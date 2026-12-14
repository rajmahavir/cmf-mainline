/*
 * fpprops: Stage 105 FP M4 helper (getSensorProps dump); based on the M3.3 test client, loaded with LD_PRELOAD into
 * /system/bin/service inside the CMF read-only sandbox (its constructor runs,
 * then exits the process). It talks to the stock AIDL fingerprint HAL through
 * libbinder_ndk: IFingerprint.createSession(sensor 0, user 0, cb) and
 * ISession.detectInteraction(), then simulates the touch screen with
 * onPointerDown/onPointerUp while the owner holds a finger on the sensor.
 * It never enrolls or authenticates, and prints only callback codes.
 * Build (freestanding, linked against stub libs for DT_NEEDED only):
 *   clang --target=aarch64-linux-android34 -nostdlib -shared -fPIC -fuse-ld=lld -O2 \
 *         -o libfpclient.so fpclient.c -L stubs -lbinder_ndk
 */
typedef int int32_t; typedef long long int64_t; typedef unsigned int uint32_t; typedef signed char int8_t;
typedef struct AIBinder AIBinder; typedef struct AIBinder_Class AIBinder_Class;
typedef struct AParcel AParcel; typedef struct AStatus AStatus;
typedef int32_t binder_status_t; typedef uint32_t transaction_code_t;

extern AIBinder_Class *AIBinder_Class_define(const char *, void *(*)(void *), void (*)(void *),
	binder_status_t (*)(AIBinder *, transaction_code_t, const AParcel *, AParcel *));
extern AIBinder *AIBinder_new(const AIBinder_Class *, void *);
extern void AIBinder_markVintfStability(AIBinder *);
extern AIBinder *AServiceManager_getService(const char *);
extern int AIBinder_associateClass(AIBinder *, const AIBinder_Class *);
extern binder_status_t AIBinder_prepareTransaction(AIBinder *, AParcel **);
extern binder_status_t AIBinder_transact(AIBinder *, transaction_code_t, AParcel **, AParcel **, uint32_t);
extern binder_status_t AParcel_writeInt32(AParcel *, int32_t);
extern binder_status_t AParcel_writeFloat(AParcel *, float);
extern binder_status_t AParcel_writeStrongBinder(AParcel *, AIBinder *);
extern binder_status_t AParcel_readStrongBinder(const AParcel *, AIBinder **);
extern binder_status_t AParcel_readByte(const AParcel *, int8_t *);
extern binder_status_t AParcel_readInt32(const AParcel *, int32_t *);
extern binder_status_t AParcel_readStatusHeader(const AParcel *, AStatus **);
extern binder_status_t AParcel_writeStatusHeader(AParcel *, const AStatus *);
extern binder_status_t AParcel_writeString(AParcel *, const char *, int32_t);
extern int AStatus_isOk(const AStatus *);
extern int32_t AStatus_getExceptionCode(const AStatus *);
extern int32_t AStatus_getServiceSpecificError(const AStatus *);
extern AStatus *AStatus_newOk(void);
extern void AStatus_delete(AStatus *);
extern void AParcel_delete(AParcel *);
extern void ABinderProcess_setThreadPoolMaxThreadCount(uint32_t);
extern void ABinderProcess_startThreadPool(void);
extern int32_t AParcel_getDataSize(const AParcel *);
extern binder_status_t AParcel_marshal(const AParcel *, unsigned char *, unsigned long, unsigned long);

