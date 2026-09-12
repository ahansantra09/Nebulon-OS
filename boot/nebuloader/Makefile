# ============================================================
# Nebulon Engineering Standard Build System
# Module Makefile
#
# Module:
# Nebuloader (bootloader) — Two-Stage Architecture
#
# Stage 1: BOOTX64.EFI (transferer)
#   Verifies nebuloader.efi signature, then loads it.
#   The transferer is the root of trust and is NOT signed.
#
# Stage 2: nebuloader.efi (full nebuloader)
#   NBT/NCFG/NBM boot logic, Ed25519 verification chain.
#   Signed by the build system after compilation.
#   Signature block appended to end of PE binary.
#
# Artifacts signed during build:
#   - nebuloader.efi  → in-place (appended sig block)
#   - nebulon.nbt     → in-place
#   - boot.ncfg       → in-place
#   - nbm/*.nbm       → in-place (including recovery)
#
# Output:
# build/
#
# Version:
# 3.0.0.1
# ============================================================


ROOT ?= /home/ahansantra09/Nebulon-OS

# Build mode: debug or release (default: release)
BUILD_MODE ?= release


MODULE_NAME := nebuloader


CC := gcc
OBJCOPY := objcopy
LD := ld


GNU_EFI_DIR := $(ROOT)/boot/gnu-efi

BUILD_DIR := $(ROOT)/boot/nebuloader/build
OBJ_DIR   := $(BUILD_DIR)/obj
BIN_DIR   := $(BUILD_DIR)/bin

SRC_DIR    := $(ROOT)/boot/nebuloader/core
WRAPPER_SRC := $(ROOT)/boot/nebuloader/src

NBT_INC    := $(ROOT)/boot/nbt/include
NBM_INC    := $(ROOT)/boot/nbm/include
NCFG_INC   := $(ROOT)/boot/ncfg/include
NVTX_INC   := $(ROOT)/log/include
NBA_INC    := $(ROOT)/boot/.nba/include
SECURITY_INC := $(ROOT)/boot/security
BOOT_ENC_INC := $(ROOT)/boot/encryption


CFLAGS := \
    -I$(NBT_INC) \
    -I$(NBM_INC) \
    -I$(NCFG_INC) \
    -I$(ROOT)/boot/nebuloader/include \
    -I$(NVTX_INC) \
    -I$(NBA_INC) \
    -I$(SECURITY_INC) \
    -I$(BOOT_ENC_INC) \
    -I$(GNU_EFI_DIR)/inc \
    -ffreestanding \
    -fshort-wchar \
    -mno-red-zone \
    -maccumulate-outgoing-args \
    -mno-sse \
    -mno-mmx \
    -mno-sse2 \
    -fno-stack-protector \
    -fno-stack-check \
    -fno-asynchronous-unwind-tables \
    -fno-unwind-tables \
    -fno-exceptions \
    -fno-plt \
    -fcf-protection=none \
    -fno-pie \
    -fpic \
    -Wall \
    -Wextra

ifeq ($(BUILD_MODE),debug)
  CFLAGS += -DNEBULON_DEBUG=1
  CFLAGS += -g -O0
else
  CFLAGS += -O2
endif


# ============================================================
# Source Files — Transferer (Stage 1)
# ============================================================

TRANSFERER_SRC := $(SRC_DIR)/transferer.c
TRANSFERER_OBJ := $(OBJ_DIR)/transferer.o

TRANSFERER_SEC_OBJ := $(OBJ_DIR)/t_ed25519.o \
                      $(OBJ_DIR)/t_sha256.o \
                      $(OBJ_DIR)/t_sha512.o \
                      $(OBJ_DIR)/t_neb_verify.o

TRANSFERER_ENC_OBJ := $(OBJ_DIR)/t_aes256.o \
                      $(OBJ_DIR)/t_gcm.o \
                      $(OBJ_DIR)/t_hkdf.o \
                      $(OBJ_DIR)/t_neb_enc_boot.o


