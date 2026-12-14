#!/bin/bash
set -eu
cd /run/cmf-gnss-test
if [ "$UID" = 0 ]; then
    test "$(readlink /proc/self/ns/net)" != "$(readlink /proc/1/ns/net)"
    test "$(readlink /proc/self/ns/mnt)" != "$(readlink /proc/1/ns/mnt)"
    ip link set lo up
    for name in /run/cmf-gps /run/cmf-geo /tmp /run/dbus /run/user/1000; do
        mount -t tmpfs -o nosuid,nodev,size=320m tmpfs "$name"
    done
    mkdir /tmp/.X11-unix; chmod 1777 /tmp /tmp/.X11-unix
    chown 1000:1000 /run/cmf-gps /run/cmf-geo /run/user/1000
    chmod 700 /run/user/1000
    export HOME=/tmp/home XDG_RUNTIME_DIR=/run/user/1000 DISPLAY=:97 XDG_CURRENT_DESKTOP=GNOME
    mkdir -p "$HOME"
    chown 1000:1000 "$HOME"
    exec setpriv --reuid=1000 --regid=1000 --init-groups /bin/bash "$PWD/lab.sh"
fi
umask 077
export XDG_CONFIG_HOME="$HOME/.config" XDG_DATA_HOME="$HOME/.local/share" XDG_CACHE_HOME="$HOME/.cache"
mkdir -p "$XDG_CONFIG_HOME/xdg-desktop-portal" "$HOME/.config/cmf-gps-chrome/Default"
printf '[preferred]\ndefault=gtk;\n' > "$XDG_CONFIG_HOME/xdg-desktop-portal/portals.conf"
echo '{"profile":{"default_content_setting_values":{"geolocation":1},"content_settings":{"exceptions":{"geolocation":{"http://127.0.0.1:18762,*":{"setting":1}}}}}}' > "$HOME/.config/cmf-gps-chrome/Default/Preferences"
./x/usr/bin/Xvfb :97 -nolisten tcp -screen 0 800x600x24 >/tmp/x 2>&1 &
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=/tmp/bus-sys
export DBUS_SESSION_BUS_ADDRESS=unix:path=/tmp/bus-user
dbus-daemon --session --address="$DBUS_SYSTEM_BUS_ADDRESS" --fork
dbus-daemon --session --address="$DBUS_SESSION_BUS_ADDRESS" --fork
python3 -c 'import socket;s=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM); s.bind("/tmp/notify"); s.recv(256)' &
sleep 0.3
NOTIFY_SOCKET=/tmp/notify python3 -IB /opt/cmf-gps/bridge.py >/tmp/bridge 2>&1 &
sleep 1
gpsd -N -n -b /run/cmf-gps/receiver >/tmp/gpsd 2>&1 &
python3 -IB /opt/cmf-gps/geo.py >/tmp/geo 2>&1 &
python3 -IB sim.py >/tmp/sim 2>&1 &
sleep 1
G_MESSAGES_DEBUG=all /usr/libexec/geoclue -t 0 >/tmp/geoclue 2>&1 &
sed '/let el=/a\    navigator.permissions.query({name:"geolocation"}).then(x=>console.log("test permission "+x.state));' /run/cmf-browser-check.py >/tmp/page.py
python3 -IB /tmp/page.py >/tmp/web 2>&1 &
sleep 2
gsettings set org.gnome.system.location enabled true
/usr/libexec/geoclue-2.0/demos/agent >/tmp/agent 2>&1 &
sleep 1
python3 -IB native.py >/tmp/native 2>&1 &
/usr/libexec/xdg-desktop-portal -v >/tmp/portal 2>&1 &
sleep 3
dbus-monitor --session "interface='org.freedesktop.portal.Location'" >/tmp/monitor 2>&1 &
url=$(head -1 /tmp/web)
echo "Lab endpoint ${url:0:22}"
CMF_PRIVATE_LAB=1 python3 -IB gps-chrome.py "$url" >/tmp/chrome 2>&1 &
sleep 49
tail -3 /tmp/native
grep -E '^GPS|^Waiting' /tmp/chrome || true
tail -n +2 /tmp/web
sleep 10
