#!/usr/bin/env bash
# Stage 105 F2.5: SECS-second Snapshot preview soak with temperature/CPU logging (root, camera idle).
set -u
export LC_ALL=C
secs=${1:-1800}; log=${2:-/root/f2-soak.log}
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus WAYLAND_DISPLAY=wayland-0)
idle() { [[ ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained && ! -e /sys/module/cmf_yuva_probe &&
            ! -e /dev/video0 && $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; }
wake() { "${U[@]}" gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null; }
exec > "$log" 2>&1
idle || { echo "NOT IDLE at start"; exit 2; }
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 0
wake; loginctl unlock-session "$(loginctl show-seat seat0 -p ActiveSession --value)"; sleep 3
since=$(date '+%Y-%m-%d %H:%M:%S'); echo "start $(date -Is) secs=$secs"
python3 /var/tmp/cmf-f2/f2-soak-log.py 60 10 | sed 's/^/baseline /'
"${U[@]}" systemd-run --user --quiet --collect --unit=f2-soak-app -E MESA_EXTENSION_OVERRIDE=-GL_EXT_buffer_storage snapshot
for _ in $(seq 200); do [[ -e /run/cmf-camera/active ]] && break; sleep 0.1; done
echo "lease $(date -Is)"
( while sleep 20; do wake; done ) & wk=$!
python3 /var/tmp/cmf-f2/f2-soak-log.py "$secs" 30
kill $wk
echo "app=$("${U[@]}" systemctl --user show f2-soak-app.service -p ActiveState --value) stopping $(date -Is)"
"${U[@]}" systemctl --user stop f2-soak-app.service; ts=$(date +%s.%N)
for _ in $(seq 300); do idle && break; sleep 0.1; done
echo "idle=$(idle && echo yes || echo NO) after $(awk -v a=$(date +%s.%N) -v b=$ts 'BEGIN{printf "%.1f",a-b}')s run=[$(ls /run/cmf-camera | tr '\n' ' ')]"
journalctl -k --no-pager -o cat --since "$since" | grep -E 'cp12 phase=|cp12 am73 summary|cp12 unmap|max_frames|cap' | cut -c1-220
journalctl --no-pager -o cat --since "$since" -u cmf-camera.service | grep -Ei 'busy=|end cleanup|hold|retain|error' | tail -5
journalctl --user -M "$(id -nu 1000)@" --no-pager -o cat --since "$since" -u cmf-camera-bridge.service 2>/dev/null | tail -8
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 60
echo "done $(date -Is)"
