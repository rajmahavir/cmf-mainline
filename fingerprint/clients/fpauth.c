/*
 * fpauth: Stage 105 FP M5 match test: repeated ISession.authenticate, pointer events follow FOD; prints outcomes only (Linux-only RAM store; no images/templates/scores printed); based on the M3.3 test client, loaded with LD_PRELOAD into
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
extern binder_status_t AParcel_writeInt64(AParcel *, int64_t);
extern binder_status_t AParcel_readInt64(const AParcel *, int64_t *);
extern binder_status_t AParcel_writeByteArray(AParcel *, const int8_t *, int32_t);
extern int32_t AParcel_getDataPosition(const AParcel *);
extern binder_status_t AParcel_setDataPosition(const AParcel *, int32_t);
extern binder_status_t AParcel_appendFrom(const AParcel *, AParcel *, int32_t, int32_t);

static long sc3(long n, long a, long b, long c)
{ register long x8 __asm__("x8") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory"); return x0; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { sc3(64, 2, (long)s, slen(s)); }
static void outn(long v) { char b[24]; int i = 23; int neg = v < 0; unsigned long u = neg ? -v : v; b[i] = 0;
  do { b[--i] = '0' + u % 10; u /= 10; } while (u); if (neg) b[--i] = '-'; out(b + i); }
static void sleep_ms(long ms) { long ts[2] = { ms / 1000, (ms % 1000) * 1000000 }; sc3(101, (long)ts, 0, 0); }

static volatile int64_t challenge;
static volatile int n_ok, n_fail, n_err, need_restart;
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
	if (code == 6) { n_ok++; need_restart = 1; }
	if (code == 7) n_fail++;
	if (code == 4) { n_err++; need_restart = 1; }
	out("CB "); out(cbname(code));
	if (code == 1) { int64_t ch = 0; AParcel_readInt64(in, &ch); challenge = ch; out(" (challenge received)"); }
	if (code == 5) { int32_t id = 0, rem = 0; AParcel_readInt32(in, &id); AParcel_readInt32(in, &rem); out(" remaining="); outn(rem); }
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



static long sc4(long n, long a, long b, long c, long d)
{ register long x8 __asm__("x8") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c, x3 __asm__("x3") = d;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory"); return x0; }
static AIBinder_Class *cls(const char *d) { return AIBinder_Class_define(d, nop_create, nop_destroy, nop_transact); }
static AIBinder *svc(const char *name, const char *desc)
{ AIBinder *b = AServiceManager_getService(name); out("svc "); out(name); out(b ? " found\n" : " MISSING\n"); if (b) AIBinder_associateClass(b, cls(desc)); return b; }
/* send; returns reply positioned after an OK status header, or 0 */
static AParcel *txn(AIBinder *b, transaction_code_t code, AParcel *in, const char *what)
{
	AParcel *reply = 0; AStatus *st = 0; int ok = 0;
	binder_status_t r = AIBinder_transact(b, code, &in, &reply, 0);
	out(what); out(": transact="); outn(r);
	if (r == 0 && reply && AParcel_readStatusHeader(reply, &st) == 0) {
		ok = AStatus_isOk(st); out(" ok="); outn(ok); out(" exc="); outn(AStatus_getExceptionCode(st));
		out(" svc="); outn(AStatus_getServiceSpecificError(st)); AStatus_delete(st);
	}
	out("\n");
	if (!ok && reply) { AParcel_delete(reply); reply = 0; }
	return reply;
}
static int pad4(int n) { return (n + 3) & ~3; }

__attribute__((constructor)) static void fpauth_main(void)
{
	ABinderProcess_setThreadPoolMaxThreadCount(2); ABinderProcess_startThreadPool();
	AIBinder *fp = svc("android.hardware.biometrics.fingerprint.IFingerprint/default", "android.hardware.biometrics.fingerprint.IFingerprint");
	if (!fp) goto done;
	AIBinder_Class *cS = cls("android.hardware.biometrics.fingerprint.ISession");
	AIBinder_Class *cCb = AIBinder_Class_define("android.hardware.biometrics.fingerprint.ISessionCallback", nop_create, nop_destroy, cb_transact);
	AParcel *in = 0, *rep;
	AIBinder *cb = AIBinder_new(cCb, 0); AIBinder_markVintfStability(cb);
	in = 0; AIBinder_prepareTransaction(fp, &in); AParcel_writeInt32(in, 0); AParcel_writeInt32(in, 0); AParcel_writeStrongBinder(in, cb);
	rep = txn(fp, 2, in, "IFingerprint.createSession(0,0)"); if (!rep) goto done;
	AIBinder *sess = 0; AParcel_readStrongBinder(rep, &sess); AParcel_delete(rep); if (!sess) goto done;
	AIBinder_associateClass(sess, cS);
	in = 0; AIBinder_prepareTransaction(sess, &in); rep = txn(sess, 6, in, "ISession.enumerateEnrollments"); if (rep) AParcel_delete(rep);
	sleep_ms(500);
	in = 0; AIBinder_prepareTransaction(sess, &in); AParcel_writeInt64(in, 0);
	rep = txn(sess, 4, in, "ISession.authenticate"); if (rep) AParcel_delete(rep);
	out("fpauth: GO - finger window open (150 s)\n");
	long fd = sc4(56, -100, (long)"/sys/cmf/fod_state", 0, 0);
	int down = 0, starts = 1;
	for (int t = 0; fd >= 0 && t < 150000; t += 30) {
		char b[32] = { 0 }; sc3(62, fd, 0, 0); sc3(63, fd, (long)b, sizeof(b) - 1);
		int now = b[0] == 'd';
		if (now && !down) {
			in = 0; AIBinder_prepareTransaction(sess, &in);
			AParcel_writeInt32(in, 0); AParcel_writeInt32(in, 500); AParcel_writeInt32(in, 2105); AParcel_writeFloat(in, 8.0f); AParcel_writeFloat(in, 8.0f);
			rep = txn(sess, 12, in, "onPointerDown"); if (rep) AParcel_delete(rep);
			in = 0; AIBinder_prepareTransaction(sess, &in); rep = txn(sess, 14, in, "onUiReady"); if (rep) AParcel_delete(rep);
		} else if (!now && down) {
			in = 0; AIBinder_prepareTransaction(sess, &in); AParcel_writeInt32(in, 0);
			rep = txn(sess, 13, in, "onPointerUp"); if (rep) AParcel_delete(rep);
			if (need_restart) {   /* success or error ended the operation: start the next attempt */
				need_restart = 0; sleep_ms(300);
				in = 0; AIBinder_prepareTransaction(sess, &in); AParcel_writeInt64(in, 0);
				rep = txn(sess, 4, in, "ISession.authenticate"); if (rep) AParcel_delete(rep); starts++;
			}
		}
		down = now; sleep_ms(30);
	}
	in = 0; AIBinder_prepareTransaction(sess, &in); rep = txn(sess, 11, in, "ISession.close"); if (rep) AParcel_delete(rep);
	sleep_ms(500);
	out("fpauth: summary succeeded="); outn(n_ok); out(" failed="); outn(n_fail); out(" errors="); outn(n_err); out(" operations="); outn(starts); out("\n");
done:
	out("fpauth: done\n");
	sc3(94, 0, 0, 0);
}
