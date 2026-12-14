> [Automatic USB switching](../auto/README.md) is now enabled. The manual procedure below is for maintenance only.

# Phone-powered USB OTG on CMF Phone 1

Verified 13 December 2026 on 104k-usb2, boot_a SHA-256 `25d23bc99653d36e50db21ffff9df2b912186a474ff1d0d5f064e3250b00c80a`. The phone keeps the existing USB dual-role kernel. The module starts only when requested. Normal boot uses USB device mode.

## Use

1. Disconnect the PC and any charger. Connect the Swift with its PD input empty and the flash drive attached.
2. From the phone terminal or Wi-Fi SSH, run `sudo /usr/local/sbin/cmf-usb otg`. Check `/usr/local/sbin/cmf-usb status`. The 5 V output is limited to 500 mA. Stay above 20% battery. The helper requires an attached USB-C sink and refuses detected incoming power.
3. Eject mounted media before unplugging. Unplug the entire Swift to trigger automatic shutoff. Removing only the flash drive leaves the Swift powered. Run `sudo /usr/local/sbin/cmf-usb device` after disconnecting the hub to restore serial mode.
4. Use `sudo /usr/local/sbin/cmf-usb host` for a separately powered Swift. Return to device mode between power sources. Never connect a charger to the hub during phone-powered operation. No PD role swap or live power handoff was tested. No HDMI support is added.

## Implementation and limits

The signed module follows the MT6375 TCPC and regulator code from the board BSP (drivers/misc/mediatek/typec/tcpc/tcpc_mt6375.c and drivers/power/nt_supply/mt6375-charger.c). It wakes the Type-C block, requires a stable sink termination and an unpowered bus, then programs the boost voltage and current limit. It polls attachment and fault status, stops on detach, and prevents system suspend during the active session. Output is disabled on clean reboot or module removal. This is a board-specific manual implementation. It is not a full Type-C policy manager and cannot guarantee cleanup during a kernel or I2C failure. The existing cmf-usb-input telemetry senses VBUS even when sourced locally, so prefer cmf-usb status to determine the source. The ADC is sampled every five seconds.

## Results

Two independent builds had unsigned SHA-256 `31095e1f65bc75f5e7e2df5a60fdc63f9d04c867c2a820302532aed40e3a04df`. The installed signed module in /opt/cmf-usb has SHA-256 `1b77682d99a06c2d652e2af12291659645cb4768531e349aa24a0a0bf6d436b6`. Run build.sh on the retained build host, sign the resulting module locally with sign-module.py, and match the new verified hash in the helper before deployment. The prior helper is /opt/cmf-usb/cmf-usb-powered-only.

With the Swift PD input empty, USB storage enumerated twice at 480M. The Alcor 058f:6387 drive contained 16,357,785,600 bytes. A bounded 1 MiB read and a 16 MiB direct read to /dev/null succeeded. The latter took 0.764 s, about 22 MB/s. Phone ADC VBUS sampled 5.025 V. The drive and partition were unmounted and read-only. The normal session was ended by physical unplug, with CC detached, boost disabled, sink configuration restored and ADC VBUS 0 V. Device mode, serial gadget and services verified. The temporary udev test rule was removed. Only the tested hub, disk and cable orientation were validated. No write test or extended-load test was performed.
