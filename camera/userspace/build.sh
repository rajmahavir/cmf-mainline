#!/bin/sh
# Build on the phone (needs gcc, pkg-config, libpipewire-0.3-dev).
set -eu
cd "$(dirname "$0")"
gcc -O2 -Wall -Wextra -Werror -o cmf-camera-bridge cmf-camera-bridge.c \
    $(pkg-config --cflags --libs libpipewire-0.3) -lpthread
sha256sum cmf-camera-bridge
