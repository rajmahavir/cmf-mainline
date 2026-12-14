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
for p in product_a system_ext_a odm_a system_a vendor_a; do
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
    is_file_test = re.compile(r"cali(?:bration)?_?file|file_?cali", re.I).search
    def literal(pos):
        header=d[pos]
        kind=header&31
        width=(header>>5)+1
        pos+=1
        if kind in (30,31): return None,pos
        if kind in (28,29):
            if kind==29: _,pos=leb(pos)
            length,pos=leb(pos)
            for _ in range(length):
                if kind==29: _,pos=leb(pos)
                _,pos=literal(pos)
            return None,pos
        value=int.from_bytes(d[pos:pos+width],"little")
        return (string(value) if kind==23 else None),pos+width
    paths=set()
    for j in range(word(96)):
        off=word(100)+j*32
        if not typ(word(off)).endswith("/TestFile;"): continue
        i=word(off+24)
        values=word(off+28)
        if not i or not values: continue
        n,i=leb(i)
        for _ in range(3): _,i=leb(i)
        count,values=leb(values)
        field=0
        for _ in range(min(n,count)):
            delta,i=leb(i)
            _,i=leb(i)
            field+=delta
            key=string(word(word(84)+field*8+4))
            value,values=literal(values)
            if is_file_test(key) and value:
                print("filecheck constant",key,repr(value)[:120])
                paths.add(value)
    for j in range(word(80)):
        field = word(84)+8*j
        label = string(word(field+4))
        if is_file_test(label):
            print("filecheck field",typ(word(field)&65535),label)
    for j in range(word(96)):
        off = word(100)+32*j
        name = typ(word(off))
        if not re.search("goodix|fingerprint|ntfactorytest",name,re.I): continue
        if "FingerprintCalibrationActivity;" in name: print("UI",name,"extends",typ(word(off+8)))
        detail = re.search("cali|rubber|g3t|GoodixSensor;",name,re.I)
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
                file_refs=set()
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
                    if op in (*range(110,115),*range(116,121),26,27,28,34,*range(82,110)):
                        idx=word(pc+2)
                        if op!=27: idx &= 65535
                        if op in (26,27): ref=string(idx)
                        elif op in (28,34): ref=typ(idx).split("/")[-1]
                        elif 82<=op<=109: ref=string(word(word(84)+8*idx+4))
                        else: ref=method(idx)
                        if ref in paths or len(ref)<120 and re.search(r"file|message|observer|callback|command|cmd|import|export|backup|restore|calib|contentresolver|open_document|inputstream|result|select|chooser|uri[.]|onActivity",ref,re.I):
                            file_refs.add(ref)
                        if not detail and not re.search(r"(CalibrationActivity|DualRubberTestActivity|CalibrateActivity);$",ref): ref=""
                        if len(ref)<120 and re.search("cali|rubber|exposure|flesh|black|chart|checkbox|target|darkbase|g3t|fingerprint|goodix|flat|press|ldc|groove|fixture",ref,re.I):
                            refs.add(ref)
                    pc+=size*2
                if pc!=end: raise ValueError("DEX instruction alignment")
                if paths & file_refs or any(map(is_file_test,file_refs)) or is_file_test(method(k)) or name.endswith("/TestFile;") or (("TestFileObserver" in name or "SPMTActivity" in name) and file_refs):
                    print("filecheck use",method(k),sorted(file_refs)[:30])
                if refs and (not detail or "FingerprintCalibrationActivity" in name or "GoodixSensor;" in name or "Activity;" in str(refs) or "startAutoCalibration" in method(k)):
                    print("flow",method(k),sorted(refs))

root = Path(sys.argv[1])
for path in root.rglob("*"):
    rel = str(path.relative_to(root))
    if path.is_symlink() or not path.is_file():
        continue
    if re.search(r"gf_cali|gf_dynamic|goodix|fingerprint|gflincoln|udfps|gf_sz|g3t", rel, re.I) and re.search(r"cali|factory|config|\.(bin|dat|ini|cfg|json|xml)$", rel, re.I):
        print("candidate", rel)
packages = list(root.rglob("*.apk"))
print("APKs", len(packages))
for apk in packages:
    with zipfile.ZipFile(apk) as z:
        manifest = z.read("AndroidManifest.xml").replace(bytes([0]), b"").lower()
        if b"goodix" in manifest or re.search(rb"(fingerprint|fod|udfps|gf)[a-z.]*cali", manifest):
            print(apk.relative_to(root))
            for member in z.namelist():
                if re.fullmatch(r"classes[0-9]*[.]dex", member): inspect_ui(z.read(member))
                if member.startswith(("assets/", "res/raw/")) and re.search(r"calib|factory|g3t|goodix|rubber", member, re.I):
                    print("asset", member)
            if "resources.arsc" in z.namelist():
                data = z.read("resources.arsc").replace(bytes([0]), b"")
                for match in sorted(set(re.findall(rb"[a-zA-Z0-9_./ ]{0,45}(?:auto.{0,10}cali|cali.{0,10}auto|self.cali|no.rubber|without.{0,12}rubber)[a-zA-Z0-9_./ ]{0,60}", data, re.I))):
                    if match.isascii() and match.decode().isprintable():
                        print("mode", match.decode())
                prompts = re.findall(rb"[ -~]{10,220}", data)
                for line in sorted(set(prompts)):
                    if re.search(rb"auto.{0,16}cali|cali.{0,16}auto|self.cali|no.rubber|without|target.free|restore.{0,20}cali| rubber|black (flat|target|block)|groove|flesh (flat|color|block)|calibration (tool|target)", line, re.I):
                        print(line.decode())
PYTHON
    umount "$work"
    dmsetup remove "$name"
    active=
done
