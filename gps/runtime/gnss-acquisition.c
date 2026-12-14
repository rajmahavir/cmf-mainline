/* Build on arm64 with gcc -shared -nostdlib -fno-stack-protector -fPIC -O2
 * -Wl,--hash-style=both -o libgnss-acquisition.so gnss-acquisition.c.
 */
#include <stddef.h>
#include <sys/types.h>

struct dl_info {
    const char *filename;
    void *base;
    const char *symbol;
    void *symbol_address;
};

extern int dladdr(const void *address, struct dl_info *info);
extern void *dlsym(void *handle, const char *name);
extern int strcmp(const char *a, const char *b);
extern ssize_t write(int fd, const void *buffer, size_t size);

int mtk_gps_set_param(unsigned int type, const void *value)
{
    int (*stock_set_param)(unsigned int, const void *) = dlsym((void *)-1, "mtk_gps_set_param");
    if (!stock_set_param)
        return -1;

    enum { RESTART_PARAMETER = 5, AUTOMATIC_RETRY = 1 };
    unsigned int restart_mode = 0;
    if (type == RESTART_PARAMETER && value)
        __builtin_memcpy(&restart_mode, value, sizeof(restart_mode));

    /* Match the automatic retry call site. Forward explicit restart requests. */
    if (restart_mode == AUTOMATIC_RETRY) {
        struct dl_info origin = {0};
        const void *caller = __builtin_return_address(0);
        if (dladdr(caller, &origin) && origin.filename &&
            strcmp(origin.filename, "/vendor/lib64/mt6878/libmnl.so") == 0 &&
            (unsigned long)caller - (unsigned long)origin.base == 0x551df0) {
            static const char note[] = "[gnss-acquisition] skipped stock automatic acquisition restart\n";
            write(2, note, sizeof(note) - 1);
            return 0;
        }
    }
    return stock_set_param(type, value);
}
