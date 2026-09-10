#!/bin/bash
set -e

# ANSI Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m'

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
NRM_DIR="$SCRIPT_DIR/../../nrm"
BUILD_DIR="$SCRIPT_DIR/build"
SRC_DIR="$SCRIPT_DIR"
OUTPUT="$SCRIPT_DIR/hal.nrm"
MKNRM="$NRM_DIR/build/bin/mknrm"

CC="gcc"
CFLAGS="-ffreestanding -nostdlib -fno-stack-protector -fno-pic -fno-pie -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fno-asynchronous-unwind-tables -fno-exceptions -c -Wall -Wextra -O2"

mkdir -p "$BUILD_DIR"

echo "[HAL] Compiling..."

$CC $CFLAGS "$SRC_DIR/hal.c" -o "$BUILD_DIR/hal.o"

echo "[HAL] Converting to NRM..."

if [ ! -f "$MKNRM" ]; then
    echo "[HAL] Building mknrm tool first..."
    (cd "$NRM_DIR" && bash build.sh)
fi

$MKNRM "$BUILD_DIR/hal.o" "$OUTPUT"

echo "[HAL] Build complete: $BUILD_DIR/hal.o -> $OUTPUT"


### ===== Deploy HAL to disk image =====
echo -e "${BLUE}[5] Deploying HAL to disk image...${NC}"

IMG="../../../vm/nebulon.img"

if [ -f "$IMG" ]; then
    LOOP_DEV=$(sudo losetup -Pf --show "$IMG")
    PARTITION="${LOOP_DEV}p1"
    sudo mkdir -p /tmp/nebulon_deploy
    sudo mount "$PARTITION" /tmp/nebulon_deploy
    sudo mkdir -p /tmp/nebulon_deploy/EFI/NEBULON
    sudo cp -f "$OUTPUT" /tmp/nebulon_deploy/EFI/NEBULON/hal.nrm
    sync
    sudo umount /tmp/nebulon_deploy
    sudo losetup -d "$LOOP_DEV"
    echo -e "${GREEN}  HAL deployed to EFI/NEBULON/hal.nrm${NC}"
else
    echo -e "${YELLOW}  Warning: $IMG not found, skipping deployment.${NC}"
fi
