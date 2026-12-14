#!/usr/bin/env python3
"""Stage 105 FP M4.1: FocalTech FT3519 FOD-mode probe over /dev/i2c-2 (address 0x38).
Register map from Nothing's GPL FT3519 driver: FOD_EN 0xCF (3 = on, 0 = off), FOD_INFO 0xE1 (9 bytes:
id, event type (0x26 = FOD), area rate, -, x hi, x lo, y hi, y lo, 0 down / 1 up).
Usage: ft-fod.py read | poll SECONDS   (poll enables FOD, polls 0xE1 every 30 ms, always restores 0xCF)"""
import ctypes, fcntl, os, struct, sys, time
I2C_RDWR, I2C_M_RD, ADDR = 0x0707, 0x0001, 0x38
class Msg(ctypes.Structure):
    _fields_ = [("addr", ctypes.c_uint16), ("flags", ctypes.c_uint16), ("len", ctypes.c_uint16), ("buf", ctypes.c_char_p)]
class Rdwr(ctypes.Structure):
    _fields_ = [("msgs", ctypes.POINTER(Msg)), ("nmsgs", ctypes.c_uint32)]
fd = os.open("/dev/i2c-2", os.O_RDWR)
def xfer(wr, rlen=0):
    wbuf = ctypes.create_string_buffer(bytes(wr), len(wr)); msgs = [Msg(ADDR, 0, len(wr), ctypes.cast(wbuf, ctypes.c_char_p))]
    if rlen:
        rbuf = ctypes.create_string_buffer(rlen); msgs.append(Msg(ADDR, I2C_M_RD, rlen, ctypes.cast(rbuf, ctypes.c_char_p)))
    arr = (Msg * len(msgs))(*msgs); fcntl.ioctl(fd, I2C_RDWR, Rdwr(arr, len(msgs)))
    return rbuf.raw if rlen else b""
rd = lambda reg, n=1: xfer([reg], n)
print("0xCF FOD_EN =", rd(0xCF).hex(), " 0xE1 =", rd(0xE1, 9).hex(), " 0xA3 chip =", rd(0xA3).hex(), " 0xA6 fw =", rd(0xA6).hex(), flush=True)
if sys.argv[1:2] == ["poll"]:
    secs = float(sys.argv[2]); orig = rd(0xCF)[0]; last = None; downs = []
    try:
        xfer([0xCF, 0x03]); print("FOD enabled (0xCF=%02x, was %02x)" % (rd(0xCF)[0], orig), flush=True)
        end = time.monotonic() + secs
        while time.monotonic() < end:
            v = rd(0xE1, 9)
            if v != last:
                x, y = v[4] << 8 | v[5], v[6] << 8 | v[7]
                print("%7.2f id=%02x ev=%02x rate=%3d x=%4d y=%4d %s" % (secs - (end - time.monotonic()), v[0], v[1], v[2], x, y,
                      "DOWN" if v[8] == 0 else "UP" if v[8] == 1 else "st=%02x" % v[8]), flush=True)
                if v[1] == 0x26 and v[8] == 0: downs.append((x, y, v[2]))
                last = v
            time.sleep(0.03)
    finally:
        xfer([0xCF, orig]); print("restored 0xCF=%02x" % rd(0xCF)[0], flush=True)
    if downs:
        xs, ys = sorted(d[0] for d in downs), sorted(d[1] for d in downs)
        print("FOD downs: %d  median x=%d y=%d  x[%d..%d] y[%d..%d]" % (len(downs), xs[len(xs)//2], ys[len(ys)//2], xs[0], xs[-1], ys[0], ys[-1]))
