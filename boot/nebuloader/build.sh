
#!/bin/bash
set -e

# ANSI Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

### ===== CONFIG =====
GNU_EFI_DIR=../gnu-efi
BUILD_DIR=build
BOOT_SRC=core/boot.c
NBT_SRC=src/nbt.c
NBM_SRC=src/nbm.c
BOOT_EFI=BOOTX64.EFI
IMG="../../vm/nebulon.img"
USB="/dev/sdb"

mkdir -p "$BUILD_DIR"

### ===== STEP 1: Compile bootloader =====
echo -e "${BLUE}[1] Compiling bootloader...${NC}"
COMMON_FLAGS="
-Iinclude
-I../nbt/include
-I../nbm/include
-I$GNU_EFI_DIR/inc
-ffreestanding
-fshort-wchar
-mno-red-zone
-maccumulate-outgoing-args
-mno-sse
-mno-mmx
-mno-sse2
-fno-stack-protector
-fno-stack-check
-fno-asynchronous-unwind-tables
-fno-unwind-tables
-fno-exceptions
-fno-plt
-fcf-protection=none
-fno-pie
-fpic
-Wall
-Wextra
"

gcc $COMMON_FLAGS -c $BOOT_SRC -o $BUILD_DIR/boot.o
gcc $COMMON_FLAGS -c $NBT_SRC -o $BUILD_DIR/nbt.o
gcc $COMMON_FLAGS -c $NBM_SRC -o $BUILD_DIR/nbm.o

### ===== STEP 2: Link bootloader =====
echo -e "${BLUE}[2] Linking bootloader...${NC}"
ld -shared -Bsymbolic -L$GNU_EFI_DIR/x86_64/lib -L$GNU_EFI_DIR/x86_64/gnuefi -T$GNU_EFI_DIR/gnuefi/elf_x86_64_efi.lds $GNU_EFI_DIR/x86_64/gnuefi/crt0-efi-x86_64.o $BUILD_DIR/boot.o \
	$BUILD_DIR/nbt.o $BUILD_DIR/nbm.o ../nbt/build/lib/libnbt.a ../nbm/build/lib/libnbm.a -o $BUILD_DIR/boot.so -lgnuefi -lefi

### ===== STEP 3: Convert to EFI =====
echo -e "${BLUE}[3] Converting bootloader to EFI...${NC}"
objcopy -j .text -j .sdata -j .data -j .rodata -j .dynamic -j .dynsym -j .rel -j .rela -j .rel.* -j .rela.* -j .reloc --output-target efi-app-x86_64 --subsystem=10 $BUILD_DIR/boot.so $BUILD_DIR/$BOOT_EFI

### ===== STEP 4: Deploy bootloader =====
echo -e "${BLUE}[4] Deploying bootloader...${NC}"

# Local deployment
if [ -f "$IMG" ]; then
    LOOP_DEV=$(sudo losetup -Pf --show "$IMG")
    PARTITION="${LOOP_DEV}p1"
    mkdir -p ../build/mnt_efi
    sudo mount "$PARTITION" ../build/mnt_efi
    sudo cp -f $BUILD_DIR/$BOOT_EFI ../build/mnt_efi/EFI/BOOT/BOOTX64.EFI
    sync
    sudo umount ../build/mnt_efi
    sudo losetup -d "$LOOP_DEV"
    echo -e "${GREEN}  Local image updated.${NC}"
fi

rm -f $BUILD_DIR/*.o $BUILD_DIR/*.so
