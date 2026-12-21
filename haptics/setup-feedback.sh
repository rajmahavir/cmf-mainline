#!/bin/bash
# Phosh feedback theme and unlock pulse for one user.
# Run as root while that user's graphical session is active:
#   bash setup-feedback.sh <username>
set -euo pipefail
cd "$(dirname "$0")"
user=${1:?usage: setup-feedback.sh <username>}
uid=$(id -u "$user")
home=$(getent passwd "$user" | cut -d: -f6)
fbd-theme-validate cmf-tetris.json
install -D -m644 unlock.py /opt/cmf-haptics/unlock.py
usercmd() {
    runuser -u "$user" -- env XDG_RUNTIME_DIR=/run/user/$uid DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$uid/bus "$@"
}
for dir in feedbackd/themes systemd/user; do
    usercmd mkdir -p "$home/.config/$dir"
done
install -o "$user" -g "$(id -gn "$user")" -m644 cmf-tetris.json "$home/.config/feedbackd/themes/"
install -o "$user" -g "$(id -gn "$user")" -m644 cmf-unlock-feedback.service "$home/.config/systemd/user/"
if [[ $(usercmd gsettings get org.sigxcpu.feedbackd theme) == "'cmf-tetris'" ]]; then
    usercmd gsettings set org.sigxcpu.feedbackd theme default
    sleep 0.4
fi
usercmd gsettings set org.sigxcpu.feedbackd theme cmf-tetris
usercmd systemctl --user daemon-reload
usercmd systemctl --user enable cmf-unlock-feedback.service
usercmd systemctl --user restart cmf-unlock-feedback.service
usercmd systemctl --user is-active cmf-unlock-feedback.service
