#!/bin/bash
# Build and sign cmf_rt6010.ko against your kernel build (guide step 2).
#   KSRC: kernel source tree   KOUT: its build output directory
# The module is signed with that build's key (KOUT/certs/signing_key.pem),
# and SHA256SUMS is written for load.sh and install.sh.
set -euo pipefail
: "${KSRC:?set KSRC to the kernel source tree}"
: "${KOUT:?set KOUT to the kernel build output directory}"
cd "$(dirname "$0")"
make -C "$KSRC" O="$KOUT" M="$PWD" ARCH=arm64 LLVM=1 W=1 modules
"$KOUT/scripts/sign-file" sha512 "$KOUT/certs/signing_key.pem" \
    "$KOUT/certs/signing_key.x509" cmf_rt6010.ko
modinfo -F vermagic cmf_rt6010.ko
sha256sum cmf_rt6010.ko > SHA256SUMS
