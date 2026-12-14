#!/usr/bin/env python3
"""CMF fingerprint illumination helper (Stage 105 FP M4.3), root.
Arms FT3519 FOD, waits on fod_state with poll(); on finger-down: disc show, then panel HBM on;
on finger-up: HBM off, then disc hide. Always disarms FOD and turns HBM off on exit.
Release debounce: FOD "up" must persist RELEASE_MS before the light goes off; with HBM on, the FT3519
reports brief false ups while a finger is held (M4.3 test: 95 of 124 downs < 0.2 s within 5 real presses).
Usage: fp-illum.py FIFO [SECONDS]   (0/omitted = run until SIGTERM)"""
RELEASE_MS = 300
import os, select, signal, sys, time
FOD = "/sys/bus/i2c/devices/2-0038/"
HBM = "/sys/bus/mipi-dsi/devices/1401a000.dsi.0/hbm"
GF = "/sys/class/misc/goodix_fp/event"   # -> stock netlink events for the HAL (finger/UI/screen)
fifo = sys.argv[1]; secs = float(sys.argv[2]) if len(sys.argv) > 2 else 0
stop = False
signal.signal(signal.SIGTERM, lambda *a: globals().__setitem__("stop", True))
def put(path, v): open(path, "w").write(v)
def gf(ev):
    try: put(GF, ev)
    except OSError as e: print("gf %s: %s" % (ev, e), flush=True)
def disc(cmd):
    try:
        fd = os.open(fifo, os.O_WRONLY | os.O_NONBLOCK); os.write(fd, (cmd + "\n").encode()); os.close(fd)
    except OSError as e: print("disc %s: %s" % (cmd, e), flush=True)
t0 = time.monotonic(); lit = False; downs = 0; up_since = None; flaps = 0
put(FOD + "fod_enable", "1"); gf("screen_on"); fx = fy = 0
try:
    fd = os.open(FOD + "fod_state", os.O_RDONLY); p = select.poll(); p.register(fd, select.POLLPRI | select.POLLERR)
    while not stop and (not secs or time.monotonic() - t0 < secs):
        os.lseek(fd, 0, 0); st = os.read(fd, 64).split(); down = st[:1] == [b"down"]
        if down and len(st) >= 3: fx, fy = int(st[1]), int(st[2])
        now = time.monotonic()
        if down:
            if up_since is not None: flaps += 1
            up_since = None
            if not lit:
                gf("finger_down %d %d" % (fx, fy)); disc("show"); put(HBM, "1"); gf("ui_ready"); lit = True; downs += 1
                print("%7.2f down -> disc + HBM" % (now - t0), flush=True)
        elif lit:
            if up_since is None: up_since = now
            if (now - up_since) * 1000 >= RELEASE_MS:
                gf("finger_up %d %d" % (fx, fy)); put(HBM, "0"); disc("hide"); gf("ui_gone"); lit = False; up_since = None
                print("%7.2f up   -> HBM off + hide" % (now - t0), flush=True)
        p.poll(50 if up_since is not None else 500)
finally:
    put(HBM, "0"); disc("hide"); put(FOD + "fod_enable", "0")
    print("stopped: %d presses, %d short drop-outs absorbed, hbm=%s fod_enable=%s" % (downs, flaps, open(HBM).read().strip(), open(FOD + "fod_enable").read().strip()), flush=True)
