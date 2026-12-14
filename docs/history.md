# Project history

The port went from a black screen to a daily-usable phone in about two weeks of November 2026, in small numbered stages. Every stage was a flash of `boot_a` with a rollback image ready. This is the condensed story, kept because the lessons are useful for other MediaTek phones.

## Early diagnostic builds (v1–v16, ~10–17 Nov)
- **Getting any output.** LK rejects `fastboot boot` and hands over its own DTB, so the first milestone was the **shim**: a tiny Image-header stub that swaps in our DTB. A **USB CDC ACM gadget with a root shell** (v7–v9) became the main debugging tool for the rest of the project. (v8 lesson: `PATH` is unset in an initramfs; v9 calls the shell by absolute path.)
- **Display** first through `simpledrm` on LK's framebuffer (pitch aligned to 4352 bytes), with a 16×32 console font.
- **UFS** fully enumerated; **SPMI RF PMIC regulators** (MT6363/MT6369) ported.
- **Wi-Fi/BT:** the MediaTek connectivity stack from the vendor GPL release was ported to Linux 7.2 as out-of-tree modules; Build #8 fixed the connectivity power domain and reached calibration, association and SSH.

## Kali era (~17–23 Nov)
- A Kali NetHunter root on the microSD, entered by chroot from the initramfs, with a private "boot profile" in the boot image carrying modules and credentials.
- **Native display** (`mediatek-drm` DSI) replaced simpledrm, with display power-domain save/restore (Stages 82–86), then **GPU (Panthor), keys and battery built in** (Stage 87), Xorg → XFCE → Phosh.
- **Cellular:** CCIF clocks, modem resources and the CCCI driver (from Serlk's Titan 2 work), the LK modem-record handoff, DPMAIF data and IMS: 5G data and VoLTE calls with audio.

## Ubuntu and native boot (23–24 Nov)
- The SD root switched from Kali to **Ubuntu 26.04 + Phosh** built with `mmdebstrap` (Stage 88: Phosh started directly).
- Stage 89 built the modem drivers in; Stage 90 added Kinibi TEE support.
- **Stage 91: native boot.** `/init` `switch_root`s into **systemd as PID 1**; the chroot glue became systemd units (Wi-Fi calibration, modem, speech, Bluetooth, audio). Phosh runs as a normal user.
- Stage 92: FUSE as a signed module; Stage 93: suspend groundwork.

## Internal storage (25–26 Nov, Stage 94)
- Android reserves a pinned, immutable 25 GiB file in `/data`; Linux maps its extents with dm-linear. Stamps per 2 MiB segment detect any change; a crash guard falls back to the SD. Verified across an Android round trip.

## Suspend and robustness (26–27 Nov, Stage 95)
- 95a: IRQ-driven PMIC keys. Real s2idle reached for 66 s with systemd holding the watchdog, waking on an incoming call.
- Two unclean resets left the internal root in emergency mode. The cause of the damage: the crash guard's `ro,noload` probe mount **carried `noload` into the live root, so it ran without its ext4 journal**. **Stage 95c (init v12)** remounts with the journal and re-checks the crash marker on the replayed view. QEMU tests showed v11 would even miss a marker that existed only in the journal.
- Emergency mode now keeps a serial root shell; logs stream off-device because RAM pstore doesn't survive resets.

## Clock, sensors, dual boot and display polish (27–28 Nov, Stages 97–101)
- MT6685 **RTC** (patches 0015–0016) and the SCP-hosted **accelerometer and light sensor** (0017–0018), so the clock survives offline boots and auto-rotation and auto-brightness work.
- Optional **dual boot**: the shim shows a 3-second Linux/Android menu when an Android kernel is embedded.
- Faster boot: the lock screen at about 8 s and SSH at about 9 s, no longer waiting for Wi-Fi calibration or a full NTP sync.
- Brightness changes are queued between video frames instead of stopping scanout (0019).

## Front camera (28 Nov – 3 Dec, Stage 103, experimental)
- The front **GC16B3C** sensor streams through SENINF and CAMSV into a reserved, guarded 8 MiB carveout, through a V4L2 capture node and a private libcamera Simple pipeline with the software ISP. The camera DMA uses a lease from the display IOMMU bank owner, with guard pages, drain checks and a "keep it pinned if unsure" teardown.
- A small GTK4 app (CMF Camera) previews at about 5 fps and takes 2300×1296 photos. A socket-activated root broker loads the camera modules per session, checks the boot image and the phone's state, and releases the camera when the screen locks or the phone suspends.
- Getting it to start after a cold boot found three steps the test harness had been doing quietly: loading the regulator and clock supplier modules, using the power controller's real sysfs name, and opening the clock's debugfs counters before the capture driver reads them.
- **The frame rate was CPU-clock bound.** Preview dropped from 4 to 3 fps between runs with no software change. Swapping the library and the app back changed nothing; holding the CPUs at full speed doubled it. The per-frame kernel cleanup runs on the big cores and the software ISP mostly on the little cores, and `schedutil` kept both near 1 GHz. The camera service now sets a minimum CPU frequency only while the camera is open (cpufreq applies a `scaling_min_freq` write asynchronously, so the restore always writes and waits for the readback). Result: a steady 5 fps.
- **Two capture buffers: 5 → 13 fps.** The capture driver now hands the sensor two buffers in turn instead of re-arming a single shot per frame. Kernel capture went from 5 to about 13 frames per second, and a 10-minute preview held 13.2 fps with the GPU going from 34 to 46 °C without cooling. The first build failed to probe because vb2 rejects a queue whose `max_num_buffers` is below its own minimum; the fix was in the module only.
- On the way, a compositor stall after a display modeset looked like a regression in the new kernel image. Running the same test on the old image reproduced it three times out of three, so the new image was cleared: Phoc stops submitting frames after a modeset, and a fresh client recovers.
- **Upright photos and a mirrored preview.** The app rotates the stream 90° (a one-line config), saves upright, unmirrored 1296×2300 photos and, by the owner's choice, mirrors the preview like a selfie camera.
- **Camera CPU from 227% to 74%.** The camera launcher's `LD_LIBRARY_PATH` pointed at the private libcamera and hid the private Mesa that Phosh uses, so GTK fell back to software rendering (llvmpipe) for the preview. Putting the private Mesa first moved drawing to the GPU (Panfrost GL), and a GTK transform replaced the `videoflip` element.
- **Colour.** The green cast in early photos turned out to be white balance that hadn't settled: grey-world AWB updates on every 4th frame and moves 20% of the way each time, so it needs about 4 s. Photos of white paper under a warm lamp come out neutral after that (R/G and B/G within 1–2%). A faster start is being tested; there is no colour matrix yet, so saturated colours aren't calibrated.
- The kernel patches are still trial-stage and **not published yet**.
- Fixed on the way: a boot-time race where the modem service checked `/dev/disk/by-partlabel/nvdata` about 200 ms before udev created it. The service now waits for its partition links (`cmf-modem.service.d/wait-partlabels.conf`).

## Hardware ISP, first steps (3–4 Dec, Stage 104, experimental)
- Goal: use the MT6878's own ISP (ISP7sp) instead of the CPU for camera processing. On Android its per-frame register program is written by closed firmware on a coprocessor, so the programming is being worked out from the GPL headers, golden captures and careful probes on the phone.
- A new boot image adds the ISP's RAW A power domain and clocks (inert at boot) and a second IOMMU lease that lets only RAW A's raw output port write, and only into the guarded camera carveout. Both leases exclude each other.
- **Stock Android never uses RAW A's raw output (IMGO).** Command-queue captures from the stock camera showed only YUV outputs in preview, video and even RAW photos in Pro and Expert mode (32 captures). So the raw-output program can't be copied; it has to be measured.
- A signed probe module drives RAW A directly from Linux with IMGO held off, behind a translation check, sentinel-filled guard memory and a "keep it pinned if unsure" teardown. Over about twenty careful runs it established:
  - the CPU can latch RAW A's double-buffered settings without the command queue;
  - **the route bug:** the probe set CAMSV's input selector in a shared SENINF register (`0x1a00e014[4:0]`) but never RAW A's (`[20:16]`), whose reset value pointed at the wrong input. With that fixed, full 2304×1296 frames reach RAW A;
  - **RAW A's timing generator counts line width in bus cycles, not pixels:** at 8 pixels per cycle a 2304-pixel line is 288 units, so a grab window written in pixels never closes a line. It counts 1297 input lines (one more than the 1296 RAW10 lines the receiver checker sees);
  - the vendor stop sequence (frames off, double-buffer toggle, wait for idle, then input off) gives a clean, releasable teardown.
- Next: the first raw frame through IMGO into the guarded buffer, compared with a CAMSV frame of the same scene. Processing blocks (demosaic, white balance, colour) come after that.

## Continuous streaming, 30 fps preview (5–6 Dec, Stage 103, experimental)
- The preview used to restart capture for every frame, which capped it at about 13 fps. A new streaming mode keeps the camera receiver (CAMSV) running and alternates between two guarded buffers: the next buffer is armed right after each start-of-frame, each finished frame is identified by its frame header, then copied out with the CPU cache handled for this core's 64-byte lines.
- The first handset run streamed 104 verified frames at about 20 fps, then the driver stopped the stream and held the buffers without logging why.
- **Cause:** the receiver's start, done and error status bits clear when they are read. The driver read the status and then the two buffer registers one after another, so a frame boundary landing in between gave an inconsistent snapshot (a buffer that had advanced with no start-of-frame seen). The safety check read that as a fault.
- **Fix:** the driver reads the status again at the end of each snapshot and keeps any late bits, re-checks a suspicious snapshot up to three times before treating it as a fault, backs off instead of failing when it arms a buffer late, and logs which check fired whenever it does stop. Frames are now assigned to app buffers when they finish rather than when they are armed, which removed the remaining drops.
- Result: 30.3 fps from the sensor and in the app, no dropped frames over a 10-minute preview (18,312 frames; about 300 torn snapshots were re-checked and recovered), clean release every time, and the display test unchanged (119 Hz, no underruns).
- Next: lower the app's CPU use at 30 fps, then return to the hardware ISP.

## Hardware ISP to applications (7–11 Dec, Stage 104, experimental)
- **Raw-path colour (7 Dec):** a colour matrix derived from Android DNG photos, a higher auto-exposure target, 30 ms anti-banding and a little extra contrast and saturation. Wall white balance now matches Android closely.
- **RAW A whole frames:** after the route fix, RAW A wrote complete raw frames to memory. The ISP's YUV outputs still produced **zero rows for dozens of attempts**, even though every ISP setting we compared matched stock.
- **The cause was a clock, not the ISP:** the camera-vcore SMI block (the memory-bus hub between the camera and DRAM) has an APB clock gate that stock Android keeps on and Linux left off. With that one bit voted on, the YUV writers completed a whole NV21 frame, and the first 1440×1082 frame was exported on 10 Dec.
- **Streaming:** per-frame buffer credits kept one frame ahead, interrupt-driven completion, a write-back copy with explicit cache maintenance, and a periodic sensor kick. 300 frames in 10 s with no drops.
- **V4L2:** first a `read()` device, then videobuf2 with mmap, restart within one module load and standard frame-interval reporting. `v4l2-compliance` passes. GStreamer captures it at 30.3 fps.
- **Controls:** live exposure and analogue gain, then a luma-driven auto-exposure loop that follows shading and uncovering the lens within about 4 s.
- **Ownership (kernel 104f):** the camera broker hands its exclusive camera lease to one load of the ISP module, tied to a generation number so a stale load can't reuse it. Competing requests get "busy", and nothing is touched while the screen is locked.
- **Applications:** a small PipeWire bridge publishes one camera node and asks the broker for the camera only while an app is streaming, returning it 2 s after the last app stops. GStreamer `pipewiresrc` gets 300/300 distinct frames at 30.3 fps, and GNOME Snapshot shows a live, auto-exposed preview through the camera portal.
- **Proper clock (kernel 104g):** the camera-vcore clock gate moved from the test module into the camera clock driver and the device tree. The kernel Image is unchanged; only the device tree and the modules changed. The first boot showed that a clock provider attached to a power domain keeps that domain on unless it enables runtime PM. A module-only fix resolved it, and the CAMSV, PipeWire and Snapshot tests all passed again.
- Next: photo and video capture in Snapshot, adaptive white balance on the ISP path, zero-copy (dmabuf) buffers in the bridge, and full-resolution stills.

## A usable front camera, GPS and USB host (11–14 Dec, Stage 105, experimental)
- **Plan:** finish the front camera on the hardware ISP path for ordinary apps, in steps: name and orientation (F0), photo and video (F1), everyday robustness (F2), then image quality and full-resolution stills (F3, F4) and packaging (F5). On 12 Dec the order changed: reliability fixes and packaging first, then other hardware (GPS, proximity), with colour tuning and stills last, sharing one Android reference session.
- **F0, orientation:** the PipeWire node became "CMF front camera" with a front-facing location hint. A metadata-only rotation made Snapshot's preview upright, but saved photos stayed sideways, so the bridge now rotates the frame itself to 1080×1440 portrait (cropping two rows so the width stays 4-byte aligned). The preview is mirrored like a selfie viewfinder, and saved photos are upright and unmirrored.
- **F1, photo and video:** every stream stopped after exactly 3600 frames, a two-minute safety cap in the ISP module. Raising the cap alone made a second, paired poll deadline expire mid-frame, so the deadline is now derived from the cap. After that, a 5-minute stream delivered 9000/9000 frames. Snapshot saved 10 photos and three videos (up to 2.5 minutes), once PipeWire's default source was pointed at the real microphones instead of a speaker monitor.
- **Display memory:** opening Snapshot froze the screen for about 30 s because the 64 MiB display scanout pool already held four full-screen buffers (the compositor's swapchain and the unused text console). Kernels 104h and 104i enlarge the pool.
- **F2, robustness:** a client that quits at any point releases the camera; locking the screen ends the lease and the bridge asks again until unlock; killing the bridge mid-stream releases the camera and systemd restarts it; 50 open/close cycles and a 30-minute preview (54,560 frames, no drops) passed. The 3.8 s start is mostly the ISP module load (1.8 s) and the broker's safety checks (1.0 s); keeping the supplier modules loaded would save only 60 ms, so that change wasn't made.
- **A rare sensor standby fault:** once in about 50 raw-path stops, the sensor's standby readback returned `0xd9` instead of `0x80`, and the safety design held the camera as intended. A diagnostic build now re-reads the register and the chip ID on a mismatch, to tell a slow transition from a bus glitch next time it happens.
- **Approved boot list:** the camera stack used to pin each approved boot image in four places. One root-owned list now names each approved image and what it may do (raw path, ISP path), and approving a new kernel is one line after its camera checks pass.
- **Boot without network (R1):** the crash-log senders waited for the network in `ExecStartPre`, which is part of the start job, so a cold boot without Wi-Fi never reached `multi-user.target` and the next boot fell back to the rescue SD. The wait moved into `ExecStart`; `multi-user.target` also comes 7 s sooner on a normal boot.
- **GPS:** the vendor GNSS daemon runs from the phone's own read-only Android partitions in a private namespace, and a small bridge feeds checksum-checked NMEA to GPSD and GeoClue. An outdoor 3D fix was seen.
- **Proximity (104k):** the SCP also reports the LTR569 proximity sensor; the driver now exposes it to `iio-sensor-proxy` (patch 0020). The first build (104j) had near and far swapped, because the SCP's first word is a distance in cm (0 near, 5 far), not a flag; 104k reports near only at distance 0. Covering the sensor flips it as expected; blanking during a real call is the next test.
- **USB host:** the MTU3 controller moved from gadget-only to dual role. A service switches roles by itself: serial console and charging on a PC, host mode for a hub and flash drive, powered either by a charger or by the phone (5 V, 500 mA cap). PC charging was unreliable until the input limit was set to match the 500 mA USB 2.0 configuration.
- **Source published (14 Dec):** the camera, GPS and USB code is in `camera/`, `gps/` and `usb/`, and proximity is patch 0020.
- Next: packaging (F5), then colour tuning and full-resolution stills from one Android reference session.

## Fingerprint enrolment from Linux (14 Dec)

- **FP1/FP2 images:** the sensor node, VFP supply and board-control driver work on the phone. FP2 adds patch 0024 (panel `hbm`) and 0025 (FT3519 `fod_enable`/`fod_state`).
- **Sandbox (M3–M5):** the stock HAL, Kinibi daemon, Trustonic KeyMint/Gatekeeper and a stand-in MediaTek power service run from read-only `vendor_a`/`system_a`. Android's calibration is a read-only copy in a per-boot RAM TEE store. Finger events reach the HAL as the stock driver's netlink messages.
- **Result:** the first enrolment from Linux: 19 good samples, template saved by the trusted app. A lit white disc is required (without it, 18 of 29 captures were SENSOR_DIRTY). Android's partitions are unchanged. Details: [fingerprint/](../fingerprint/README.md).

## Fingerprint, kernel side (14 Dec, experimental, untested)

- **Board control (14 Dec):** the Goodix sensor is read and matched inside the Kinibi TEE by the phone's own software, so Linux only needs its supply, pins, reset and interrupt. Patch 0023 adds the MT6369 VFP supply, the device trees gain the sensor node (pins checked against the phone's own overlay) and `drivers-oot/goodix-fp` provides `/dev/goodix_fp` with the interface the stock fingerprint HAL expects. Built in the cloud; the M1/M2 phone test is next.

## Lessons
1. Get a **serial console** working before anything else, and keep it working in every failure mode.
2. **Flash one partition**, keep the rollback image and check hashes every time.
3. Vendor drivers with **one-shot probes** need explicit ordering; don't let udev race them.
4. **Mount options survive remounts**: `noload`/`norecovery` from a probe mount silently disabled the journal.
5. **Test failure paths** (crashes, corrupted journals) in QEMU with fixture disks before they happen on the phone.
6. Credit and reuse the work of people porting the same SoC: Serlk's Titan 2 port saved weeks on the modem and audio.
7. **Test harnesses hide setup.** Before calling something standalone, run it after a cold boot with the harness gone, and make every check name the first thing that failed.
8. **Log CPU frequency with every performance number.** A "regression" can be the governor, not the code; check it before bisecting software.
9. **Run the control before blaming the change.** Repeat a failing test on the known-good image first; the "new" bug may have been there all along.
10. **A custom `LD_LIBRARY_PATH` can quietly drop GPU rendering.** If an app ships private libraries, check which EGL/Mesa it really loads.
11. **Check every field of a shared register.** Copying a working path's register write can silently configure the wrong instance; read the field layout for the unit you're driving.
12. **Let the hardware's own counters settle unknown units.** When the source doesn't say whether a window is in pixels or bus cycles, a frame-size counter on the device answers it.
13. **Boot-success markers shouldn't depend on the network.** A service that waits for the network inside `multi-user.target` turns a network failure into a failed boot and a rescue fallback.
14. **Status bits that clear on read need a consistent snapshot.** Read them once more at the end and merge, and re-check before calling a mismatch a fault; a frame boundary between two reads is not a hardware error.
15. **Every safety stop should say which check fired.** A silent stop costs a whole debug cycle; a site number in the log costs nothing.
16. **When writes vanish on the way to memory, check every clock on the path, not just the block's settings.** One missing bus-hub clock looked like an ISP configuration problem for dozens of attempts.
17. **A power domain attached to a device stays on after probe unless the driver enables runtime PM.** Release the probe-time reference explicitly, and check the domain is off before the next user arrives.
18. **A device node disappearing doesn't mean its owner has finished.** Retry a short "busy" when reopening right after a release.
19. **A safety limit often has a partner.** Raising a frame cap without its matching timeout turned a clean stop into a mid-frame timeout. Look for every limit sized from the one you change.
20. **Waits in `ExecStartPre` hold the boot target.** For a `Type=simple` service, put a network wait in `ExecStart`; the start job then completes at fork.
21. **A health check must cover what you're about to use.** A postflight passed while a camera power domain was still latched on from a warm reboot. After a hardware hold, power off fully.
