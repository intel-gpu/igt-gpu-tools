// SPDX-License-Identifier: MIT
/*
 * Fuzz ioctl operations and query IDs added or extended by the
 * unified-interface kernel and absent from staging. Keep these UAPI
 * definitions local until IGT's vendored header is updated.
 *
 * The fixture probes a distinct unified-only INFO query before any
 * unified-only request can be issued, so this test is a no-op on staging.
 */

#include "igt.h"

#include <amdgpu_drm.h>

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>

#define AMD_UNIFIED_INFO_CLOCK_COUNTERS  0x06
#define AMD_UNIFIED_INFO_CWSR            0x25
#define AMD_UNIFIED_GEM_OP_OPEN_GLOBAL   3
#define AMD_UNIFIED_GEM_GLOBAL_MMIO_REMAP 0
#define AMD_UNIFIED_USERQ_OP_MODIFY      3
#define AMD_UNIFIED_USERQ_AQL_COMPUTE    (1u << 3)

/* AMDGPU_VM_OP_SET_L2_TRAP/CLEAR_L2_TRAP are new operations on the existing
 * DRM_IOCTL_AMDGPU_VM ioctl (command number unchanged from staging). The
 * vendored drm_amdgpu_vm_in/drm_amdgpu_vm structs predate this growth (they
 * only have op/flags), so build the request locally sized to match the
 * kernel's current layout.
 */
#define AMD_UNIFIED_VM_OP_SET_L2_TRAP    4
#define AMD_UNIFIED_VM_OP_CLEAR_L2_TRAP  5

struct amd_unified_vm_in {
	uint32_t op;
	uint32_t flags;
	union {
		struct {
			uint64_t tba_va;
			uint64_t tma_va;
			uint32_t tba_sz;
			uint32_t tma_sz;
		} l2trap;
		uint64_t reserved[4];
	};
};

struct amd_unified_vm_out {
	uint64_t flags;
};

union amd_unified_vm {
	struct amd_unified_vm_in in;
	struct amd_unified_vm_out out;
};

#define AMD_UNIFIED_IOCTL_VM \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_AMDGPU_VM, union amd_unified_vm)

/* AMDGPU_INFO_DEV_INFO is an existing query; the unified kernel appends four
 * new fields (LDS/scratch aperture) after drm_amdgpu_info_device's last
 * vendored field (userq_ip_mask). Append them locally to reach past where
 * the vendored header ends.
 */
struct amd_unified_info_device_tail {
	struct drm_amdgpu_info_device base;
	uint64_t lds_base;
	uint64_t lds_limit;
	uint64_t scratch_base;
	uint64_t scratch_limit;
};

struct amd_unified_clock_counters {
	uint64_t gpu_clock_counter;
	uint64_t cpu_clock_counter;
	uint64_t system_clock_counter;
	uint64_t system_clock_freq;
};

struct amd_unified_cwsr_info {
	uint32_t ctl_stack_size;
	uint32_t dbg_mem_size;
	uint32_t min_save_area_size;
};

/* Probe a distinct unified-only INFO query before issuing any unified-only
 * request.
 */
static bool
unified_interface_present(int fd)
{
	struct amd_unified_clock_counters counters = {};
	struct drm_amdgpu_info info = {};

	info.return_pointer = (uintptr_t)&counters;
	info.return_size = sizeof(counters);
	info.query = AMD_UNIFIED_INFO_CLOCK_COUNTERS;

	return drmIoctl(fd, DRM_IOCTL_AMDGPU_INFO, &info) == 0;
}

/* Shared setup lets INFO tests vary output size and pointer to exercise
 * successful copyout and EFAULT handling. */
static int
query_info(int fd, uint32_t query, void *buffer, uint32_t size)
{
	struct drm_amdgpu_info info = {};

	info.return_pointer = (uintptr_t)buffer;
	info.return_size = size;
	info.query = query;

	return drmIoctl(fd, DRM_IOCTL_AMDGPU_INFO, &info);
}

/* CLOCK_COUNTERS returns synchronized CPU/GPU/system counters. A short result
 * is accepted; an invalid output pointer should return EFAULT, not crash.
 */
