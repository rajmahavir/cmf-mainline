#!/usr/bin/env bash
# Stage 105 F2.8 option A: CAMSV standby-readback rate. N CAMSV-only cycles, then M YUV->CAMSV quick hand-overs.
# Stops at the first hold/retained. Usage (root, camera idle): f2-camsv-rate.sh N M HOLD_S
set -u
export LC_ALL=C
n=${1:-30}; m=${2:-10}; hold=${3:-5}
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus WAYLAND_DISPLAY=wayland-0)
idle() { [[ ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained && ! -e /sys/module/cmf_yuva_probe &&
            ! -e /sys/module/cmf_camsv_video && ! -e /dev/video0 && $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; }
wake() { "${U[@]}" gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null; }
now() { date +%s.%N; }
el() { awk -v a=$(now) -v b=$1 'BEGIN{printf "%.1f",a-b}'; }
waitidle() { local t=$(now); for _ in $(seq 300); do idle && break; sleep 0.1; done; el $t; }
camsv() { # one CAMSV open/close; prints a result line; returns 1 on a hold
  local tag=$1 cur t0 ready=NO tr ci k rel bad sb sum
  wake; cur=$(journalctl -b --no-pager -n 1 --show-cursor -o cat | sed -n 's/^-- cursor: //p')
  "${U[@]}" systemd-run --user --quiet --collect --unit=f2-camsv /opt/cmf-camera/bin/cmf-camera
  t0=$(now)
  for _ in $(seq 60); do sleep 0.25; journalctl -b --after-cursor="$cur" --no-pager -o cat _UID=1000 | grep -q 'CMF_LIFECYCLE preview-ready' && { ready=yes; break; }; done
  tr=$(el $t0); sleep "$hold"
  "${U[@]}" gdbus call --timeout 3 --session --dest org.cmf.Camera --object-path /org/cmf/Camera --method org.gtk.Actions.Activate quit '[]' '{}' >/dev/null 2>&1
  ci=$(waitidle); "${U[@]}" systemctl --user stop f2-camsv.service 2>/dev/null; "${U[@]}" systemctl --user reset-failed f2-camsv.service 2>/dev/null
  k=$(journalctl -b -k --after-cursor="$cur" --no-pager -o cat)
  rel=$(grep -c 'paired stream released A/B; guards intact' <<< "$k")
  bad=$(grep -Eic 'pinned=1|stream pin|HOLD:|lease.*retained|translation fault' <<< "$k")
  sb=$(grep -o 'standby readback.*' <<< "$k" | head -1)
  sum=$(grep -o 'stream summary verified=[0-9]* published=[0-9]* hw_drops=[0-9]*' <<< "$k" | tail -1 | sed 's/stream summary //')
  echo "$tag camsv ready=$ready ${tr}s [$sum] released=$rel bad=$bad idle_after=${ci}s $(idle && echo idle || echo NOT-IDLE) ${sb:+STANDBY_FAULT: $sb}"
  [[ $ready == yes && $rel -ge 1 && $bad == 0 ]] && idle
}
idle || { echo "NOT IDLE at start"; exit 2; }
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 0
wake; loginctl unlock-session "$(loginctl show-seat seat0 -p ActiveSession --value)"; sleep 3
pass=0; fail=0; stop=
for i in $(seq "$n"); do
  if camsv "C$i"; then pass=$((pass+1)); else fail=$((fail+1)); stop=C$i; break; fi
  sleep 1
done
if [[ -z $stop ]]; then
  for i in $(seq "$m"); do
    wake; v=$("${U[@]}" python3 /var/tmp/cmf-f2/verify-pw.py --frames 60 2>&1); rc=$?
    ti=$(waitidle)
    echo "H$i yuv rc=$rc idle_after=${ti}s $(tail -1 <<< "$v" | cut -c1-70)"
    if camsv "H$i"; then pass=$((pass+1)); else fail=$((fail+1)); stop=H$i; break; fi
    sleep 1
  done
fi
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 60
echo "done camsv_pass=$pass camsv_fail=$fail stopped_at=${stop:-none} run=[$(ls /run/cmf-camera | tr '\n' ' ')]"
