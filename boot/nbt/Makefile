# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# NBT
#
# Output:
# build/
#
# Version:
# 2.2.0
# ============================================================


# Repository root, derived from this Makefile's location so the
# build works from any checkout path.
#
#   <root>/boot/nbt/Makefile  ->  <root>
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)


# The recursion rule for security/crypto's libnebcrypto.a lives between the
# variable blocks below, so name the default goal explicitly instead
# of relying on rule order.
.DEFAULT_GOAL := all


MODULE_NAME := nbt


CC := gcc
AR := ar


# ============================================================
# EFI Runtime Build Flags
# Used by libnbt.a
# ============================================================

EFI_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-ffreestanding \
-fno-stack-protector \
-fno-stack-check \
-fshort-wchar \
-fpic \
-mno-red-zone \
-maccumulate-outgoing-args \
-mno-mmx \
-mno-sse \
-mno-sse2 \
-I$(ROOT)/boot/nbt/include \
-I$(ROOT)/boot/gnu-efi/inc



# ============================================================
# Host Tool Build Flags
# Used by mknbt and the NBT host tools (nbt-sign / nbt-verify)
# and the master test.
#
# Host crypto (Ed25519 signing, PEM keys, file helpers) lives once
# in boot/nbm/tools/common/ - the same sources nbm-sign links - and
# are compiled straight into the NBT binaries here.  Single
# implementation, no copies in boot/nbt/tools/ (mirrors how
# boot/nbm/Makefile compiles security/key-management sources).
# ============================================================

HOST_COMMON_DIR := $(ROOT)/security/host

HOST_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-I$(ROOT)/boot/nbt/include \
-I$(ROOT)/boot/nbt/tools/common/include \
-I$(ROOT)/security/crypto/verification/include \
-I$(ROOT)/boot/security/verification/include \
-I$(ROOT)/boot/security/encryption/include \
-I$(HOST_COMMON_DIR)/include/security \
-I$(HOST_COMMON_DIR)/include/host



# ============================================================
# Directories
# ============================================================

SRC_DIR   := $(ROOT)/boot/nbt/src
TOOLS_DIR := $(ROOT)/boot/nbt/tools

BUILD_DIR := $(ROOT)/boot/nbt/build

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
# NBT host tools (boot/nbt/tools/<tool>)
# ============================================================
#
# Each tool is a real, multi-file folder split into include/ (its
# private headers) + src/:
#
#   mknbt       create/edit .nbt boot tables (cli.c + mknbt.c)
#   nbt-sign    sign a .nbt    (Ed25519, appends NEB_SIG_BLOCK)
#   nbt-verify  verify a .nbt  (boot trust anchor, or explicit key)
#
# Shared support (tool version string) lives in tools/common;
# shared host crypto is compiled from boot/nbm/tools/common (above).