static void
fuzz_clock_counters(int fd)
{
	struct amd_unified_clock_counters counters;
	int ret;

	ret = query_info(fd, AMD_UNIFIED_INFO_CLOCK_COUNTERS,
			 &counters, sizeof(counters));
	igt_assert_f(ret == 0, "CLOCK_COUNTERS query failed: errno=%d\n", errno);

	ret = query_info(fd, AMD_UNIFIED_INFO_CLOCK_COUNTERS, &counters, 1);
	igt_assert_f(ret == 0, "short CLOCK_COUNTERS query failed: errno=%d\n",
		     errno);

	errno = 0;
	ret = query_info(fd, AMD_UNIFIED_INFO_CLOCK_COUNTERS,
			 (void *)(uintptr_t)1, sizeof(counters));
	igt_assert_f(ret == -1 && errno == EFAULT,
		     "invalid CLOCK_COUNTERS output pointer: ret=%d errno=%d\n",
		     ret, errno);
}

/* CWSR reports per-process save-area sizes. Unsupported devices/processes
 * return EOPNOTSUPP and should skip; supported paths must handle copyout errors.
 */
static void
fuzz_cwsr_info(int fd)
{
	struct amd_unified_cwsr_info cwsr;
	int ret;

	errno = 0;
	ret = query_info(fd, AMD_UNIFIED_INFO_CWSR, &cwsr, sizeof(cwsr));
	if (ret == -1 && errno == EOPNOTSUPP) {
		igt_skip("CWSR is unavailable on this device/process\n");
		return;
	}
	igt_assert_f(ret == 0, "CWSR query failed: errno=%d\n", errno);

	ret = query_info(fd, AMD_UNIFIED_INFO_CWSR, &cwsr, 1);
	igt_assert_f(ret == 0, "short CWSR query failed: errno=%d\n", errno);

	errno = 0;
	ret = query_info(fd, AMD_UNIFIED_INFO_CWSR,
			 (void *)(uintptr_t)1, sizeof(cwsr));
	igt_assert_f(ret == -1 && errno == EFAULT,
		     "invalid CWSR output pointer: ret=%d errno=%d\n", ret, errno);
}

/* DEV_INFO is an existing query that the unified kernel extends with
 * trailing LDS/scratch aperture fields - an operation-level extension to an
 * existing ioctl, not a new one. It still runs behind the fixture's
 * unified_interface_present() check along with every other subtest here, so
 * it stays a no-op on staging like the rest of this file.
 */
static void
fuzz_dev_info_aperture(int fd)
{
	struct amd_unified_info_device_tail dev = {};
	int ret;

	ret = query_info(fd, AMDGPU_INFO_DEV_INFO, &dev, sizeof(dev));
	igt_assert_f(ret == 0, "DEV_INFO query failed: errno=%d\n", errno);

	if (!dev.lds_base && !dev.lds_limit &&
	    !dev.scratch_base && !dev.scratch_limit) {
		igt_skip("LDS/scratch aperture fields are unpopulated on this ASIC\n");
		return;
	}

	igt_assert_f(dev.lds_base <= dev.lds_limit,
		     "LDS aperture inverted: base=0x%llx limit=0x%llx\n",
		     (unsigned long long)dev.lds_base,
		     (unsigned long long)dev.lds_limit);
	igt_assert_f(dev.scratch_base <= dev.scratch_limit,
		     "scratch aperture inverted: base=0x%llx limit=0x%llx\n",
		     (unsigned long long)dev.scratch_base,
		     (unsigned long long)dev.scratch_limit);

	ret = query_info(fd, AMDGPU_INFO_DEV_INFO, &dev, 1);
	igt_assert_f(ret == 0, "short DEV_INFO query failed: errno=%d\n", errno);

	errno = 0;
	ret = query_info(fd, AMDGPU_INFO_DEV_INFO, (void *)(uintptr_t)1, sizeof(dev));
	igt_assert_f(ret == -1 && errno == EFAULT,
		     "invalid DEV_INFO output pointer: ret=%d errno=%d\n", ret, errno);
}

/* MODIFY is new on the existing USERQ ioctl. These malformed cases reach flag
 * validation and queue lookup; valid lifecycle setup remains hardware-dependent.
 */
