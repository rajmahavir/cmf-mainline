#!/usr/bin/env python3
"""Minimal resources.arsc reader: print default-config values of resources whose names match a regex.
Usage: arsc-values.py APK REGEX   (read-only; Stage 105 FP M4 research)"""
import re, struct, sys, zipfile
apk, rx = sys.argv[1], re.compile(sys.argv[2])
d = zipfile.ZipFile(apk).read("resources.arsc")
def strpool(off):
    typ, hsz, size, n, nstyle, flags, sstart, _ = struct.unpack_from("<HHIIIIII", d, off)
    utf8 = flags & 0x100; offs = struct.unpack_from("<%dI" % n, d, off + hsz); out = []
    for o in offs:
        p = off + sstart + o
        if utf8:
            l = d[p]; p += 2 if l & 0x80 else 1
            l = d[p]; ll = ((l & 0x7f) << 8 | d[p+1]) if l & 0x80 else l; p += 2 if l & 0x80 else 1
            out.append(d[p:p+ll].decode("utf-8", "replace"))
        else:
            l = struct.unpack_from("<H", d, p)[0]; p += 2
            if l & 0x8000: l = ((l & 0x7fff) << 16) | struct.unpack_from("<H", d, p)[0]; p += 2
            out.append(d[p:p+2*l].decode("utf-16-le", "replace"))
    return out
_, hsz, size, npk = struct.unpack_from("<HHII", d, 0)
gstr = strpool(hsz)
off = hsz + struct.unpack_from("<I", d, hsz + 4)[0]
UNITS = ["px", "dp", "sp", "pt", "in", "mm"]
def val(t, data):
    if t == 0x10: return str(struct.unpack("<i", struct.pack("<I", data))[0])
    if t == 0x11: return hex(data)
    if t == 0x12: return "true" if data else "false"
    if t == 0x05: return "%g%s" % ((data >> 8) * [1/256, 1/32768, 1/8388608, 1/2147483648][(data >> 4) & 3], UNITS[data & 15])
    if t == 0x04: return "%g" % struct.unpack("<f", struct.pack("<I", data))[0]
    if t == 0x03: return repr(gstr[data])
    if t == 0x01: return "@0x%08x" % data
    if t in (0x1c, 0x1d): return "#%08x" % data
    return "t%02x:%x" % (t, data)
for _ in range(npk):
    ptyp, phsz, psize, pid = struct.unpack_from("<HHII", d, off)
    pname = d[off+12:off+12+256].decode("utf-16-le").split("\0")[0]
    tso, kso = struct.unpack_from("<II", d, off + 268), struct.unpack_from("<I", d, off + 276)[0]
    types = strpool(off + tso[0]); keys = strpool(off + kso)
    c = off + phsz
    while c < off + psize:
        ctyp, chsz, csize = struct.unpack_from("<HHI", d, c)
        if ctyp == 0x0201:
            tid, flags, _, n, estart = struct.unpack_from("<BBHII", d, c + 8)
            cfgsize = struct.unpack_from("<I", d, c + 20)[0]
            cfg = d[c+20:c+20+cfgsize]; default = not any(cfg[4:])
            if flags & 1:   # sparse: (uint16 index, uint16 offset/4) pairs
                pairs = struct.unpack_from("<%dH" % (2 * n), d, c + chsz)
                ents = [(pairs[2*k], pairs[2*k+1] * 4) for k in range(n)]
            elif flags & 2: # 16-bit offsets (/4), 0xffff = none
                o16 = struct.unpack_from("<%dH" % n, d, c + chsz)
                ents = [(k, o * 4) for k, o in enumerate(o16) if o != 0xffff]
            else:
                o32 = struct.unpack_from("<%dI" % n, d, c + chsz)
                ents = [(k, o) for k, o in enumerate(o32) if o != 0xffffffff]
            for i, eo in ents:
                e = c + estart + eo
                esz, ef = struct.unpack_from("<HH", d, e)
                tag = "" if default else " [cfg]"
                if ef & 8:   # compact entry: key index in esz, type in ef high byte, data follows
                    name = keys[esz]
                    if rx.search(name):
                        print("%s %s/%s = %s%s" % (pname, types[tid-1], name, val(ef >> 8, struct.unpack_from("<I", d, e + 4)[0]), tag))
                    continue
                name = keys[struct.unpack_from("<I", d, e + 4)[0]]
                if not rx.search(name): continue
                if ef & 1:
                    parent, cnt = struct.unpack_from("<II", d, e + 8); vals = []
                    for k in range(cnt):
                        _, _, _, t, data = struct.unpack_from("<IHBBI", d, e + 16 + k * 12); vals.append(val(t, data))
                    print("%s %s/%s = [%s]%s" % (pname, types[tid-1], name, ", ".join(vals), tag))
                else:
                    _, _, t, data = struct.unpack_from("<HBBI", d, e + 8)
                    print("%s %s/%s = %s%s" % (pname, types[tid-1], name, val(t, data), tag))
        c += csize
    off += psize
