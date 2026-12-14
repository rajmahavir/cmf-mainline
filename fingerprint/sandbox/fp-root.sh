#!/bin/bash
# Stage 105 FP M3: read-only Android root for the fingerprint stack (pattern: gps/runtime/bionic-root.sh).
# Usage (root, inside `unshare -m -p -n -f`): fp-root.sh WORK SECONDS -- extra args for run-fp.py
# Never mounts the real persist, userdata or any writable Android partition; all writable paths are tmpfs.
set -euo pipefail
work=$(cd -- "${1:?RAM workspace}" && pwd -P); seconds=${2:?seconds}; shift 2; [[ ${1:-} == -- ]] && shift
[[ $work == /run/cmf-fp-m3.* && $(stat -c '%u %a' "$work") == '0 700' ]]
here=$(cd "$(dirname "$0")" && pwd -P)
cd "$work"
super=/dev/disk/by-partlabel/super
maps=(); mounts=()
cleanup() {
    local i rc=$?
    trap - EXIT
    for ((i=${#mounts[@]}-1; i>=0; i--)); do umount "${mounts[i]}" || rc=1; done
    for ((i=${#maps[@]}-1; i>=0; i--)); do dmsetup remove "${maps[i]}" || rc=1; done
    exit "$rc"
}
trap cleanup EXIT
[[ -d /sys/module/erofs ]] || modprobe erofs
for p in vendor_a system_a; do
    mkdir -p "$p"
    dmsetup create "cmf-fp-$p" --readonly --table "$(python3 -I /opt/cmf-gps/lpmeta.py "$super" --table "$p")"
    maps+=("cmf-fp-$p")
    [[ $(blockdev --getro "/dev/mapper/cmf-fp-$p") == 1 ]]
    mount -t erofs -o ro,nodev,nosuid "/dev/mapper/cmf-fp-$p" "$p"; mounts+=("$p")
done
mkdir -p root/{vendor,system,proc,sys,dev,cmf,data,mnt/vendor/persist,apex/com.android.runtime}
mount --bind vendor_a root/vendor; mounts+=(root/vendor)
mount --bind system_a/system root/system; mounts+=(root/system)
mount -t proc -o nosuid,nodev,noexec proc root/proc; mounts+=(root/proc)
# /sys: a tmpfs with only what the stack needs (M4.3). CPU topology read-only for bionic; a static thermal
# reading; and the HAL's panel HBM path bound to the real FP2 panel attribute ("150"/"0" -> on/off).
mount -t tmpfs -o nosuid,nodev,noexec,mode=0755,size=1m tmpfs root/sys; mounts+=(root/sys)
mkdir -p root/sys/devices/system/cpu root/sys/class/thermal/thermal_zone74 root/sys/panel_feature
mount --bind -o ro /sys/devices/system/cpu root/sys/devices/system/cpu; mounts+=(root/sys/devices/system/cpu)
echo 35000 > root/sys/class/thermal/thermal_zone74/temp
hbm=/sys/bus/mipi-dsi/devices/1401a000.dsi.0/hbm
fod=/sys/bus/i2c/devices/2-0038/fod_state
if [[ -f $fod ]]; then mkdir -p root/sys/cmf; touch root/sys/cmf/fod_state; mount --bind -o ro "$fod" root/sys/cmf/fod_state; mounts+=(root/sys/cmf/fod_state); fi
if [[ -f $hbm ]]; then
    touch root/sys/panel_feature/hbm_mode
    chgrp 1000 "$hbm"; chmod 0664 "$hbm"   # sandbox `system` (uid/gid 1000) may write it; reset at reboot
    mount --bind "$hbm" root/sys/panel_feature/hbm_mode; mounts+=(root/sys/panel_feature/hbm_mode)
fi
mount -t tmpfs -o nosuid,nodev,noexec,mode=0771,size=16m tmpfs root/data; mounts+=(root/data)
# TEE store for /mnt/vendor/persist. The daemon rejects tmpfs, and the TEE discovers its partitions once per
# boot at the daemon's first connection, so with FP_STORE_IMG the store is one RAM-backed ext4 image under /run
# that persists across runs (until reboot): Store_1.tf = read-only copy of Android's (factory calibration),
# Store_0.tf = created by the TEE (templates). Never the real persist. Without FP_STORE_IMG: a fresh image per run.
if [[ -n ${FP_STORE_IMG:-} ]]; then
    img=$FP_STORE_IMG; [[ $img == /run/cmf-fp-store*.img ]]
    if [[ ! -f $img ]]; then
        truncate -s 64M "$img"; chmod 600 "$img"; mkfs.ext4 -q -F -L cmf-fp-store -O ^has_journal "$img"
        mkdir -p seed; mount -t ext4 -o loop,nosuid,nodev,noexec "$img" seed
        install -d -m 0770 -o 1000 -g 1000 seed/mcRegistry
        pdev=$(readlink -f /dev/disk/by-partlabel/persist); blockdev --setro "$pdev"
        mkdir -p persist-ro; mount -t ext4 -o ro,noload,nodev,nosuid,noexec "$pdev" persist-ro
        install -m 0600 -o 1000 -g 1000 persist-ro/mcRegistry/Store_1.tf seed/mcRegistry/Store_1.tf
        umount persist-ro; blockdev --setrw "$pdev"; umount seed
        echo "store image created with Store_1.tf copy"
    fi
    mount -t ext4 -o loop,nosuid,nodev,noexec "$img" root/mnt/vendor/persist; mounts+=(root/mnt/vendor/persist)
    ls -l root/mnt/vendor/persist/mcRegistry | awk 'NR>1{print "store:", $5, $9}'
else
    truncate -s 16M persist-ram.img
    mkfs.ext4 -q -F -L cmf-fp-ram -O ^has_journal persist-ram.img
    mount -t ext4 -o loop,nosuid,nodev,noexec persist-ram.img root/mnt/vendor/persist; mounts+=(root/mnt/vendor/persist)
fi
[[ $(findmnt -n -o SOURCE root/mnt/vendor/persist) == /dev/loop* ]]
chmod 0771 root/mnt/vendor/persist
install -d -m 0770 -o 1000 -g 1000 root/mnt/vendor/persist/mcRegistry root/data/vendor root/data/vendor/mcRegistry
# The TEE's second store (TA secure objects) lives in /data/vendor/mcRegistry; it must be a real fs too (RAM ext4).
truncate -s 32M data-mcreg-ram.img
mkfs.ext4 -q -F -L cmf-fp-ram2 -O ^has_journal data-mcreg-ram.img
mount -t ext4 -o loop,nosuid,nodev,noexec data-mcreg-ram.img root/data/vendor/mcRegistry; mounts+=(root/data/vendor/mcRegistry)
chown 1000:1000 root/data/vendor/mcRegistry; chmod 0770 root/data/vendor/mcRegistry
install -d -m 0777 -o 1000 -g 1000 root/data/vendor/goodix; install -d -m 0771 -o 1000 -g 1000 root/data/vendor_de root/data/vendor_de/0
mount -t tmpfs -o nosuid,mode=0755,size=1m tmpfs root/dev; mounts+=(root/dev)
mkdir -m 0755 root/dev/socket
mk() { local n=$1 mode=$2 own=$3 maj min; [[ -c /dev/$n ]] || { echo "missing /dev/$n" >&2; exit 1; }
       read -r maj min < <(stat -c '%t %T' "/dev/$n"); mknod -m "$mode" "root/dev/$n" c $((16#$maj)) $((16#$min)); chown "$own" "root/dev/$n"; }
mk null 0666 0:0; mk zero 0666 0:0; mk urandom 0666 0:0; mk random 0666 0:0
mk mobicore 0600 1000:1000; mk mobicore-user 0666 1000:1000
for extra in ${FP_DEVS:-}; do mk "${extra%%=*}" "${extra#*=}" 1000:1000; done
runtime=/run/cmf-fp-runtime.img
if [[ ! -f $runtime ]]; then
    python3 -I - "$runtime" <<'PY'
import os, shutil, sys
from zipfile import ZipFile
with ZipFile("system_a/system/apex/com.android.runtime.apex") as a, a.open("apex_payload.img") as s, open(sys.argv[1] + ".part", "xb") as t:
    shutil.copyfileobj(s, t)
os.replace(sys.argv[1] + ".part", sys.argv[1])
PY
fi
case "$(blkid -p -o value -s TYPE "$runtime")" in
    ext4) mount -t ext4 -o ro,noload,loop,nodev,nosuid "$runtime" root/apex/com.android.runtime ;;
    erofs) mount -t erofs -o ro,loop,nodev,nosuid "$runtime" root/apex/com.android.runtime ;;
esac
mounts+=(root/apex/com.android.runtime)
install -m 0644 /opt/cmf-gps/libpropshim.so root/cmf/
for shim in libselinuxshim.so libbinderctxshim.so libnosidshim.so libfpclient.so libfpprops.so libfpenroll.so libfphat.so libfppower.so libfpauth.so sandbox-test.sh; do [[ -f $here/$shim ]] && install -m 0644 "$here/$shim" root/cmf/; done
{ cat system_a/system/build.prop; echo; cat vendor_a/build.prop; echo; cat "$here/fp-props" 2>/dev/null || true; } > root/cmf/props
chmod 0644 root/cmf/props
python3 -I "$here/run-fp.py" "$PWD/root" "$seconds" "$@"
