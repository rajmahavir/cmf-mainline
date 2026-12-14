#!/usr/bin/env bash
# Stage 105 F2.7 (optional): CAMSV app and Snapshot alternately, N rounds (root, camera idle).
set -u
export LC_ALL=C
n=${1:-10}; hold=${2:-8}
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus WAYLAND_DISPLAY=wayland-0)
idle() { [[ ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained && ! -e /sys/module/cmf_yuva_probe &&
            ! -e /sys/module/cmf_camsv_video && ! -e /dev/video0 && $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; }
wake() { "${U[@]}" gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null; }
waitidle() { local t=$(date +%s.%N); for _ in $(seq 300); do idle && break; sleep 0.1; done; awk -v a=$(date +%s.%N) -v b=$t 'BEGIN{printf "%.1f",a-b}'; }
idle || { echo "NOT IDLE at start"; exit 2; }
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 0
wake; loginctl unlock-session "$(loginctl show-seat seat0 -p ActiveSession --value)"; sleep 3
fails=0
for i in $(seq "$n"); do
  # CAMSV app
  wake; cur=$(journalctl -b --no-pager -n 1 --show-cursor -o cat | sed -n 's/^-- cursor: //p')
  "${U[@]}" systemd-run --user --quiet --collect --unit=f2-camsv /opt/cmf-camera/bin/cmf-camera
  ready=NO; t0=$(date +%s.%N)
  for _ in $(seq 60); do sleep 0.5; journalctl -b --after-cursor="$cur" --no-pager -o cat _UID=1000 | grep -q 'CMF_LIFECYCLE preview-ready' && { ready=yes; break; }; done
  tr=$(awk -v a=$(date +%s.%N) -v b=$t0 'BEGIN{printf "%.1f",a-b}')
  sleep "$hold"
  "${U[@]}" gdbus call --timeout 3 --session --dest org.cmf.Camera --object-path /org/cmf/Camera --method org.gtk.Actions.Activate quit '[]' '{}' >/dev/null 2>&1
  ci=$(waitidle); "${U[@]}" systemctl --user stop f2-camsv.service 2>/dev/null; "${U[@]}" systemctl --user reset-failed f2-camsv.service 2>/dev/null
  k=$(journalctl -b -k --after-cursor="$cur" --no-pager -o cat)
  rel=$(grep -c 'paired stream released A/B; guards intact' <<< "$k"); bad=$(grep -Eic 'pinned=1|stream pin|HOLD:|lease.*retained|translation fault' <<< "$k")
  paint=$(journalctl -b --after-cursor="$cur" --no-pager -o cat _UID=1000 | grep -c 'CMF_PAINT ')
  ci_ok=$(idle && echo idle || echo NOT-IDLE)
  # Snapshot
  wake; sleep 1; since=$(date '+%Y-%m-%d %H:%M:%S')
  "${U[@]}" systemd-run --user --quiet --collect --unit=f2-snap -E MESA_EXTENSION_OVERRIDE=-GL_EXT_buffer_storage snapshot
  t0=$(date +%s.%N); lease=NO
  for _ in $(seq 200); do [[ -e /run/cmf-camera/active ]] && { lease=yes; break; }; sleep 0.1; done
  for _ in $(seq 100); do [[ -e /dev/video0 ]] && break; sleep 0.1; done
  sleep "$hold"
  "${U[@]}" systemctl --user stop f2-snap.service
  si=$(waitidle); "${U[@]}" systemctl --user reset-failed f2-snap.service 2>/dev/null
  sum=$(journalctl -k --no-pager -o cat --since "$since" | grep -o 'am73 summary.*' | tail -1 | cut -c1-110)
  si_ok=$(idle && echo idle || echo NOT-IDLE)
  [[ $ready == yes && $rel -ge 1 && $bad == 0 && $ci_ok == idle && $lease == yes && $si_ok == idle && $sum == *ring_drops=0* ]] || fails=$((fails+1))
  echo "$i camsv ready=$ready in ${tr}s paints=$paint released=$rel bad=$bad idle_after=${ci}s $ci_ok | snapshot lease=$lease idle_after=${si}s $si_ok [$sum]"
  [[ -e /run/cmf-camera/retained ]] && { echo RETAINED; break; }
  sleep 2
done
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 60
echo "done fails=$fails run=[$(ls /run/cmf-camera | tr '\n' ' ')]"
