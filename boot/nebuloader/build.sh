
#!/bin/bash
set -e

# ANSI Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

### ===== CONFIG =====
GNU_EFI_DIR=gnu-efi
BOOT_SRC=boot.c
BOOT_OBJ=boot.o
BOOT_SO=boot.so
BOOT_EFI=BOOTX64.EFI
IMG="../../vm/nebulon.img"
USB="/dev/sdb"

### ===== STEP 1: Compile bootloader =====
echo -e "${BLUE}[1] Compiling bootloader...${NC}"
gcc -I../nbt/include -I$GNU_EFI_DIR/inc -fpic -ffreestanding -fno-stack-protector -fno-stack-check -fshort-wchar -mno-red-zone -maccumulate-outgoing-args -mno-sse -mno-mmx -mno-sse2 -c $BOOT_SRC -o $BOOT_OBJ
gcc -I../nbt/include -I$GNU_EFI_DIR/inc -fpic -ffreestanding -fno-stack-protector -fno-stack-check -fshort-wchar -mno-red-zone -maccumulate-outgoing-args -mno-sse -mno-mmx -mno-sse2 -c nbt.c -o nbt.o

echo -e "${BLUE}[2] Linking bootloader...${NC}"
ld -shared -Bsymbolic -L$GNU_EFI_DIR/x86_64/lib -L$GNU_EFI_DIR/x86_64/gnuefi -T$GNU_EFI_DIR/gnuefi/elf_x86_64_efi.lds $GNU_EFI_DIR/x86_64/gnuefi/crt0-efi-x86_64.o $BOOT_OBJ nbt.o  ../nbt/build/lib/libnbt.a -o $BOOT_SO -lgnuefi -lefi

echo -e "${BLUE}[3] Converting bootloader to EFI...${NC}"
objcopy -j .text -j .sdata -j .data -j .rodata -j .dynamic -j .dynsym -j .rel -j .rela -j .rel.* -j .rela.* -j .reloc --output-target efi-app-x86_64 --subsystem=10 $BOOT_SO $BOOT_EFI
rm *.o *.so

### ===== STEP 4: Deploy bootloader =====
echo -e "${BLUE}[4] Deploying bootloader...${NC}"

# Local deployment
if [ -f "$IMG" ]; then
    LOOP_DEV=$(sudo losetup -Pf --show "$IMG")
    PARTITION="${LOOP_DEV}p1"
    mkdir -p ../build/mnt_efi
    sudo mount "$PARTITION" ../build/mnt_efi
    sudo cp -f $BOOT_EFI ../build/mnt_efi/EFI/BOOT/BOOTX64.EFI
    sudo umount ../build/mnt_efi
    sudo losetup -d "$LOOP_DEV"
    echo -e "${GREEN}  Local image updated.${NC}"
fi

