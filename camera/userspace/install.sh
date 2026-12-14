#!/bin/sh
# Run as root on the phone after build.sh. Installs for the camera user (uid 1000).
set -eu
cd "$(dirname "$0")"
USER_NAME=$(id -nu 1000)
install -D -m 0755 cmf-camera-bridge /usr/local/libexec/cmf-camera-bridge
install -D -m 0644 cmf-camera-bridge.service /etc/systemd/user/cmf-camera-bridge.service
install -D -m 0644 51-cmf-no-v4l2-yuv.conf /etc/wireplumber/wireplumber.conf.d/51-cmf-no-v4l2-yuv.conf
U="systemctl --user -M $USER_NAME@"
$U daemon-reload
$U restart wireplumber
$U enable --now cmf-camera-bridge.service
sleep 2
$U --no-pager status cmf-camera-bridge.service | head -12
