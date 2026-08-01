set -e
GNU_EFI_DIR=../gnu-efi

# Compile the NBM module with proper UEFI flags
gcc \
        -ffreestanding \
        -fno-stack-protector -fshort-wchar \
        -nostdlib \
        -mno-red-zone \
        -mno-mmx -mno-sse -mno-sse2 \
        -maccumulate-outgoing-args \
        -fno-asynchronous-unwind-tables \
        -fno-unwind-tables \
        -fno-exceptions \
        -fno-plt \
        -fcf-protection=none \
        -fno-pie \
        -fpic \
        -Iinclude -I../gnu-efi/inc \
        -c Nebulon_OS.c \
        -o Nebulon_OS.o

# Compile the ABI wrapper
gcc \
        -ffreestanding \
        -fno-stack-protector \
        -nostdlib \
        -mno-red-zone \
        -c uefi_wrap.S \
        -o uefi_wrap.o

# Link into a single ELF with nbm_main as entry point
ld -Ttext=0x100000 -e nbm_main Nebulon_OS.o uefi_wrap.o -o test.elf

# Build the NBM module
./build/bin/mknbm test.elf Nebulon_OS.nbm

# Deploy to disk image
LOOP_DEV=$(sudo losetup -Pf --show "../../vm/nebulon.img")
PARTITION="${LOOP_DEV}p1"
mkdir -p ../build/mnt_efi
sudo mount "$PARTITION" ../build/mnt_efi
sudo cp -f Nebulon_OS.nbm ../build/mnt_efi/EFI/NEBULON/manifest/Nebulon_OS.nbm
sync
sudo umount ../build/mnt_efi
sudo losetup -d "$LOOP_DEV"
echo "NBM module built and deployed."