# ============================================================
# Source Files — Nebuloader (Stage 2)
# ============================================================

NCFG_LOADER_SRC := $(ROOT)/boot/ncfg/src/ncfg_loader.c

IMG ?= $(ROOT)/vm/nebulon.img


BOOT_SRC     := $(SRC_DIR)/boot.c
NBT_WRAP_SRC := $(WRAPPER_SRC)/nbt.c
NBM_WRAP_SRC := $(WRAPPER_SRC)/nbm.c
NCFG_WRAP_SRC := $(WRAPPER_SRC)/ncfg.c
NVTX_WRAP_SRC := $(WRAPPER_SRC)/nvtx_wrapper.c
NBA_SRC      := $(WRAPPER_SRC)/nba.c
INFLATE_SRC  := $(WRAPPER_SRC)/inflate.c

BOOT_OBJ     := $(OBJ_DIR)/boot.o
NBT_OBJ      := $(OBJ_DIR)/nbt.o
NBM_OBJ      := $(OBJ_DIR)/nbm.o
NCFG_OBJ     := $(OBJ_DIR)/ncfg.o
NCFG_LDR_OBJ := $(OBJ_DIR)/ncfg_loader.o
NVTX_OBJ     := $(OBJ_DIR)/nvtx_wrapper.o
NBA_OBJ      := $(OBJ_DIR)/nba.o
INFLATE_OBJ  := $(OBJ_DIR)/inflate.o
SECURITY_OBJ := $(OBJ_DIR)/ed25519.o \
                $(OBJ_DIR)/sha256.o \
                $(OBJ_DIR)/sha512.o \
                $(OBJ_DIR)/neb_verify.o

ENC_OBJ := $(OBJ_DIR)/aes256.o \
           $(OBJ_DIR)/gcm.o \
           $(OBJ_DIR)/hkdf.o \
           $(OBJ_DIR)/neb_enc_boot.o


# ============================================================
# Signing
# ============================================================

SEC_DIR      := $(ROOT)/security
SEC_LIB      := $(SEC_DIR)/build/lib/libnebcrypto.a
NEB_SIGN     := $(SEC_DIR)/build/neb_sign
DEV_KEY      := $(ROOT)/security/keys/signing.priv.pem

NBT_FILE     := $(ROOT)/boot/nbt/nebulon.nbt
NCFG_FILE    := $(ROOT)/boot/ncfg/build/boot.ncfg
NBM_DIR      := $(ROOT)/boot/nbm/build/bin
NBM_RECOVERY := $(ROOT)/boot/nbm/build/bin/Recovery.nbm

# ============================================================
# Main Targets
# ============================================================


.PHONY: all clean rebuild deploy dirs scan-keys


all: dirs $(BUILD_DIR)/BOOTX64.EFI $(BUILD_DIR)/nebuloader.efi


dirs:
	mkdir -p $(OBJ_DIR)
	mkdir -p $(BIN_DIR)
	mkdir -p $(SEC_DIR)/build


# ============================================================
# Build neb_sign (host tool)
# ============================================================

$(NEB_SIGN): $(SEC_DIR)/tools/neb_sign_tool.c $(SEC_LIB)
	@echo "  HOSTCC  neb_sign"
	gcc -O2 -o $@ $(SEC_DIR)/tools/neb_sign_tool.c -I$(SEC_DIR)/include -L$(SEC_DIR)/build/lib -lnebcrypto -lssl -lcrypto


# ============================================================
# Build-time private key scan
# ============================================================

scan-keys:
	@echo "  SCAN    Checking for private keys in build artifacts..."
	@bash $(SEC_DIR)/scan_private_key.sh


# ============================================================
# Stage 1: Transferer (BOOTX64.EFI)
# ============================================================


