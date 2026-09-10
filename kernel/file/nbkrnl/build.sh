#!/bin/bash
set -e

# ANSI Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
NKRN_DIR="$SCRIPT_DIR/../../nkrn"
BUILD_DIR="$SCRIPT_DIR/build"
CORE_DIR="$SCRIPT_DIR/core"
OUTPUT="$SCRIPT_DIR/nbkrnl.nkrn"
LINKER_SCRIPT="$SCRIPT_DIR/linker.ld"
MKNKRN="$NKRN_DIR/build/bin/mknkrn"

CC="gcc"
ROOT_DIR="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CFLAGS="-ffreestanding -nostdlib -fno-stack-protector -fpie -mno-red-zone -mno-sse -mno-sse2 -fno-asynchronous-unwind-tables -fno-exceptions -c -Wall -Wextra -O2 -I$NKRN_DIR/include -I$ROOT_DIR/drivers/nbdrv/include"
LDFLAGS="-T $LINKER_SCRIPT -nostdlib -pie -z max-page-size=0x1000 --no-dynamic-linker"

mkdir -p "$BUILD_DIR"

echo "[KERNEL] Compiling..."

$CC $CFLAGS "$CORE_DIR/kmain.c" -o "$BUILD_DIR/kernel.o"
$CC $CFLAGS "$CORE_DIR/idt_stub.S" -o "$BUILD_DIR/idt_stub.o"

echo "[KERNEL] Linking..."

ld $LDFLAGS "$BUILD_DIR/kernel.o" "$BUILD_DIR/idt_stub.o" -o "$BUILD_DIR/kernel.elf"

echo "[KERNEL] Converting to NKRN..."

if [ ! -f "$MKNKRN" ]; then
    echo "[KERNEL] Building mknkrn tool first..."
    (cd "$NKRN_DIR" && make)
fi

$MKNKRN "$BUILD_DIR/kernel.elf" "$OUTPUT"

echo "[KERNEL] Build complete: $BUILD_DIR/kernel.elf"


### ===== STEP 5: Deploy kernel to NXFS partition =====
echo -e "${BLUE}[5] Deploying kernel to NXFS partition...${NC}"

IMG="$ROOT_DIR/vm/nebulon.img"
NXFS_OFFSET=2002944
NXFS_TOOL="$ROOT_DIR/filesystems/nxfs/build/bin/nxfs_tool"

if [ -f "$IMG" ]; then
    if [ -f "$NXFS_TOOL" ]; then
        "$NXFS_TOOL" copy-in "$IMG" "$BUILD_DIR/kernel.elf" "/Nebulon/System32/nbkrnl.nkrn" "$NXFS_OFFSET"
        echo -e "${GREEN}  Kernel deployed to N:/Nebulon/System32/nbkrnl.nkrn${NC}"
    else
        echo -e "${YELLOW}  Warning: nxfs_tool not found, skipping deployment.${NC}"
    fi
else
    echo -e "${YELLOW}  Warning: $IMG not found, skipping deployment.${NC}"
fi
