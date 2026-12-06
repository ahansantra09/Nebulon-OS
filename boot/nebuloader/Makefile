# ============================================================
# Nebulon Engineering Standard Build System
# Module Makefile
#
# Module:
# Nebuloader (bootloader) — Two-Stage Architecture
#
# Stage 1: BOOTX64.EFI (transferer)
#   Decrypts and verifies nebuloader.efi, then loads it.
#   The transferer is unsigned; firmware Secure Boot must authenticate it.
#   Nebulon Secure Boot key enrollment is not implemented yet.
#
# Stage 2: nebuloader.efi (full nebuloader)
#   NBT/NCFG/NBM boot logic, Ed25519 verification chain.
#   Signed by the build system after compilation.
#   Signature block appended to end of PE binary.
#
# Stage 2 is signed and AES-256-GCM encrypted by the host-only
# `efi-pack` target before it is deployed to the EFI System Partition.
#
# Output:
# build/
#
# Version:
# 3.0.0.1
# ============================================================


# Repository root, derived from this Makefile location so the build
# works from any checkout path.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)

# Build mode: debug or release (default: release)
BUILD_MODE ?= release


# The libnbmcrypto rule below is defined before `all:` so that the
# shared archive exists ahead of every link step. That would
# otherwise make it make's implicit default goal, so pin `all`.
.DEFAULT_GOAL := all


MODULE_NAME := nebuloader


CC := gcc
OBJCOPY := objcopy
LD := ld


GNU_EFI_DIR := $(ROOT)/boot/gnu-efi

BUILD_DIR := $(ROOT)/boot/nebuloader/build
OBJ_DIR   := $(BUILD_DIR)/obj
BIN_DIR   := $(BUILD_DIR)/bin

# Host-only packer for the encrypted, signed Stage-2 EFI payload.
HOST_COMMON := $(ROOT)/boot/nbm/tools/common
EFI_PACK_BIN := $(BIN_DIR)/efi-pack
EFI_PACK_SOURCES := \
    $(ROOT)/boot/nebuloader/tools/efi_pack.c \
    $(HOST_COMMON)/src/security/neb_sign.c \
    $(HOST_COMMON)/src/security/pemkey.c \
    $(HOST_COMMON)/src/host/hostfile.c \
    $(HOST_COMMON)/src/host/keyfile.c \
    $(HOST_COMMON)/src/encryption/neb_encryption.c

SRC_DIR    := $(ROOT)/boot/nebuloader/core
WRAPPER_SRC := $(ROOT)/boot/nebuloader/src
INSTALL_TOOLS := $(ROOT)/tools
INSTALL_TESTS := $(ROOT)/tests

NBT_INC    := $(ROOT)/boot/nbt/include
NBM_INC    := $(ROOT)/boot/nbm/include
NCFG_INC   := $(ROOT)/boot/ncfg/include
NVTX_INC   := $(ROOT)/log/include
NBA_INC    := $(ROOT)/boot/nba/include
SECURITY_INC := $(ROOT)/security/crypto/verification/include
BOOT_ENC_INC := $(ROOT)/security/crypto/encryption/include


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
    -fvisibility=default \
    -Wall \
    -Wextra \
    -MMD \
    -MP

ifeq ($(BUILD_MODE),debug)
  CFLAGS += -DNEBULON_DEBUG=1
  CFLAGS += -g -O0
else
  CFLAGS += -O0
endif


# ============================================================
# Source Files — Transferer (Stage 1)
# ============================================================

TRANSFERER_SRC := $(SRC_DIR)/transferer.c
TRANSFERER_OBJ := $(OBJ_DIR)/transferer.o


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
TPM_OBJ      := $(OBJ_DIR)/tpm.o
TPM_SRC      := $(SRC_DIR)/tpm.c
NCFG_OBJ     := $(OBJ_DIR)/ncfg.o
NCFG_LDR_OBJ := $(OBJ_DIR)/ncfg_loader.o
NVTX_OBJ     := $(OBJ_DIR)/nvtx_wrapper.o
NBA_OBJ      := $(OBJ_DIR)/nba.o
INFLATE_OBJ  := $(OBJ_DIR)/inflate.o


# ============================================================
# Shared crypto — libnbmcrypto.a
# ============================================================
#
# All boot-time crypto (ed25519, sha256/512, neb_verify, aes256,
# gcm, hkdf, neb_enc_boot) now lives under boot/nbm/ and is
# compiled once into libnbmcrypto.a by boot/nbm's Makefile.
#
# This replaces four things this Makefile used to do: compile a
# private t_*.o copy for the transferer, compile a second private
# copy for stage 2, and (indirectly) make boot/nbm borrow objects
# back out of this build directory for Recovery.elf. One archive,
# one build rule, no duplicate symbols.

CRYPTO_SRC_DIR := $(ROOT)/boot/nbm
SECURITY_SRC_DIR := $(ROOT)/security/crypto
CRYPTO_LIB     := $(CRYPTO_SRC_DIR)/build/lib/libnbmcrypto.a

