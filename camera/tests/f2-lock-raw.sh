#!/usr/bin/env bash
# Stage 105 F2.2: lock while a non-pausing client (gst-launch -> fakesink) streams.
set -u
export LC_ALL=C
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus WAYLAND_DISPLAY=wayland-0)
S=$(loginctl show-seat seat0 -p ActiveSession --value)
wake() { "${U[@]}" gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null; }
idle() { [[ ! -e /run/cmf-camera/active && ! -e /sys/module/cmf_yuva_probe && ! -e /dev/video0 &&
            $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; }
wait_for() { local i; for i in $(seq "$2"); do eval "$1" && return 0; sleep 0.1; done; return 1; }
st() { printf '%s active=%s idle=%s locked=%s\n' "$1" "$([[ -e /run/cmf-camera/active ]] && echo 1 || echo 0)" \
        "$(idle && echo yes || echo no)" "$(loginctl show-session "$S" -p LockedHint --value)"; }
command -v gst-launch-1.0 >/dev/null || { echo "no gst-launch-1.0"; exit 2; }
idle || { echo "NOT IDLE at start"; exit 2; }
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 0
loginctl unlock-session "$S"; wake; sleep 3
since=$(date '+%Y-%m-%d %H:%M:%S')
"${U[@]}" systemd-run --user --quiet --collect --unit=f2-raw gst-launch-1.0 -q pipewiresrc target-object=cmf-front ! video/x-raw,format=NV21,width=1080,height=1440 ! fakesink sync=false
wait_for '[[ -e /run/cmf-camera/active ]]' 200 || echo "no lease"
sleep "${STREAM_S:-3}"; st "streaming:"
loginctl lock-session "$S"
wait_for idle 300; sleep 1; st "after lock:"
sleep "${LOCK_S:-20}"
loginctl unlock-session "$S"; wake; tu=$(date +%s.%N)
if wait_for '[[ -e /run/cmf-camera/active ]]' 400; then
  echo "lease back $(awk -v a="$(date +%s.%N)" -v b="$tu" 'BEGIN{printf "%.1f", a-b}') s after unlock"
else echo "NO lease within 40 s of unlock"; fi
sleep 8; st "8 s later, client still running:"
echo "client: $("${U[@]}" systemctl --user is-active f2-raw.service)"
"${U[@]}" systemctl --user stop f2-raw.service 2>/dev/null; "${U[@]}" systemctl --user reset-failed f2-raw.service 2>/dev/null
wait_for idle 300; st "client stopped:"
echo "--- bridge"
journalctl --no-pager -o cat --since "$since" _COMM=cmf-camera-brid | cut -c1-160 | tail -20
echo "--- client"
journalctl --no-pager -o cat --since "$since" --user-unit f2-raw.service _UID=1000 2>/dev/null | tail -5
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 60
echo "final: $(ls /run/cmf-camera | tr '\n' ' ') locked=$(loginctl show-session "$S" -p LockedHint --value)"