static void
fuzz_userq_modify(int fd)
{
	union drm_amdgpu_userq userq = {};
	int ret;

	userq.in.op = AMD_UNIFIED_USERQ_OP_MODIFY;
	userq.in.ip_type = AMDGPU_HW_IP_COMPUTE;
	userq.in.flags = UINT32_C(1) << 31;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_USERQ, &userq);
	if (ret == -1 && errno == EOPNOTSUPP)
		igt_skip("USERQ is unavailable on this device\n");
	igt_assert_f(ret == -1 && errno == EINVAL,
		     "USERQ MODIFY unknown flags: ret=%d errno=%d\n", ret, errno);

	memset(&userq, 0, sizeof(userq));
	userq.in.op = AMD_UNIFIED_USERQ_OP_MODIFY;
	userq.in.queue_id = UINT32_MAX;
	userq.in.ip_type = AMDGPU_HW_IP_COMPUTE;
	userq.in.queue_va = 0x1000;
	userq.in.queue_size = 0x1000;
	userq.in.rptr_va = 0x1000;
	userq.in.wptr_va = 0x1008;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_USERQ, &userq);
	igt_assert_f(ret == -1 && errno == EINVAL,
		     "USERQ MODIFY nonexistent queue: ret=%d errno=%d\n", ret,
		     errno);
}

/* SIGNAL already exists on the staging kernel; struct drm_amdgpu_userq_signal
 * is identical between the vendored header and the unified kernel's current
 * UAPI (verified against both), so this fuzzes it directly with no local
 * redefinition needed.
 */
static void
fuzz_userq_signal(int fd)
{
	struct drm_amdgpu_userq_signal signal = {};
	int ret;

	signal.queue_id = UINT32_MAX;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_USERQ_SIGNAL, &signal);
	igt_assert_f(ret == -1 && errno == ENOENT,
		     "SIGNAL invalid queue_id: ret=%d errno=%d\n", ret, errno);

	memset(&signal, 0, sizeof(signal));
	signal.num_syncobj_handles = 1;
	signal.syncobj_handles = 0x1;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_USERQ_SIGNAL, &signal);
	igt_assert_f(ret == -1 && (errno == EFAULT || errno == EINVAL),
		     "SIGNAL invalid syncobj_handles pointer: ret=%d errno=%d\n",
		     ret, errno);

	memset(&signal, 0, sizeof(signal));
	signal.num_bo_read_handles = UINT32_MAX;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_USERQ_SIGNAL, &signal);
	igt_assert_f(ret == -1 && errno == EINVAL,
		     "SIGNAL oversized num_bo_read_handles: ret=%d errno=%d\n",
		     ret, errno);

	memset(&signal, 0, sizeof(signal));
	signal.num_bo_write_handles = UINT32_MAX;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_USERQ_SIGNAL, &signal);
	igt_assert_f(ret == -1 && errno == EINVAL,
		     "SIGNAL oversized num_bo_write_handles: ret=%d errno=%d\n",
		     ret, errno);
}

static void
close_gem_handle(int fd, uint32_t handle)
{
	struct drm_gem_close close_args = { .handle = handle };

	if (handle)
		igt_assert_eq(drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &close_args), 0);
}

/* OPEN_GLOBAL is a new GEM_OP value, not a new command. It returns a per-file
 * handle and optionally copies the BO metadata to args.value.
 */
static void
fuzz_gem_open_global(int fd)
{
	struct drm_amdgpu_gem_op args = {};
	uint8_t create_info[64] = {};
	int ret;

	args.op = AMD_UNIFIED_GEM_OP_OPEN_GLOBAL;
	args.handle = UINT32_MAX;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_GEM_OP, &args);
	igt_assert_f(ret == -1,
		     "OPEN_GLOBAL accepted invalid global id: ret=%d errno=%d\n",
		     ret, errno);

	args.handle = AMD_UNIFIED_GEM_GLOBAL_MMIO_REMAP;
	args.value = 0;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_GEM_OP, &args);
	if (ret == -1 && (errno == EOPNOTSUPP || errno == ENODEV))
		igt_skip("MMIO remap global BO is unavailable\n");
	igt_assert_f(ret == 0, "OPEN_GLOBAL handle-only request failed: errno=%d\n",
		     errno);
	close_gem_handle(fd, args.handle);

	memset(&args, 0, sizeof(args));
	args.op = AMD_UNIFIED_GEM_OP_OPEN_GLOBAL;
	args.handle = AMD_UNIFIED_GEM_GLOBAL_MMIO_REMAP;
	args.value = (uintptr_t)create_info;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_GEM_OP, &args);
	igt_assert_f(ret == 0, "OPEN_GLOBAL create-info request failed: errno=%d\n",
		     errno);
	close_gem_handle(fd, args.handle);

	args.handle = AMD_UNIFIED_GEM_GLOBAL_MMIO_REMAP;
	args.value = 1;
	errno = 0;
	ret = drmIoctl(fd, DRM_IOCTL_AMDGPU_GEM_OP, &args);
	igt_assert_f(ret == -1 && errno == EFAULT,
		     "OPEN_GLOBAL invalid output pointer: ret=%d errno=%d\n", ret,
		     errno);
}

