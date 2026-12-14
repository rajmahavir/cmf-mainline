#!/bin/bash
# Add one more accepted boot_a hash to the USB, GPS and camera-gate scripts that pin it (run as root on the phone).
# Usage: pins-add.sh NEW_SHA256 REFERENCE_SHA256   (REFERENCE = a hash already accepted everywhere, e.g. FP1)
# Backups go to /root/cmf-pins-backup-<date>/. Camera approved-boots is NOT touched (add that after qualification).
set -euo pipefail
N=${1:?new hash}; O=${2:?reference hash}
[[ $N =~ ^[0-9a-f]{64}$ && $O =~ ^[0-9a-f]{64}$ ]]
B=/root/cmf-pins-backup-$(date +%Y%m%d-%H%M%S); mkdir -m 700 "$B"
files=(/usr/local/sbin/cmf-usb /opt/cmf-usb/auto.py /opt/cmf-gps/control.sh /opt/cmf-gps/checksums /opt/cmf-camera/libexec/camera-gates.sh)
for f in "${files[@]}"; do cp -p "$f" "$B/$(echo "$f" | tr / _)"; done
for f in /usr/local/sbin/cmf-usb /opt/cmf-usb/auto.py /opt/cmf-gps/control.sh /opt/cmf-camera/libexec/camera-gates.sh; do
    grep -q "$N" "$f" && { echo "$f already has it"; continue; }
    grep -q "$O" "$f" || { echo "reference hash missing in $f" >&2; exit 1; }
done
grep -q "$N" /usr/local/sbin/cmf-usb || sed -i "s/|$O)\\\$ ]]/|$O|$N)\$ ]]/; s/(\([0-9a-f|]*\)$O)\\\$ ]]/(\1$O|$N)\$ ]]/" /usr/local/sbin/cmf-usb
grep -q "$N" /opt/cmf-usb/auto.py || sed -i "s/'$O')  # /'$O','$N')  # /" /opt/cmf-usb/auto.py
grep -q "$N" /opt/cmf-gps/control.sh || sed -i "s/$O) ;;/$O|$N) ;;/" /opt/cmf-gps/control.sh
grep -q "$N" /opt/cmf-camera/libexec/camera-gates.sh || sed -i "s/|| \${current_image%% \*} == $O ]]; then/|| \${current_image%% *} == $O || \${current_image%% *} == $N ]]; then/" /opt/cmf-camera/libexec/camera-gates.sh
sed -i "s/^[0-9a-f]\{64\}  control.sh\$/$(sha256sum /opt/cmf-gps/control.sh | cut -c1-64)  control.sh/" /opt/cmf-gps/checksums
(cd /opt/cmf-gps && sha256sum -c checksums --quiet)
bash -n /usr/local/sbin/cmf-usb; bash -n /opt/cmf-gps/control.sh; bash -n /opt/cmf-camera/libexec/camera-gates.sh; python3 -m py_compile /opt/cmf-usb/auto.py
for f in /usr/local/sbin/cmf-usb /opt/cmf-usb/auto.py /opt/cmf-gps/control.sh /opt/cmf-camera/libexec/camera-gates.sh; do
    grep -q "$N" "$f" || { echo "FAILED to add to $f (restore from $B)" >&2; exit 1; }
done
echo "added ${N:0:16}… to 4 scripts (+ GPS checksums); backups in $B"
