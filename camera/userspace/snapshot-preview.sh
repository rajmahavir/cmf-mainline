#!/usr/bin/env bash
# Observe a 30 s GNOME Snapshot preview through the Am79 PipeWire bridge.
set -euo pipefail
run=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus)
unit=cmf-am80c-snapshot
[[ $EUID == 0 && ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained && ! -e /dev/video0 ]]
sid=$(loginctl show-seat seat0 -p ActiveSession --value)
loginctl unlock-session "$sid"
"${run[@]}" gdbus call --timeout 3 --session --dest org.gnome.ScreenSaver --object-path /org/gnome/ScreenSaver --method org.gnome.ScreenSaver.SetActive false >/dev/null
cursor=$(journalctl -b --no-pager -n 1 --show-cursor -o cat | sed -n 's/^-- cursor: //p')
[[ -n $cursor ]]
cleanup() { "${run[@]}" systemctl --user stop "$unit.service" >/dev/null 2>&1 || true; }
trap cleanup EXIT
"${run[@]}" systemd-run --user --quiet --collect --unit="$unit" /usr/bin/snapshot
started=0
for i in $(seq 1 120); do
    if [[ -e /dev/video0 ]]; then started=1; break; fi
    sleep .5
done
if (( ! started )); then
    echo 'Snapshot did not start a camera stream' >&2
    exit 1
fi
sleep 30
cleanup
trap - EXIT
for i in $(seq 1 80); do
    if [[ ! -e /dev/video0 && ! -e /run/cmf-camera/active &&
          $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; then break; fi
    sleep .25
done
[[ ! -e /dev/video0 && ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained ]]
journalctl -b -k --after-cursor="$cursor" --no-pager -o cat | grep -E 'am64 vote|am64 release|am73 summary|lease_pinned|ring_drops'
echo 'Snapshot preview ran 30 s and released camera'
