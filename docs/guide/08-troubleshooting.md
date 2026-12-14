# 8. Troubleshooting and crash logs

## First tools

- **USB serial console** (step 5.2): works from the initramfs onward, and in emergency mode.
- `journalctl -b`, `journalctl -b -1` (the previous boot), `systemctl --failed`.
- `dmesg | grep -E 'cmf-init|native'`: what `/init` decided.

## Off-device crash logging

RAM-based pstore (ramoops at `0x48090000`, 896 KiB, already in the DT) registers, but **nothing survives a reset on this phone**, not even a warm reboot: the bootloader clears or reuses that memory. So the phone streams its logs, as they are written, to another machine. After a hang or watchdog reset, the last lines are already off the device.

`tools/crashlog/`:
- **Phone:** `cmf-crashlog-kmsg.service` (`/dev/kmsg` → UDP 5514) and `cmf-crashlog-journal.service` (userspace journal → UDP 5515). Replace `RECEIVER_IP` in both units. Each sender waits up to 180 s for the Tailscale route to the receiver before it opens its socket (a connected UDP socket keeps the route it opened with). The wait runs inside `ExecStart`, so a boot without network still reaches `multi-user.target` and the crash guard still records a good boot. If your receiver is on your LAN, drop the two `tailscale0` checks. Earlier versions waited in `ExecStartPre` (`wait-tailscale.conf`): remove that drop-in and `start-timeout.conf` when you update.
- **Receiver:** `receiver.py` + `cmf-phone-log.service` (a systemd user service; enable linger with `loginctl enable-linger <user>` so it survives logout and reboot). It writes `~/cmf-phone-log/phone-YYYYMMDD.log`, one line per message with the receive time.
- `journald.conf.d/cmf-sync.conf` (journal synced every 10 s) and `cmf-wlan-quiet.service` (Wi-Fi driver log level WARN/ERROR) keep the on-phone journal useful too.

## Known issues

| Symptom | Cause and fix |
|---|---|
| Emergency mode after a crash, "fsck failed" | Before init v12 the internal root ran without its journal (`noload` from the crash-guard probe carried over). Rebuild with the current `initramfs/init`; repair once from the microSD (step 7). |
| Occasional reset a few seconds after pressing Power to wake the screen | Under investigation (display power-on path or watchdog). The crash log captures the last lines; please report them. |
| No Wi-Fi after boot | `journalctl -b -u cmf-wifi-calibrate`. Usually missing firmware/NVRAM in `/lib/firmware` or modules not in `/usr/local/lib/cmf-wifi/<release>/`. The vendor probe runs only once per boot: reboot after fixing. |
| Wi-Fi driver floods the log | `cmf-wlan-quiet` sets `/proc/net/wlan/dbgLevel` to `0xff:0x03`. |
| No mobile data | Check the APNs in `/etc/default/cmf-modem` and the udev rule; `journalctl -b -u cmf-modem -u ModemManager`; `mmcli -m 0`. |
| `cmf-modem` fails at boot right after `FSM state: lk-owned` | The service started before udev created the partition links it needs. Install `cmf-modem.service.d/wait-partlabels.conf` from the rootfs overlay, which waits up to 15 s for them. |
| ModemManager marks the modem unusable after a manual modem restart | ModemManager probed the AT port while the modem service was still provisioning it. Restart in this order: `systemctl stop ModemManager`, `systemctl restart cmf-modem`, then `systemctl start ModemManager` after the handover. At boot the order is already right. |
| Phosh doesn't start | `journalctl -b -u phosh`; check `/dev/dri/card0` (mediatek-drm) and `renderD128` (panthor) exist and that the Mesa path in the Phosh drop-in exists. |
| Suspend | s2idle works for a while and wakes on an incoming call, but it isn't finished (watchdog handling in suspend, Power-key wake). The sleep targets are masked by default. |
| Clock is wrong at boot | The MT6685 RTC (patches 0015–0016) should set it; check `/dev/rtc0` and `dmesg | grep rtc`. `systemd-timesyncd` corrects it once the network is up. |

## Reporting problems

Include: the boot image SHA-256, the output of `journalctl -b -1 | tail -200` or the crash-log tail, `dmesg | grep cmf-init`, and what you did right before.
