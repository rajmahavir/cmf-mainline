/*
 * propshim: LD_PRELOAD for bionic processes in the CMF read-only Android chroot.
 * Serves properties from /cmf/props (key=value lines built from the real
 * build.prop files), logs every lookup to stderr, and accepts property_set
 * without persisting anything. Freestanding: no libc, raw syscalls only.
 * Build: clang --target=aarch64-linux-android34 -nostdlib -shared -fPIC \
 *        -fuse-ld=lld -O2 -o libpropshim.so propshim.c
 */
typedef unsigned long size_t;
typedef long ssize_t;
typedef unsigned int uint32_t;

#define PROPS_PATH "/cmf/props"
#define BUF_MAX (512 * 1024)
#define MAX_PROPS 8192
#define VAL_MAX 92 /* PROP_VALUE_MAX */

static long sys3(long n, long a, long b, long c)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
	return x0;
}
static long sys4(long n, long a, long b, long c, long d)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
	return x0;
}
#define SYS_openat 56
#define SYS_close 57
#define SYS_read 63
#define SYS_write 64
#define AT_FDCWD (-100)

static size_t slen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void out(const char *s) { sys3(SYS_write, 2, (long)s, (long)slen(s)); }

struct prop { const char *name; const char *value; };
static char buf[BUF_MAX];
static struct prop props[MAX_PROPS];
static int nprops = -1;

static void load(void)
{
	long fd, n, len = 0;
	char *p, *end;

	nprops = 0;
	fd = sys4(SYS_openat, AT_FDCWD, (long)PROPS_PATH, 0, 0);
	if (fd < 0) { out("[propshim] cannot open " PROPS_PATH "\n"); return; }
	while (len < BUF_MAX - 1 && (n = sys3(SYS_read, fd, (long)(buf + len), BUF_MAX - 1 - len)) > 0)
		len += n;
	sys3(SYS_close, fd, 0, 0);
	buf[len] = 0;
	p = buf; end = buf + len;
	while (p < end && nprops < MAX_PROPS) {
		char *line = p, *eq = 0;
		while (p < end && *p != '\n') { if (!eq && *p == '=') eq = p; p++; }
		if (p < end) *p++ = 0;
		if (line[0] == '#' || !eq || eq == line) continue;
		*eq = 0;
		props[nprops].name = line;
		props[nprops].value = eq + 1;
		nprops++;
	}
}

static const struct prop *lookup(const char *name)
{
	int i;
	if (nprops < 0) load();
	/* last definition wins, like init's build.prop loading order */
	for (i = nprops - 1; i >= 0; i--)
		if (seq(props[i].name, name)) return &props[i];
	return 0;
}

static void logq(const char *what, const char *name, const char *val)
{
	out("[propshim] "); out(what); out(" "); out(name);
	out(val ? " = " : " (unset)"); if (val) out(val); out("\n");
}

static int copyval(char *dst, const char *src)
{
	int n = 0;
	while (src[n] && n < VAL_MAX - 1) { dst[n] = src[n]; n++; }
	dst[n] = 0;
	return n;
}

__attribute__((visibility("default")))
int __system_property_get(const char *name, char *value)
{
	const struct prop *p = lookup(name);
	logq("get", name, p ? p->value : 0);
	if (!p) { value[0] = 0; return 0; }
	return copyval(value, p->value);
}

__attribute__((visibility("default")))
const void *__system_property_find(const char *name)
{
	const struct prop *p = lookup(name);
	logq("find", name, p ? p->value : 0);
	return p;
}

__attribute__((visibility("default")))
void __system_property_read_callback(const void *pi,
		void (*cb)(void *cookie, const char *name, const char *value, uint32_t serial),
		void *cookie)
{
	const struct prop *p = pi;
	if (p) cb(cookie, p->name, p->value, 0);
}

__attribute__((visibility("default")))
int __system_property_read(const void *pi, char *name, char *value)
{
	const struct prop *p = pi;
	if (!p) return -1;
	if (name) { int i = 0; while (p->name[i] && i < 31) { name[i] = p->name[i]; i++; } name[i] = 0; }
	return copyval(value, p->value);
}

/* Never persisted: logged only, so the TEE daemon can "announce" readiness. */
__attribute__((visibility("default")))
int __system_property_set(const char *name, const char *value)
{
	logq("SET(ignored)", name, value);
	return 0;
}
