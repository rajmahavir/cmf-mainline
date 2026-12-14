#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
[ ! -f checksums ] || sha256sum -c checksums --quiet
test ! -e /opt/cmf-gps
test ! -e /etc/geoclue/conf.d/90-cmf-gps.conf
test ! -e /etc/systemd/system/gpsd.service.d/cmf.conf
grep -q 'UseOzonePlatform,OverlayScrollbar' /usr/local/bin/google-chrome-mobile
test -f libpropshim.so  # build: see propshim.c
gcc -shared -nostdlib -fno-stack-protector -fPIC -O2 -Wl,--hash-style=both -o libgnss-acquisition.so gnss-acquisition.c
bash -n bionic-root.sh
bash -n control.sh
python3 -m py_compile gps-chrome.py stop.py geo.py bridge.py run-mnld.py lpmeta.py
install -d -m 755 /opt/cmf-gps
cp -r . /opt/cmf-gps/
chown -R root:root /opt/cmf-gps
chmod 755 /opt/cmf-gps
chmod 644 /opt/cmf-gps/{geo,bridge}.py
chmod 700 /opt/cmf-gps/assistance
install -m 0644 *.service /etc/systemd/system/
install -D -m 0644 gpsd.conf /etc/systemd/system/gpsd.service.d/cmf.conf
install -m 0644 geoclue.conf /etc/geoclue/conf.d/90-cmf-gps.conf
cp -p /usr/local/bin/google-chrome-mobile /opt/cmf-gps/google-chrome-mobile.before
install -m755 gps-chrome.py /usr/local/bin/cmf-gps-chrome
install -m644 cmf-gps-chrome.desktop /usr/local/share/applications/cmf-gps-chrome.desktop
update-desktop-database /usr/local/share/applications
bash -n /usr/local/bin/google-chrome-mobile
runuser -u "$(id -nu 1000)" -- env XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus gsettings set org.gnome.system.location enabled true
systemctl daemon-reload
systemctl enable cmf-mnld.service cmf-geo.service
systemctl start cmf-geo.service cmf-mnld.service
systemctl is-active cmf-gps-feed gpsd cmf-geo
for i in {1..10}; do [[ -S /run/cmf-geo/gps.sock ]] && break; sleep 1; done
test -S /run/cmf-geo/gps.sock
ls -l /run/cmf-gps /run/cmf-geo
ss -lnt | grep 2947
journalctl -u gpsd -u cmf-gps-feed -u cmf-geo --no-pager -n 10 -o cat
