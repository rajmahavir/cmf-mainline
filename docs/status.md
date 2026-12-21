# Hardware status

State on our reference phone (14 December 2026): Ubuntu 26.04 + Phosh 0.54, booted from the internal root. The published patches (0001–0025) build everything below except the camera ISP modules, GPS and USB host mode. Those run on the Stage 105 development images (104i–104k, now 104k-usb2); their source is in [camera/](../camera/), [gps/](../gps/) and [usb/](../usb/). The vibration module is built out of tree against the published kernel from [haptics/](../haptics/). The camera clocks, power domains, display IOMMU camera windows and device tree are in patches 0021–0022 and `kernel/dts/mt6878-cmf-phone-1-camera.dts`. "Works" means it was used, not just probed.

| Component | Status | Notes |
|---|---|---|
| Boot | ✅ works | Stock LK (unlocked) → shim → Linux 7.2. Only `boot_a` is flashed. `fastboot boot` is not accepted by LK. |
| Dual boot with Android | ✅ works | optional: a 3-second boot menu (Linux default, Volume Down switches) boots Linux or Android from the same `boot_a` ([guide step 3](guide/03-boot-image.md)) |
| USB serial console | ✅ works | CDC ACM gadget, root shell from the initramfs onward and in emergency mode |
| Display | ✅ works | 1080×2400 AMOLED, native `mediatek-drm` + DSI, display power cycling, backlight. Brightness changes are sent between frames, so automatic brightness no longer stops the picture (patch 0019) |
| GPU | ✅ works | Mali-G615 MC2, **Panthor** (built in, Mali CSF firmware built into the Image) + Mesa 26.3; Phosh renders with GLES2 |
| Touch | ✅ works | FocalTech FT3519 |
| Keys | ✅ works | Power + Volume Up via MT6363 PMIC IRQs; Volume Down via gpio-keys |
| Storage | ✅ works | UFS (all partitions visible); internal Linux root via dm-linear over a pinned file in `/data`; microSD |
| Wi-Fi | ✅ works | MediaTek gen4m (Wi-Fi 6), vendor modules out of tree, NVRAM from the phone |
| Bluetooth | ✅ works (basic) | vendor BT driver + HCI bridge; pairing lightly tested |
| Cellular data | ✅ works | 5G NR / LTE through CCCI + ModemManager (`mtk-ccci` plugin); tested on Reliance Jio |
| Voice calls | ✅ works | VoLTE (IMS) with call audio through `t2-speechd`; GNOME Calls |
| SMS | ⚠️ untested | ModemManager plugin has SMS support; not verified on this phone |
| Audio | ✅ works | speaker (AW88261 amp), microphones, call audio; headset jack not tested |
| Battery | ✅ works | MT6375 fuel gauge: capacity, charging status |
| Charging | ✅ works | charges while running Linux. On the 104k-usb2 image the USB input is capped at 500 mA, so charging from a PC works and wall charging is slower; a dedicated wall adapter is not tested yet |
| Suspend (s2idle) | 🚧 in progress | real s2idle for >60 s and wake on incoming call verified; Power-key wake and watchdog handling in suspend still open; sleep targets masked by default |
| TEE (Kinibi) | ✅ optional | driver loads and talks to the TEE; nothing in the default system uses it yet |
| Hardware watchdog | ✅ works | fed by systemd (20 s) |
| RTC | ✅ works | MT6685 exposes `/dev/rtc0`, sets the system clock at boot and accepts time updates. Offline boot, time set/readback and the Android round trip verified on Stage 97. |
| Camera | 🚧 experimental | Front GC16B3C through the MT6878 hardware ISP, shown to apps as **"CMF front camera"** through PipeWire. GNOME Snapshot gives an upright, mirrored 1080×1440 portrait preview at 30 fps, saves upright photos and records H.264 video with microphone audio (a 2.5-minute clip tested). Locking the screen pauses the camera and it comes back on unlock; killing the app or the bridge releases it cleanly; 50 open/close cycles and a 30-minute preview (54,560 frames, no drops, about 8% CPU, 42 °C) passed. The first frame takes about 3.8 s. The raw path (libcamera soft ISP, calibrated colour matrix) stays as a fallback. Not done yet: adaptive white balance and colour tuning on the ISP path, full 16 MP stills. Rear cameras not started. Source: [camera/](../camera/); the camera device tree nodes and the display IOMMU header are not split into patches yet. |
| Accelerometer and ambient light | ✅ works | The MT6878 SCP driver exposes the ICM4N607 accelerometer and LTR569 light sensor at boot. Verified automatic dimming and brightening on Stage 99. The owner confirmed portrait and both landscape orientations with the corrected mount matrix, carried in the Stage 99b device tree. |
| Proximity | 🚧 experimental | LTR569 through the same SCP driver (patch 0020): `cmf-scp-ltr569-ps` reports `in_proximity_raw` 1000 near / 0 far and `in_proximity_nearlevel` 500, and `iio-sensor-proxy` shows HasProximity. Verified by covering the sensor on 104k. Screen blanking during a real call not tested yet. |
| Fingerprint | 🚧 enrolment works, unlock not yet | The phone's own Goodix stack runs from Linux in a read-only sandbox ([fingerprint/](../fingerprint/README.md)): first enrolment on 14 Dec (template kept in RAM until reboot). Kernel: `drivers-oot/goodix-fp`, patches 0023–0025. Next: match test, persistent store, fprintd/PAM. |
| NFC | ❌ missing | |
| GPS/GNSS | 🚧 experimental | The phone's own MediaTek GNSS receiver runs through the vendor location daemon, taken read-only from the phone's Android vendor partition and run in a sandbox. Its NMEA goes to GPSD and GeoClue, so Linux apps get the location. An outdoor 3D fix has been seen; indoors there is no fix. It runs continuously and uses battery. Source: [gps/](../gps/). |
| Vibration | 🚧 experimental | ICS RT6010 haptic controller (I2C bus 0, 0x5f) through the out-of-tree `cmf_rt6010` module: a force-feedback input device used by feedbackd, with Phosh button, keyboard and unlock pulses. The waveform file is copied from the phone's own vendor partition. Pulses are capped at 1.5 s. Source: [haptics/](../haptics/). |
| USB OTG / host | 🚧 experimental | Dual-role USB with automatic switching: serial console and charging on a PC, USB host for a flash drive through a hub, either phone-powered (5 V, 500 mA cap, battery above 20%) or charger-powered. USB 2.0 High Speed. Charging from a PC is limited to 500 mA. No PD negotiation, fast charging or HDMI. Automatic switching and reboot checks passed on 14 December. Source: [usb/](../usb/). |