CRYPTO_DEPS := \
$(wildcard $(SECURITY_SRC_DIR)/verification/src/*.c) \
$(wildcard $(SECURITY_SRC_DIR)/verification/src/*.h) \
$(wildcard $(SECURITY_SRC_DIR)/verification/include/*.h) \
$(wildcard $(SECURITY_SRC_DIR)/encryption/src/*.c) \
$(wildcard $(SECURITY_SRC_DIR)/encryption/include/*.h) \
$(CRYPTO_SRC_DIR)/Makefile

# Recurse only when a crypto source/header actually changes; the
# sub-make then applies its own fine-grained dependency tracking.
$(CRYPTO_LIB): $(CRYPTO_DEPS)
	$(MAKE) -C $(CRYPTO_SRC_DIR) libnbmcrypto


# ============================================================
# Signing
# ============================================================
#
# Host-side signing tooling and the build-time key scan moved into
# the NBM folder along with everything else cryptographic.

SEC_DIR      := $(ROOT)/security/key-management

NBT_FILE     := $(ROOT)/boot/nbt/nebulon.nbt
NCFG_FILE    := $(ROOT)/boot/ncfg/build/boot.ncfg
NBM_DIR      := $(ROOT)/boot/nbm/build/bin
NBM_RECOVERY := $(ROOT)/boot/nbm/build/bin/Recovery.nbm

# ============================================================
# Main Targets
# ============================================================


.PHONY: all clean rebuild deploy dirs scan-keys efi-pack


all: dirs $(BUILD_DIR)/BOOTX64.EFI $(BUILD_DIR)/nebuloader.efi


dirs:
	mkdir -p $(OBJ_DIR)
	mkdir -p $(BIN_DIR)


efi-pack: $(EFI_PACK_BIN)

$(EFI_PACK_BIN): $(EFI_PACK_SOURCES)
	mkdir -p $(dir $@)
	$(CC) -D_GNU_SOURCE -std=c17 -Wall -Wextra -Werror -O2 \
		-I$(HOST_COMMON)/include/security \
		-I$(HOST_COMMON)/include/encryption \
		-I$(HOST_COMMON)/include/host \
		-o $@ $(EFI_PACK_SOURCES) -lcrypto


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


$(BUILD_DIR)/transferer.so: $(TRANSFERER_OBJ) $(TPM_OBJ) $(CRYPTO_LIB)
	$(LD) -shared -Bsymbolic \
		-L$(GNU_EFI_DIR)/x86_64/lib \
		-L$(GNU_EFI_DIR)/x86_64/gnuefi \
		-T$(GNU_EFI_DIR)/gnuefi/elf_x86_64_efi.lds \
		$(GNU_EFI_DIR)/x86_64/gnuefi/crt0-efi-x86_64.o \
		$(TRANSFERER_OBJ) $(TPM_OBJ) $(CRYPTO_LIB) \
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

$(TPM_OBJ): $(TPM_SRC) $(ROOT)/boot/nebuloader/include/neb_tpm.h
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


# Build the NVTX runtime with the same freestanding x86_64/UEFI
# constraints as Nebuloader. The host-oriented log/Makefile enables
# the SysV red zone and normal SIMD defaults, which are not suitable
# for this UEFI execution environment.
NVTX_SRC    := $(ROOT)/log/src/nvtx.c
NVTX_RUNTIME_OBJ := $(OBJ_DIR)/nvtx_runtime.o
NVTX_LIB    := $(BUILD_DIR)/lib/libnvtx_uefi.a
NBT_LIB     := $(ROOT)/boot/nbt/build/lib/libnbt.a
NBM_LIB     := $(ROOT)/boot/nbm/build/lib/libnbm.a
NBA_LINK    := $(ROOT)/boot/nba/build/lib/libnba.a

$(NVTX_RUNTIME_OBJ): $(NVTX_SRC) $(ROOT)/log/include/nvtx.h $(ROOT)/log/include/nvtx_format.h
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -std=gnu99 -I$(ROOT)/log/include -c $< -o $@

$(NVTX_LIB): $(NVTX_RUNTIME_OBJ)
	mkdir -p $(dir $@)
	ar rcs $@ $(NVTX_RUNTIME_OBJ)


# ============================================================
# Link Nebuloader
# ============================================================


NEBULOADER_OBJS := $(BOOT_OBJ) $(NBT_OBJ) $(NBM_OBJ) $(TPM_OBJ) $(NCFG_OBJ) \
                   $(NCFG_LDR_OBJ) $(NVTX_OBJ) $(NBA_OBJ) $(INFLATE_OBJ)

# $(CRYPTO_LIB) is listed last on purpose: libnbm.a references the
# ed25519/SHA symbols, so an archive providing them must be scanned
# after libnbm.a or those members will not be pulled in.
$(BUILD_DIR)/nebuloader.so: $(NEBULOADER_OBJS) $(NBT_LIB) $(NBM_LIB) $(NVTX_LIB) $(NBA_LINK) $(CRYPTO_LIB)
	$(LD) -shared -Bsymbolic \
		-L$(GNU_EFI_DIR)/x86_64/lib \
		-L$(GNU_EFI_DIR)/x86_64/gnuefi \
		-T$(GNU_EFI_DIR)/gnuefi/elf_x86_64_efi.lds \
		$(GNU_EFI_DIR)/x86_64/gnuefi/crt0-efi-x86_64.o \
		$(NEBULOADER_OBJS) \
		$(NBT_LIB) $(NBM_LIB) $(NVTX_LIB) $(NBA_LINK) \
		$(CRYPTO_LIB) \
		-o $@ -lgnuefi -lefi


# ============================================================
# Signing — Sign all boot artifacts
# ============================================================

$(BUILD_DIR)/nebuloader.efi: $(BUILD_DIR)/nebuloader.so
	$(OBJCOPY) \
		-j .text -j .sdata -j .data -j .data.* \
		-j .rodata -j .dynamic -j .dynsym \
		-j .rel -j .rela -j .rel.* -j .rela.* -j .reloc \
		--output-target efi-app-x86_64 \
		--subsystem=10 \
		$< $@
	@echo "  Built: nebuloader.efi (sign via: make -C boot/nbm sign)"


# ============================================================
# Deploy — Local disk image
# ============================================================


deploy: all scan-keys efi-pack
	@set -euo pipefail; \
	: "$$${AUTHENTICODE_SIGNED_STAGE2:?Set AUTHENTICODE_SIGNED_STAGE2 to the Authenticode-signed Stage-2 PE image}"; \
	: "$$${STAGE2_SIGNING_KEY:?Set STAGE2_SIGNING_KEY to the dedicated Nebuloader Ed25519 private key}"; \
	: "$$${STAGE2_ENCRYPTION_KEY:?Set STAGE2_ENCRYPTION_KEY to the development encryption key file}"; \
	if [ ! -f "$(IMG)" ]; then echo "Error: disk image not found: $(IMG)"; exit 1; fi; \
	for f in "$$AUTHENTICODE_SIGNED_STAGE2" "$$STAGE2_SIGNING_KEY" "$$STAGE2_ENCRYPTION_KEY" "$(NBT_FILE)"; do \
	  if [ ! -s "$$f" ]; then echo "Error: required deployment input missing or empty: $$f"; exit 1; fi; \
	done; \
	if [ "$$STAGE2_SIGNING_KEY" = "$(SEC_DIR)/security/nbm/keys/signing.priv.pem" ]; then \
	  echo "Error: Stage-2 must use its dedicated signing identity, not the NBM key."; exit 1; \
	fi; \
	TMP_DIR=$$(mktemp -d); LOOP_DEV=""; MNT="$(ROOT)/boot/build/mnt_efi"; MOUNTED=0; \
	cleanup() { if [ "$$MOUNTED" -eq 1 ]; then sudo umount "$$MNT" || true; fi; if [ -n "$$LOOP_DEV" ]; then sudo losetup -d "$$LOOP_DEV" || true; fi; rm -rf "$$TMP_DIR"; }; \
	trap cleanup EXIT; \
	"$(EFI_PACK_BIN)" "$$AUTHENTICODE_SIGNED_STAGE2" "$$TMP_DIR/nebuloader.efi" "$$STAGE2_SIGNING_KEY" "$$STAGE2_ENCRYPTION_KEY"; \
	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); mkdir -p "$$MNT"; \
	sudo mount "$$LOOP_DEV"p1 "$$MNT"; MOUNTED=1; \
	sudo mkdir -p "$$MNT/EFI/BOOT" "$$MNT/EFI/NEBULON/log"; \
	sudo install -m 0644 "$(BUILD_DIR)/BOOTX64.EFI" "$$MNT/EFI/BOOT/BOOTX64.EFI"; \
	sudo install -m 0644 "$$TMP_DIR/nebuloader.efi" "$$MNT/EFI/NEBULON/nebuloader.efi"; \
	sudo install -m 0644 "$(NBT_FILE)" "$$MNT/EFI/NEBULON/nebulon.nbt"; \
	sudo mkdir -p "$$MNT/EFI/NEBULON/manifest" "$$MNT/EFI/NEBULON/Configuration"; \
	sync; sudo umount "$$MNT"; MOUNTED=0; sudo losetup -d "$$LOOP_DEV"; LOOP_DEV=""; \
	echo "Encrypted Stage-2 deployment complete. Stage-2 signing identity is separate from NBM.";


# ============================================================
# Clean
# ============================================================


clean:
	rm -rf $(BUILD_DIR)

install: all
	@echo "Installing nebuloader tools..."
	mkdir -p $(INSTALL_TOOLS)/EFI/BOOT
	cp $(BUILD_DIR)/BOOTX64.EFI $(INSTALL_TOOLS)/EFI/BOOT/BOOTX64.EFI
	@echo "BOOTX64.EFI installed."

rebuild:
	$(MAKE) clean
	$(MAKE) all


# Track header dependencies for every UEFI and wrapper object. This prevents
# incremental builds from silently retaining objects compiled against old ABIs.
-include $(TRANSFERER_OBJ:.o=.d) $(NEBULOADER_OBJS:.o=.d) \
         $(NCFG_LDR_OBJ:.o=.d) $(NVTX_RUNTIME_OBJ:.o=.d)
