#!/bin/bash
# Load the RT6010 haptics module. Run as root (cmf-haptics.service does).
set -euo pipefail
cd "$(dirname "$0")"
# Device links can lag local-fs.target during coldplug.
for attempt in {1..80}; do
    [[ -d /sys/bus/i2c/devices/i2c-0 ]] && break
    sleep 0.1
done
[[ -d /sys/bus/i2c/devices/i2c-0 ]]
sha256sum -c SHA256SUMS
[[ $(modinfo -F vermagic ./cmf_rt6010.ko | cut -d' ' -f1) == "$(uname -r)" ]]
fw=/lib/firmware/cmf/haptic_config.bin
fwsum=cc96b784e2343833c316424bfd409c984299701840629e8f7ad6083f059b7da1
if [[ ! -e $fw ]]; then
    # First run: copy the waveform from this phone's own Android vendor
    # partition, through the read-only mapping the GPS setup creates.
    vendor=/dev/mapper/cmf-g1-vendor_a
    [[ $(blockdev --getro "$vendor") == 1 ]]
    d=$(mktemp -d /run/cmf-haptic.XXXXXXXX)
    trap 'if mountpoint -q "$d"; then umount "$d"; fi; rmdir "$d"' EXIT
    mount -t erofs -o ro,nodev,nosuid,noexec "$vendor" "$d"
    echo "$fwsum  $d/firmware/haptic_config.bin" | sha256sum -c -
    install -D -m 0644 "$d/firmware/haptic_config.bin" "$fw"
    umount "$d"
    rmdir "$d"
    trap - EXIT
fi
echo "$fwsum  $fw" | sha256sum -c -
[[ -z $(lsmod | grep '^cmf_rt6010 ' || true) ]] || exit 0
[[ ! -e /sys/bus/i2c/devices/0-005f ]]
insmod ./cmf_rt6010.ko
cat /sys/bus/i2c/devices/0-005f/stats