/* SET_L2_TRAP/CLEAR_L2_TRAP install or remove the second-level trap handler
 * for a GPUVM. Both require the first-level CWSR handler to be available
 * (EOPNOTSUPP otherwise), and SET_L2_TRAP requires a non-empty TBA/TMA range
 * actually mapped in this GPUVM. Keep this negative-only: a valid mapped
 * TBA/TMA setup needs real GPUVM mappings, out of scope here.
 */
static void
fuzz_vm_l2trap(int fd)
{
	union amd_unified_vm vm = {};
	int ret;

	vm.in.op = AMD_UNIFIED_VM_OP_SET_L2_TRAP;
	vm.in.l2trap.tba_va = 0x1000;
	vm.in.l2trap.tma_va = 0x2000;
	vm.in.l2trap.tba_sz = 0x1000;
	vm.in.l2trap.tma_sz = 0x1000;
	errno = 0;
	ret = drmIoctl(fd, AMD_UNIFIED_IOCTL_VM, &vm);
	if (ret == -1 && errno == EOPNOTSUPP) {
		igt_skip("Second-level trap handler is unavailable (no CWSR)\n");
		return;
	}
	igt_assert_f(ret == -1 && errno == EINVAL,
		     "SET_L2_TRAP accepted unmapped TBA/TMA: ret=%d errno=%d\n",
		     ret, errno);

	memset(&vm, 0, sizeof(vm));
	vm.in.op = AMD_UNIFIED_VM_OP_SET_L2_TRAP;
	vm.in.l2trap.tba_va = 0x1000;
	vm.in.l2trap.tma_va = 0x2000;
	errno = 0;
	ret = drmIoctl(fd, AMD_UNIFIED_IOCTL_VM, &vm);
	igt_assert_f(ret == -1 && errno == EINVAL,
		     "SET_L2_TRAP accepted empty TBA/TMA range: ret=%d errno=%d\n",
		     ret, errno);

	memset(&vm, 0, sizeof(vm));
	vm.in.op = AMD_UNIFIED_VM_OP_CLEAR_L2_TRAP;
	vm.in.l2trap.tba_va = 0x1000;
	errno = 0;
	ret = drmIoctl(fd, AMD_UNIFIED_IOCTL_VM, &vm);
	igt_assert_f(ret == -1 && errno == EINVAL,
		     "CLEAR_L2_TRAP accepted non-zero l2trap fields: ret=%d errno=%d\n",
		     ret, errno);
}

int igt_main()
{
	int fd = -1;

	igt_fixture() {
		fd = drm_open_driver(DRIVER_AMDGPU);
		igt_require(unified_interface_present(fd));
	}

	igt_subtest("clock-counters-fuzzing")
		fuzz_clock_counters(fd);

	igt_subtest("cwsr-info-fuzzing")
		fuzz_cwsr_info(fd);

	igt_subtest("userq-modify-fuzzing")
		fuzz_userq_modify(fd);

	igt_subtest("userq-signal-fuzzing")
		fuzz_userq_signal(fd);

	igt_subtest("gem-open-global-fuzzing")
		fuzz_gem_open_global(fd);

	igt_subtest("vm-l2trap-fuzzing")
		fuzz_vm_l2trap(fd);

	igt_subtest("dev-info-aperture-fuzzing")
		fuzz_dev_info_aperture(fd);

	igt_fixture()
		drm_close_driver(fd);
}
