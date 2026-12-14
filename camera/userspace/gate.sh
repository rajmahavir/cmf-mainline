#!/usr/bin/env bash
# Stage 104d Part B admission and postflight. Run only after Part A review.
set -euo pipefail
export LC_ALL=C
# Stage 105 F1b: 104i (128 MiB scanout pool, disp-iommu pool from DT); 104g stays accepted for rollback.
# Stage 105 R2: fail on the domain-3 latch and on a camera power controller that failed to probe.
# Stage 105 R3: approved images come from the shared list (yuv-capable lines), not this file.
readonly boot_list=/etc/cmf-camera/approved-boots
readonly boot=/dev/disk/by-partlabel/boot_a

fail() { printf 'CP12 gate failed: %s\n' "$*" >&2; exit 1; }
uptime_seconds() {
    local uptime
    read -r uptime _ < /proc/uptime
    printf '%s\n' "${uptime%%.*}"
}

[[ $# == 1 && ( $1 == preflight || $1 == postflight ) ]] || fail "usage: $0 preflight|postflight"
[[ $EUID == 0 && -b $boot ]] || fail 'root and boot_a required'
[[ $(blockdev --getsize64 "$boot") == 67108864 ]] || fail 'boot_a has the wrong size'
current=$(cat /proc/sys/kernel/random/boot_id)
until (( $(uptime_seconds) >= 120 )); do sleep 2; done
[[ -f $boot_list && ! -L $boot_list && $(stat -c '%u %a' "$boot_list") == '0 600' ]] ||
    fail "$boot_list must be a root-owned 0600 file"
boot_hashes=$(awk '{sub(/#.*/, "")} NF == 3 && length($1) == 64 && $1 ~ /^[0-9a-f]+$/ && $3 ~ /(^|,)yuv(,|$)/ {print $1}' "$boot_list")
[[ -n $boot_hashes ]] || fail "no yuv-capable image in $boot_list"
actual_boot=$(sha256sum "$boot" | cut -d" " -f1)
[[ " ${boot_hashes//$'\n'/ } " == *" $actual_boot "* ]] || fail "boot_a $actual_boot is not a yuv-capable image in $boot_list"
printf 'boot_a %s: OK\n' "$actual_boot"
[[ $(findmnt -n -o SOURCE,FSTYPE /) == '/dev/mapper/cmf-root ext4' ]] || fail 'expected the internal ext4 root'

# Stage 105 R2: a warm reboot after a camera hold can leave CSI-RX domain 3 on
# ("must be quiescent/off"); the controller then fails to probe and the camera
# can't open, though everything else is healthy. Normal state: the controller is
# bound, or deferred only on its domain-@a supply. Arguments are for tests only.
readonly cam_pc=1c001000.syscon:camera-power-controller
camera_power_ok() {
    local deferred_file=${1:-/sys/kernel/debug/devices_deferred} kernel_log=${2:-}
    [[ -n $kernel_log ]] || kernel_log=$(journalctl -b -k --no-pager -o cat) ||
        fail 'cannot read the kernel journal'
    if grep -q 'must be quiescent/off' <<< "$kernel_log"; then
        fail 'camera power domain latched on (must be quiescent/off): power off fully, not a reboot'
    fi
    [[ -e /sys/bus/platform/devices/$cam_pc ]] || fail "$cam_pc is missing"
    [[ -e /sys/bus/platform/devices/$cam_pc/driver ]] && return 0
    [[ -r $deferred_file ]] || fail "$deferred_file unreadable (is debugfs mounted?)"
    grep -Eq "^$cam_pc[[:space:]].*power-domain@a: failed to get power supply" "$deferred_file" ||
        fail "$cam_pc is neither bound nor deferred on its domain-@a supply: power off fully, not a reboot"
}

irq_clear() {
    awk '$1 == "172:" {
        found = 1
        for (i = 2; i <= NF && $i ~ /^[0-9]+$/; i++) if ($i != 0) busy = 1
    } END { exit !(found && !busy) }' /proc/interrupts &&
        grep -qx 'unhandled 0' /proc/irq/172/spurious
}

idle_camera() {
    [[ $(systemctl show cmf-camera.socket -p SubState --value) == listening &&
       $(systemctl show cmf-camera.service -p ActiveState --value) == inactive &&
       ! -e /sys/module/cmf_yuva_probe && ! -e /sys/module/cmf_rawa_imgo &&
       ! -e /sys/module/cmf_camsv_video && ! -e /dev/video0 &&
       ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained &&
       ! -e /run/cmf-camera/cpu-floor.json ]] || return 1
    local journal
    journal=$(journalctl -b -k --no-pager -o cat) || return 1
    ! grep -Eiq 'lease_pinned=1|release_uncertain=1|keeping lease|lease.*(is pinned|is retained)|hold:.*lease' <<< "$journal"
}

ready() {
    local failed
    [[ $(cat /proc/sys/kernel/random/boot_id) == "$current" ]] || fail 'boot changed while polling'
    systemctl is-active --quiet multi-user.target || return 1
    failed=$(systemctl --failed --no-legend --plain) || return 1
    [[ -z $failed &&
       ! -e /var/lib/cmf-native/attempt && -s /var/lib/cmf-native/last-ok ]] || return 1
    grep -Fq "$current" /var/lib/cmf-native/last-ok || return 1
    irq_clear && idle_camera || return 1
    [[ -n $(ip -4 -o addr show dev wlan0 scope global) &&
       -n $(ip -4 route show default dev wlan0) ]] || return 1
    timeout 6 mmcli -m any -K | grep -qi '5gnr' || return 1
    timeout 6 nmcli -t -f TYPE connection show --active | grep -qx '802-11-wireless' || return 1
    pgrep -u 1000 -x phosh >/dev/null
}

camera_power_ok
printf 'camera power controller: OK\n'
deadline=$(( $(uptime_seconds) + 120 ))
until ready; do
    (( $(uptime_seconds) < deadline )) || fail "$1 readiness deadline"
    sleep 2
done
printf 'CP12 %s passed on boot %s at uptime %ss\n' "$1" "$current" "$(uptime_seconds)"
