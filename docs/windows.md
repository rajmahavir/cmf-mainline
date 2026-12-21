# Windows on the CMF Phone 1 (experiment)

State on 20 December 2026. **This is an experiment, not something to install.** It doesn't run Windows: Setup starts from a microSD card and stops at its first pages. No firmware images or Windows files are published, and the firmware source isn't in this repository yet.

## What works

- **UEFI firmware from LK.** An EDK2 build for the MT6878, based on the [MT6878-Mainline EDK2 fork](https://github.com/MT6878-Mainline/edk2-mt6878), runs as a third entry in the boot menu (Linux stays the default, then Android, then UEFI). Before it hands over, the selector checks the firmware checksum, watchdog, scanout, memory map, exception level and MMU state. If any check fails, it boots Linux.
- **microSD in UEFI.** A small read-only SD driver lets the firmware find the Windows Boot Manager on a FAT partition of the card and start it.
- **Windows PE boots.** Windows 11 ARM64 Setup loads its `boot.wim` from the card, draws its frame on the phone's display and reaches the **load driver** page.

## What doesn't (yet)

- **Most of the screen isn't updated after the firmware hands over.** Windows draws Setup's frame, but not the page contents or a diagnostic status overlay that draws itself straight to the screen. In an emulator, the same boot image draws everything correctly. So the open problem is the phone's display path after `ExitBootServices`, not Windows itself.
- **No drivers after the handover:** no storage (UFS or microSD), touch, keys, USB, Wi-Fi or cellular. Setup asks for a driver because it can't see any disk.
- **No watchdog recovery.** Windows has no driver for the MediaTek watchdog, so the firmware turns it off at the handover. If Windows hangs, hold Power for about 10 seconds. The phone then boots Linux.

## Safety

The experiment only adds a boot menu entry and files on the microSD card. Linux and Android partitions aren't touched, and Linux stays the default boot.
