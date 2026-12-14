#!/usr/bin/env bash
# Stage 105 F2.3: a bridge crash mid-stream must release the camera, and systemd
# must restart the bridge so the next open streams.
# Usage (root, 104i, camera idle): f2-bridge-kill.sh bridge OFFSET...   (gst consumer, SIGKILL the bridge)
#                                  f2-bridge-kill.sh snapshot OFFSET... (SIGKILL Snapshot, the client)
# OFFSET counts from the broker lease (/run/cmf-camera/active), as in F2.1.
set -u
export LC_ALL=C
mode=$1; shift
U=(runuser -u "$(id -nu 1000)" -- env HOME="$(getent passwd 1000 | cut -d: -f6)" XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus WAYLAND_DISPLAY=wayland-0)
d() { awk -v a="$1" -v b="$2" 'BEGIN{printf "%.2f", a-b}'; }
idle() { [[ ! -e /run/cmf-camera/active && ! -e /run/cmf-camera/retained && ! -e /sys/module/cmf_yuva_probe &&
            ! -e /dev/video0 && $(systemctl show cmf-camera.service -p ActiveState --value) == inactive ]]; }
bpid() { "${U[@]}" systemctl --user show cmf-camera-bridge.service -p MainPID --value; }
bstate() { "${U[@]}" systemctl --user show cmf-camera-bridge.service -p ActiveState --value; }
idle || { echo "NOT IDLE at start"; ls /run/cmf-camera; exit 2; }
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 0
wake() { "${U[@]}" gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null; }
wake
loginctl unlock-session "$(loginctl show-seat seat0 -p ActiveSession --value)"; sleep 3
for off in "$@"; do
  wake; since=$(date '+%Y-%m-%d %H:%M:%S'); sleep 1
  p0=$(bpid); r0=$("${U[@]}" systemctl --user show cmf-camera-bridge.service -p NRestarts --value)
  if [[ $mode == snapshot ]]; then
    "${U[@]}" systemd-run --user --quiet --collect --unit=f2-cons -E MESA_EXTENSION_OVERRIDE=-GL_EXT_buffer_storage snapshot
  else
    "${U[@]}" systemd-run --user --quiet --collect --unit=f2-cons gst-launch-1.0 -q pipewiresrc target-object=cmf-front ! \
      video/x-raw,format=NV21,width=1080,height=1440 ! fakesink
  fi
  t0=$(date +%s.%N); got=
  for _ in $(seq 200); do [[ -e /run/cmf-camera/active ]] && { got=1; break; }; sleep 0.1; done
  ta=$(date +%s.%N)
  [[ -n $got ]] || echo "off=$off: no lease within 20 s"
  sleep "$off"
  if [[ $mode == snapshot ]]; then
    "${U[@]}" systemctl --user kill -s KILL f2-cons.service
  else
    kill -KILL "$p0"
  fi
  tk=$(date +%s.%N)
  for _ in $(seq 300); do idle && break; sleep 0.1; done
  tr=$(date +%s.%N)
  # bridge back: active with a new PID (or, in snapshot mode, the same PID)
  for _ in $(seq 150); do p1=$(bpid); [[ $(bstate) == active && $p1 != 0 ]] && { [[ $mode == snapshot || $p1 != "$p0" ]] && break; }; sleep 0.1; done
  tb=$(date +%s.%N)
  r1=$("${U[@]}" systemctl --user show cmf-camera-bridge.service -p NRestarts --value)
  cons=$("${U[@]}" systemctl --user show f2-cons.service -p ActiveState --value 2>/dev/null)
  "${U[@]}" systemctl --user stop f2-cons.service 2>/dev/null; "${U[@]}" systemctl --user reset-failed f2-cons.service 2>/dev/null
  printf 'mode=%s off=%s lease_after=%ss killed_at=+%ss idle_after_kill=%ss idle=%s run=[%s] bridge pid %s->%s restarts %s->%s back_after_kill=%ss consumer_after=%s\n' \
    "$mode" "$off" "$(d "$ta" "$t0")" "$(d "$tk" "$ta")" "$(d "$tr" "$tk")" "$(idle && echo yes || echo NO)" \
    "$(ls /run/cmf-camera | tr '\n' ' ')" "$p0" "$p1" "$r0" "$r1" "$(d "$tb" "$tk")" "$cons"
  journalctl -k --no-pager -o cat --since "$since" | grep -E 'cp12 phase=|cp12 am73 summary|cp12 unmap' | cut -c1-200
  journalctl --no-pager -o cat --since "$since" -u cmf-camera.service | grep -Ei 'busy=|hold|retain|uncertain|refus|end cleanup|error|release' | cut -c1-200 | tail -8
  [[ -e /run/cmf-camera/retained ]] && { echo "RETAINED: stopping series"; break; }
  sleep 2
  # next open on the (new) bridge must stream
  wake
  v=$("${U[@]}" python3 /var/tmp/cmf-f2/verify-pw.py --frames 60 2>&1); rc=$?; echo "next-open rc=$rc $(tail -1 <<< "$v")"
  for _ in $(seq 100); do idle && break; sleep 0.1; done
  sleep 3
done
"${U[@]}" gsettings set org.gnome.desktop.session idle-delay 60
echo "final: $(ls /run/cmf-camera | tr '\n' ' ') idle=$(idle && echo yes || echo NO) bridge=$(bstate) idle-delay=$("${U[@]}" gsettings get org.gnome.desktop.session idle-delay)"
