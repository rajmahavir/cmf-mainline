# Permanent CMF 104k GPS selector

The current [USB dual-role selector](../../usb/host/README.md) retains GPS and is also approved for the camera. The original GPS selector below is the rollback image.

Original build `7acf04c01d2c53ded293c55e205d9f4f58a1630eb324be4bd830433e32f4dba7` on boot_a. The DTB comes from the tested stock-EMI image. The selector, menu, Linux kernel and Android payload match the previous selector. The Linux root contains the runtime. The boot image alone does not install the services. Camera qualification passed on 13 December 2026. The R3 list approves this exact image as 104k-gps for camsv, yuv and raw-exclusion.

## How it works

1. cmf-mnld.service runs after connectivity initialization. It verifies the image hash and package, loads the signed modules, and starts the vendor receiver in a private mount, network and PID namespace. The read-only Android vendor and system partition mappings provide the original bionic libraries. The runtime stores working state in RAM. No raw GNSS files are logged in continuous mode.
2. cmf-gps-feed.service presents checksum-validated NMEA through a private pseudo-terminal to GPSD. GPSD listens on localhost port 2947 and its system socket. Local GPSD clients can read location independently of desktop app permissions.
3. cmf-geo.service asks GPSD for NMEA, filters invalid fixes and converts GN talker names to GP with updated checksums for GeoClue. It uses /run/cmf-geo/gps.sock. Desktop Location Services are enabled for the Phosh user.
4. Launch **Chrome GPS** from Phosh. It opens Maps in a dedicated Incognito profile. Grant location when prompted and use the location button. The regular launcher is unchanged. Chrome 158 crashed on its Geolocation thread during the PlatformOnly portal test. The dedicated launcher instead uses an inherited Chrome DevTools pipe to feed fresh GeoClue positions to page targets after checking GPSD mode, age and agreement within 50 m. It opens no debugging port. Chrome still checks site permission. Accuracy uses GeoClue, then GPSD, with a fallback estimate of 50 m if unavailable. This profile uses the phone's basic password store in Incognito mode and is intended for GPS use. Avoid storing credentials there.
5. An empty override reports unavailable during signal loss. Some pages also receive a transient unavailable event when Chrome replaces the prior reading. A site may retain an old marker. Location Services and a fresh receiver fix are required. A regular Chrome tab may still show network-based location.

## Operations

```sh
systemctl status cmf-mnld cmf-gps-feed gpsd cmf-geo
journalctl -b -u cmf-mnld --no-pager
systemctl restart cmf-mnld
```

The receiver runs continuously on Linux and consumes battery. To stop it for privacy or power savings use `sudo systemctl stop cmf-mnld`. Use `sudo systemctl start cmf-mnld` to resume. Turning off desktop Location Services alone does not stop GPSD. Satellite assistance is a snapshot. Expired orbit data can increase acquisition time. Use ../tools/collect-assistance.py on paired Android for a fresh set. Refresh the six files and the verified manifest together while the receiver is stopped. Never import Android's position caches.

## Recovery

Previous selector SHA-256 `b2795bb484ed94218c3b54b6d871c3bfa1d16a1f577f176e050d72f7789937db` at cmf-mainline/images/stage105-selector/boot.img. The GPS image is in the sibling stage105-gps-selector directory. Only restore the expected slot and verified phone serial. The PC selector checks the hash, so update its BOOT pin when rolling back. The GPS unit skips a boot without the GPS DT node.

For a full Linux rollback, disable and stop cmf-mnld and cmf-geo, stop gpsd and cmf-gps-feed, remove only the CMF GPSD override and GeoClue drop-in, reload systemd and restart GeoClue. The normal launcher matches /opt/cmf-gps/google-chrome-mobile.before. Remove /usr/local/bin/cmf-gps-chrome and /usr/local/share/applications/cmf-gps-chrome.desktop to remove the separate GPS app. The prior desktop location switch was off. The GPSD package and socket were installed as part of this deployment.

## Test tooling

browser-check.py runs only on the handset's loopback interface. It compares fresh browser and GPSD readings in memory. No coordinates are printed. A test page needs Chrome site permission. The native client uses GeoClue through D-Bus. Treat only new updates as evidence, as the first GeoClue report can be cached.


## Validation on 13 December 2026

The new boot_a hash matched after boot. Receiver startup, checksummed indoor NMEA, local GPSD and clean receiver restart passed. No satellite fix indoors. The earlier outdoor 3D fix and manually checked Maps pin used a temporary image.

For isolated tests stage lab.sh, sim.py, gps-chrome.py, native.py and extracted Xvfb under /run/cmf-gnss-test and browser-check.py under /run/cmf-browser-check.py. Use only the isolated command below. The test temporarily uses private mounts, buses, profile, X display, network and IPC. The lab profile preauthorizes the local test site. The deployed launcher uses Incognito with normal permission prompts.

```sh
systemd-run --unit=cmf-isotest --collect --property=RuntimeMaxSec=220 --property=PrivateIPC=yes --property=PrivateNetwork=yes --property=PrivateMounts=yes /usr/bin/unshare --mount --propagation private /bin/bash /run/cmf-gnss-test/lab.sh
```

Results with simulated NMEA through the installed adapters and GPSD, GeoClue and Chrome included two positions about 111 m apart, 0.0 m separation between browser and GPSD at both, unavailable after a pause and recovery when resumed. The denied-permission run reported permission denied. These are software checks only. No outdoor accuracy measurement is implied.

To check real GPS locally run browser-check.py on the phone and pass the printed loopback URL as the sole argument to /usr/local/bin/cmf-gps-chrome as the desktop user. Approve the location prompt. Stop the check server after use. The browser helper uses python3-dbus. Include gps-chrome.py, cmf-gps-chrome.desktop and stop.py in the runtime staging directory and checksums for reinstalls. Do not stage lab scripts or simulator in the runtime.

## Helpers the sandbox needs

`control.sh` copies three helpers next to `bionic-root.sh`. Their sources are here:

- `lpmeta.py`: reads the super partition's layout so `vendor_a` and `system_a` can be mapped read-only.
- `propshim.c` → `libpropshim.so`: serves Android properties from `/cmf/props` inside the sandbox. Build: `clang --target=aarch64-linux-android34 -nostdlib -shared -fPIC -fuse-ld=lld -O2 -o libpropshim.so propshim.c`.
- `gnss-acquisition.c` → `libgnss-acquisition.so`: skips the stock receiver's automatic restart. Build on the phone: `gcc -shared -nostdlib -fno-stack-protector -fPIC -O2 -Wl,--hash-style=both -o libgnss-acquisition.so gnss-acquisition.c`.
