# ============================================================
# Nebulon Engineering Standard Build System
# Module Makefile
#
# Module:
# Nebuloader (bootloader) — Two-Stage Architecture
#
# Stage 1: BOOTX64.EFI (transferer)
#   Decrypts and verifies nebuloader.efi, then loads it.
#   The transferer is unsigned by Nebulon and must be Authenticode-signed
#   for firmware Secure Boot. CI uses an ephemeral enrolled test certificate;
#   consumer firmware enrollment is a release provisioning requirement.
#
# Stage 2: nebuloader.efi (full nebuloader)
#   NBT/NCFG/NBM boot logic, Ed25519 verification chain.
#   Signed by the build system after compilation.
#   Signature block appended to end of PE binary.
#
# Stage 2 is processed by the universal host-side `nebuloader` tool using
# three separate commands: sign, encrypt, then package. The shared NBDE
# container implementation is owned by crypto/encryption/.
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


# The libnebcrypto rule below is defined before `all:` so that the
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

# Universal host utility for Nebuloader-specific Stage-2 operations.
HOST_COMMON := $(ROOT)/crypto/security/host
NEBULOADER_TOOL := $(BIN_DIR)/nebuloader
NEBULOADER_TOOL_SRC := $(ROOT)/boot/nebuloader/tools/nebuloader.c
NEBULOADER_TOOL_SOURCES := \
    $(NEBULOADER_TOOL_SRC) \
    $(HOST_COMMON)/src/security/neb_sign.c \
    $(HOST_COMMON)/src/security/pemkey.c \
    $(HOST_COMMON)/src/host/hostfile.c \
    $(HOST_COMMON)/src/host/keyfile.c \
    $(ROOT)/crypto/encryption/host/src/encryption/neb_encryption.c \
    $(ROOT)/crypto/encryption/host/src/encryption/nbde_host.c

SRC_DIR    := $(ROOT)/boot/nebuloader/core
WRAPPER_SRC := $(ROOT)/boot/nebuloader/src
INSTALL_TOOLS := $(ROOT)/tools
INSTALL_TESTS := $(ROOT)/tests

NBT_INC    := $(ROOT)/boot/nbt/include
NBM_INC    := $(ROOT)/boot/nbm/include
NCFG_INC   := $(ROOT)/boot/ncfg/include
NVTX_INC   := $(ROOT)/log/include
SECURITY_INC := $(ROOT)/boot/crypto/verification/include
BOOT_ENC_INC := $(ROOT)/boot/crypto/encryption/include


CFLAGS := \
    -I$(NBT_INC) \
    -I$(NBM_INC) \
    -I$(NCFG_INC) \
    -I$(ROOT)/boot/nebuloader/include \
    -I$(ROOT)/boot/nba/include \
    -I$(ROOT)/boot/nba/uefi/include \
    -I$(NVTX_INC) \
    -I$(ROOT)/crypto/verification/include \
    -I$(ROOT)/crypto/encryption/include \
    -I$(SECURITY_INC) \
    -I$(BOOT_ENC_INC) \
    -I$(GNU_EFI_DIR)/inc \
    -DGNU_EFI_USE_MS_ABI \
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
  CFLAGS += -g -O1
else
  CFLAGS += -O1
endif

# NBA playback/decoder objects retain the conservative optimization level.
NBA_CFLAGS := $(CFLAGS)


# ============================================================
# Source Files — Transferer (Stage 1)
# ============================================================

TRANSFERER_SRC := $(SRC_DIR)/transferer.c
TRANSFERER_OBJ := $(OBJ_DIR)/transferer.o

# Stage-1 NBA renderer and freestanding decoder objects.
NBA_SRC_DIR := $(ROOT)/boot/nba/src
NBA_UEFI_SRC := $(ROOT)/boot/nba/uefi/src/nba_display.c
NBA_DISPLAY_OBJ := $(OBJ_DIR)/nba_display.o
NBA_DECODER_SRC := $(NBA_SRC_DIR)/nba_decode.c $(NBA_SRC_DIR)/nba_deflate.c \
                   $(NBA_SRC_DIR)/nba_validate.c $(NBA_SRC_DIR)/nba_error.c \
                   $(NBA_SRC_DIR)/nba_blake2s.c $(NBA_SRC_DIR)/nba_blake2b.c $(NBA_SRC_DIR)/nba_manifest.c
