/*
 * binderctxshim: LD_PRELOAD (servicemanager only) for the CMF FP M3 sandbox.
 * Build: clang --target=aarch64-linux-android34 -nostdlib -shared -fPIC \
 *        -fuse-ld=lld -O2 -Wl,--version-script=binderctxshim.map -o libbinderctxshim.so binderctxshim.c
 * (ioctl must be exported as ioctl@@LIBC to interpose bionic's versioned symbol.)
 */
#define EXPORT __attribute__((visibility("default")))

/*
 * Binder: servicemanager asks for per-transaction security contexts with
 * BINDER_SET_CONTEXT_MGR_EXT; without an LSM the kernel then fails every
 * transaction (-EOPNOTSUPP). Refuse only that ioctl so libbinder falls back
 * to the plain BINDER_SET_CONTEXT_MGR. Every other ioctl goes straight to the
 * kernel.
 */
extern int *__errno(void);
#define BINDER_SET_CONTEXT_MGR_EXT 0x4018620du /* _IOW('b', 13, struct flat_binder_object) */
static long raw_ioctl(long fd, long req, long arg)
{
	register long x8 __asm__("x8") = 29; /* __NR_ioctl */
	register long x0 __asm__("x0") = fd;
	register long x1 __asm__("x1") = req;
	register long x2 __asm__("x2") = arg;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
	return x0;
}
EXPORT int ioctl(int fd, int req, ...)
{
	__builtin_va_list ap;
	long arg, r;
	__builtin_va_start(ap, req);
	arg = __builtin_va_arg(ap, long);
	__builtin_va_end(ap);
	if ((unsigned int)req == BINDER_SET_CONTEXT_MGR_EXT) {
		*__errno() = 22; /* EINVAL */
		return -1;
	}
	r = raw_ioctl(fd, req, arg);
	if (r < 0 && r > -4096) {
		*__errno() = (int)-r;
		return -1;
	}
	return (int)r;
}
