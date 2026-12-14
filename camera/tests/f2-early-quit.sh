#!/usr/bin/env bash
# Stage 105 F2: a client that quits before the first frame must release cleanly.
# Usage (root, 104i, camera idle): f2-early-quit.sh SIGNAL OFFSET... e.g. KILL 0.5 2.0 3.0
# Each run starts Snapshot, waits for the broker lease (/run/cmf-camera/active),
# sends SIGNAL to Snapshot OFFSET seconds later, then waits for the release.
set -u
export LC_ALL=C
sig=$1; shift
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus WAYLAND_DISPLAY=wayland-0)
d() { awk -v a="$1" -v b="$2" 'BEGIN{printf "%.2f", a-b}'; }
idle() { [[ ! -e /run/cmf-camera/active && ! -e /sys/module/cmf_yuva_probe && ! -e /dev/video0 &&
            $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; }
idle || { echo "NOT IDLE at start"; ls /run/cmf-camera; exit 2; }
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 0
wake() { "${U[@]}" gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null; }
wake
loginctl unlock-session "$(loginctl show-seat seat0 -p ActiveSession --value)"; sleep 3
for off in "$@"; do
  wake; since=$(date '+%Y-%m-%d %H:%M:%S'); sleep 1
  "${U[@]}" systemd-run --user --quiet --collect --unit=f2-early -E MESA_EXTENSION_OVERRIDE=-GL_EXT_buffer_storage snapshot
  t0=$(date +%s.%N); got=
  for _ in $(seq 200); do [[ -e /run/cmf-camera/active ]] && { got=1; break; }; sleep 0.1; done
  ta=$(date +%s.%N)
  [[ -n $got ]] || echo "off=$off: no lease within 20 s"
  sleep "$off"
  "${U[@]}" systemctl --user kill -s "$sig" f2-early.service
  tk=$(date +%s.%N)
  for _ in $(seq 300); do idle && break; sleep 0.1; done
  tr=$(date +%s.%N)
  "${U[@]}" systemctl --user stop f2-early.service 2>/dev/null; "${U[@]}" systemctl --user reset-failed f2-early.service 2>/dev/null
  printf 'off=%s sig=%s lease_after=%ss killed_at=+%ss idle_after_kill=%ss idle=%s run=[%s]\n' \
    "$off" "$sig" "$(d "$ta" "$t0")" "$(d "$tk" "$ta")" "$(d "$tr" "$tk")" \
    "$(idle && echo yes || echo NO)" "$(ls /run/cmf-camera | tr '\n' ' ')"
  journalctl -k --no-pager -o cat --since "$since" | grep -E 'cp12 phase=|cp12 am73 summary|cp12 unmap|cmf-camera:' | cut -c1-200
  journalctl --no-pager -o cat --since "$since" -u cmf-camera.service | grep -Ei 'hold|retain|uncertain|refus|gate|end cleanup|error' | cut -c1-200 | tail -8
  [[ -e /run/cmf-camera/retained ]] && { echo "RETAINED: stopping series"; break; }
  sleep 4
done
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 60
echo "final: $(ls /run/cmf-camera | tr '\n' ' ') idle-delay=$("${U[@]}" gsettings get org.gnome.desktop.session idle-delay)"
