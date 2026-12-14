#!/bin/bash
# Observe startup calibration events with an empty RAM registry. No enrollment or factory commands.
set -euo pipefail
cd /var/tmp/cmf-fp/m3
gate=/root/cmf-104i-run/gate.sh
"$gate" preflight
[[ $(findmnt -n -o FSTYPE /run) == tmpfs ]]
[[ ! -e /dev/goodix_fp ]]
! pgrep -x mcDriverDaemon >/dev/null || exit 1
if fuser /dev/binder /dev/hwbinder /dev/vndbinder 2>/dev/null; then exit 1; fi
hbm=/sys/bus/mipi-dsi/devices/1401a000.dsi.0/hbm
fod=/sys/bus/i2c/devices/2-0038/fod_enable
[[ $(cat "$hbm") == 0 && $(cat "$fod") == 0 ]]
hashes() { sha256sum /dev/disk/by-partlabel/{persist,protect1,protect2,nvdata,nvcfg,metadata}; }
before=$(hashes)
printf '%s\n' "$before" > hashes-before-auto.txt
work=$(mktemp -d /run/cmf-fp-m3.XXXXXXXX)
cleanup() {
    rc=$?
    trap - EXIT
    if [[ -c /dev/goodix_fp ]]; then ../gf-ctl off >/dev/null || rc=1; rmmod cmf_goodix_fp || rc=1; fi
    if ! mountpoint -q "$work" && [[ -z $(findmnt -rn -o TARGET | grep "^$work/" || true) ]]; then
        find "$work" -xdev -depth -delete || rc=1
    fi
    hashes > hashes-after-auto.txt
    [[ "$before" == "$(cat hashes-after-auto.txt)" ]] || { echo "guard mismatch"; exit 1; }
    echo "Six guarded hashes matched"
    [[ $(cat "$hbm") == 0 && $(cat "$fod") == 0 ]] || rc=1
    if pgrep -x mcDriverDaemon >/dev/null || compgen -G '/dev/mapper/cmf-fp-*' >/dev/null; then rc=1; fi
    "$gate" postflight
    exit "$rc"
}
trap cleanup EXIT
insmod ../cmf_goodix_fp.ko
../gf-ctl on
start=$(date +%s)
export FP_DEVS="binder=0666 goodix_fp=0660 kmsg=0622"
unshare -m -p -n -f --propagation private bash ./fp-root.sh "$work" 36 -- --delay 6 \
 --cmd '/vendor/bin/mcDriverDaemon --P1 /mnt/vendor/persist/mcRegistry -r /vendor/app/mcRegistry/020f0000000000000000000000000000.drbin -r /vendor/app/mcRegistry/05120000000000000000000000000001.drbin -r /vendor/app/mcRegistry/031c0000000000000000000000000000.drbin -r /vendor/app/mcRegistry/05070000000000000000000000000000.drbin' \
 --cmd /system/bin/servicemanager --cmd /vendor/bin/hw/vendor.nothing.hardware.biometrics.fingerprint-service \
 --cmd '/system/bin/service fpprops' 2>&1 | grep --line-buffered -Eio 'START /[^ ]+|STOPPED [^ ]+|EXIT [^ ]+ rc=-?[0-9]+|getSensorProps: transact=[-0-9]+ ok=[0-9]+|calibration (started|failed|success|finished|not ready)|sync cali persist to TA failed|permission denied|no such file or directory'
journalctl -k -b --since "@$start" -o cat --no-pager | grep -Eio 'GF_CHIP_SZ_G3T|gf_(cali|dynamic)_persist[.]so(_bak)?|DATA_KB_PREPROCESS_ST failed|load cali from file success|allocate empty full memory|calibration (started|failed|success|finished|not ready)|bad.calibration|auto.calibrat[a-z]+' | sort | uniq -c || true
