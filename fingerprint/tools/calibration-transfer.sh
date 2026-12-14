#!/bin/bash
# Run under unshare -m --propagation private. Check packaged calibration transfer terminology only.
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
for p in system_ext_a odm_a vendor_a; do
    name=cmf-fp-inventory-$$-$p
    table=$(python3 -I /opt/cmf-gps/lpmeta.py "$partlabels/super" --table "$p")
    dmsetup create "$name" --readonly --table "$table"
    active=$name
    [[ $(blockdev --getro "/dev/mapper/$name") == 1 ]]
    mount -t erofs -o ro,nodev,noexec,nosuid "/dev/mapper/$name" "$work"
    echo "$p"
    timeout 35s python3 -I - "$work" <<'PYTHON'
from pathlib import Path
import re, sys, zipfile, struct
root = Path(sys.argv[1])
transfer = re.compile(r'import|export|backup|restore|sync|persist|transfer|upload|download|fromfile|tofile|loadcali|savecali|readcali|writecali|calidata|calibrationdata', re.I)
cal = re.compile(r'cali|goodix|fingerprint|gf_|factory', re.I)
def report(data):
    lines=set()
    for raw in re.findall(rb'[ -~]{5,240}',data):
        s=raw.decode()
        if (re.search(r"cali.*file|file.*cali|cali.*(save|load|read|write)|cali.*path",s,re.I) or (cal.search(s) and transfer.search(s))) and not re.search(r'async|android.permission|synchronized',s,re.I):
            lines.add(s)
    for s in sorted(lines): print(s)
def methods(d):
    def u(i): return struct.unpack_from('<I',d,i)[0]
    def string(n):
        i=u(u(60)+4*n)
        while d[i]&128: i+=1
        return d[i+1:d.index(b'\0',i+1)].decode('utf8','replace')
    for k in range(u(88)):
        off=u(92)+8*k
        owner=string(u(u(68)+4*(u(off)&65535)))
        if not cal.search(owner): continue
        name=string(u(off+4))
        if transfer.search(name) and 'async' not in name.lower():
            print('method',owner.split('/')[-1],name)
for lib in ('lib64/libgf_hal.so','lib64/libvendor.goodix.hardware.biometrics.fingerprint.so','bin/hw/vendor.nothing.hardware.biometrics.fingerprint-service','lib64/hw/fingerprint.default.so'):
    path=root/lib
    if path.is_file() and not path.is_symlink():
        print(lib)
        blob=path.read_bytes()
        report(blob)
        if path.name=='libgf_hal.so':
            for raw in sorted(set(re.findall(rb'[ -~]{4,240}',blob))):
                if re.search(rb'cali|/persist|[.]dat$|[.]bin$|[.]cfg$|/mnt/|/vendor/etc/',raw,re.I):
                    print("HAL",raw.decode())
for path in root.rglob('*.apk'):
    if path.name not in ('CIT.apk','GFLincoln.apk') or path.is_symlink(): continue
    print(path.name)
    with zipfile.ZipFile(path) as z:
        for item in z.namelist():
            if re.fullmatch(r'classes[0-9]*[.]dex', item):
                data=z.read(item)
                methods(data)
                report(data)
            elif item=='resources.arsc':
                report(z.read(item).replace(bytes([0]),b''))
PYTHON
    umount "$work"
    dmsetup remove "$name"
    active=
done
