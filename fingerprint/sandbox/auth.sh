#!/bin/bash
# Fingerprint match run: host illumination + sandbox stack + fpauth client (success/failure counts only)
set -u; cd /var/tmp/cmf-fp/m3; R=/vendor/app/mcRegistry
FP_USER=${FP_USER:-$(id -nu 1000)}  # desktop user (uid 1000) owning the Wayland session
[ -c /dev/goodix_fp ] || insmod ../cmf_goodix_fp.ko
U="sudo -u $FP_USER XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus"
$U gsettings set org.gnome.desktop.session idle-delay 0
$U gdbus call --session -d org.gnome.ScreenSaver -o /org/gnome/ScreenSaver -m org.gnome.ScreenSaver.SetActive false >/dev/null
loginctl unlock-session $(loginctl list-sessions --no-legend | awk -v u="$FP_USER" '$3==u && $4=="seat0"{print $1}')
/opt/cmf-fp/fp-disc-start.sh || exit 1
python3 -I /opt/cmf-fp/fp-illum.py /run/cmf-fp/disc 235 > m53-illum.log 2>&1 &
W=$(mktemp -d /run/cmf-fp-m3.XXXXXX); chmod 700 $W
journalctl -b -k -n 0 --show-cursor --no-pager -o cat | sed -n 's/^-- cursor: //p' > kcursor-enr.txt
D="-r $R/020f0000000000000000000000000000.drbin -r $R/05120000000000000000000000000001.drbin -r $R/031c0000000000000000000000000000.drbin -r $R/05070000000000000000000000000000.drbin -r $R/07170000000000000000000000000000.drbin -r $R/07210000000000000000000000000000.drbin -r $R/06090000000000000000000000000000.drbin"
FP_STORE_IMG=/run/cmf-fp-store.img FP_DEVS="binder=0666 goodix_fp=0660 kmsg=0622" unshare -m -p -f --propagation private bash ./fp-root.sh $W 230 -- --delay 6 \
  --cmd "/vendor/bin/mcDriverDaemon --P1 /mnt/vendor/persist/mcRegistry --P0 /mnt/vendor/persist/mcRegistry $D" --cmd "/system/bin/servicemanager" --cmd "/system/bin/service fppower" \
  --cmd "/vendor/bin/hw/android.hardware.security.keymint@3.0-service.trustonic" --cmd "/vendor/bin/hw/android.hardware.gatekeeper-service.trustonic" \
  --cmd "/vendor/bin/hw/vendor.nothing.hardware.biometrics.fingerprint-service" --cmd "/system/bin/service fpauth" > m53-auth.log 2>&1; echo "sandbox rc=$?"
wait
rm -rf --one-file-system $W
$U gsettings set org.gnome.desktop.session idle-delay 60