$(TRANSFERER_OBJ): $(TRANSFERER_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/t_ed25519.o: $(ROOT)/security/ed25519.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/t_sha256.o: $(ROOT)/security/sha256.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/t_sha512.o: $(ROOT)/security/sha512.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/t_neb_verify.o: $(ROOT)/boot/security/neb_verify.c
	$(CC) $(CFLAGS) -c $< -o $@

# Transferer encryption objects
$(OBJ_DIR)/t_aes256.o: $(ROOT)/boot/encryption/aes256.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/t_gcm.o: $(ROOT)/boot/encryption/gcm.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/t_hkdf.o: $(ROOT)/boot/encryption/hkdf.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/t_neb_enc_boot.o: $(ROOT)/boot/encryption/neb_enc_boot.c
	$(CC) $(CFLAGS) -c $< -o $@


$(BUILD_DIR)/transferer.so: $(TRANSFERER_OBJ) $(TRANSFERER_SEC_OBJ) $(TRANSFERER_ENC_OBJ)
	$(LD) -shared -Bsymbolic \
		-L$(GNU_EFI_DIR)/x86_64/lib \
		-L$(GNU_EFI_DIR)/x86_64/gnuefi \
		-T$(GNU_EFI_DIR)/gnuefi/elf_x86_64_efi.lds \
		$(GNU_EFI_DIR)/x86_64/gnuefi/crt0-efi-x86_64.o \
		$(TRANSFERER_OBJ) $(TRANSFERER_SEC_OBJ) $(TRANSFERER_ENC_OBJ) \
		-o $@ -lgnuefi -lefi


$(BUILD_DIR)/BOOTX64.EFI: $(BUILD_DIR)/transferer.so
	$(OBJCOPY) \
		-j .text -j .sdata -j .data -j .data.* \
		-j .rodata -j .dynamic -j .dynsym \
		-j .rel -j .rela -j .rel.* -j .rela.* -j .reloc \
		--output-target efi-app-x86_64 \
		--subsystem=10 \
		$< $@


# ============================================================
# Stage 2: Nebuloader (nebuloader.efi)
# ============================================================


$(BOOT_OBJ): $(BOOT_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(NBT_OBJ): $(NBT_WRAP_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(NBM_OBJ): $(NBM_WRAP_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(NCFG_OBJ): $(NCFG_WRAP_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(NCFG_LDR_OBJ): $(NCFG_LOADER_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(NVTX_OBJ): $(NVTX_WRAP_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(NBA_OBJ): $(NBA_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(INFLATE_OBJ): $(INFLATE_SRC)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/ed25519.o: $(ROOT)/boot/security/ed25519.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/sha256.o: $(ROOT)/boot/security/sha256.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/sha512.o: $(ROOT)/boot/security/sha512.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_verify.o: $(ROOT)/boot/security/neb_verify.c
	$(CC) $(CFLAGS) -c $< -o $@

# Nebuloader encryption objects
$(OBJ_DIR)/aes256.o: $(ROOT)/boot/encryption/aes256.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/gcm.o: $(ROOT)/boot/encryption/gcm.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/hkdf.o: $(ROOT)/boot/encryption/hkdf.c
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_enc_boot.o: $(ROOT)/boot/encryption/neb_enc_boot.c
	$(CC) $(CFLAGS) -c $< -o $@


NVTX_LIB    := $(ROOT)/log/build/lib/libnvtx.a
NBT_LIB     := $(ROOT)/boot/nbt/build/lib/libnbt.a
NBM_LIB     := $(ROOT)/boot/nbm/build/lib/libnbm.a
NBA_LINK    := $(ROOT)/boot/.nba/build/lib/libnba.a


# ============================================================
# Link Nebuloader
# ============================================================


NEBULOADER_OBJS := $(BOOT_OBJ) $(NBT_OBJ) $(NBM_OBJ) $(NCFG_OBJ) \
                   $(NCFG_LDR_OBJ) $(NVTX_OBJ) $(NBA_OBJ) $(INFLATE_OBJ) \
                   $(SECURITY_OBJ) $(ENC_OBJ)

$(BUILD_DIR)/nebuloader.so: $(NEBULOADER_OBJS) $(NBT_LIB) $(NBM_LIB) $(NVTX_LIB) $(NBA_LINK)
	$(LD) -shared -Bsymbolic \
		-L$(GNU_EFI_DIR)/x86_64/lib \
		-L$(GNU_EFI_DIR)/x86_64/gnuefi \
		-T$(GNU_EFI_DIR)/gnuefi/elf_x86_64_efi.lds \
		$(GNU_EFI_DIR)/x86_64/gnuefi/crt0-efi-x86_64.o \
		$(NEBULOADER_OBJS) \
		$(NBT_LIB) $(NBM_LIB) $(NVTX_LIB) $(NBA_LINK) \
		-o $@ -lgnuefi -lefi


# ============================================================
# Signing — Sign all boot artifacts
# ============================================================

$(BUILD_DIR)/nebuloader.efi: $(BUILD_DIR)/nebuloader.so $(NEB_SIGN)
	$(OBJCOPY) \
		-j .text -j .sdata -j .data -j .data.* \
		-j .rodata -j .dynamic -j .dynsym \
		-j .rel -j .rela -j .rel.* -j .rela.* -j .reloc \
		--output-target efi-app-x86_64 \
		--subsystem=10 \
		$< $(BUILD_DIR)/nebuloader_unsigned.efi
	@echo "  SIGN    nebuloader.efi"
	$(NEB_SIGN) -key $(DEV_KEY) -in $(BUILD_DIR)/nebuloader_unsigned.efi -out $@ -raw -verify -secver 1
	@rm -f $(BUILD_DIR)/nebuloader_unsigned.efi


# ============================================================
# Deploy — Local disk image
# ============================================================


deploy: all scan-keys
	@if [ ! -f "$(IMG)" ]; then \
		echo "No VM image found at $(IMG), skipping deploy."; \
		exit 0; \
	fi
	@echo "Deploying to $(IMG)..."
	@# Find existing loop with partitions, or create new one
	LOOP_DEV=$$(sudo losetup -j "$(IMG)" | grep -m1 "p1:" | cut -d: -f1); \
	if [ -z "$$LOOP_DEV" ]; then \
		LOOP_DEV=$$(sudo losetup -fP --show "$(IMG)"); \
		sleep 1; \
	fi; \
	echo "Using loop: $${LOOP_DEV}"; \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	MNT=$(ROOT)/boot/build/mnt_efi; \
	sudo mkdir -p "$$MNT/EFI/BOOT"; \
	sudo cp -f $(BUILD_DIR)/BOOTX64.EFI "$$MNT/EFI/BOOT/BOOTX64.EFI"; \
	echo "Deployed: EFI/BOOT/BOOTX64.EFI"; \
	sudo mkdir -p "$$MNT/EFI/NEBULON/log"; \
	sudo cp -f $(BUILD_DIR)/nebuloader.efi "$$MNT/EFI/NEBULON/nebuloader.efi"; \
	echo "Deployed: EFI/NEBULON/nebuloader.efi"; \
	sudo cp -f $(NBT_FILE) "$$MNT/EFI/NEBULON/nebulon.nbt"; \
	echo "Deployed: EFI/NEBULON/nebulon.nbt"; \
	if [ -d "$(NBM_DIR)" ]; then \
		for f in $(NBM_DIR)/*.nbm; do \
			sudo cp -f "$$f" "$$MNT/EFI/NEBULON/" 2>/dev/null; \
		done; \
		echo "Deployed: NBM modules"; \
	fi; \
	sudo mkdir -p "$$MNT/EFI/NEBULON/Configuration"; \
	sync; \
	sudo umount "$$MNT"


# ============================================================
# Clean
# ============================================================


clean:
	rm -rf $(BUILD_DIR)
	rm -f $(NEB_SIGN)


# ============================================================
# Full Rebuild
# ============================================================


rebuild:
	$(MAKE) clean
	$(MAKE) all
