#!/bin/bash
# Controlled data-role switch. Use with a powered Swift attached, never a PC.
set -euo pipefail
role=/sys/class/usb_role/11201000.usb0-role-switch/role
udc=/sys/kernel/config/usb_gadget/g1/UDC
rules=/run/udev/rules.d/71-cmf-otg-trial.rules
case "${1:-}" in
host)
 test "$(cat "$role")" = device
 test "$(cat /sys/class/power_supply/cmf-usb-input/online)" = 1
 test "$(cat "$udc")" = 11201000.usb0
 mkdir -p /run/udev/rules.d
 echo 'SUBSYSTEM=="block", SUBSYSTEMS=="usb", ENV{UDISKS_IGNORE}="1", ENV{UDISKS_AUTO}="0", RUN+="/usr/sbin/blockdev --setro /dev/%k"' >"$rules"
 udevadm control --reload
 modprobe usb-storage
 systemctl stop serial-getty@ttyGS0.service
 echo '' >"$udc"
 sleep 1
 echo host >"$role"
 sleep 2
 test "$(cat "$role")" = host
 ;;
device)
 echo device >"$role"
 sleep 1
 test "$(cat "$role")" = device
 if [ -z "$(cat "$udc")" ]; then echo 11201000.usb0 >"$udc"; fi
 systemctl start serial-getty@ttyGS0.service
 if [ -f "$rules" ]; then unlink "$rules"; udevadm control --reload; fi
 ;;
status) ;;
*) exit 2;;
esac
cat "$role"; lsusb -t; lsusb; cat /sys/class/power_supply/cmf-usb-input/online
lsblk -dno NAME,TRAN,SIZE,RO|awk '$2=="usb"'
