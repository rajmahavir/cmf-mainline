#!/usr/bin/env python3
"""PC control for the CMF Phone 1 one-time Android selector.

Linux -> Android: writes one request to /dev/pmsg0 over SSH and warm-reboots.
Android -> Linux: checks the phone's serial over adb and reboots.
"""
import argparse
import os
import subprocess
import time

TOKEN = "CMF-ANDROID-ONCE-104K-v1"


def adb(*args):
    return subprocess.check_output(["adb", *args], text=True, timeout=35).strip()


def android_device(target, serial):
    if target and ":" in target:
        if [target, "offline"] in [line.split() for line in adb("devices").splitlines()]:
            adb("disconnect", target)
            time.sleep(2)
        print(adb("connect", target))
        for _ in range(10):
            if [target, "device"] in [line.split() for line in adb("devices").splitlines()]:
                break
            time.sleep(0.5)
    devices = [line.split()[0] for line in adb("devices").splitlines()
               if line.endswith("\tdevice")]
    if target:
        devices = [device for device in devices if device == target]
    for device in devices:
        if adb("-s", device, "shell", "getprop", "ro.serialno") == serial:
            return device
    raise SystemExit("CMF Android unavailable. Check adb devices and Wireless debugging.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("os", choices=["android", "linux"])
    parser.add_argument("--serial", default=os.environ.get("CMF_SERIAL"),
                        help="phone serial (ro.serialno); or set CMF_SERIAL")
    parser.add_argument("--boot", default=os.environ.get("CMF_BOOT_SHA256"),
                        help="expected SHA-256 of boot_a; or set CMF_BOOT_SHA256")
    parser.add_argument("--host", default=os.environ.get("CMF_SSH_HOST"),
                        help="SSH destination of the phone under Linux, e.g. root@phone")
    parser.add_argument("--known-hosts", default=os.environ.get("CMF_KNOWN_HOSTS"),
                        help="pinned known_hosts file for the phone (strict host key checking)")
    parser.add_argument("--gate", default=os.environ.get("CMF_GATE", "/root/cmf-camera/gate.sh"),
                        help="path of camera/userspace/gate.sh on the phone (for its idle_camera check)")
    parser.add_argument("--device", help="adb transport (USB serial or host:port)")
    parser.add_argument("--check", action="store_true", help="verify the running OS without rebooting")
    args = parser.parse_args()

    if args.os == "linux":
        if not args.serial:
            parser.error("--serial (or CMF_SERIAL) is required")
        device = android_device(args.device, args.serial)
        print("Verified Android on", device)
        if not args.check:
            adb("-s", device, "reboot")
        return

    if args.device:
        parser.error("--device applies only to linux")
    if not (args.boot and args.host):
        parser.error("--boot and --host (or CMF_BOOT_SHA256 and CMF_SSH_HOST) are required")
    script = """set -eu
echo '%s  /dev/disk/by-partlabel/boot_a' | sha256sum -c -
if [ -e /var/lib/cmf-native/attempt ]; then
    echo "Linux startup is still pending. Wait for the boot success marker before switching." >&2
    exit 1
fi
test -c /dev/pmsg0
source <(sed -n '/^idle_camera() {/,/^}/p' %s)
idle_camera
echo "Verified idle Linux selector"
""" % (args.boot, args.gate)
    if not args.check:
        script += """printf %s %s > /dev/pmsg0
systemd-run --unit=cmf-boot-android --on-active=3s /usr/bin/systemctl reboot
""" % ("%s", TOKEN)
    ssh = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10", "-o", "StrictHostKeyChecking=yes"]
    if args.known_hosts:
        ssh += ["-o", "UserKnownHostsFile=" + args.known_hosts]
    subprocess.run([*ssh, args.host, "bash -se"], input=script.encode(), check=True, timeout=35)


if __name__ == "__main__":
    main()