static long sc3(long n, long a, long b, long c)
{ register long x8 __asm__("x8") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory"); return x0; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { sc3(64, 2, (long)s, slen(s)); }
static void outn(long v) { char b[24]; int i = 23; int neg = v < 0; unsigned long u = neg ? -v : v; b[i] = 0;
  do { b[--i] = '0' + u % 10; u /= 10; } while (u); if (neg) b[--i] = '-'; out(b + i); }
static void sleep_ms(long ms) { long ts[2] = { ms / 1000, (ms % 1000) * 1000000 }; sc3(101, (long)ts, 0, 0); }

static const char *cbname(transaction_code_t c)
{
	static const char *n[] = { "?", "onChallengeGenerated", "onChallengeRevoked", "onAcquired", "onError",
		"onEnrollmentProgress", "onAuthenticationSucceeded", "onAuthenticationFailed", "onLockoutTimed",
		"onLockoutPermanent", "onLockoutCleared", "onInteractionDetected", "onEnrollmentsEnumerated",
		"onEnrollmentsRemoved", "onAuthenticatorIdRetrieved", "onAuthenticatorIdInvalidated", "onSessionClosed" };
	return c < 17 ? n[c] : "other";
}
static binder_status_t cb_transact(AIBinder *b, transaction_code_t code, const AParcel *in, AParcel *o)
{
	(void)b;
	if (code == 0xfffffe || code == 0xfffffd) { /* getInterfaceVersion / getInterfaceHash */
		AStatus *ok = AStatus_newOk(); AParcel_writeStatusHeader(o, ok); AStatus_delete(ok);
		if (code == 0xfffffe) AParcel_writeInt32(o, 3); else AParcel_writeString(o, "notfrozen", 9);
		return 0;
	}
	out("CB "); out(cbname(code));
	if (code == 3 || code == 4) { /* onAcquired(byte info, int vendor) / onError(byte error, int vendor) */
		int8_t a = 0; int32_t v = 0; AParcel_readByte(in, &a); AParcel_readInt32(in, &v);
		out(" code="); outn(a); out(" vendor="); outn(v);
	}
	out("\n");
	AStatus *ok = AStatus_newOk(); AParcel_writeStatusHeader(o, ok); AStatus_delete(ok);
	return 0;
}
static void *nop_create(void *a) { return a; }
static void nop_destroy(void *a) { (void)a; }
static binder_status_t nop_transact(AIBinder *b, transaction_code_t c, const AParcel *i, AParcel *o)
{ (void)b; (void)c; (void)i; (void)o; return -1; }

static AParcel *call(AIBinder *b, transaction_code_t code, AParcel *in, const char *what)
{
	AParcel *reply = 0; AStatus *st = 0;
	binder_status_t r = AIBinder_transact(b, code, &in, &reply, 0);
	out(what); out(": transact="); outn(r);
	if (r == 0 && reply && AParcel_readStatusHeader(reply, &st) == 0) {
		out(" ok="); outn(AStatus_isOk(st)); out(" exc="); outn(AStatus_getExceptionCode(st));
		out(" svc="); outn(AStatus_getServiceSpecificError(st)); AStatus_delete(st);
	}
	out("\n");
	return reply;
}

__attribute__((constructor)) static void fpprops_main(void)
{
	AIBinder_Class *cF = AIBinder_Class_define("android.hardware.biometrics.fingerprint.IFingerprint", nop_create, nop_destroy, nop_transact);
	AIBinder *fp = AServiceManager_getService("android.hardware.biometrics.fingerprint.IFingerprint/default");
	out("fpprops: IFingerprint "); out(fp ? "found\n" : "MISSING\n"); if (!fp) goto done;
	AIBinder_associateClass(fp, cF);
	AParcel *in = 0; AIBinder_prepareTransaction(fp, &in);
	AParcel *rep = call(fp, 1, in, "getSensorProps");
	if (rep) {
		static unsigned char buf[4096]; int32_t n = AParcel_getDataSize(rep); if (n > 4096) n = 4096;
		AParcel_marshal(rep, buf, 0, n);
		out("fpprops: reply bytes="); outn(n); out("\n");
		for (int i = 0; i + 4 <= n; i += 4) {
			int32_t v = buf[i] | buf[i+1] << 8 | buf[i+2] << 16 | buf[i+3] << 24;
			out("W "); outn(i); out(" "); outn(v); out(" ");
			for (int k = 0; k < 4; k++) { char c[2] = { (buf[i+k] >= 32 && buf[i+k] < 127) ? buf[i+k] : '.', 0 }; out(c); }
			out("\n");
		}
	}
done:
	out("fpprops: done\n");
	sc3(94, 0, 0, 0);
}
