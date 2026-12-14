#!/usr/bin/env bash
# Stage 105 F2.2 baseline: lock while Snapshot streams, unlock, then reopen Snapshot.
set -u
export LC_ALL=C
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus WAYLAND_DISPLAY=wayland-0)
S=$(loginctl show-seat seat0 -p ActiveSession --value)
wake() { "${U[@]}" gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null; }
idle() { [[ ! -e /run/cmf-camera/active && ! -e /sys/module/cmf_yuva_probe && ! -e /dev/video0 &&
            $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; }
wait_for() { local i; for i in $(seq "$2"); do eval "$1" && return 0; sleep 0.1; done; return 1; }
snap() { "${U[@]}" systemd-run --user --quiet --collect --unit=f2-lock -E MESA_EXTENSION_OVERRIDE=-GL_EXT_buffer_storage snapshot; }
stop_snap() { "${U[@]}" systemctl --user stop f2-lock.service 2>/dev/null; "${U[@]}" systemctl --user reset-failed f2-lock.service 2>/dev/null; }
st() { printf '%s active=%s idle=%s locked=%s\n' "$1" "$([[ -e /run/cmf-camera/active ]] && echo 1 || echo 0)" \
        "$(idle && echo yes || echo no)" "$(loginctl show-session "$S" -p LockedHint --value)"; }
idle || { echo "NOT IDLE at start"; exit 2; }
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 0
loginctl unlock-session "$S"; wake; sleep 3
since=$(date '+%Y-%m-%d %H:%M:%S')
snap; wait_for '[[ -e /run/cmf-camera/active ]]' 200 || echo "no lease"
sleep 4; st "streaming:"
loginctl lock-session "$S"
wait_for idle 300; st "after lock:"
sleep 5
loginctl unlock-session "$S"; wake
sleep 10; st "10 s after unlock, app still open:"
stop_snap; wait_for idle 300; sleep 3; st "app closed:"
snap; wait_for '[[ -e /run/cmf-camera/active ]]' 200 && echo "reopen: lease granted" || echo "reopen: NO lease in 20 s"
sleep 5; st "reopened 5 s:"
stop_snap; wait_for idle 300; st "closed again:"
echo "--- bridge"
journalctl --no-pager -o cat --since "$since" _COMM=cmf-camera-brid | cut -c1-160 | tail -30
echo "--- broker"
journalctl --no-pager -o cat --since "$since" -u cmf-camera.service | grep -Ei 'lock|refus|revok|hold|retain|end cleanup|start standalone|error' | cut -c1-160 | tail -15
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 60
echo "final: $(ls /run/cmf-camera | tr '\n' ' ') locked=$(loginctl show-session "$S" -p LockedHint --value)"
