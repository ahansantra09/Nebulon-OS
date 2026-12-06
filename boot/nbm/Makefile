# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# NBM
#
# Output:
# build/
#
# Version:
# 2.3.1.2
# ============================================================


# Repository root, derived from this Makefile's location so the
# build works from any checkout path.
#
#   <root>/boot/nbm/Makefile  ->  <root>
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)


# Build mode: debug or release (default: release)
BUILD_MODE ?= release


MODULE_NAME := nbm


CC := gcc
AR := ar



# ============================================================
# EFI Runtime Build Flags
# Used by libnbm.a
# ============================================================

EFI_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-fpic \
-fshort-wchar \
-mno-red-zone \
-fno-stack-protector \
-fno-stack-check \
-I$(ROOT)/boot/nbm/include \
-I$(ROOT)/boot/gnu-efi/inc \
-I$(ROOT)/security/crypto/verification/include \
-I$(ROOT)/security/crypto/encryption/include



# ============================================================
# Host Tool Build Flags
# Used by mknbm and the NBM host tools
# (nbm-sign / nbm-verify / nbm-encrypt / nbm-decrypt)
# ============================================================

HOST_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-I$(ROOT)/boot/nbm/include \
-I$(ROOT)/boot/gnu-efi/inc \
-I$(ROOT)/security/crypto/verification/include \
-I$(ROOT)/security/crypto/encryption/include \
-I$(ROOT)/boot/nbm/tools/common/include/security \
-I$(ROOT)/boot/nbm/tools/common/include/encryption \
-I$(ROOT)/boot/nbm/tools/common/include/host



# ============================================================
# NBM Module Build Flags
# Used by Nebulon_OS.c and Recovery.c
# ============================================================

# NBM modules are loaded at arbitrary physical addresses. Link them as
# self-contained shared ELF images so the builder retains SHT_RELA
# records and the runtime loader can rebase absolute data/function
# pointers. A fixed-address ET_EXEC silently loses these relocations.
NBM_LINK_FLAGS := -shared -Bsymbolic --no-undefined -Ttext=0x100000 -e nbm_main

NBM_MODULE_CFLAGS := \
-ffreestanding \
-fno-stack-protector \
-fshort-wchar \
-nostdlib \
-mno-red-zone \
-mno-mmx \
-mno-sse \
-mno-sse2 \
-maccumulate-outgoing-args \
-fno-asynchronous-unwind-tables \
-fno-unwind-tables \
-fno-exceptions \
-fno-plt \
-fcf-protection=none \
-fPIC \
-I$(ROOT)/boot/nbm/include \
-I$(ROOT)/boot/gnu-efi/inc \
-I$(ROOT)/security/crypto/verification/include \
-I$(ROOT)/drivers/nbdrv/include

ifeq ($(BUILD_MODE),debug)
  NBM_MODULE_CFLAGS += -DNEBULON_DEBUG=1
endif



# ============================================================
# Directories
# ============================================================

SRC_DIR   := $(ROOT)/boot/nbm/src
TOOLS_DIR := $(ROOT)/boot/nbm/tools

BUILD_DIR := $(ROOT)/boot/nbm/build

OBJ_DIR := $(BUILD_DIR)/obj
BIN_DIR := $(BUILD_DIR)/bin
LIB_DIR := $(BUILD_DIR)/lib

INSTALL_TOOLS := $(ROOT)/tools
INSTALL_TESTS := $(ROOT)/tests



# ============================================================
# Runtime Library Sources
# ============================================================

SRC := $(shell find $(SRC_DIR) -type f -name "*.c")

OBJ := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/src/%.o,$(SRC))



# ============================================================
# Freestanding crypto — libnbmcrypto.a
# ============================================================
#
# Every boot-time cryptographic primitive now lives under
# boot/nbm/ (security/ for signing & verification, encryption/
# for AES-GCM/HKDF). They are compiled ONCE into a single
# archive that every consumer links:
#
#   mknbm, test_nbm     host tool and unit tests
#   libnbm.a users      nebuloader (which links CRYPTO_LIB too)
#   nebuloader.efi      stage 1 transferer + stage 2
#   Recovery.elf        the NBM recovery module
#
# libnbm.a deliberately does NOT contain these objects: it used
# to, which forced every EFI consumer to either double-define the
# symbols or to compile its own private copies. Keeping crypto in
# its own archive makes the ownership unambiguous — one copy, one
# build rule, one set of flags.
#
# The flags are freestanding-safe, so this one archive links into
# both host executables and EFI images.