NBA_DECODER_OBJ := $(patsubst $(NBA_SRC_DIR)/%.c,$(OBJ_DIR)/nba/%.o,$(NBA_DECODER_SRC))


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

BOOT_OBJ     := $(OBJ_DIR)/boot.o
NBT_OBJ      := $(OBJ_DIR)/nbt.o
NBM_OBJ      := $(OBJ_DIR)/nbm.o
TPM_OBJ      := $(OBJ_DIR)/tpm.o
TPM_SRC      := $(SRC_DIR)/tpm.c
NCFG_OBJ     := $(OBJ_DIR)/ncfg.o
NCFG_LDR_OBJ := $(OBJ_DIR)/ncfg_loader.o
NVTX_OBJ     := $(OBJ_DIR)/nvtx_wrapper.o


# ============================================================
# Shared crypto — libnebcrypto.a
# ============================================================
#
# Shared freestanding primitives (Ed25519, SHA-256/512, AES-256, GCM and HKDF)
# are owned by crypto/ and built into libnebcrypto.a. Boot-only trust policy
# and NBEN integration live in boot/crypto/ and build libnebbootsec.a.
#
# This replaces four things this Makefile used to do: compile a
# private t_*.o copy for the transferer, compile a second private
# copy for stage 2, and (indirectly) make boot/nbm borrow objects
# back out of this build directory for Recovery.elf. One archive,
# one build rule, no duplicate symbols.

