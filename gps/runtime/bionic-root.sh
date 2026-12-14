#!/bin/bash
# Run in a private mount, PID and network namespace on the handset.
set -euo pipefail
work=$(cd -- "${1:?RAM workspace required}" && pwd -P)
mode=${2:?smoke or gnss}
seconds=${3:-15}
[[ $work == /run/cmf-g1-bionic.* && $(stat -c '%u %a' "$work") == '0 700' ]]
[[ $mode == smoke || $mode == gnss ]]
cd "$work"
super=/dev/disk/by-partlabel/super
loaded=0
maps=()
mounts=()
cleanup() {
    local i rc=$?
    trap - EXIT
    for ((i=${#mounts[@]}-1; i>=0; i--)); do umount "${mounts[i]}" || rc=1; done
    for ((i=${#maps[@]}-1; i>=0; i--)); do dmsetup remove "${maps[i]}" || rc=1; done
    if (( loaded )); then rmmod erofs || rc=1; fi
    exit "$rc"
}
trap cleanup EXIT
if [[ ! -d /sys/module/erofs ]]; then modprobe erofs; loaded=1; fi
for partition in vendor_a system_a; do
    mkdir -p "$partition"
    table=$(python3 lpmeta.py "$super" --table "$partition")
    dmsetup create "cmf-g1-$partition" --readonly --table "$table"
    maps+=("cmf-g1-$partition")
    test "$(blockdev --getro "/dev/mapper/cmf-g1-$partition")" = 1
    mount -t erofs -o ro,nodev,nosuid "/dev/mapper/cmf-g1-$partition" "$partition"
    mounts+=("$partition")
done
mkdir -p root/{vendor,system,proc,dev/socket,cmf,data/vendor/gps,apex/com.android.runtime}
mount -t tmpfs -o nosuid,nodev,noexec,mode=0755,size=32m tmpfs root/data
mounts+=(root/data)
mkdir -p root/data/vendor/gps
chown 1021:1021 root/data/vendor/gps
chmod 0700 root/data/vendor/gps
mount --bind vendor_a root/vendor; mounts+=(root/vendor)
mount --bind system_a/system root/system; mounts+=(root/system)
mount -t proc -o ro,nosuid,nodev,noexec proc root/proc; mounts+=(root/proc)
if [[ ! -f runtime.img ]]; then
    python3 - <<'PY'
import os
import shutil
from zipfile import ZipFile

with ZipFile("system_a/system/apex/com.android.runtime.apex") as archive:
    with archive.open("apex_payload.img") as source, open("runtime.img.part", "xb") as target:
        shutil.copyfileobj(source, target)
os.replace("runtime.img.part", "runtime.img")
PY
fi
case "$(blkid -p -o value -s TYPE runtime.img)" in
    ext4) mount -t ext4 -o ro,noload,loop,nodev,nosuid runtime.img root/apex/com.android.runtime ;;
    erofs) mount -t erofs -o ro,loop,nodev,nosuid runtime.img root/apex/com.android.runtime ;;
    *) echo "Unsupported runtime APEX filesystem" >&2; exit 1 ;;
esac
mounts+=(root/apex/com.android.runtime)
if [[ $mode == gnss ]]; then
    mount -t tmpfs -o nosuid,noexec,mode=0755 tmpfs root/dev
    mounts+=(root/dev)
    mkdir -m 0755 root/dev/socket
    for node in null zero urandom gpsdl0 gpsdl1 gps_emi gps_pwr; do
        test -c "/dev/$node"
        read -r major minor < <(stat -c '%t %T' "/dev/$node")
        if [[ $node == gps* ]]; then
            mknod -m 0600 "root/dev/$node" c "$((16#$major))" "$((16#$minor))"
            chown 1021:1021 "root/dev/$node"
        else
            mknod -m 0666 "root/dev/$node" c "$((16#$major))" "$((16#$minor))"
        fi
    done
else
    for node in null zero urandom; do
        touch "root/dev/$node"
        mount --bind "/dev/$node" "root/dev/$node"
        mounts+=("root/dev/$node")
    done
fi
# Populate only the private RAM filesystem. Never mount Android userdata here.
if [[ $mode == gnss && ${CMF_GPS_ASSISTANCE:-0} == 1 ]]; then
    [[ -d assistance && ! -L assistance ]]
    for name in EPO.DAT QEPO.DAT QEPO_BD.DAT QEPO_GA.DAT MTKNAV.DAT MTKNAV.MD5; do
        src=assistance/$name
        [[ -f $src && ! -L $src && -s $src && $(stat -c %s "$src") -le 1048576 ]]
        install -m 0600 -o 1021 -g 1021 "$src" "root/data/vendor/gps/$name"
    done
    install -m 0600 -o 1021 -g 1021 root/vendor/etc/MNL_Config.xml root/data/vendor/gps/
fi
factory_gps=0
if [[ $mode == gnss && ${CMF_GPS_FACTORY_NV:-0} == 1 ]]; then
    mkdir -p factory-nvdata root/mnt/vendor/nvdata
    mount -t ext4 -o ro,noload,nodev,nosuid,noexec /dev/disk/by-partlabel/nvdata factory-nvdata
    mounts+=(factory-nvdata)
    record=factory-nvdata/APCFG/APRDEB/GPS
    [[ -f $record && ! -L $record && $(stat -c '%s' "$record") == 54 ]]
    mount -t tmpfs -o nosuid,nodev,noexec,mode=0755,size=1m tmpfs root/mnt/vendor/nvdata
    mounts+=(root/mnt/vendor/nvdata)
    install -D -m 0600 -o 1021 -g 1021 "$record" root/mnt/vendor/nvdata/APCFG/APRDEB/GPS
    version=factory-nvdata/APCFG/APRDCL/FILE_VER
    [[ -f $version && ! -L $version && $(stat -c %s "$version") -le 65536 ]]
    install -D -m 0600 -o 1021 -g 1021 "$version" root/mnt/vendor/nvdata/APCFG/APRDCL/FILE_VER
    factory_gps=1
fi
if [[ -f libpropshim.so ]]; then
    install -m 0644 libpropshim.so root/cmf/
    for props in system_a/system/build.prop vendor_a/build.prop; do
        if [[ -f $props ]]; then cat "$props"; printf '\n'; fi
    done > root/cmf/props
    if [[ $mode == gnss ]]; then
        test -d /sys/module/conninfra
        printf '%s\n' persist.vendor.connsys.chipid=0x6878 vendor.connsys.driver.ready=yes vendor.connsys.adie.chipid=0x6631 vendor.connsys.gps.adie.chipid=0x6631 vendor.gpsdbglog.enable=0 vendor.gpsdbglog.size=8 debug.debug_nmea=1 >> root/cmf/props
    fi
    if (( factory_gps )); then
        test -r root/vendor/etc/fstab.mt6878
        printf '%s\n' ro.boot.fstab_suffix=mt6878 ro.boot.slot_suffix=_a vendor.service.nvram_init=Ready >> root/cmf/props
    fi
    chmod 0644 root/cmf/props
fi
runner_args=()
if [[ $mode == gnss && ${CMF_GPS_STANDALONE_ACQUISITION:-0} == 1 ]]; then
    # The interposer identifies the caller by offset in this exact stock library.
    echo '3b3501d46031fb22cf399f3495211a3d2202acd04df489fa827e383852ceff90  root/vendor/lib64/mt6878/libmnl.so' | sha256sum -c -
    install -m 0644 libgnss-acquisition.so root/cmf/libgnss-acquisition.so
    runner_args+=(--standalone-acquisition)
fi
python3 ./run-mnld.py "$PWD/root" "$mode" "$seconds" "${runner_args[@]}"
