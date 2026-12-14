#!/usr/bin/env bash
# Stage 105 F2.4: N open/close cycles of verify-pw.py --frames 60 on the current bridge.
set -u
export LC_ALL=C
n=${1:-50}; log=${2:-/root/f2-cycles60.log}
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus WAYLAND_DISPLAY=wayland-0)
idle() { [[ ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained && ! -e /sys/module/cmf_yuva_probe &&
            ! -e /dev/video0 && $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; }
wake() { "${U[@]}" gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null; }
: > "$log"
echo "start $(date -Is) bridge=$(sha256sum /usr/local/libexec/cmf-camera-bridge | cut -c1-16) pid=$("${U[@]}" systemctl --user show cmf-camera-bridge.service -p MainPID --value)" >> "$log"
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 0
wake; loginctl unlock-session "$(loginctl show-seat seat0 -p ActiveSession --value)"; sleep 3
fails=0
for i in $(seq "$n"); do
  wake
  v=$("${U[@]}" python3 /var/tmp/cmf-f2/verify-pw.py --frames 60 2>&1); rc=$?
  for _ in $(seq 100); do idle && break; sleep 0.1; done
  st=$(idle && echo idle || echo NOT-IDLE)
  (( rc == 0 )) && [[ $st == idle ]] || fails=$((fails+1))
  echo "$i rc=$rc $st $(tail -1 <<< "$v")" >> "$log"
  [[ -e /run/cmf-camera/retained ]] && { echo "RETAINED: stop" >> "$log"; break; }
  sleep 1
done
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 60
echo "done $(date -Is) fails=$fails pid=$("${U[@]}" systemctl --user show cmf-camera-bridge.service -p MainPID --value) restarts=$("${U[@]}" systemctl --user show cmf-camera-bridge.service -p NRestarts --value) retained_lines=$(journalctl -b -k --no-pager -o cat | grep -Ec 'lease_pinned=1|release_uncertain=1')" >> "$log"
