#!/usr/bin/env bash
# Stage 105 F2.2: what does the broker answer to ACQUIRE YUV while the session is locked?
set -u
export LC_ALL=C
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus)
S=$(loginctl show-seat seat0 -p ActiveSession --value)
[[ ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained ]] || { echo "NOT IDLE"; exit 2; }
since=$(date '+%Y-%m-%d %H:%M:%S')
loginctl lock-session "$S"; sleep 3
echo "locked=$(loginctl show-session "$S" -p LockedHint --value)"
for i in 1 2 3; do
  t0=$(date +%s.%N)
  r=$("${U[@]}" python3 -I -c '
import socket; c = socket.socket(socket.AF_UNIX); c.settimeout(15)
c.connect("/run/cmf-camera/control.sock"); c.sendall(b"ACQUIRE YUV\n")
print(c.recv(256).decode().strip())' 2>&1)
  printf 'try %s: %ss reply=[%s] run=[%s]\n' "$i" "$(awk -v a="$(date +%s.%N)" -v b="$t0" 'BEGIN{printf "%.2f", a-b}')" "$r" "$(ls /run/cmf-camera | tr '\n' ' ')"
  sleep 2
done
sleep 4
echo "after: run=[$(ls /run/cmf-camera | tr '\n' ' ')] svc=$(systemctl show cmf-camera.service -p ActiveState --value) modules=$(ls /sys/module | grep -cE '^(gc16b3c|cmf_yuva_probe|videodev)$')"
journalctl --no-pager -o cat --since "$since" -u cmf-camera.service | grep -Eiv 'systemd-inhibit' | cut -c1-150 | tail -12
loginctl unlock-session "$S"
"${U[@]}" env WAYLAND_DISPLAY=wayland-0 gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null
sleep 2; echo "final locked=$(loginctl show-session "$S" -p LockedHint --value) run=[$(ls /run/cmf-camera | tr '\n' ' ')]"
