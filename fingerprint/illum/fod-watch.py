#!/usr/bin/env python3
"""Stage 105 FP M4.2 test: arm FT3519 FOD via sysfs, wait on fod_state with poll(), print transitions, disarm.
Usage (root): fod-watch.py SECONDS"""
import os, select, sys, time
D = "/sys/bus/i2c/devices/2-0038/"
secs = float(sys.argv[1]); downs = []
open(D + "fod_enable", "w").write("1")
try:
    fd = os.open(D + "fod_state", os.O_RDONLY); p = select.poll(); p.register(fd, select.POLLPRI | select.POLLERR)
    t0 = time.monotonic(); last = None
    while time.monotonic() - t0 < secs:
        os.lseek(fd, 0, 0); v = os.read(fd, 64).decode().strip()
        if v != last:
            print("%6.2f %s" % (time.monotonic() - t0, v), flush=True); last = v
            if v.startswith("down"): downs.append(tuple(int(x) for x in v.split()[1:3]))
        p.poll(500)
finally:
    open(D + "fod_enable", "w").write("0")
    print("disarmed, fod_enable=%s" % open(D + "fod_enable").read().strip())
if downs:
    xs = sorted(d[0] for d in downs); ys = sorted(d[1] for d in downs)
    print("down events %d  x[%d..%d] y[%d..%d] median (%d,%d)" % (len(downs), xs[0], xs[-1], ys[0], ys[-1], xs[len(xs)//2], ys[len(ys)//2]))
