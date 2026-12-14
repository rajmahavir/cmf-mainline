#!/bin/bash
# Run under unshare -m --propagation private. Inventory packaged utilities only.
set -euo pipefail
[[ $(readlink /proc/self/ns/mnt) != "$(readlink /proc/1/ns/mnt)" ]]
gate=/root/cmf-104i-run/gate.sh
"$gate" preflight
work=$(mktemp -d /run/cmf-fp-inventory.XXXXXXXX)
partlabels=/dev/disk/by-partlabel
hashes() { sha256sum "$partlabels"/{persist,protect1,protect2,nvdata,nvcfg,metadata}; }
before=$(hashes)
echo "$before"
active=
cleanup() {
    rc=$?
    trap - EXIT
    if mountpoint -q "$work"; then umount "$work" || rc=1; fi
    if [[ $active ]]; then dmsetup remove "$active" || rc=1; fi
    rmdir "$work" || rc=1
    after=$(hashes)
    echo "$after"
    [[ $before == "$after" ]] || { echo "Partition hash mismatch"; exit 1; }
    "$gate" postflight
    exit "$rc"
}
trap cleanup EXIT
for p in system_ext_a odm_a; do
    name=cmf-fp-inventory-$$-$p
    table=$(python3 -I /opt/cmf-gps/lpmeta.py "$partlabels/super" --table "$p")
    dmsetup create "$name" --readonly --table "$table"
    active=$name
    [[ $(blockdev --getro "/dev/mapper/$name") == 1 ]]
    mount -t erofs -o ro,nodev,noexec,nosuid "/dev/mapper/$name" "$work"
    echo "$p"
    timeout 35s python3 -I - "$work" <<'PYTHON'
from pathlib import Path
import sys, zipfile, re

import struct, ast
def resources(apk):
    result={}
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
                    if not default or types[tid-1] not in ("string","layout"): continue
                    rid=(pid<<24)|(tid<<16)|i
                    if ef & 8:   # compact entry: key index in esz, type in ef high byte, data follows
                        name = keys[esz]
                        result[rid]=(name,val(ef>>8,struct.unpack_from("<I",d,e+4)[0]))
                    else:
                        if ef & 1: continue
                        name = keys[struct.unpack_from("<I", d, e + 4)[0]]
                        _, _, t, data = struct.unpack_from("<HBBI", d, e + 8)
                        result[rid]=(name,val(t,data))
            c += csize
        off += psize

    return result
def inspect_ui(d):
    """Report calibration screen names and related UI references, never run APK code."""
    import struct
    def word(i): return struct.unpack_from("<I", d, i)[0]
    def leb(i):
        n = 0
        for shift in range(0,35,7):
            b = d[i]
            i += 1
            n |= (b & 127) << shift
            if b < 128: return n, i
        raise ValueError("bad DEX number")
    def string(k):
        i = leb(word(word(60)+4*k))[1]
        return d[i:d.index(b"\0", i)].decode("utf8","replace")
    def typ(k): return string(word(word(68)+4*k))
    def method(k):
        i = word(92)+8*k
        return typ(word(i)&65535).split("/")[-1][:-1]+"."+string(word(i+4))

    for j in range(word(96)):
        off = word(100)+32*j
        name = typ(word(off))

        if not re.search("goodix|ntfactorytest|fingerprint",name,re.I): continue
        i = word(off+24)
        if not i: continue
        counts=[]
        for _ in range(4):
            n,i=leb(i)
            counts.append(n)
        for _ in range(2*sum(counts[:2])): _,i=leb(i)
        for count in counts[2:]:
            k=0
            for _ in range(count):
                delta,i=leb(i)
                k+=delta
                _,i=leb(i)
                code,i=leb(i)
                if not code: continue
                refs=set()

                start=code+16
                end=start+2*word(code+12)
                pc=start
                while pc<end:
                    op=d[pc]
                    size=1
                    if op in (2,5,8,19,21,22,25,26,28,31,32,34,35,41) or 45<=op<=61 or 68<=op<=109 or 144<=op<=175 or 208<=op<=226 or op in (254,255): size=2
                    if op in (3,6,9,20,23,27,36,37,38,42,43,44,252,253) or 110<=op<=114 or 116<=op<=120: size=3
                    if op in (250,251): size=4
                    if op==24: size=5
                    if op==0 and d[pc+1]:
                        payload=d[pc+1]
                        n=word(pc+2)&65535
                        if payload==1: size=4+2*n
                        elif payload==2: size=2+4*n
                        elif payload==3: size=4+(n*word(pc+4)+1)//2
                        else: raise ValueError("unknown payload")


                    if op==20: refs.add(word(pc+2))
                    if op==21: refs.add((word(pc+2)&65535)<<16)
                    pc+=size*2
                if pc!=end: raise ValueError("DEX instruction alignment")
                for rid in sorted(refs & labels.keys()):
                    key,value=labels[rid]
                    if not re.search("operation_step|calibra|spmt_(dark|flesh|chart)|rubber|cali_|_cali|target_free",key,re.I): continue
                    if not re.search("goodix|fingerprint|rubber|kbcalib|spmt",name,re.I) and not re.search("rubber|operation_step|fingerprint|kb_cali|spmt_", key,re.I): continue
                    print(method(k),key,value[:170])
                    if value.startswith("'res/") and value.endswith(".xml'"):
                        xml=z.read(ast.literal_eval(value))
                        for offset in range(0,len(xml)-3,4):
                            ref=struct.unpack_from("<I",xml,offset)[0]
                            if ref in labels and not labels[ref][0].startswith("errorcode"): print("layout",key,*labels[ref])
for apk in Path(sys.argv[1]).rglob('*.apk'):
    if apk.name not in ('CIT.apk','GFLincoln.apk') or apk.is_symlink(): continue
    labels=resources(apk)
    print(apk.name,len(labels))
    with zipfile.ZipFile(apk) as z:
        for n in z.namelist():
            if re.fullmatch(r"classes[0-9]*[.]dex",n): inspect_ui(z.read(n))
PYTHON
    umount "$work"
    dmsetup remove "$name"
    active=
done
