#!/bin/bash
set -euo pipefail
cd /opt/cmf-gps
work=/run/cmf-g1-bionic.live
case "$1" in
prepare)
    [[ $(uname -r) == 7.2.0-cmf-wifi-pmic-camera-m3+ ]]
    case $(sha256sum /dev/disk/by-partlabel/boot_a | cut -d' ' -f1) in
        7acf04c01d2c53ded293c55e205d9f4f58a1630eb324be4bd830433e32f4dba7|25d23bc99653d36e50db21ffff9df2b912186a474ff1d0d5f064e3250b00c80a) ;;
        *) echo 'Unverified GPS boot' >&2; exit 1 ;;
    esac
    test -d /sys/module/conninfra
    test -d /sys/module/connadp
    test -d /sys/bus/platform/devices/18c00000.gps
    test ! -L /sys/bus/platform/devices/18c00000.gps/driver
    sha256sum -c checksums --quiet
    for module in gps-native-clock.ko gps_pwr.ko; do
        test "$(modinfo -F signer "$module")" = 'CMF Mainline Kernel Module Signing'
    done
    cp bionic-root.sh run-mnld.py lpmeta.py libpropshim.so libgnss-acquisition.so "$work/"
    cp -r assistance "$work/"
    test ! -e /dev/mapper/cmf-g1-system_a
    test ! -e /dev/mapper/cmf-g1-vendor_a
    touch "$work/managed"
    insmod ./gps-native-clock.ko
    udevadm settle --timeout=8
    [[ -c /dev/gps_emi && -c /dev/gpsdl0 && -c /dev/gpsdl1 ]]
    [[ $(grep -Ec '[[:space:]](gps_da[01]|gps_nd[01]|gps_mb[01]|gps_dma)$' /proc/interrupts) == 7 ]]
    insmod ./gps_pwr.ko
    udevadm settle --timeout=8
    test -c /dev/gps_pwr
    ;;
stop)
    [[ -e "$work/managed" ]] || exit 0
    for part in system_a vendor_a; do
        if [[ -b /dev/mapper/cmf-g1-$part ]]; then dmsetup remove --retry "cmf-g1-$part"; fi
    done
    for m in gps_pwr gps_drv_dl_v051; do
        if [[ -d /sys/module/$m ]]; then rmmod "$m"; fi
    done
    ;;
esac
