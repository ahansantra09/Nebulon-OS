#!/bin/bash
# ============================================================
# NRM (Nebulon Relocatable Module) - Build Script
# ============================================================
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SRC_DIR="$SCRIPT_DIR/src"
INC_DIR="$SCRIPT_DIR/include"
TOOL_DIR="$SCRIPT_DIR/tools/mknrm"
BUILD_DIR="$SCRIPT_DIR/build"
OBJ_DIR="$BUILD_DIR/obj"
LIB_DIR="$BUILD_DIR/lib"
BIN_DIR="$BUILD_DIR/bin"

LIB_SOURCES=$(find "$SRC_DIR" -name "*.c" 2>/dev/null)
TOOL_SOURCES=$(find "$TOOL_DIR" -name "*.c" 2>/dev/null)

# Library flags (for EFI/kernel freestanding use)
LIB_CFLAGS="-ffreestanding -fshort-wchar -fpic -fno-stack-protector -fno-stack-check -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -std=c17 -Wall -Wextra -I$INC_DIR"

# Host tool flags
TOOL_CFLAGS="-std=c17 -Wall -Wextra -I$INC_DIR -I$TOOL_DIR -O2"

echo "=== Building NRM (Nebulon Relocatable Module) ==="

# Clean previous build
rm -rf "$OBJ_DIR" "$LIB_DIR" "$BIN_DIR"

# Create output directories
mkdir -p "$OBJ_DIR/src" "$OBJ_DIR/tools/mknrm" "$LIB_DIR" "$BIN_DIR"

# ---- Build library (libnrm.a) ----
echo "[LIB] Compiling sources..."
for src in $LIB_SOURCES; do
    name=$(basename "$src" .c)
    echo "  CC  $name.c"
    gcc $LIB_CFLAGS -c "$src" -o "$OBJ_DIR/src/$name.o"
done

echo "[LIB] Creating static library..."
ar rcs "$LIB_DIR/libnrm.a" "$OBJ_DIR/src/"*.o
echo "[LIB] $LIB_DIR/libnrm.a"

# ---- Build host tool (mknrm) ----
echo "[TOOL] Compiling mknrm..."
for src in $TOOL_SOURCES; do
    name=$(basename "$src" .c)
    echo "  CC  $name.c"
    gcc $TOOL_CFLAGS -c "$src" -o "$OBJ_DIR/tools/mknrm/$name.o"
done

echo "[TOOL] Linking mknrm..."
gcc $TOOL_CFLAGS -o "$BIN_DIR/mknrm" "$OBJ_DIR/tools/mknrm/"*.o
echo "[TOOL] $BIN_DIR/mknrm"

echo ""
echo "=== NRM build complete ==="
echo "  Library:  $LIB_DIR/libnrm.a"
echo "  Tool:     $BIN_DIR/mknrm"
