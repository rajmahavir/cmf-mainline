/*
 * nosidshim: LD_PRELOAD for the stock fingerprint HAL in the CMF FP sandbox.
 * The host kernel has no LSM, so a binder node that requests caller security
 * contexts makes every incoming transaction fail (-EOPNOTSUPP). Make libbinder
 * never request them. Build like selinuxshim.c (no version script).
 */
#define EXPORT __attribute__((visibility("default")))
EXPORT int _ZN7android7BBinder15isRequestingSidEv(void *self) { (void)self; return 0; }
EXPORT void _ZN7android7BBinder16setRequestingSidEb(void *self, int on) { (void)self; (void)on; }

/*
 * MediaTek CPU-boost client (libmtkperf_client_vendor.so): on each finger-down the HAL calls
 * perf_lock_acq(), which waits forever for IMtkPowerService (absent in the sandbox), so capture
 * never starts before the finger lifts (HAL then reports TOO_FAST). No-op the boost instead.
 */
EXPORT int perf_lock_acq(int handle, int duration, int *list, int num)
{ (void)duration; (void)list; (void)num; return handle > 0 ? handle : 1; }
EXPORT int perf_lock_rel(int handle) { (void)handle; return 0; }
EXPORT int perf_lock_rel_async(int handle) { (void)handle; return 0; }
