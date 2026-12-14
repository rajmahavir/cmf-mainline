#!/bin/sh
# CMF Phone 1 GPU benchmark: one A/B run of a Mesa build on the phone, with GPU clock
# residency, temperature and battery power sampled alongside. It changes no setting and
# writes only into its own result folder.
#
#   phone$ gpu/bench/cmf-gpu-bench.sh /opt/cmf-mesa-26.3       # today's stock build
#   phone$ gpu/bench/cmf-gpu-bench.sh /opt/cmf-gpu-mesa-tuned  # the tuned build
#
# Run it as the Phosh user inside the session (glmark2 uses the Wayland compositor), with
# the screen on, brightness fixed, on battery, after the phone has cooled to idle temperature.
# Needs: glmark2-es2-wayland and vkmark (Ubuntu packages).
set -eu

PREFIX=${1:?usage: $0 <mesa prefix>}
RUNS=${RUNS:-3}
OUTDIR=${OUTDIR:-$HOME/cmf-gpu-bench/$(date +%Y%m%d-%H%M%S)-$(basename "$PREFIX")}
mkdir -p "$OUTDIR"

export LD_LIBRARY_PATH="$PREFIX/lib"
ICD=$(ls "$PREFIX"/share/vulkan/icd.d/panfrost_icd*.json 2>/dev/null | head -1 || true)
[ -n "$ICD" ] && export VK_ICD_FILENAMES="$ICD"
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1

DEVFREQ=$(ls -d /sys/class/devfreq/*.gpu 2>/dev/null | head -1 || true)
GPU_TZ=
for z in /sys/class/thermal/thermal_zone*; do
	case $(cat "$z/type") in *gpu*) GPU_TZ=$z; break ;; esac
done
BAT=
for s in /sys/class/power_supply/*; do
	[ "$(cat "$s/type" 2>/dev/null)" = Battery ] && { BAT=$s; break; }
done

snap() { # label
	{
		echo "== $1 $(date +%s)"
		if [ -n "$DEVFREQ" ]; then
			for f in governor cur_freq min_freq max_freq available_frequencies; do
				echo "$f: $(cat "$DEVFREQ/$f" 2>/dev/null)"
			done
			cat "$DEVFREQ/trans_stat" 2>/dev/null
		fi
	} >> "$OUTDIR/devfreq.txt"
}

sampler() { # 4 samples a second: time, GPU kHz, GPU m°C, battery µA, battery µV
	while :; do
		printf '%s %s %s %s %s\n' "$(date +%s.%N)" \
			"$( [ -n "$DEVFREQ" ] && cat "$DEVFREQ/cur_freq" || echo -)" \
			"$( [ -n "$GPU_TZ" ] && cat "$GPU_TZ/temp" || echo -)" \
			"$( [ -n "$BAT" ] && cat "$BAT/current_now" || echo -)" \
			"$( [ -n "$BAT" ] && cat "$BAT/voltage_now" || echo -)"
		sleep 0.25
	done >> "$OUTDIR/samples.txt"
}

{
	echo "prefix: $PREFIX"
	uname -a
	echo "devfreq: ${DEVFREQ:-none}  gpu thermal: ${GPU_TZ:-none}  battery: ${BAT:-none}"
	eglinfo -B 2>/dev/null | grep -iE 'version|renderer' | sort -u || true
	vulkaninfo --summary 2>/dev/null | grep -iE 'apiVersion|driverName|driverInfo|deviceName' || true
} > "$OUTDIR/system.txt" 2>&1

snap idle-before
sampler & SAMPLER=$!
trap 'kill $SAMPLER 2>/dev/null || true' EXIT INT TERM

i=1
while [ "$i" -le "$RUNS" ]; do
	echo "== glmark2 run $i $(date +%s)" >> "$OUTDIR/samples.txt"
	glmark2-es2-wayland --off-screen > "$OUTDIR/glmark2-$i.txt" 2>&1 || true
	echo "== vkmark run $i $(date +%s)" >> "$OUTDIR/samples.txt"
	vkmark --winsys headless > "$OUTDIR/vkmark-$i.txt" 2>&1 || true
	i=$((i + 1))
done

snap after
kill "$SAMPLER" 2>/dev/null || true
grep -h 'glmark2 Score' "$OUTDIR"/glmark2-*.txt || true
grep -h 'vkmark Score' "$OUTDIR"/vkmark-*.txt || true
echo "results: $OUTDIR"
