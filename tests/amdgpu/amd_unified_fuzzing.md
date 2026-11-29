# AMDGPU Unified-Interface Fuzzing

## Scope

This note tracks IGT coverage for ioctl differences between the unified
AMDGPU interface and the regular AMDGPU staging tree. The comparison
snapshots were kernel branch `amd-unified-interface` at `dce7d587df52` and
staging kernel branch `amd-staging-drm-next_clean2` at `8f724a2b7d18`.

The IGT test is intentionally limited to ioctl additions or operation-level
extensions. Sysfs and debugfs are separate interfaces, not ioctl groups. No
unified sysfs/debugfs test binaries were added. The compared KFD ioctl request
numbers were unchanged, so no unified KFD fuzzer was added either.

## Implemented

`amd_unified_fuzzing.c` is registered in `tests/amdgpu/meson.build`. The
source defines unified-only numbers and payloads locally when the IGT
vendored AMDGPU UAPI header does not yet contain them (`CLOCK_COUNTERS`,
`CWSR`, `GEM_OP_OPEN_GLOBAL`, `USERQ_OP_MODIFY`, the `VM_OP_SET/CLEAR_L2_TRAP`
growth of `drm_amdgpu_vm_in`, and the trailing LDS/scratch fields of
`drm_amdgpu_info_device`). `USERQ_SIGNAL` does not need a local redefinition:
`struct drm_amdgpu_userq_signal` was checked against the unified kernel's
UAPI header directly and is byte-for-byte identical, `syncobj_points`
included.

The seven subtests currently cover:

- `clock-counters-fuzzing`: full-size and short output buffers, plus an
  invalid output pointer for `AMDGPU_INFO_CLOCK_COUNTERS`.
- `cwsr-info-fuzzing`: full-size and short buffers, plus an invalid output
  pointer for `AMDGPU_INFO_CWSR`; skips when CWSR is unsupported.
- `userq-modify-fuzzing`: unknown flags and a nonexistent queue for
  `AMDGPU_USERQ_OP_MODIFY`.
- `userq-signal-fuzzing`: invalid `queue_id` (expects `ENOENT` — confirmed
  against `amdgpu_userq_signal_ioctl()`'s `amdgpu_userq_get()` failure path,
  not `EINVAL`), an invalid `syncobj_handles` pointer, and oversized
  `num_bo_read_handles`/`num_bo_write_handles` (expects `EINVAL` from the
  `AMDGPU_USERQ_MAX_HANDLES` bound check) for `DRM_IOCTL_AMDGPU_USERQ_SIGNAL`.
- `gem-open-global-fuzzing`: invalid global ID, handle-only open, create-info
  output, and invalid output pointer for `AMDGPU_GEM_OP_OPEN_GLOBAL`; skips if
  the MMIO-remap global BO is unavailable.
- `vm-l2trap-fuzzing`: unmapped TBA/TMA, an empty TBA/TMA range for
  `AMDGPU_VM_OP_SET_L2_TRAP`, and non-zero `l2trap` fields for
  `AMDGPU_VM_OP_CLEAR_L2_TRAP` (which the kernel doc comment says must be
  zero) on `DRM_IOCTL_AMDGPU_VM`. The second-level trap handler feature is
  two new operations on the **existing** `DRM_IOCTL_AMDGPU_VM` ioctl (command
  `0x13`, unchanged between staging and the unified interface), not a
  standalone ioctl.
  `struct drm_amdgpu_vm_in` grew a union after `flags`:

  ```c
  union {
          struct { __u64 tba_va; __u64 tma_va; __u32 tba_sz; __u32 tma_sz; } l2trap;
          __u64 reserved[4];   /* keeps union at fixed 32 bytes */
  };
  ```

  This subtest is negative-only: a valid mapped TBA/TMA setup needs a real
  GPUVM mapping and is left as follow-up.
- `dev-info-aperture-fuzzing`: full-size and short buffers, an invalid output
  pointer, and a `base <= limit` sanity check on the new LDS/scratch aperture
  fields for `AMDGPU_INFO_DEV_INFO`.

The fixture probes `AMDGPU_INFO_CLOCK_COUNTERS` before running any subtest,
so a kernel without the unified interface (including staging) fails
the probe and every subtest in this binary skips before it can issue any
unified-only request.

## Required Follow-Up

1. Extend `USERQ MODIFY` with a valid create/modify/free lifecycle using
   hardware-backed queue setup. Add AQL and extended MQD-field boundary cases
   where the hardware supports them. Current coverage is still negative-only;
   nothing in the tree (checked `lib/amdgpu` and every other test) creates a
   real user queue to build on, so this needs GFX11 MQD/ring BO setup written
   from scratch against a kernel this new — deliberately left out of this
   pass as the highest-risk item (wrong MQD contents can hang the GPU).
2. `vm-l2trap-fuzzing` covers unmapped/empty TBA-TMA for `SET_L2_TRAP` and
   non-zero fields for `CLEAR_L2_TRAP`; a valid mapped TBA/TMA lifecycle case
   is still open.
3. Keep the locally defined ioctl numbers and structures synchronized with
   the unified kernel UAPI. Prefer replacing them with shared UAPI definitions
   once IGT's vendored header is updated through the appropriate process.

## Validation So Far

- `ninja -C build tests/amdgpu/amd_unified_fuzzing`: passed.
- `build/tests/amdgpu/amd_unified_fuzzing --list-subtests`: lists all seven
  subtests without issuing GPU ioctls.
- `sudo gdb -batch -ex run -ex "bt full" -args build/tests/amdgpu/amd_unified_fuzzing`
  on a unified-interface kernel (build `#108`, built 2026-11-27 17:18): all 7
  subtests report `SUCCESS`, no crash.
- Standalone re-run (no gdb) immediately after: same result, consistent; no
  concerning dmesg output.
- Staging-kernel build compatibility and runtime SKIP behavior: see "Run"
  below — tracked separately once verified there.

## Run

Build and list subtests:

```sh
cd /home/vprosyak/src/igt-gpu-tools
ninja -C build tests/amdgpu/amd_unified_fuzzing
build/tests/amdgpu/amd_unified_fuzzing --list-subtests
```

Only run the unified ioctl test against a unified-interface kernel. Do not
bypass its capability probe when running on a staging kernel. Before trusting
a run, confirm the target machine is actually booted into the kernel you
expect (`uname -r` alone isn't enough if a rebuild reused the same version
string — check `cat /proc/version` for the build timestamp against the
source tree's last build time).
