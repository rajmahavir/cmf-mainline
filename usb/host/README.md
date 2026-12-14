**Update** [Phone-powered OTG](../otg-source/README.md) is now available on this kernel via cmf-usb otg. The following instructions describe the earlier charger-powered test.

# CMF Phone 1 · powered USB host mode

The installed selector is images/stage105-usb2/boot.img, SHA-256 `25d23bc99653d36e50db21ffff9df2b912186a474ff1d0d5f064e3250b00c80a`. Its default USB role remains device (USB serial, g1). The new command switches the data role to host manually. This build uses external power from the Swift. It does not enable phone-supplied OTG voltage, PD negotiation, automatic role detection or HDMI output.

## Using the Swift

1. Disconnect the PC cable. Connect the charger to the Swift PD input, then connect the Swift to the phone. Use a phone terminal or Wi-Fi SSH, since serial disconnects in host mode.
2. Run `sudo /usr/local/sbin/cmf-usb host`. Connect your USB device. Check `/usr/local/sbin/cmf-usb status`. The USB-A path supports USB 2.0 High Speed. A reported 480M is bus speed, not measured file throughput.
3. Eject any mounted disk through Files and unplug peripherals. Disconnect the Swift. Run `sudo /usr/local/sbin/cmf-usb device` before using PC serial. The helper refuses to switch to device while port 1 has an attached peripheral. Reboot also defaults to device.
4. The helper does not identify the cable. Only run host with the externally powered hub in place. The temporary test rule set storage read-only and excluded it from desktop automount. Normal future insertions use standard Linux permissions.

## Evidence from 13 December 2026

First trial 75180f28 had the same delayed-work kernel warning seen on the previous GPS selector. The PHY graph pointed to the xHCI child that does not exist yet at PHY startup. Moving the existing port to the MTU3 parent fixed the work initialization. The two independent kernel builds produced `b237ef12eb9c54912eb04d314d603f1d001b910e8807d8c46c97b74940620a52`. The module signing certificate, release and Module.symvers match the 104k base. All 410 modules in build A match the originals. The boot shim, selector and Android payload remain identical. The USB changes are confined to CONFIG_USB_MTU3_DUAL_ROLE in place of gadget-only and the device-tree role properties and endpoint.

Two separate boots detected the same Alcor 058f:6387 device with usb-storage through the charger-powered Portronics Mport Swift. Both times Linux read 1 MiB from the unmounted, read-only 16,357,785,600-byte drive to /dev/null. Serial mode reconnected to the PC after the first test. The battery reported Charging with the drive attached. Charging rate depends on load. HDMI was not tested.

The camera previously pinned the kernel taint to 4608 (external modules plus warning). For this exact corrected image, camera-gates.sh now requires 4096 (external modules only). The first blocked start retained the kernel exclusion until reboot. The ordinary camera service's recovery verified idle rails and domains before reboot. Backups are on the phone in /root/cmf-usb2-backup. GPS accepts both the previous GPS selector and this one. The PC selector checks the installed image hash.

## Build and rollback

Use build.sh in a new ~/cmf-stage105-usb1 on the build host with retained ~/cmf-stage105-104k. Apply otg.dtso to stage105-g1/permanent/gps.dtb with dtc and fdtoverlay to form otg.dtb, then run fix-phy.py to form usb2.dtb. package2.py verifies the exact Image, DTB and GPS selector and signs the resulting boot.img. The first trial package.py is for diagnostics only. Keep signing keys out of the build folder.

The working rollback is images/stage105-gps-selector/boot.img, SHA-256 `7acf04c01d2c53ded293c55e205d9f4f58a1630eb324be4bd830433e32f4dba7`. For rollback, verify the phone serial and slot A, restore only boot_a and restore the PC selector pin. The prior hash is still allowed for the camera and GPS. The USB helper requires the corrected dual-role image.
