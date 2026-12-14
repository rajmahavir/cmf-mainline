/*
 * selinuxshim: LD_PRELOAD for Android's servicemanager in the CMF read-only
 * Android chroot (Stage 105 FP M3). The host kernel has no SELinux, so
 * servicemanager's CHECK(selinux_status_open(true) >= 0) aborts. Inside this
 * private sandbox only, answer "SELinux present, everything allowed":
 * every context is the same fixed string, every access check passes.
 * Freestanding (no libc); build like gps/runtime/propshim.c:
 *   clang --target=aarch64-linux-android34 -nostdlib -shared -fPIC \
 *         -fuse-ld=lld -O2 -o libselinuxshim.so selinuxshim.c
 */
typedef unsigned long size_t;
static char ctx[] = "u:r:cmf_sandbox:s0";
static int handle_dummy;

#define EXPORT __attribute__((visibility("default")))
EXPORT int is_selinux_enabled(void) { return 1; }
EXPORT int selinux_status_open(int fallback) { (void)fallback; return 0; }
EXPORT int selinux_status_updated(void) { return 0; }
EXPORT void selinux_status_close(void) {}
EXPORT int selinux_status_getenforce(void) { return 0; }
EXPORT int security_getenforce(void) { return 0; }
EXPORT int getcon(char **c) { *c = ctx; return 0; }
EXPORT int getpidcon(int pid, char **c) { (void)pid; *c = ctx; return 0; }
EXPORT int getpeercon(int fd, char **c) { (void)fd; *c = ctx; return 0; }
EXPORT void freecon(char *c) { (void)c; }
EXPORT int selinux_check_access(const char *s, const char *t, const char *cls, const char *perm, void *aux)
{ (void)s; (void)t; (void)cls; (void)perm; (void)aux; return 0; }
EXPORT void selinux_set_callback(int type, void *cb) { (void)type; (void)cb; }
EXPORT void *selinux_android_service_context_handle(void) { return &handle_dummy; }
EXPORT void *selinux_android_vendor_service_context_handle(void) { return &handle_dummy; }
EXPORT void *selinux_android_hw_service_context_handle(void) { return &handle_dummy; }
EXPORT int selabel_lookup(void *h, char **c, const char *key, int type)
{ (void)h; (void)key; (void)type; *c = ctx; return 0; }
EXPORT void selabel_close(void *h) { (void)h; }


/*
 * With the plain context manager (see binderctxshim.c) the kernel sends no
 * caller security ID, and servicemanager aborts ("Did not get context from
 * PID"). Interpose libbinder's const char *IPCThreadState::getCallingSid() const
 * so every caller has the same fixed sandbox context.
 */
EXPORT const char *_ZNK7android14IPCThreadState13getCallingSidEv(const void *self)
{ (void)self; return ctx; }
