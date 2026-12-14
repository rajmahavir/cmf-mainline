#!/usr/bin/env python3
"""Stage 105 FP M3: run vendor processes in the read-only Android chroot as `system`,
capture their logd output (events only; this stage reads no biometric data)."""
import argparse, os, selectors, signal, socket, subprocess, sys, time
from pathlib import Path

SYSTEM = 1000
P = argparse.ArgumentParser(description=__doc__)
P.add_argument("root", type=Path); P.add_argument("seconds", type=int)
P.add_argument("--cmd", action="append", required=True, help="'/vendor/bin/x arg ...' (repeatable, started in order)")
P.add_argument("--groups", default="1000", help="comma-separated supplementary gids")
P.add_argument("--delay", type=float, default=1.0, help="seconds between starts")
a = P.parse_args()
assert 1 <= a.seconds <= 600
os.chroot(a.root); os.chdir("/")
log = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); log.bind("/dev/socket/logdw")
os.chown("/dev/socket/logdw", SYSTEM, SYSTEM); os.chmod("/dev/socket/logdw", 0o666)
env = {"ANDROID_ROOT": "/system", "ANDROID_DATA": "/data", "PATH": "/system/bin:/vendor/bin",
       "LD_LIBRARY_PATH": "/apex/com.android.runtime/lib64/bionic:/vendor/lib64:/system/lib64:/apex/com.android.runtime/lib64",
       "LD_PRELOAD": "/cmf/libpropshim.so"}
groups = [int(g) for g in a.groups.split(",") if g]
def enter():
    os.setgroups(groups); os.setgid(SYSTEM); os.setuid(SYSTEM)
t0 = time.monotonic()
def ts(): return f"{time.monotonic()-t0:7.2f}"
kids = []
for c in a.cmd:
    argv = c.split()
    e = dict(env)
    if argv[0].endswith("/servicemanager") and os.path.exists("/cmf/libselinuxshim.so"):
        e["LD_PRELOAD"] += ":/cmf/libselinuxshim.so:/cmf/libbinderctxshim.so"   # no SELinux on the host kernel; sandbox-only allow-all
    if "/hw/" in argv[0] and os.path.exists("/cmf/libnosidshim.so"):
        e["LD_PRELOAD"] += ":/cmf/libnosidshim.so"   # HAL: don't request caller SIDs (no LSM on the host)
    if argv[-1] == "fpauth":
        e["LD_PRELOAD"] += ":/cmf/libfpauth.so"
        argv = argv[:-1]
    if argv[-1] == "fppower":
        e["LD_PRELOAD"] += ":/cmf/libfppower.so"
        argv = argv[:-1]
    if argv[-1] == "fphat":
        e["LD_PRELOAD"] += ":/cmf/libfphat.so"
        argv = argv[:-1]
    if argv[-1] == "fpenroll":
        e["LD_PRELOAD"] += ":/cmf/libfpenroll.so"
        argv = argv[:-1]
    if argv[-1] == "fpprops":
        e["LD_PRELOAD"] += ":/cmf/libfpprops.so"
        argv = argv[:-1]
    if argv[-1] == "fpclient":
        e["LD_PRELOAD"] += ":/cmf/libfpclient.so"   # M3.3 test client runs from its constructor
        argv = argv[:-1]
    kids.append((argv[0].rsplit("/", 1)[-1], subprocess.Popen(["/apex/com.android.runtime/bin/linker64", *argv], env=e,
                 preexec_fn=enter, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)))
    print(f"{ts()} START {c}", flush=True); time.sleep(a.delay)
sel = selectors.DefaultSelector(); sel.register(log, selectors.EVENT_READ, "logd")
for name, k in kids: os.set_blocking(k.stdout.fileno(), False); sel.register(k.stdout, selectors.EVENT_READ, name)
PRI = "VDIWEF"
def logd(pkt):
    # logd writer packet: id(1) tid(2) realtime(8) then [prio(1) tag\0 msg\0]
    body = pkt[11:]
    if not body: return
    prio = PRI[body[0] - 2] if 2 <= body[0] <= 7 else "?"
    parts = body[1:].split(b"\0")
    tag = parts[0].decode(errors="replace"); msg = (parts[1] if len(parts) > 1 else b"").decode(errors="replace").rstrip()
    print(f"{ts()} {prio} {tag}: {msg}", flush=True)
end = t0 + a.seconds
while time.monotonic() < end:
    for key, _ in sel.select(timeout=0.5):
        if key.data == "logd": logd(log.recv(8192))
        else:
            data = key.fileobj.read() or b""
            for line in data.decode(errors="replace").splitlines(): print(f"{ts()} [{key.data}] {line}", flush=True)
    for name, k in kids:
        if k.poll() is not None and not getattr(k, "_said", False):
            k._said = True; print(f"{ts()} EXIT {name} rc={k.returncode}", flush=True)
for name, k in reversed(kids):
    if k.poll() is None:
        k.send_signal(signal.SIGTERM)
        try: k.wait(5)
        except subprocess.TimeoutExpired: k.kill(); k.wait()
        print(f"{ts()} STOPPED {name} rc={k.returncode}", flush=True)
