#!/bin/bash
# M2 check for the fingerprint board control, run on the phone as root:
#   sudo ./m2-test.sh [path/to/cmf_goodix_fp.ko]
# It loads the module, checks power, reset, clock and interrupt, asks for one
# touch of the sensor area and prints PASS or FAIL. It reads no fingerprint
# data. Log: /var/log/cmf-fp-m2.log (nothing personal in it).
set -u
KO=${1:-./cmf_goodix_fp.ko}
DIR=$(cd "$(dirname "$0")" && pwd)
LOG=/var/log/cmf-fp-m2.log
SYS=/sys/class/misc/goodix_fp
FAIL=0

exec > >(tee "$LOG") 2>&1
say()  { echo "== $*"; }
ok()   { echo "   ok: $*"; }
bad()  { echo "   FAIL: $*"; FAIL=1; }

[ "$(id -u)" = 0 ] || { echo "run as root"; exit 2; }
say "kernel $(uname -r)"

say "device tree"
if [ -d /proc/device-tree/soc@0/fingerprint ] || [ -d /proc/device-tree/soc/fingerprint ]; then
	ok "fingerprint node present"
else
	bad "no fingerprint node: this boot image predates the fingerprint DT"
fi

say "module"
if ! grep -q '^cmf_goodix_fp ' /proc/modules; then
	insmod "$KO" || bad "insmod $KO"
fi
sleep 1
dmesg | grep -i -E 'goodix|cmf-goodix' | tail -5
[ -c /dev/goodix_fp ] && ok "/dev/goodix_fp" || bad "/dev/goodix_fp missing"
[ -r $SYS/state ] && ok "state: $(cat $SYS/state)" || bad "no $SYS/state"

say "supply"
RS=/sys/kernel/debug/regulator/regulator_summary
[ -r $RS ] || mount -t debugfs none /sys/kernel/debug 2>/dev/null
if grep -i vfp $RS 2>/dev/null; then
	grep -i vfp $RS | grep -q -E '3300mV|3300 mV' && ok "VFP at 3.3 V" || bad "VFP not at 3.3 V"
else
	bad "VFP not in regulator summary"
fi

say "pins (GPIO18 irq, 60-63 SPI1, 73 reset)"
for f in /sys/kernel/debug/pinctrl/*/pinconf-pins; do
	grep -E '^pin (18|60|61|62|63|73) ' "$f" 2>/dev/null
done

say "gf-ctl"
GF=$DIR/gf-ctl
[ -x "$GF" ] || cc -O2 -Wall -o "$GF" "$DIR/gf-ctl.c" || bad "build gf-ctl"
"$GF" off   && ok "power off"  || bad "power off"
grep -q 'power=0' $SYS/state && ok "state shows off" || bad "state after off: $(cat $SYS/state)"
"$GF" on    && ok "power on + reset" || bad "power on"
grep -q 'power=1 clk=1' $SYS/state && ok "state shows on" || bad "state after on: $(cat $SYS/state)"

say "interrupt: touch the fingerprint area on the screen a few times (15 s)"
before=$(sed -n 's/.*irq_count=\([0-9]*\).*/\1/p' $SYS/state)
timeout -s INT 15 "$GF" listen
after=$(sed -n 's/.*irq_count=\([0-9]*\).*/\1/p' $SYS/state)
if [ "${after:-0}" -gt "${before:-0}" ]; then
	ok "$((after - before)) interrupts"
else
	bad "no interrupt from the sensor"
fi

say "leave the sensor in the stock idle state (on)"
"$GF" on >/dev/null
echo
[ $FAIL = 0 ] && echo "M2 PASS" || echo "M2 FAIL (see $LOG)"
exit $FAIL
