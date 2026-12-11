# Hardware status

State on our reference phone (11 December 2026): Ubuntu 26.04 + Phosh 0.54, booted from the internal root. The published patches (0001–0019) build everything below except the camera, which runs on a Stage 104 development image (104g). "Works" means it was used, not just probed.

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
| Charging | ✅ works | charges while running Linux |
| Suspend (s2idle) | 🚧 in progress | real s2idle for >60 s and wake on incoming call verified; Power-key wake and watchdog handling in suspend still open; sleep targets masked by default |
| TEE (Kinibi) | ✅ optional | driver loads and talks to the TEE; nothing in the default system uses it yet |
| Hardware watchdog | ✅ works | fed by systemd (20 s) |
| RTC | ✅ works | MT6685 exposes `/dev/rtc0`, sets the system clock at boot and accepts time updates. Offline boot, time set/readback and the Android round trip verified on Stage 97. |
| Camera | 🚧 experimental | Front GC16B3C, two paths. **Raw path:** the camera receiver streams at 30 fps into a small app that does the image processing in software (libcamera's soft ISP), with auto-exposure, anti-banding, auto white balance and a colour matrix calibrated against Android photos; a 10-minute preview held 30.3 fps with no dropped frames. **Hardware ISP path (new):** the MT6878 ISP turns the sensor's raw frames into 1440×1082 NV21 at 30 fps, exposed as a V4L2 capture device with mmap, live exposure and gain controls and a simple auto-exposure loop; GStreamer captures it with no dropped frames. A camera broker grants one owner at a time and refuses access while the screen is locked. A small PipeWire bridge publishes the ISP camera to apps and takes the camera only while an app is streaming; GNOME Snapshot shows a live preview through the camera portal. Only one ISP mode so far (no full 16 MP stills); photo and video capture in Snapshot not tested yet; ISP white balance not adaptive yet. Rear cameras not started. The kernel patches are still trial-stage and not published yet. |
| Accelerometer and ambient light | ✅ works | The MT6878 SCP driver exposes the ICM4N607 accelerometer and LTR569 light sensor at boot. Verified automatic dimming and brightening on Stage 99. The owner confirmed portrait and both landscape orientations with the corrected mount matrix, carried in the Stage 99b device tree. |
| Fingerprint | ❌ missing | |
| NFC | ❌ missing | |
| GPS/GNSS | ❌ missing | |
| Vibration | ❌ not tested | |
| USB OTG / host | ❌ not tested | the port runs in gadget mode for the serial console |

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
- **A cold boot from power-off can come up without Wi-Fi and the modem** (`WF MCU init failed`, `missing inherited MD power ACK`); a normal reboot fixes it. Because the crash-log senders wait for the network inside `multi-user.target`, such a boot never reaches multi-user, and the next boot falls back to the rescue SD. Fix in progress.
- An experimental camera test that stops with its memory lease held can leave a camera power domain on across warm reboots; the camera power controller then refuses to bind. Power the phone off fully to clear it.
