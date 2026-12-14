# Automatic USB roles on CMF Phone 1

This is the current USB policy for 104k-usb2 (boot_a SHA-256 `25d23bc99653d36e50db21ffff9df2b912186a474ff1d0d5f064e3250b00c80a`). It requires the signed module from [stage105-usb-source](../otg-source/README.md). The root service cmf-usb-auto.service runs /opt/cmf-usb/auto.py. No commands are required for ordinary use.

## Cable changes

- PC connection uses the USB serial gadget. Use a data-capable USB cable.
- For phone power, insert the flash drive in the Swift and connect the Swift directly to the phone. Leave the PD input empty. Wait a few seconds. Phone power is limited to 5 V and 500 mA and requires at least 20% battery. The driver blocks system suspend while actively sourcing.
- For charger power, connect the charger and peripheral to the Swift before attaching it to the phone. Allow about 10 seconds for USB serial detection and storage enumeration. A plain charger supplies power without a USB peripheral. An empty powered hub can look like a charger. If you insert a drive later and it does not appear, reconnect the whole hub with the drive already inserted.
- Eject mounted media first. Unplug the entire hub and wait five seconds before changing cables or power sources. Do not plug a charger into a phone-powered Swift, or remove the charger during transfers. Live PD swaps are unsupported. Filesystem mounting depends on desktop policy.

## Design

MT6375 hardware DRP detection operates while idle. Incoming power is checked using the TCPC. The charging indicator in cmf-usb-input alone cannot distinguish incoming VBUS from local boost. The policy waits in sink mode before assuming an accessory is unpowered. A signed module independently checks CC termination, voltage, data role, battery and faults. It disables boost on detach. The service then restores the serial gadget. Externally powered connections use the gadget's negotiated speed together with UDC state to recognize the PC. A bounded host probe tests for an attached peripheral if no PC link appears.

## Maintenance

Use `cmf-usb status` or `journalctl -b -u cmf-usb-auto` for diagnostics. The service owns the USB role lock. For manual operation, disconnect peripherals first, then run `sudo systemctl disable --now cmf-usb-auto.service`. The manual host, otg and device subcommands remain available. Restore automatic switching with `sudo cmf-usb auto`. The previous helper is /opt/cmf-usb/cmf-usb-before-auto. The current service intentionally refuses unknown boot images and module hashes. Check the USB controller, PHY and source module before qualifying another kernel.


## Reboot verification, 14 December 2026

Linux boot 6fa241aa-ae9c-4f3c-84cc-e1ff8dc997ae on 104k-usb2 with direct PC USB. The enabled service started at 7.05 seconds and detected the PC at 9.51 seconds without retries. Windows restored COM12. The input limit moved from 100 to 500 mA. Screen-on battery current was +69 to +219 mA at 96%, with charge increasing by 524 µAh in about 15 seconds. All 150 controller samples were in fast charge state.

The phone-powered Swift passed a 16 MiB direct read in 0.76 seconds. The kernel logged output disabled and sink restored on removal. The PC-powered Swift passed the same read in 0.75 seconds while the phone charged at +236 to +348 mA with the display off. All 100 samples were in fast charge state. The Swift was detached from the phone before power changes.

Returning to direct USB restored COM12 at high speed. The phone gained 1,095 µAh in about 15 seconds at +192 to +354 mA across screen on and off, with no faults in 150 samples. Linux was running with no failed units and zero automatic USB service restarts.

## Direct PC charging, 14 December 2026

The comparison used the same PC port and cable both directly and through the Swift's PD input. The baseline Swift was PC-powered. Direct USB previously requested 250 mA while MT6375 allowed up to 1,000 mA. That setting was a ceiling, not a measurement of actual draw. Direct USB showed intermittent fault state 8 and net discharge. Reducing the ceiling alone to 250 mA stabilized charging. Windows then configured the 500 mA USB 2.0 gadget. At that setting net battery current was +346 to +378 mA with the display off and +195 to +209 mA with it on. No fault samples occurred in the 200 and 150 respective controller reads. The PC-powered Swift still enumerated the 15.2 GiB drive and showed +340 to +373 mA with the display off after settling.

The service sets configfs MaxPower to 500 when rebinding the original 250 mA gadget. On the qualified build only, the input policy accesses MT6375 register 0x22 via combined transfers and verifies the selector by readback. The NT BSP mt6375-charger.c defines F_IAICR as bits 6–0, 100 mA plus 25 mA per step above selector 2. Unknown settings and the hardware ILIM bit are rejected. The service uses 100 mA while waiting for the PC and 500 mA once configured. The same conservative 500 mA ceiling applies to a detected externally powered peripheral or a plain supply after detection. This can slow wall charging. No fast charging negotiation is implemented. Battery charge voltage, thermal limits, fault protections and OTG output settings are unchanged. The policy runs after Linux starts, with no changes to the boot image. The previous service script is /opt/cmf-usb/auto-before-pc-charge.py. Reverting that script alone does not undo live register or gadget settings.

Final automatic reconnect from PC-powered Swift to PC on 14 December restored COM12 and showed the charging icon at 95%. Screen-on battery current was +193 to +261 mA, with charge rising from 4761498 to 4762741 µAh in 20 seconds and no faults in 200 samples. Verified live after service restart and cable changes.

## Verification on 13 December 2026

The service started on reboot after one retry. The boot partition readiness check was then moved before hashing and the service restarted successfully. Both PC-powered and phone-powered Swift connections passed 16 MiB direct reads. Removing the unpowered Swift stopped phone power and connecting the PC restored Windows COM12. Switching back from the PC to the PC-powered Swift also passed, with the 15.2 GiB drive at 480 Mb/s and a 16 MiB read in 0.73 s.

External power means voltage is present. Check battery status separately. On the powered Swift, five readings over 20 seconds showed +429 to +473 mA with charge increasing from 4732516 to 4735082 µAh. On the PC, serial remained connected but charging was intermittent, with charger faults and net discharge both with automatic switching active and paused. This was the baseline before the 14 December fix.