SEC_DIR := $(ROOT)/security/crypto/verification
ENC_DIR := $(ROOT)/security/crypto/encryption

CRYPTO_SRC := \
$(SEC_DIR)/src/ed25519.c \
$(SEC_DIR)/src/sha256.c \
$(SEC_DIR)/src/sha512.c \
$(SEC_DIR)/src/neb_verify.c \
$(ENC_DIR)/src/aes256.c \
$(ENC_DIR)/src/gcm.c \
$(ENC_DIR)/src/hkdf.c \
$(ENC_DIR)/src/neb_enc_boot.c

CRYPTO_SEC_OBJ := $(patsubst $(SEC_DIR)/src/%.c,$(OBJ_DIR)/crypto/sec/%.o,\
                  $(filter $(SEC_DIR)/src/%,$(CRYPTO_SRC)))

CRYPTO_ENC_OBJ := $(patsubst $(ENC_DIR)/src/%.c,$(OBJ_DIR)/crypto/enc/%.o,\
                  $(filter $(ENC_DIR)/src/%,$(CRYPTO_SRC)))

CRYPTO_OBJ := $(CRYPTO_SEC_OBJ) $(CRYPTO_ENC_OBJ)

CRYPTO_LIB := $(LIB_DIR)/libnbmcrypto.a

CRYPTO_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-fpic \
-fshort-wchar \
-mno-red-zone \
-fno-stack-protector \
-fno-stack-check \
-ffreestanding \
-I$(SEC_DIR)/include \
-I$(SEC_DIR)/src \
-I$(ENC_DIR)/include



# ============================================================
# HOST-ONLY signing objects (builder)
# ============================================================
#
# Deliberately NOT an archive: libnbmsign.a is gone, so there is no
# intermediate library that could ever be linked into the bootloader
# by accident. These bare objects are linked straight into mknbm, the
# NBM host tools and the master test. The bootloader links CRYPTO_LIB
# only and can never reach a signing primitive.
#
#   ed25519_sign.o  base-point signing  (tools/common/src/security)
#   nbm_sign.o      seal an NBM image   (tools/common/src/security)

SIGN_SRC := \
$(TOOLS_DIR)/common/src/security/ed25519_sign.c \
$(TOOLS_DIR)/common/src/security/nbm_sign.c

SIGN_OBJ := $(patsubst $(TOOLS_DIR)/common/src/security/%.c,$(OBJ_DIR)/crypto/sign/%.o,$(SIGN_SRC))

SIGN_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-fpic \
-fshort-wchar \
-mno-red-zone \
-fno-stack-protector \
-fno-stack-check \
-ffreestanding \
-I$(SEC_DIR)/include \
-I$(SEC_DIR)/src \
-I$(TOOLS_DIR)/common/include/security \
-I$(TOOLS_DIR)/common/src/security \
-I$(ROOT)/boot/nbm/include \
-I$(ROOT)/boot/gnu-efi/inc



# ============================================================
# mknbm Sources
# ============================================================

MKNBM_SRC := $(shell find $(TOOLS_DIR)/mknbm -type f -name "*.c")

MKNBM_OBJ := $(patsubst $(TOOLS_DIR)/mknbm/%.c,$(OBJ_DIR)/tools/mknbm/%.o,$(MKNBM_SRC))



# ============================================================
# NBM host tools (boot/nbm/tools/<tool>)
# ============================================================
#
# Each tool is a real, multi-file folder under boot/nbm/tools/
# split into include/ (its private headers) + src/:
#
#   nbm-sign    sign a .nbm    (Ed25519, appends NEB_SIG_BLOCK)
#   nbm-verify  verify a .nbm  (boot trust anchor, or explicit key)
#   nbm-encrypt encrypt a .nbm (AES-256-GCM master key)
#   nbm-decrypt decrypt a .nbm.enc
#
# Shared host code (Ed25519 signing, PEM keys, AES-256-GCM, file and
# key helpers) lives in tools/common and is compiled directly into
# each binary - no intermediate archives anywhere in the link.

NBM_TOOL_NAMES := nbm-sign nbm-verify nbm-encrypt nbm-decrypt nbm-device-package

