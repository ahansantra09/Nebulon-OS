#!/bin/bash
set -e

# ANSI Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
NKRN_DIR="$SCRIPT_DIR/../nkrn"
BUILD_DIR="$SCRIPT_DIR/build"
CORE_DIR="$SCRIPT_DIR/core"
OUTPUT="$SCRIPT_DIR/nbkrnl.nkrn"
LINKER_SCRIPT="$SCRIPT_DIR/linker.ld"
MKNKRN="$NKRN_DIR/build/bin/mknkrn"

CC="gcc"
CFLAGS="-ffreestanding -nostdlib -fno-stack-protector -fno-pic -fno-pie -mno-red-zone -mcmodel=kernel -fno-asynchronous-unwind-tables -fno-exceptions -c -Wall -Wextra -O2 -I$NKRN_DIR/include"
LDFLAGS="-T $LINKER_SCRIPT -nostdlib -z max-page-size=0x1000"

mkdir -p "$BUILD_DIR"

echo "[KERNEL] Compiling..."

$CC $CFLAGS "$CORE_DIR/kernel.c" -o "$BUILD_DIR/kernel.o"

echo "[KERNEL] Linking..."

ld $LDFLAGS "$BUILD_DIR/kernel.o" -o "$BUILD_DIR/kernel.elf"

echo "[KERNEL] Converting to NKRN..."

if [ ! -f "$MKNKRN" ]; then
    echo "[KERNEL] Building mknkrn tool first..."
    (cd "$NKRN_DIR" && make)
fi

$MKNKRN "$BUILD_DIR/kernel.elf" "$OUTPUT"

echo "[KERNEL] Build complete: $BUILD_DIR/kernel.elf"


### ===== STEP 5: Deploy kernel to disk image =====
echo -e "${BLUE}[5] Deploying kernel to disk image...${NC}"

IMG="../../vm/nebulon.img"

if [ -f "$IMG" ]; then
    LOOP_DEV=$(sudo losetup -Pf --show "$IMG")
    PARTITION="${LOOP_DEV}p1"
    sudo mkdir -p /tmp/nebulon_deploy
    sudo mount "$PARTITION" /tmp/nebulon_deploy
    sudo mkdir -p /tmp/nebulon_deploy/EFI/NEBULON
    sudo cp -f "$BUILD_DIR/kernel.elf" /tmp/nebulon_deploy/EFI/NEBULON/nbkrnl.nkrn
    sync
    sudo umount /tmp/nebulon_deploy
    sudo losetup -d "$LOOP_DEV"
    echo -e "${GREEN}  Kernel deployed to EFI/NEBULON/nbkrnl.nkrn${NC}"
else
    echo -e "${YELLOW}  Warning: $IMG not found, skipping deployment.${NC}"
fi
