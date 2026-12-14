#!/bin/bash
# Start the fingerprint disc overlay in the Phosh session if it isn't running (root). Checks /proc cmdlines,
# not pgrep -f (which matches the calling shell's own command line).
running() { for p in $(pgrep -x python3); do tr '\0' ' ' < /proc/$p/cmdline | grep -q 'fp-disc.py' && return 0; done; return 1; }
FP_USER=${FP_USER:-$(id -nu 1000)}  # desktop user (uid 1000) owning the Wayland session
mkdir -p /run/cmf-fp; chown "root:$FP_USER" /run/cmf-fp; chmod 0770 /run/cmf-fp
if ! running || [[ ! -p /run/cmf-fp/disc ]]; then
    sudo -u "$FP_USER" XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
        setsid python3 /opt/cmf-fp/fp-disc.py /run/cmf-fp/disc > /run/cmf-fp/disc.log 2>&1 < /dev/null &
    for i in $(seq 20); do [[ -p /run/cmf-fp/disc ]] && break; sleep 0.5; done
fi
running && [[ -p /run/cmf-fp/disc ]] && echo "disc overlay ready: $(head -1 /run/cmf-fp/disc.log)" || { echo "disc overlay NOT running" >&2; exit 1; }
