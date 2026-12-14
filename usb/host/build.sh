#!/bin/bash
set -euo pipefail
umask 077
# BASE: a built 104k tree (linux/, out-a/, out-b/); WORK: an empty work folder.
base=${BASE:?set BASE to the 104k build folder}
cd "${WORK:?set WORK to a work folder}"
export KBUILD_BUILD_USER=cmf KBUILD_BUILD_HOST=cmf-mainline KBUILD_BUILD_VERSION=3
export KBUILD_BUILD_TIMESTAMP='2026-12-03 07:22:00 UTC' LC_ALL=C
cp -a --reflink=auto "$base/linux" linux
for s in a b; do
 cp -a --reflink=auto "$base/out-$s" "out-$s"
 out=$PWD/out-$s
 linux/scripts/config --file "$out/.config" -d USB_MTU3_GADGET -e EXTCON -e USB_MTU3_DUAL_ROLE
 make -s -C linux O="$out" ARCH=arm64 LLVM=1 LOCALVERSION=+ olddefconfig
 grep -qx CONFIG_USB_MTU3_DUAL_ROLE=y "$out/.config"
 linux/scripts/diffconfig "$base/out-$s/.config" "$out/.config"
 nice make -C linux O="$out" ARCH=arm64 LLVM=1 LOCALVERSION=+ -j20 Image modules >"kernel-$s.log" 2>&1
 for f in certs/signing_key.x509 include/config/kernel.release Module.symvers; do cmp "$base/out-$s/$f" "$out/$f"; done
 sha256sum "$out/arch/arm64/boot/Image"
done
cmp out-{a,b}/arch/arm64/boot/Image
echo REPRODUCIBLE
