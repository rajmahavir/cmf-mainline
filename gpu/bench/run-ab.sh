#!/usr/bin/env bash
# One-command A/B on the phone: today's Mesa (/opt/cmf-mesa-26.3) against the tuned cloud
# build, run alternately three times each. Nothing in use is replaced: the tuned build goes
# to its own folder, and on exit everything this script added is removed again.
#
#   phone$ curl -fsSL https://raw.githubusercontent.com/rajmahavir/cmf-mainline/main/gpu/bench/run-ab.sh | bash
#
# Run it as your Phosh user from the phone's terminal, screen on, brightness fixed, on
# battery. It asks for your sudo password once (packages and /opt). Results stay in
# ~/cmf-gpu-bench/.
set -euo pipefail

REPO=https://github.com/rajmahavir/cmf-mainline
RAW=https://raw.githubusercontent.com/rajmahavir/cmf-mainline/main
STOCK=${STOCK:-/opt/cmf-mesa-26.3}
TUNED=/opt/cmf-gpu-mesa-tuned
TAR=cmf-gpu-mesa-26.3.0-tuned-arm64
ROUNDS=${ROUNDS:-3}
ROOT=$HOME/cmf-gpu-bench/ab-$(date +%Y%m%d-%H%M%S)
TMP=$(mktemp -d)
ADDED_PKGS=()
ADDED_TUNED=0

cleanup() {
	[ "$ADDED_TUNED" = 1 ] && sudo rm -rf "$TUNED"
	[ "${#ADDED_PKGS[@]}" -gt 0 ] && sudo apt-get purge -y -q "${ADDED_PKGS[@]}" >/dev/null 2>&1 || true
	rm -rf "$TMP"
	echo "restored: added files and packages removed"
}
trap cleanup EXIT

[ -d "$STOCK/lib" ] || { echo "no $STOCK; set STOCK=<your Mesa prefix>" >&2; exit 1; }
sudo -v
mkdir -p "$ROOT"

UPDATED=0
for p in glmark2-es2-wayland vkmark; do
	if ! dpkg -s "$p" >/dev/null 2>&1 && [ "$UPDATED" = 0 ]; then
		sudo apt-get update -q >/dev/null || true
		UPDATED=1
	fi
	if ! dpkg -s "$p" >/dev/null 2>&1; then
		sudo apt-get install -y -q "$p" >/dev/null && ADDED_PKGS+=("$p") || echo "skipping $p (not installable)"
	fi
done

if [ ! -d "$TUNED" ]; then
	curl -fsSL -o "$TMP/$TAR.tar.xz" "$REPO/releases/download/gpu-mesa/$TAR.tar.xz"
	curl -fsSL -o "$TMP/$TAR.SHA256SUMS" "$REPO/releases/download/gpu-mesa/$TAR.SHA256SUMS"
	(cd "$TMP" && grep " $TAR.tar.xz\$" "$TAR.SHA256SUMS" | sha256sum -c -)
	sudo tar -C / -xJf "$TMP/$TAR.tar.xz" ./opt/cmf-gpu-mesa-tuned
	ADDED_TUNED=1
fi
curl -fsSL -o "$TMP/cmf-gpu-bench.sh" "$RAW/gpu/bench/cmf-gpu-bench.sh"

# Over SSH there is no session environment: use the running compositor's socket.
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}
if [ -z "${WAYLAND_DISPLAY:-}" ]; then
	WAYLAND_DISPLAY=$(basename "$(ls "$XDG_RUNTIME_DIR"/wayland-[0-9] 2>/dev/null | head -1)")
	export WAYLAND_DISPLAY
fi

for r in $(seq "$ROUNDS"); do
	for prefix in "$STOCK" "$TUNED"; do
		echo "round $r: $(basename "$prefix")"
		RUNS=1 OUTDIR="$ROOT/$(basename "$prefix")-$r" sh "$TMP/cmf-gpu-bench.sh" "$prefix" >/dev/null
		sleep 30 # let the GPU cool between runs
	done
done

summary() { # prefix name
	local name=$1
	local score watts
	score=$(cat "$ROOT/$name"-*/glmark2-1.txt 2>/dev/null | awk '/glmark2 Score/ {s+=$NF; n++} END {if (n) printf "%.0f", s/n; else print "-"}')
	watts=$(cat "$ROOT/$name"-*/samples.txt 2>/dev/null | awk '$1 !~ /==/ && $4 != "-" && $5 != "-" {w=($4<0?-$4:$4)*$5/1e12; s+=w; n++} END {if (n) printf "%.2f", s/n; else print "-"}')
	echo "$name: glmark2 $score, battery ${watts} W"
}
{
	summary "$(basename "$STOCK")"
	summary "$(basename "$TUNED")"
} | tee "$ROOT/summary.txt"
echo "results: $ROOT"