CRYPTO_SRC_DIR := $(ROOT)/crypto
SECURITY_SRC_DIR := $(ROOT)/boot/crypto
CRYPTO_LIB     := $(CRYPTO_SRC_DIR)/build/lib/libnebcrypto.a
BOOTSEC_SRC_DIR := $(ROOT)/boot/crypto
BOOTSEC_LIB := $(BOOTSEC_SRC_DIR)/build/lib/libnebbootsec.a
BOOTSEC_DEPS := $(wildcard $(BOOTSEC_SRC_DIR)/verification/src/*.c) $(wildcard $(BOOTSEC_SRC_DIR)/verification/src/*.h) $(wildcard $(BOOTSEC_SRC_DIR)/verification/include/*.h) $(wildcard $(BOOTSEC_SRC_DIR)/encryption/src/*.c) $(wildcard $(BOOTSEC_SRC_DIR)/encryption/src/*.h) $(wildcard $(BOOTSEC_SRC_DIR)/encryption/include/*.h) $(BOOTSEC_SRC_DIR)/Makefile
$(BOOTSEC_LIB): $(BOOTSEC_DEPS) $(CRYPTO_LIB)
	$(MAKE) -C $(BOOTSEC_SRC_DIR) all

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
	$(MAKE) -C $(CRYPTO_SRC_DIR) all


# ============================================================
# Signing
# ============================================================
#
# Key material remains centralized under crypto/key-management.
# This module owns only its Stage-2 host command and boot runtime.

SEC_DIR      := $(ROOT)/crypto/key-management

NBT_FILE     := $(ROOT)/boot/nbt/nebulon.nbt
NCFG_FILE    := $(ROOT)/boot/ncfg/build/boot.ncfg
NBM_DIR      := $(ROOT)/boot/nbm/build/bin
NBM_RECOVERY := $(ROOT)/boot/nbm/build/bin/Recovery.nbm

# ============================================================
# Main Targets
# ============================================================


.PHONY: all clean dirs scan-keys list

all: dirs libs tools $(BUILD_DIR)/BOOTX64.EFI $(BUILD_DIR)/nebuloader.efi

dirs:
	mkdir -p $(OBJ_DIR)
	mkdir -p $(BIN_DIR)


$(NEBULOADER_TOOL): $(NEBULOADER_TOOL_SOURCES) $(CRYPTO_LIB)
	mkdir -p $(dir $@)
	$(CC) -D_GNU_SOURCE -std=c17 -Wall -Wextra -Werror -O1 \
		-I$(HOST_COMMON)/include/security \
		-I$(ROOT)/crypto/encryption/host/include/encryption \
		-I$(ROOT)/crypto/encryption/include \
		-I$(HOST_COMMON)/include/host \
		-o $@ $(NEBULOADER_TOOL_SOURCES) $(CRYPTO_LIB) -lcrypto

list:
	@printf '%s\n' 'UEFI: $(BUILD_DIR)/BOOTX64.EFI $(BUILD_DIR)/nebuloader.efi' 'Host tool: $(NEBULOADER_TOOL)' 'Host commands: nebuloader sign, encrypt, package'


# ============================================================
# Build-time private key scan
# ============================================================

scan-keys:
	@echo "  SCAN    Checking for private keys in build artifacts..."
	@bash $(SEC_DIR)/scan_private_key.sh


# ============================================================
# Stage 1: Transferer (BOOTX64.EFI)
# ============================================================


$(TRANSFERER_OBJ): $(TRANSFERER_SRC) $(ROOT)/boot/nebuloader/include/neb_firmware_policy.h $(ROOT)/boot/nba/uefi/include/nba_display.h
	$(CC) $(CFLAGS) -c $< -o $@

$(NBA_DISPLAY_OBJ): $(NBA_UEFI_SRC) $(ROOT)/boot/nba/include/nba.h $(ROOT)/boot/nba/include/nba_manifest.h $(ROOT)/boot/nba/include/nba_blake2s.h $(ROOT)/boot/nba/include/nba_blake2b.h $(ROOT)/boot/nba/uefi/include/nba_display.h
	$(CC) $(NBA_CFLAGS) -I$(ROOT)/boot/crypto/verification/include -c $< -o $@

$(OBJ_DIR)/nba/%.o: $(NBA_SRC_DIR)/%.c $(ROOT)/boot/nba/include/nba.h $(ROOT)/boot/nba/include/nba_manifest.h $(ROOT)/boot/nba/include/nba_blake2s.h $(ROOT)/boot/nba/include/nba_blake2b.h
	mkdir -p $(dir $@)
	$(CC) $(NBA_CFLAGS) -I$(ROOT)/boot/nba/include -c $< -o $@

# BLAKE2s uses SSE2 to evaluate four independent G lanes in parallel.
# SSE2 is mandatory on x86-64; all other NBA UEFI objects retain the
# conservative no-SIMD flags. Keep optimization at -O1.
$(OBJ_DIR)/nba/nba_blake2s.o: $(NBA_SRC_DIR)/nba_blake2s.c $(ROOT)/boot/nba/include/nba_blake2s.h
	mkdir -p $(dir $@)
	$(CC) $(NBA_CFLAGS) -msse2 -funroll-loops -I$(ROOT)/boot/nba/include -c $< -o $@

# BLAKE2b's four-frame verifier also has an SSE2 multi-buffer path.
# The global UEFI flags deliberately disable SIMD; opt this object back in
# explicitly. SSE2 is part of the x86-64 baseline, so no runtime dispatch or
# newer-CPU assumption is introduced. Keep optimization at -O1.
$(OBJ_DIR)/nba/nba_blake2b.o: $(NBA_SRC_DIR)/nba_blake2b.c $(ROOT)/boot/nba/include/nba_blake2b.h
	mkdir -p $(dir $@)
	$(CC) $(NBA_CFLAGS) -msse2 -I$(ROOT)/boot/nba/include -c $< -o $@

$(BUILD_DIR)/transferer.so: $(TRANSFERER_OBJ) $(TPM_OBJ) $(NBA_DISPLAY_OBJ) $(NBA_DECODER_OBJ) $(BOOTSEC_LIB) $(CRYPTO_LIB)
	$(LD) -shared -Bsymbolic \
		-L$(GNU_EFI_DIR)/x86_64/lib \
		-L$(GNU_EFI_DIR)/x86_64/gnuefi \
		-T$(GNU_EFI_DIR)/gnuefi/elf_x86_64_efi.lds \
		$(GNU_EFI_DIR)/x86_64/gnuefi/crt0-efi-x86_64.o \
		$(TRANSFERER_OBJ) $(TPM_OBJ) $(NBA_DISPLAY_OBJ) $(NBA_DECODER_OBJ) $(BOOTSEC_LIB) $(CRYPTO_LIB) \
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


$(BOOT_OBJ): $(BOOT_SRC) $(ROOT)/boot/nebuloader/include/neb_firmware_policy.h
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



# Build the NVTX runtime with the same freestanding x86_64/UEFI
# constraints as Nebuloader. The host-oriented log/Makefile enables
# the SysV red zone and normal SIMD defaults, which are not suitable
# for this UEFI execution environment.
NVTX_SRC    := $(ROOT)/log/src/nvtx.c
NVTX_RUNTIME_OBJ := $(OBJ_DIR)/nvtx_runtime.o
NVTX_LIB    := $(BUILD_DIR)/lib/libnvtx_uefi.a
NBT_LIB     := $(ROOT)/boot/nbt/build/lib/libnbt.a
NBM_LIB     := $(ROOT)/boot/nbm/build/lib/libnbm.a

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
                   $(NCFG_LDR_OBJ) $(NVTX_OBJ)

# $(BOOTSEC_LIB) $(CRYPTO_LIB) is listed last on purpose: libnbm.a references the
# ed25519/SHA symbols, so an archive providing them must be scanned
# after libnbm.a or those members will not be pulled in.
$(BUILD_DIR)/nebuloader.so: $(NEBULOADER_OBJS) $(NBT_LIB) $(NBM_LIB) $(NVTX_LIB) $(BOOTSEC_LIB) $(CRYPTO_LIB)
	$(LD) -shared -Bsymbolic \
		-L$(GNU_EFI_DIR)/x86_64/lib \
		-L$(GNU_EFI_DIR)/x86_64/gnuefi \
		-T$(GNU_EFI_DIR)/gnuefi/elf_x86_64_efi.lds \
		$(GNU_EFI_DIR)/x86_64/gnuefi/crt0-efi-x86_64.o \
		$(NEBULOADER_OBJS) \
		$(NBT_LIB) $(NBM_LIB) $(NVTX_LIB) \
		$(BOOTSEC_LIB) $(CRYPTO_LIB) \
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


# ============================================================
# Clean
# ============================================================


clean:
	rm -rf $(BUILD_DIR)

# Track header dependencies for every UEFI and wrapper object. This prevents
# incremental builds from silently retaining objects compiled against old ABIs.
-include $(TRANSFERER_OBJ:.o=.d) $(NBA_DISPLAY_OBJ:.o=.d) $(NBA_DECODER_OBJ:.o=.d) $(NEBULOADER_OBJS:.o=.d) \
         $(NCFG_LDR_OBJ:.o=.d) $(NVTX_RUNTIME_OBJ:.o=.d)

# Standard host-tool publication. This is the single Nebuloader packaging utility.
.PHONY: libs tools files help
libs: $(NBT_LIB) $(NBM_LIB) $(NVTX_LIB) $(BOOTSEC_LIB) $(CRYPTO_LIB)
tools: $(NEBULOADER_TOOL)
	@set -eu; mkdir -p "$(ROOT)/tools"; tmp="$(ROOT)/tools/.nebuloader.tmp.$$$$"; \
	  trap 'rm -f "$$tmp"' EXIT; install -m 0755 "$(NEBULOADER_TOOL)" "$$tmp"; \
	  mv -f "$$tmp" "$(ROOT)/tools/nebuloader"
files: all
help: list
