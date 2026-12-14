#!/usr/bin/env bash
# CMF Phone 1 GPU stack: reproducible Mesa build for the Mali-G615 MC2 (Panthor).
#
# Runs as root inside an arm64 Ubuntu 26.04 container (the phone's own userland), so the
# libraries match the phone. The GitHub workflow .github/workflows/gpu-mesa.yml runs it on
# an arm64 runner; on any arm64 Linux host with Docker:
#
#   host$ docker run --rm -v "$PWD":/w -w /w ubuntu:26.04 gpu/mesa/build-mesa.sh tuned
#
# Profiles:
#   stock  the build the phone runs today (docs/guide/04-rootfs.md), for A/B baselines
#   tuned  stock + NDEBUG (assertions off) + code scheduled for the Cortex-A78 cores
#          (Mesa refuses LTO builds, so LTO is not used)
#
# Output in out/gpu-mesa/: cmf-gpu-mesa-<ver>-<profile>-arm64.tar.xz (installs to
# /opt/cmf-gpu-mesa-<profile>), BUILDINFO.txt and SHA256SUMS.
set -euo pipefail

PROFILE=${1:-tuned}
# Mesa 26.3.0 release archive and its sha512, as pinned by titan2-tools scripts/build-mesa.sh
# (published in Mesa's docs/relnotes/26.3.0.rst). The download is refused if the hash differs.
MESA_VER=${MESA_VER:-26.3.0}
MESA_SHA512=${MESA_SHA512:-b4abd266ecaf813ef078a0461bcdf7c03d2ecddeb5b6e1c51054fb0afe0d830c0f27fc78f0effe68df5ea7b48f76f4e6ca36ed9afe98513f0e4bf8e0bbbe96dd}
MESA_URL=${MESA_URL:-https://mesa.freedesktop.org/archive/mesa-$MESA_VER.tar.xz}
# The five Panfrost/PanVK/EGL fixes the phone runs (titan2-tools patches/mesa, MIT), pinned.
TITAN2_COMMIT=${TITAN2_COMMIT:-d3f83853e8f01f7ab197faa5756c0a5945d2cd7a}
TITAN2_URL=https://github.com/Serlk/titan2-tools

HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-$PWD/out/gpu-mesa}
WORK=${WORK:-/tmp/cmf-gpu-mesa}
PREFIX=/opt/cmf-gpu-mesa-$PROFILE

case $PROFILE in
stock)
	OPTS=(-Dbuildtype=release)
	CFLAGS_EXTRA=""
	;;
tuned)
	# Dimensity 7300: 4x Cortex-A78 + 4x Cortex-A55, both ARMv8.2-A. -march stays at the
	# common baseline so the library runs on either core; -mtune schedules for the A78s,
	# where the render threads run.
	OPTS=(-Dbuildtype=release -Db_ndebug=true)
	CFLAGS_EXTRA="-march=armv8.2-a -mtune=cortex-a78"
	;;
*)
	echo "unknown profile $PROFILE (stock|tuned)" >&2
	exit 2
	;;
esac

[ "$(uname -m)" = aarch64 ] || { echo "run this on arm64 (see the header)" >&2; exit 2; }

export DEBIAN_FRONTEND=noninteractive
# Ubuntu's own Mesa build dependencies (LLVM/Clang/libclc/SPIR-V for the Panfrost
# precompiled CL kernels, Wayland, libdrm, glslang ...), plus the fetch tools.
sed -i 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/ubuntu.sources
apt-get update -q
apt-get install -y -q --no-install-recommends ca-certificates curl git xz-utils patch \
	build-essential meson ninja-build pkg-config
apt-get build-dep -y -q mesa

rm -rf "$WORK" && mkdir -p "$WORK" "$OUT"
cd "$WORK"
curl -fsSL -o mesa.tar.xz "$MESA_URL"
echo "$MESA_SHA512  mesa.tar.xz" | sha512sum -c -
tar xf mesa.tar.xz
SRC=$WORK/mesa-$MESA_VER

git init -q titan2 && git -C titan2 fetch -q --depth 1 "$TITAN2_URL" "$TITAN2_COMMIT"
git -C titan2 checkout -q FETCH_HEAD
for p in titan2/patches/mesa/*.patch "$HERE"/patches/*.patch; do
	[ -e "$p" ] || continue
	echo "applying $(basename "$p")"
	patch -d "$SRC" -p1 --forward --batch < "$p"
done

# Ubuntu 26.04 has wayland-protocols 1.47; Mesa 26.3 needs 1.49 and falls back to its wrap.
# The 1.49 headers fail wayland-scanner 1.24's built-in DTD check, which --strict turns into
# an error. The generated headers are identical without --strict, so drop it there only.
(cd "$SRC" && meson subprojects download wayland-protocols)
WLP=$(ls -d "$SRC"/subprojects/wayland-protocols-*/ 2>/dev/null | head -1 || true)
if [ -n "$WLP" ]; then
	grep -rl --include=meson.build -e "'--strict'" "$WLP" | xargs -r sed -i "s/'--strict', *//g; s/, *'--strict'//g; s/'--strict'//g"
	if grep -r --include=meson.build -e "--strict" "$WLP"; then
		echo "--strict still set in $WLP" >&2
		exit 1
	fi
fi

export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(stat -c %Y "$SRC/VERSION")}
CFLAGS="-g0 -ffile-prefix-map=$SRC=. $CFLAGS_EXTRA"
meson setup build "$SRC" --prefix="$PREFIX" --libdir=lib \
	-Dgallium-drivers=panfrost -Dvulkan-drivers=panfrost \
	-Dplatforms=wayland -Dglx=disabled \
	-Dc_args="$CFLAGS" -Dcpp_args="$CFLAGS" \
	"${OPTS[@]}"
ninja -C build
DESTDIR=$WORK/root ninja -C build install

NAME=cmf-gpu-mesa-$MESA_VER-$PROFILE-arm64
tar --sort=name --mtime="@$SOURCE_DATE_EPOCH" --owner=0 --group=0 --numeric-owner \
	-C "$WORK/root" -cJf "$OUT/$NAME.tar.xz" .
{
	echo "profile: $PROFILE"
	echo "prefix: $PREFIX"
	echo "mesa: $MESA_VER sha512 $MESA_SHA512"
	echo "titan2-tools: $TITAN2_COMMIT"
	echo "own patches: $(cd "$HERE/patches" && ls *.patch 2>/dev/null | tr '\n' ' ')"
	echo "meson options: ${OPTS[*]}"
	echo "cflags: $CFLAGS"
	echo "compiler: $(cc --version | head -1)"
	echo "os: $(. /etc/os-release && echo "$PRETTY_NAME")"
	echo "SOURCE_DATE_EPOCH: $SOURCE_DATE_EPOCH"
	echo
	meson configure build | grep -E '^ *(b_lto|b_ndebug|buildtype|gallium-drivers|vulkan-drivers|platforms) '
} > "$OUT/$NAME.BUILDINFO.txt"
dpkg-query -W > "$OUT/$NAME.packages.txt"
(cd "$OUT" && sha256sum "$NAME".tar.xz "$NAME".*.txt > "$NAME.SHA256SUMS.tmp" && mv "$NAME.SHA256SUMS.tmp" "$NAME.SHA256SUMS")
cat "$OUT/$NAME.SHA256SUMS"