NBM_SIGN_SRC   := $(wildcard $(TOOLS_DIR)/nbm-sign/src/*.c)
NBM_VERIFY_SRC := $(wildcard $(TOOLS_DIR)/nbm-verify/src/*.c)
NBM_ENC_SRC    := $(wildcard $(TOOLS_DIR)/nbm-encrypt/src/*.c)
NBM_DEC_SRC    := $(wildcard $(TOOLS_DIR)/nbm-decrypt/src/*.c)

NBM_SIGN_OBJ   := $(patsubst $(TOOLS_DIR)/nbm-sign/src/%.c,$(OBJ_DIR)/tools/nbm-sign/src/%.o,$(NBM_SIGN_SRC))
NBM_VERIFY_OBJ := $(patsubst $(TOOLS_DIR)/nbm-verify/src/%.c,$(OBJ_DIR)/tools/nbm-verify/src/%.o,$(NBM_VERIFY_SRC))
NBM_ENC_OBJ    := $(patsubst $(TOOLS_DIR)/nbm-encrypt/src/%.c,$(OBJ_DIR)/tools/nbm-encrypt/src/%.o,$(NBM_ENC_SRC))
NBM_DEC_OBJ    := $(patsubst $(TOOLS_DIR)/nbm-decrypt/src/%.c,$(OBJ_DIR)/tools/nbm-decrypt/src/%.o,$(NBM_DEC_SRC))
NBM_DEVICE_PACKAGE_OBJ := $(OBJ_DIR)/tools/nbm-device-package/src/main.o

NBM_TOOL_OBJ := $(NBM_SIGN_OBJ) $(NBM_VERIFY_OBJ) $(NBM_ENC_OBJ) $(NBM_DEC_OBJ) $(NBM_DEVICE_PACKAGE_OBJ)



# ============================================================
# Shared host tool support objects (tools/common)
# ============================================================

TOOL_COMMON_SRC := \
$(TOOLS_DIR)/common/src/security/neb_sign.c \
$(TOOLS_DIR)/common/src/security/pemkey.c \
$(TOOLS_DIR)/common/src/encryption/neb_encryption.c \
$(TOOLS_DIR)/common/src/host/hostfile.c \
$(TOOLS_DIR)/common/src/host/keyfile.c

TOOL_COMMON_OBJ := $(patsubst $(TOOLS_DIR)/common/src/%.c,$(OBJ_DIR)/tools/common/%.o,$(TOOL_COMMON_SRC))

# The exact subset each tool links - nothing unused in any binary.
NBMSIGN_COMMON := \
$(OBJ_DIR)/tools/common/security/neb_sign.o \
$(OBJ_DIR)/tools/common/security/pemkey.o \
$(OBJ_DIR)/tools/common/host/hostfile.o

NBMVERIFY_COMMON := \
$(OBJ_DIR)/tools/common/security/neb_sign.o \
$(OBJ_DIR)/tools/common/security/pemkey.o \
$(OBJ_DIR)/tools/common/host/hostfile.o

NBMENC_COMMON := \
$(OBJ_DIR)/tools/common/encryption/neb_encryption.o \
$(OBJ_DIR)/tools/common/host/hostfile.o \
$(OBJ_DIR)/tools/common/host/keyfile.o

NBMDEC_COMMON := \
$(OBJ_DIR)/tools/common/encryption/neb_encryption.o \
$(OBJ_DIR)/tools/common/host/hostfile.o \
$(OBJ_DIR)/tools/common/host/keyfile.o



# ============================================================
# Key management (security/key-management)
# ============================================================
#
# Keys are organised by FILE FORMAT, not by tool: every .nbm in the
# system is signed with the one Ed25519 pair under
# security/nbm/keys/ and encrypted with the one AES-256 master key
# under encryption/nbm/keys/, and the code that generates each key
# lives beside the key it produces.  boot/nbm/tools therefore holds
# no key material and no key-generation code - nbm-sign and
# nbm-encrypt just link these objects.
#
# security/common/tools/ holds the format-agnostic PEM pair writer
# shared by every per-format keygen (security/nbm/, security/nbt/,
# ...); it is compiled here as a bare object, never archived.
# boot/nbt/Makefile compiles the same sources for nbt-sign.

KEYMGMT_DIR       := $(ROOT)/security/key-management
KEYSEC_COMMON_DIR := $(KEYMGMT_DIR)/security/common
KEYSEC_NBM_DIR    := $(KEYMGMT_DIR)/security/nbm
KEYENC_NBM_DIR    := $(KEYMGMT_DIR)/encryption/nbm

KEYSEC_NBM_SRC := \
$(wildcard $(KEYSEC_NBM_DIR)/tools/*.c) \
$(wildcard $(KEYSEC_COMMON_DIR)/tools/*.c)

KEYENC_NBM_SRC := $(wildcard $(KEYENC_NBM_DIR)/tools/*.c)

KEYSEC_NBM_OBJ := \
$(patsubst $(KEYSEC_NBM_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/nbm/%.o,\
           $(filter $(KEYSEC_NBM_DIR)/tools/%,$(KEYSEC_NBM_SRC))) \
$(patsubst $(KEYSEC_COMMON_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/common/%.o,\
           $(filter $(KEYSEC_COMMON_DIR)/tools/%,$(KEYSEC_NBM_SRC)))

KEYENC_NBM_OBJ := $(patsubst $(KEYENC_NBM_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/encryption/nbm/%.o,$(KEYENC_NBM_SRC))



# ============================================================
# NBM Module Sources
# ============================================================

NBM_MODULES := Nebulon_OS Recovery

NBM_ELF := $(patsubst %,$(OBJ_DIR)/%.elf,$(NBM_MODULES))

NBM_BIN := $(patsubst %,$(BIN_DIR)/%.nbm,$(NBM_MODULES))



# ============================================================
# Output
# ============================================================

LIB    := $(LIB_DIR)/lib$(MODULE_NAME).a
MKNBM  := $(BIN_DIR)/mknbm

NBM_TOOL_BINS := $(patsubst %,$(BIN_DIR)/%,$(NBM_TOOL_NAMES))
NBM_SIGN      := $(BIN_DIR)/nbm-sign
NBM_VERIFY    := $(BIN_DIR)/nbm-verify
NBM_SIGN_KEY  := $(ROOT)/security/key-management/security/nbm/keys/signing.priv.pem



# ============================================================
# Targets
# ============================================================

.PHONY: all dirs clean rebuild deploy modules sign-modules install test libnbmcrypto

# Build outputs (.elf chain) are real artifacts - never let make
# delete them as intermediates after a build.
.SECONDARY:

all: dirs $(LIB) $(CRYPTO_LIB) $(MKNBM) $(NBM_TOOL_BINS) modules

# Standalone entry point so boot/nebuloader can ask for just the
# shared crypto archive with a sub-make, without building modules.
libnbmcrypto: dirs $(CRYPTO_LIB)

-include $(OBJ:.o=.d)
-include $(MKNBM_OBJ:.o=.d)
-include $(CRYPTO_OBJ:.o=.d)
-include $(SIGN_OBJ:.o=.d)
-include $(NBM_TOOL_OBJ:.o=.d)
-include $(TOOL_COMMON_OBJ:.o=.d)
-include $(KEYSEC_NBM_OBJ:.o=.d)
-include $(KEYENC_NBM_OBJ:.o=.d)



# ============================================================
# Create directories
# ============================================================

dirs:
	mkdir -p $(OBJ_DIR)
	mkdir -p $(BIN_DIR)
	mkdir -p $(LIB_DIR)
	mkdir -p $(INSTALL_TOOLS)
	mkdir -p $(INSTALL_TESTS)



# ============================================================
# Compile EFI runtime objects
# ============================================================

$(OBJ_DIR)/src/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(EFI_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Compile freestanding crypto objects
# ============================================================

$(OBJ_DIR)/crypto/sec/%.o: $(SEC_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(CRYPTO_CFLAGS) \
	-c $< \
	-o $@

$(OBJ_DIR)/crypto/enc/%.o: $(ENC_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(CRYPTO_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Build libnbmcrypto.a
# ============================================================
#
# The one archive holding all boot-time crypto. See the
# CRYPTO_SRC block above for the list of consumers.

$(CRYPTO_LIB): $(CRYPTO_OBJ)
	$(AR) rcs \
	$@ \
	$(CRYPTO_OBJ)

$(OBJ_DIR)/crypto/sign/%.o: $(TOOLS_DIR)/common/src/security/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(SIGN_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Compile mknbm host objects
# ============================================================

$(OBJ_DIR)/tools/mknbm/src/%.o: $(TOOLS_DIR)/mknbm/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/mknbm/include \
	-c $< \
	-o $@



# ============================================================
# Build libnbm.a
# ============================================================

$(LIB): $(OBJ)
	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Build mknbm tool
# ============================================================
#
# Linked against libnbm.a so the builder and the loader share one
# implementation of the checksum, the canonical digest and the
# Ed25519 signer.

$(MKNBM): $(MKNBM_OBJ) $(SIGN_OBJ) $(LIB) $(CRYPTO_LIB)
	$(CC) \
	$(MKNBM_OBJ) \
	$(SIGN_OBJ) \
	$(LIB) \
	$(CRYPTO_LIB) \
	-o $@



# ============================================================
# Compile shared host tool objects (tools/common)
# ============================================================

$(OBJ_DIR)/tools/common/%.o: $(TOOLS_DIR)/common/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Compile NBM host tool objects
# ============================================================
#
# One rule per tool, each adding ONLY that tool's private include
# directory (plus the security/key-management keygen header for the two
# tools that can generate keys).  Every tool has its own cli.h, so a
# shared include path on HOST_CFLAGS would cross-wire them silently.

$(OBJ_DIR)/tools/nbm-sign/src/%.o: $(TOOLS_DIR)/nbm-sign/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nbm-sign/include \
	-I$(KEYSEC_NBM_DIR)/tools \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nbm-verify/src/%.o: $(TOOLS_DIR)/nbm-verify/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nbm-verify/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nbm-encrypt/src/%.o: $(TOOLS_DIR)/nbm-encrypt/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nbm-encrypt/include \
	-I$(KEYENC_NBM_DIR)/tools \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nbm-decrypt/src/%.o: $(TOOLS_DIR)/nbm-decrypt/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nbm-decrypt/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nbm-device-package/src/main.o: $(TOOLS_DIR)/nbm-device-package/src/main.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-c $< \
	-o $@




# ============================================================
# Compile key-management objects (security/key-management)
# ============================================================
#
# The keygen objects live under security/key-management/<side>/<fmt>/tools
# and are compiled straight into the tool that exposes them - no
# archive, no copy into boot/nbm.

$(OBJ_DIR)/keymgmt/security/nbm/%.o: $(KEYSEC_NBM_DIR)/tools/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(KEYSEC_NBM_DIR)/tools \
	-I$(KEYSEC_COMMON_DIR)/tools \
	-c $< \
	-o $@

$(OBJ_DIR)/keymgmt/security/common/%.o: $(KEYSEC_COMMON_DIR)/tools/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(KEYSEC_COMMON_DIR)/tools \
	-c $< \
	-o $@

$(OBJ_DIR)/keymgmt/encryption/nbm/%.o: $(KEYENC_NBM_DIR)/tools/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(KEYENC_NBM_DIR)/tools \
	-c $< \
	-o $@



# ============================================================
# Build NBM host tools
# ============================================================
#
# Signing tools link libnbm.a so a signed image is validated by the
# same structural checks the loader uses; nbm-verify additionally
# links libnbmcrypto.a so its default check IS the bootloader's
# verifier. The encryption tools link only the host encryption
# objects plus OpenSSL: signing is never in their path and
# encryption is never in the bootloader's.

$(BIN_DIR)/nbm-sign: $(NBM_SIGN_OBJ) $(KEYSEC_NBM_OBJ) $(NBMSIGN_COMMON) $(LIB)
	$(CC) \
	$(NBM_SIGN_OBJ) \
	$(KEYSEC_NBM_OBJ) \
	$(NBMSIGN_COMMON) \
	$(LIB) \
	-lcrypto \
	-o $@

$(BIN_DIR)/nbm-verify: $(NBM_VERIFY_OBJ) $(NBMVERIFY_COMMON) $(LIB) $(CRYPTO_LIB)
	$(CC) \
	$(NBM_VERIFY_OBJ) \
	$(NBMVERIFY_COMMON) \
	$(LIB) \
	$(CRYPTO_LIB) \
	-lcrypto \
	-o $@

$(BIN_DIR)/nbm-encrypt: $(NBM_ENC_OBJ) $(KEYENC_NBM_OBJ) $(NBMENC_COMMON)
	$(CC) \
	$(NBM_ENC_OBJ) \
	$(KEYENC_NBM_OBJ) \
	$(NBMENC_COMMON) \
	-lcrypto \
	-o $@

$(BIN_DIR)/nbm-decrypt: $(NBM_DEC_OBJ) $(NBMDEC_COMMON)
	$(CC) \
	$(NBM_DEC_OBJ) \
	$(NBMDEC_COMMON) \
	-lcrypto \
	-o $@

$(BIN_DIR)/nbm-device-package: $(NBM_DEVICE_PACKAGE_OBJ)
	$(CC) \
	$(NBM_DEVICE_PACKAGE_OBJ) \
	-lcrypto \
	-o $@




# ============================================================
# Master test suite (single compiled C binary)
# ============================================================
#
# boot/nbm/tests/test_nbm.c is the one NBM test entry point. It runs the
# libnbm/libnbmcrypto unit checks in-process and then exercises the
# real tool binaries in boot/nbm/build/bin (mknbm, nbm-sign,
# nbm-verify, nbm-encrypt, nbm-decrypt) as child processes, with
# positive and negative cases for each. It replaces the old
# test_nbm / test_signing / test_encryption binaries.

MASTER_TEST_SRC := $(ROOT)/boot/nbm/tests/test_nbm.c
MASTER_TEST_BIN := $(INSTALL_TESTS)/test_nbm

$(MASTER_TEST_BIN): $(MASTER_TEST_SRC) $(SIGN_OBJ) $(TOOL_COMMON_OBJ) $(LIB) $(CRYPTO_LIB)
	@mkdir -p $(dir $@)
	$(CC) \
	$(filter-out -MMD -MP,$(HOST_CFLAGS)) \
	-DNBM_BINDIR=\"$(BIN_DIR)\" \
	-DNBM_SECKEYDIR=\"$(KEYSEC_NBM_DIR)/keys\" \
	-DNBM_ENCKEYDIR=\"$(KEYENC_NBM_DIR)/keys\" \
	-DNBM_ELFPATH=\"$(OBJ_DIR)/Recovery.elf\" \
	-DNBM_MODULEDIR=\"$(BIN_DIR)\" \
	$< \
	$(SIGN_OBJ) \
	$(TOOL_COMMON_OBJ) \
	$(LIB) \
	$(CRYPTO_LIB) \
	-lcrypto \
	-o $@

test: dirs $(MKNBM) $(NBM_TOOL_BINS) modules $(MASTER_TEST_BIN)
	$(MASTER_TEST_BIN)



# ============================================================
# Build NBM modules (Nebulon_OS, Recovery)
# ============================================================

modules: $(NBM_BIN)

# mknbm creates unsigned images. Sign each deployable NBM so the
# Nebuloader's boot-time NEB_SIG_BLOCK verification can accept it.
# nbm-sign replaces an existing signature block, so this is repeatable.
sign-modules: modules $(NBM_SIGN) $(NBM_VERIFY) $(NBM_SIGN_KEY)
	$(NBM_SIGN) -in $(BIN_DIR)/Nebulon_OS.nbm -key $(NBM_SIGN_KEY)
	$(NBM_SIGN) -in $(BIN_DIR)/Recovery.nbm -key $(NBM_SIGN_KEY)
	$(NBM_VERIFY) $(BIN_DIR)/Nebulon_OS.nbm
	$(NBM_VERIFY) $(BIN_DIR)/Recovery.nbm

$(OBJ_DIR)/uefi_wrap.o: $(ROOT)/boot/nbm/uefi_wrap.S
	@mkdir -p $(dir $@)
	gcc -ffreestanding -fno-stack-protector -nostdlib -mno-red-zone \
		-c $< -o $@

$(OBJ_DIR)/%.o: $(ROOT)/boot/nbm/%.c
	@mkdir -p $(dir $@)
	gcc $(NBM_MODULE_CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.elf: $(OBJ_DIR)/%.o $(OBJ_DIR)/uefi_wrap.o
	$(LD) $(NBM_LINK_FLAGS) $^ -o $@

# Explicit rule (mirroring Recovery.elf below) so Nebulon_OS.elf is never
# an implicit-chain intermediate: make must rebuild it when it is missing
# (e.g. `make deploy` removes the .elf/.o files afterwards) instead of
# skipping the whole chain and shipping a stale .nbm. The link inputs are
# identical to the generic pattern rule above.
$(OBJ_DIR)/Nebulon_OS.elf: $(OBJ_DIR)/Nebulon_OS.o $(OBJ_DIR)/uefi_wrap.o $(OBJ_DIR)/libc_shim.o $(CRYPTO_LIB)
	$(LD) $(NBM_LINK_FLAGS) \
		$(OBJ_DIR)/Nebulon_OS.o $(OBJ_DIR)/uefi_wrap.o $(OBJ_DIR)/libc_shim.o $(CRYPTO_LIB) \
		-o $@

$(OBJ_DIR)/libc_shim.o: $(ROOT)/boot/nbm/libc_shim.c
	@mkdir -p $(dir $@)
	gcc -ffreestanding -fno-stack-protector -mno-red-zone -mno-sse -mno-mmx -c $< -o $@

# Recovery.elf used to borrow crypto objects out of boot/nebuloader's
# build directory. That forced a specific module build order, and a
# recovery image could silently link against a stale neb_verify.o —
# i.e. verify modules with the wrong trust anchor. It now links the
# shared libnbmcrypto.a built right here, so there is no cross-module
# ordering constraint and no staleness window.
$(OBJ_DIR)/Recovery.elf: $(OBJ_DIR)/Recovery.o $(OBJ_DIR)/uefi_wrap.o $(OBJ_DIR)/libc_shim.o $(CRYPTO_LIB)
	$(LD) $(NBM_LINK_FLAGS) \
		$(OBJ_DIR)/Recovery.o $(OBJ_DIR)/uefi_wrap.o $(OBJ_DIR)/libc_shim.o \
		$(CRYPTO_LIB) \
		-o $@

$(BIN_DIR)/%.nbm: $(OBJ_DIR)/%.elf $(MKNBM)
	$(MKNBM) $< $@



# ============================================================
# Install tools and tests to Nebulon-OS root
# ============================================================

install: all
	@echo "Installing NBM tools..."
	cp $(MKNBM) $(INSTALL_TOOLS)/mknbm
	@echo "NBM install complete."






# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(OBJ_DIR)
	rm -rf $(BIN_DIR)
	rm -rf $(LIB_DIR)



# ============================================================
# Full rebuild
# ============================================================

rebuild: clean all



# ============================================================
# Deploy NBM modules to disk image
#
# Auto-detects partition 2 GUID from NBT and renames
# .nbm files to {guid}.nbm before deploying.
# ============================================================


IMG ?= $(ROOT)/vm/nebulon.img

NBT_TOOL := $(ROOT)/boot/nbt/build/bin/mknbt
NBT_FILE := $(ROOT)/boot/nbt/nebulon.nbt


deploy: sign-modules $(BIN_DIR)/nbm-encrypt
	@set -eu; \
	if [ ! -f "$(IMG)" ]; then echo "Error: disk image not found: $(IMG)"; exit 1; fi; \
	if [ ! -f "$(KEYENC_NBM_DIR)/keys/encryption.key" ]; then echo "Error: development encryption key missing: $(KEYENC_NBM_DIR)/keys/encryption.key"; exit 1; fi; \
	GUID=$$($(NBT_TOOL) list "$(NBT_FILE)" 2>/dev/null | awk '/^ID/ { gsub(/[[:space:]]/, "", $$3); print $$3; exit }'); \
	if [ -z "$GUID" ]; then echo "Error: could not detect partition GUID from NBT."; exit 1; fi; \
	TMP_DIR=$(mktemp -d); LOOP_DEV=""; MNT="$(ROOT)/boot/build/mnt_efi"; MOUNTED=0; \
	cleanup() { if [ "$MOUNTED" -eq 1 ]; then sudo umount "$MNT" || true; fi; if [ -n "$LOOP_DEV" ]; then sudo losetup -d "$LOOP_DEV" || true; fi; rm -rf "$TMP_DIR"; }; \
	trap cleanup EXIT; \
	"$(BIN_DIR)/nbm-encrypt" -key "$(KEYENC_NBM_DIR)/keys/encryption.key" "$(BIN_DIR)/Nebulon_OS.nbm" "$TMP_DIR/Nebulon_OS.nbm"; \
	"$(BIN_DIR)/nbm-encrypt" -key "$(KEYENC_NBM_DIR)/keys/encryption.key" "$(BIN_DIR)/Recovery.nbm" "$TMP_DIR/Recovery.nbm"; \
	LOOP_DEV=$(sudo losetup -Pf --show "$(IMG)"); \
	mkdir -p "$MNT"; sudo mount "$LOOP_DEV"p1 "$MNT"; MOUNTED=1; \
	sudo mkdir -p "$MNT/EFI/NEBULON/manifest"; \
	sudo install -m 0644 "$TMP_DIR/Nebulon_OS.nbm" "$MNT/EFI/NEBULON/manifest/{$GUID}.nbm"; \
	sudo install -m 0644 "$TMP_DIR/Recovery.nbm" "$MNT/EFI/NEBULON/manifest/Recovery.nbm"; \
	sudo find "$$MNT/EFI/NEBULON/manifest/" -maxdepth 1 -type f -name "*.nbm" -delete; \
	sync; sudo umount "$MNT"; MOUNTED=0; sudo losetup -d "$LOOP_DEV"; LOOP_DEV=""; \
	echo "Encrypted NBM deployment complete (development key; not production provisioning).";



# ============================================================
# Unified NBM CLI: one executable with format subcommands.
# Existing operation implementations are linked as renamed entrypoints.
# Legacy build/bin names are symlink aliases for existing test harnesses;
# install exports only the unified executable.
# ============================================================

UNIFIED_TOOL := $(BIN_DIR)/nbm

$(OBJ_DIR)/tools/mknbm/src/mknbm.o: $(TOOLS_DIR)/mknbm/src/mknbm.c $(ROOT)/boot/nbm/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbm_cmd_build -I$(TOOLS_DIR)/mknbm/include -c $< -o $@

$(OBJ_DIR)/tools/nbm-sign/src/nbm_sign.o: $(TOOLS_DIR)/nbm-sign/src/nbm_sign.c $(ROOT)/boot/nbm/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbm_cmd_sign -I$(TOOLS_DIR)/nbm-sign/include -c $< -o $@

$(OBJ_DIR)/tools/nbm-verify/src/nbm_verify.o: $(TOOLS_DIR)/nbm-verify/src/nbm_verify.c $(ROOT)/boot/nbm/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbm_cmd_verify -I$(TOOLS_DIR)/nbm-verify/include -c $< -o $@

$(OBJ_DIR)/tools/nbm-encrypt/src/nbm_encrypt.o: $(TOOLS_DIR)/nbm-encrypt/src/nbm_encrypt.c $(ROOT)/boot/nbm/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbm_cmd_encrypt -I$(TOOLS_DIR)/nbm-encrypt/include -c $< -o $@

$(OBJ_DIR)/tools/nbm-decrypt/src/nbm_decrypt.o: $(TOOLS_DIR)/nbm-decrypt/src/nbm_decrypt.c $(ROOT)/boot/nbm/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbm_cmd_decrypt -I$(TOOLS_DIR)/nbm-decrypt/include -c $< -o $@

$(OBJ_DIR)/tools/nbm-device-package/src/main.o: $(TOOLS_DIR)/nbm-device-package/src/main.c $(ROOT)/boot/nbm/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbm_cmd_package -I$(TOOLS_DIR)/nbm-device-package/include -c $< -o $@

$(UNIFIED_TOOL): $(MKNBM_OBJ) $(SIGN_OBJ) $(NBM_TOOL_OBJ) $(TOOL_COMMON_OBJ) $(KEYSEC_NBM_OBJ) $(KEYENC_NBM_OBJ) $(LIB) $(CRYPTO_LIB) $(TOOLS_DIR)/nbm/main.c
	$(CC) $(TOOLS_DIR)/nbm/main.c $(MKNBM_OBJ) $(SIGN_OBJ) $(NBM_TOOL_OBJ) $(TOOL_COMMON_OBJ) $(KEYSEC_NBM_OBJ) $(KEYENC_NBM_OBJ) $(LIB) $(CRYPTO_LIB) -lcrypto -o $@

all: $(UNIFIED_TOOL)

$(BIN_DIR)/mknbm: $(UNIFIED_TOOL)
	ln -sf nbm $@

$(BIN_DIR)/nbm-sign: $(UNIFIED_TOOL)
	ln -sf nbm $@

$(BIN_DIR)/nbm-verify: $(UNIFIED_TOOL)
	ln -sf nbm $@

$(BIN_DIR)/nbm-encrypt: $(UNIFIED_TOOL)
	ln -sf nbm $@

$(BIN_DIR)/nbm-decrypt: $(UNIFIED_TOOL)
	ln -sf nbm $@

$(BIN_DIR)/nbm-device-package: $(UNIFIED_TOOL)
	ln -sf nbm $@

install: all
	@echo "Installing unified NBM tool..."
	install -m 0755 $(UNIFIED_TOOL) $(INSTALL_TOOLS)/nbm
	@echo "NBM install complete."

# Extra private key-generation headers for the unified NBM entrypoints.
$(OBJ_DIR)/tools/nbm-sign/src/nbm_sign.o: $(TOOLS_DIR)/nbm-sign/src/nbm_sign.c $(ROOT)/boot/nbm/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbm_cmd_sign -I$(TOOLS_DIR)/nbm-sign/include -I$(KEYSEC_NBM_DIR)/tools -c $< -o $@

$(OBJ_DIR)/tools/nbm-encrypt/src/nbm_encrypt.o: $(TOOLS_DIR)/nbm-encrypt/src/nbm_encrypt.c $(ROOT)/boot/nbm/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbm_cmd_encrypt -I$(TOOLS_DIR)/nbm-encrypt/include -I$(KEYENC_NBM_DIR)/tools -c $< -o $@
