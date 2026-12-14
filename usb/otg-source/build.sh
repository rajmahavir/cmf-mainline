#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
for n in a b; do
    mkdir -p "$n"
    cp Makefile cmf_source.c "$n/"
    make -s -C "${KBUILD_OUT:?set KBUILD_OUT to the usb kernel build folder}-$n" ARCH=arm64 LLVM=1 LOCALVERSION=+ M="$PWD/$n" modules
    sha256sum "$n/cmf_source.ko"
done
cmp a/cmf_source.ko b/cmf_source.ko