MKNBT_SRC    := $(wildcard $(TOOLS_DIR)/mknbt/src/*.c)
NBT_SIGN_SRC := $(wildcard $(TOOLS_DIR)/nbt-sign/src/*.c)
NBT_VERIFY_SRC := $(wildcard $(TOOLS_DIR)/nbt-verify/src/*.c)

MKNBT_OBJ    := $(patsubst $(TOOLS_DIR)/mknbt/src/%.c,$(OBJ_DIR)/tools/mknbt/src/%.o,$(MKNBT_SRC))
NBT_SIGN_OBJ := $(patsubst $(TOOLS_DIR)/nbt-sign/src/%.c,$(OBJ_DIR)/tools/nbt-sign/src/%.o,$(NBT_SIGN_SRC))
NBT_VERIFY_OBJ := $(patsubst $(TOOLS_DIR)/nbt-verify/src/%.c,$(OBJ_DIR)/tools/nbt-verify/src/%.o,$(NBT_VERIFY_SRC))



# ============================================================
# Shared host tool support objects (from boot/nbm/tools/common)
# ============================================================
#
# The exact subset each tool links - nothing unused in any binary.
# No intermediate archive anywhere in the link.

NBTSIGN_COMMON := \
$(OBJ_DIR)/tools/common/security/neb_sign.o \
$(OBJ_DIR)/tools/common/security/pemkey.o \
$(OBJ_DIR)/tools/common/host/hostfile.o

NBTVERIFY_COMMON := \
$(OBJ_DIR)/tools/common/security/neb_sign.o \
$(OBJ_DIR)/tools/common/security/pemkey.o \
$(OBJ_DIR)/tools/common/host/hostfile.o



# ============================================================
# Key management (security/key-management)
# ============================================================
#
# Keys are organised by FILE FORMAT: every .nbt is signed with the
# one Ed25519 pair under security/nbt/keys/, and the code that
# generates it lives beside the key.  boot/nbt/tools therefore holds
# no key material and no key-generation code - nbt-sign links these
# objects and exposes them as `-keygen`.
#
# security/common/tools/ is the format-agnostic PEM pair writer
# shared by every per-format keygen (compiled as a bare object).

KEYMGMT_DIR       := $(ROOT)/security/key-management
KEYSEC_COMMON_DIR := $(KEYMGMT_DIR)/security/common
KEYSEC_NBT_DIR    := $(KEYMGMT_DIR)/security/nbt

KEYSEC_NBT_SRC := \
$(wildcard $(KEYSEC_NBT_DIR)/tools/*.c) \
$(wildcard $(KEYSEC_COMMON_DIR)/tools/*.c)

KEYSEC_NBT_OBJ := \
$(patsubst $(KEYSEC_NBT_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/nbt/%.o,\
           $(filter $(KEYSEC_NBT_DIR)/tools/%,$(KEYSEC_NBT_SRC))) \
$(patsubst $(KEYSEC_COMMON_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/common/%.o,\
           $(filter $(KEYSEC_COMMON_DIR)/tools/%,$(KEYSEC_NBT_SRC)))



# ============================================================
# Shared boot crypto is owned by security/crypto.
# ============================================================

CRYPTO_SRC_DIR := $(ROOT)/security/crypto
CRYPTO_LIB := $(CRYPTO_SRC_DIR)/build/lib/libnebcrypto.a
BOOTSEC_SRC_DIR := $(ROOT)/boot/security
BOOTSEC_LIB := $(BOOTSEC_SRC_DIR)/build/lib/libnebbootsec.a
BOOTSEC_DEPS := $(wildcard $(BOOTSEC_SRC_DIR)/verification/src/*.c) $(wildcard $(BOOTSEC_SRC_DIR)/verification/src/*.h) $(wildcard $(BOOTSEC_SRC_DIR)/verification/include/*.h) $(wildcard $(BOOTSEC_SRC_DIR)/encryption/src/*.c) $(wildcard $(BOOTSEC_SRC_DIR)/encryption/src/*.h) $(wildcard $(BOOTSEC_SRC_DIR)/encryption/include/*.h) $(BOOTSEC_SRC_DIR)/Makefile
$(BOOTSEC_LIB): $(BOOTSEC_DEPS) $(CRYPTO_LIB)
	$(MAKE) -C $(BOOTSEC_SRC_DIR) all
CRYPTO_DEPS := \
$(wildcard $(CRYPTO_SRC_DIR)/verification/src/*.c) \
$(wildcard $(CRYPTO_SRC_DIR)/verification/src/*.h) \
$(wildcard $(CRYPTO_SRC_DIR)/verification/include/*.h) \
$(wildcard $(CRYPTO_SRC_DIR)/encryption/src/*.c) \
$(wildcard $(CRYPTO_SRC_DIR)/encryption/src/*.h) \
$(wildcard $(CRYPTO_SRC_DIR)/encryption/include/*.h) \
$(CRYPTO_SRC_DIR)/Makefile

$(CRYPTO_LIB): $(CRYPTO_DEPS)
	$(MAKE) -C $(CRYPTO_SRC_DIR) all

# ============================================================
# Output
# ============================================================

LIB := $(LIB_DIR)/lib$(MODULE_NAME).a

MKNBT     := $(BIN_DIR)/mknbt
NBT_SIGN  := $(BIN_DIR)/nbt-sign
NBT_VERIFY := $(BIN_DIR)/nbt-verify

NBT_TOOL_BINS := $(MKNBT) $(NBT_SIGN) $(NBT_VERIFY)



# ============================================================
# Targets
# ============================================================

.PHONY: all dirs clean rebuild test install verify sign deploy

all: dirs $(LIB) $(NBT_TOOL_BINS)

-include $(OBJ:.o=.d)
-include $(MKNBT_OBJ:.o=.d)
-include $(NBT_SIGN_OBJ:.o=.d)
-include $(NBT_VERIFY_OBJ:.o=.d)



# ============================================================
# Directory Creation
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
	$(CC) $(EFI_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Build libnbt.a
# ============================================================

$(LIB): $(OBJ)
	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Compile NBT host tool objects
# ============================================================
#
# One rule per tool, each adding ONLY that tool's private include
# directory (plus the security/key-management keygen header for the tool
# that can generate keys).  Every tool has its own cli.h, so a shared
# include path on HOST_CFLAGS would cross-wire them silently.

$(OBJ_DIR)/tools/mknbt/src/%.o: $(TOOLS_DIR)/mknbt/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/mknbt/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nbt-sign/src/%.o: $(TOOLS_DIR)/nbt-sign/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nbt-sign/include \
	-I$(KEYSEC_NBT_DIR)/tools \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nbt-verify/src/%.o: $(TOOLS_DIR)/nbt-verify/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nbt-verify/include \
	-c $< \
	-o $@



# ============================================================
# Compile shared host tool objects (boot/nbm/tools/common)
# ============================================================

$(OBJ_DIR)/tools/common/%.o: $(HOST_COMMON_DIR)/src/%.c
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
# archive, no copy into boot/nbt.

$(OBJ_DIR)/keymgmt/security/nbt/%.o: $(KEYSEC_NBT_DIR)/tools/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(KEYSEC_NBT_DIR)/tools \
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



# ============================================================
# Build NBT host tools
# ============================================================
#
# mknbt links libnbt.a so the editor and the loader share one
# implementation of the parser/validator.  nbt-sign additionally
# links libnbt.a (structural gate before signing) plus the keygen
# objects; nbt-verify links libnebcrypto.a so its default check IS
# the bootloader's verifier.

$(MKNBT): $(MKNBT_OBJ) $(LIB)
	$(CC) \
	$^ \
	-o $@

$(NBT_SIGN): $(NBT_SIGN_OBJ) $(KEYSEC_NBT_OBJ) $(NBTSIGN_COMMON) $(LIB)
	$(CC) \
	$(NBT_SIGN_OBJ) \
	$(KEYSEC_NBT_OBJ) \
	$(NBTSIGN_COMMON) \
	$(LIB) \
	-lcrypto \
	-o $@

$(NBT_VERIFY): $(NBT_VERIFY_OBJ) $(NBTVERIFY_COMMON) $(CRYPTO_LIB) $(BOOTSEC_LIB)
	$(CC) \
	$(NBT_VERIFY_OBJ) \
	$(NBTVERIFY_COMMON) \
	$(CRYPTO_LIB) $(BOOTSEC_LIB) \
	-lcrypto \
	-o $@



# ============================================================
# Master test suite (single compiled C binary)
# ============================================================
#
# boot/nbt/tests/test_nbt.c is the one NBT test entry point.  It runs the
# libnbt/libnebcrypto checks in-process and then exercises the real
# tool binaries in boot/nbt/build/bin (mknbt, nbt-sign, nbt-verify)
# as child processes, with positive and negative cases for each.
# It replaces the old tools/test*.c runners.

MASTER_TEST_SRC := $(ROOT)/boot/nbt/tests/test_nbt.c
MASTER_TEST_BIN := $(INSTALL_TESTS)/test_nbt

$(MASTER_TEST_BIN): $(MASTER_TEST_SRC) $(NBTSIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB)
	@mkdir -p $(dir $@)
	$(CC) \
	$(filter-out -MMD -MP,$(HOST_CFLAGS)) \
	-I$(SRC_DIR) \
	-DNBT_BINDIR=\"$(BIN_DIR)\" \
	-DNBT_SECKEYDIR=\"$(KEYSEC_NBT_DIR)/keys\" \
	$< \
	$(NBTSIGN_COMMON) \
	$(LIB) \
	$(CRYPTO_LIB) $(BOOTSEC_LIB) \
	-lcrypto \
	-o $@

test: all $(MASTER_TEST_BIN)
	$(MASTER_TEST_BIN)



# ============================================================
# Install tools to Nebulon-OS root
# ============================================================
#
# The master test is built directly into tests/, so it is not
# copied here.

install: all
	@echo "Installing NBT tools..."
	cp $(MKNBT) $(INSTALL_TOOLS)/mknbt
	cp $(NBT_SIGN) $(INSTALL_TOOLS)/nbt-sign
	cp $(NBT_VERIFY) $(INSTALL_TOOLS)/nbt-verify
	@echo "NBT install complete."



# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(OBJ_DIR)
	rm -rf $(BIN_DIR)
	rm -rf $(LIB_DIR)



# ============================================================
# Full Rebuild
# ============================================================

rebuild: clean all



# ============================================================
# Signing key (per format - security/nbt/keys/)
# ============================================================

NBT_KEY ?= $(KEYSEC_NBT_DIR)/keys/signing.priv.pem
NBT_FILE := $(ROOT)/boot/nbt/nebulon.nbt



# ============================================================
# Sign nebulon.nbt in place
# ============================================================
#
# Any mknbt edit rewrites the table without a signature block, so
# the boot table must be (re)signed before deployment.

sign: all
	$(NBT_SIGN) -in $(NBT_FILE) -key $(NBT_KEY)



# ============================================================
# Verify nebulon.nbt (structure + signature)
# ============================================================

verify: all
	$(BIN_DIR)/mknbt list $(NBT_FILE)
	$(NBT_VERIFY) $(NBT_FILE)



# ============================================================
# Deploy nebulon.nbt to disk image
#
# Auto-detects partition 2 GUID from disk image and updates
# the NBT entry ID to match before deploying.  The table is
# signed after the edits (edits invalidate any signature) and
# verified with the bootloader's own verifier before copying.
# ============================================================


IMG ?= $(ROOT)/vm/nebulon.img


deploy: all

	@echo "Deploying nebulon.nbt..."

	@if [ ! -f $(NBT_FILE) ]; then \
		echo "Error: nebulon.nbt not found. Create it first with mknbt."; \
		exit 1; \
	fi

	@echo "  Auto-detecting partition 2 GUID..."
	GUID=$$($(BIN_DIR)/mknbt update $(NBT_FILE) --index 0 --id 2 --disk "$(IMG)" 2>&1 | \
	 awk '/Updated GUID/ { gsub(/.*: /, ""); gsub(/\n/, ""); print; exit }'); \
	$(BIN_DIR)/mknbt update $(NBT_FILE) --index 0 --nbm "manifest/{$${GUID}}.nbm"; \
	echo "  NBM path: manifest/{$${GUID}}.nbm"

	@echo "  Signing nebulon.nbt (nbt-sign, security/nbt key)..."
	$(NBT_SIGN) -in $(NBT_FILE) -key $(NBT_KEY)

	$(BIN_DIR)/mknbt list $(NBT_FILE)
	$(NBT_VERIFY) $(NBT_FILE)

	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	sudo cp -f $(NBT_FILE) $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/nebulon.nbt; \
	echo "Deployed: EFI/NEBULON/nebulon.nbt"; \
	sync; \
	sudo umount $(ROOT)/boot/build/mnt_efi; \
	sudo losetup -d "$${LOOP_DEV}"



# ============================================================
# Unified NBT CLI: one executable with format subcommands.
# Existing operation implementations are linked as renamed entrypoints.
# Legacy build/bin names are symlink aliases for existing test harnesses;
# install exports only the unified executable.
# ============================================================

UNIFIED_TOOL := $(BIN_DIR)/nbt

$(OBJ_DIR)/tools/mknbt/src/cli.o: $(TOOLS_DIR)/mknbt/src/cli.c $(ROOT)/boot/nbt/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbt_cmd_create -I$(TOOLS_DIR)/mknbt/include -c $< -o $@

$(OBJ_DIR)/tools/nbt-sign/src/nbt_sign.o: $(TOOLS_DIR)/nbt-sign/src/nbt_sign.c $(ROOT)/boot/nbt/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbt_cmd_sign -I$(TOOLS_DIR)/nbt-sign/include -c $< -o $@

$(OBJ_DIR)/tools/nbt-verify/src/nbt_verify.o: $(TOOLS_DIR)/nbt-verify/src/nbt_verify.c $(ROOT)/boot/nbt/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbt_cmd_verify -I$(TOOLS_DIR)/nbt-verify/include -c $< -o $@

$(UNIFIED_TOOL): $(MKNBT_OBJ) $(NBT_SIGN_OBJ) $(NBT_VERIFY_OBJ) $(KEYSEC_NBT_OBJ) $(NBTSIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB) $(TOOLS_DIR)/nbt/main.c
	$(CC) $(TOOLS_DIR)/nbt/main.c $(MKNBT_OBJ) $(NBT_SIGN_OBJ) $(NBT_VERIFY_OBJ) $(KEYSEC_NBT_OBJ) $(NBTSIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB) -lcrypto -o $@

all: $(UNIFIED_TOOL)

$(BIN_DIR)/mknbt: $(UNIFIED_TOOL)
	ln -sf nbt $@

$(BIN_DIR)/nbt-sign: $(UNIFIED_TOOL)
	ln -sf nbt $@

$(BIN_DIR)/nbt-verify: $(UNIFIED_TOOL)
	ln -sf nbt $@

install: all
	@echo "Installing unified NBT tool..."
	install -m 0755 $(UNIFIED_TOOL) $(INSTALL_TOOLS)/nbt
	@echo "NBT install complete."

# Extra private key-generation header for the unified NBT signer.
$(OBJ_DIR)/tools/nbt-sign/src/nbt_sign.o: $(TOOLS_DIR)/nbt-sign/src/nbt_sign.c $(ROOT)/boot/nbt/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nbt_cmd_sign -I$(TOOLS_DIR)/nbt-sign/include -I$(KEYSEC_NBT_DIR)/tools -c $< -o $@