Windows: an experimental UEFI boot reaches the Windows 11 Setup driver page from a microSD card; see [windows.md](windows.md).

## Reference device

| | |
|---|---|
| Model | CMF Phone 1, A015 (`tetris`) |
| RAM / storage | 8 GB / 128 GB, SK hynix `H9QT0G6CN6X146` (RAM + UFS 2.2 package) |
| Display / touch | Samsung `s6e8fc3x02` AMOLED, FocalTech FT3519 |
| Bootloader | LK from an Android 16 Nothing OS build |

Other units may differ. The **6 GB** model (India only) should work: the boot shim copies the RAM layout LK reports into the device tree (tested in QEMU at 3, 6 and 8 GB; on the 8 GB phone it reads `lk`), but no 6 GB phone has run it yet. Phones with another display panel, touch controller or bootloader version are untested.

## Known problems

- **Rare reset a few seconds after a Power-key screen wake** (seen twice in about two days). Under investigation; stream the crash log ([guide step 8](guide/08-troubleshooting.md)) if you see it.
- **Brief black flash when the screen rotates.** The compositor (phoc 0.54) covers the output while the layout changes; the display hardware keeps scanning out. Under investigation.
- Automatic brightness changes in visible steps: Phosh fades in steps about 150–400 ms apart.
- RAM pstore doesn't survive resets on this phone (the bootloader clears it).
- Don't unbind and rebind the sound card (`/sys/bus/platform/drivers/mt6878-cmf`): the rebind oopses (CFI) in `snd_soc_bind_card` and the next reboot hangs. Reboot instead.
- The connectivity drivers are vendor code with a one-shot probe: if Wi-Fi calibration fails, reboot rather than reloading modules.
- **A cold boot from power-off can come up without Wi-Fi and the modem** (`WF MCU init failed`, `missing inherited MD power ACK`); a normal reboot fixes it. Such a boot no longer stalls before `multi-user.target`: the crash-log senders now wait for the network inside `ExecStart` ([guide step 8](guide/08-troubleshooting.md)), so the crash guard still records a good boot instead of falling back to the rescue SD.
- An experimental camera test that stops with its memory lease held can leave a camera power domain on across warm reboots; the camera power controller then refuses to bind. Power the phone off fully to clear it.
- **Camera hold after a raw-path stop (about 1 in 50).** The front sensor occasionally fails its standby check when the raw-path app closes, and the camera safety stop holds the camera. Power the phone off fully, not a warm reboot, to clear it; a diagnostic sensor build is logging the next occurrence.
