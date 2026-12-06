# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# NCFG
#
# Output:
# build/
#
# Version:
# 1.2.0
# ============================================================
#
# The loader side of NCFG (freestanding parse of a loaded file) is
# compiled by boot/nebuloader's Makefile directly - ncfg_loader.c and
# boot/nebuloader/src/ncfg.c - so everything built HERE is host-only:
# libncfg.a (the full in-memory library) and the host tools.  There is
# deliberately no EFI_CFLAGS section: the bootloader never links
# libncfg.a.


# Repository root, derived from this Makefile's location so the
# build works from any checkout path.
#
#   <root>/boot/ncfg/Makefile  ->  <root>
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)


# The recursion rule for security/crypto's libnebcrypto.a lives between the
# variable blocks below, so name the default goal explicitly instead
# of relying on rule order.
.DEFAULT_GOAL := all


MODULE_NAME := ncfg


CC := gcc
AR := ar


# ============================================================
# Host Tool Build Flags
# Used by libncfg.a, the NCFG host tools (mkncfg, ncfg-edit,
# ncfg-view, ncfg-sign, ncfg-verify) and the master test.
#
# Host crypto (Ed25519 signing, PEM keys, file helpers) lives once
# in boot/nbm/tools/common/ - the same sources nbm-sign links - and
# is compiled straight into the NCFG binaries here.  Single
# implementation, no copies in boot/ncfg/tools/ (mirrors how
# boot/nbm/Makefile compiles security/key-management sources).
# ============================================================

HOST_COMMON_DIR := $(ROOT)/security/host

HOST_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-Werror \
-g \
-MMD \
-MP \
-I$(ROOT)/boot/ncfg/include \
-I$(ROOT)/boot/ncfg/tools/common/include \
-I$(ROOT)/security/crypto/verification/include \
-I$(ROOT)/boot/security/verification/include \
-I$(ROOT)/boot/security/encryption/include \
-I$(HOST_COMMON_DIR)/include/security \
-I$(HOST_COMMON_DIR)/include/host



# ============================================================
# Directories
# ============================================================

SRC_DIR   := $(ROOT)/boot/ncfg/src
TOOLS_DIR := $(ROOT)/boot/ncfg/tools

BUILD_DIR := $(ROOT)/boot/ncfg/build

OBJ_DIR := $(BUILD_DIR)/obj
BIN_DIR := $(BUILD_DIR)/bin
LIB_DIR := $(BUILD_DIR)/lib

INSTALL_TOOLS := $(ROOT)/tools
INSTALL_TESTS := $(ROOT)/tests



# ============================================================
# Library Sources
# ============================================================

SRC := $(shell find $(SRC_DIR) -type f -name "*.c")

OBJ := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/src/%.o,$(SRC))



# ============================================================
# NCFG host tools (boot/ncfg/tools/<tool>)
# ============================================================
#
# Each tool is a real, multi-file folder split into include/ (its
# private headers) + src/:
#
#   mkncfg      build .ncfg from .ini (cli.c + mkncfg.c)
#   ncfg-edit   edit .ncfg          (cli.c + ncfg_edit.c)
#   ncfg-view   inspect .ncfg        (cli.c + ncfg_view.c)
#   ncfg-sign   sign .ncfg           (Ed25519, appends NEB_SIG_BLOCK)
#   ncfg-verify verify .ncfg         (boot trust anchor, or explicit key)
#
# Shared support (tool version string) lives in tools/common;
# shared host crypto is compiled from boot/nbm/tools/common (above).

MKNCFG_SRC     := $(wildcard $(TOOLS_DIR)/mkncfg/src/*.c)
NCFG_EDIT_SRC  := $(wildcard $(TOOLS_DIR)/ncfg-edit/src/*.c)
NCFG_VIEW_SRC  := $(wildcard $(TOOLS_DIR)/ncfg-view/src/*.c)
NCFG_SIGN_SRC  := $(wildcard $(TOOLS_DIR)/ncfg-sign/src/*.c)
NCFG_VERIFY_SRC := $(wildcard $(TOOLS_DIR)/ncfg-verify/src/*.c)

MKNCFG_OBJ     := $(patsubst $(TOOLS_DIR)/mkncfg/src/%.c,$(OBJ_DIR)/tools/mkncfg/src/%.o,$(MKNCFG_SRC))
NCFG_EDIT_OBJ  := $(patsubst $(TOOLS_DIR)/ncfg-edit/src/%.c,$(OBJ_DIR)/tools/ncfg-edit/src/%.o,$(NCFG_EDIT_SRC))
NCFG_VIEW_OBJ  := $(patsubst $(TOOLS_DIR)/ncfg-view/src/%.c,$(OBJ_DIR)/tools/ncfg-view/src/%.o,$(NCFG_VIEW_SRC))
NCFG_SIGN_OBJ  := $(patsubst $(TOOLS_DIR)/ncfg-sign/src/%.c,$(OBJ_DIR)/tools/ncfg-sign/src/%.o,$(NCFG_SIGN_SRC))
NCFG_VERIFY_OBJ := $(patsubst $(TOOLS_DIR)/ncfg-verify/src/%.c,$(OBJ_DIR)/tools/ncfg-verify/src/%.o,$(NCFG_VERIFY_SRC))



# ============================================================
# Shared host tool support objects (from boot/nbm/tools/common)
# ============================================================
#
# The exact subset each tool links - nothing unused in any binary.
# No intermediate archive anywhere in the link.

NCFGSIGN_COMMON := \
$(OBJ_DIR)/tools/common/security/neb_sign.o \
$(OBJ_DIR)/tools/common/security/pemkey.o \
$(OBJ_DIR)/tools/common/host/hostfile.o

NCFGVERIFY_COMMON := \
$(OBJ_DIR)/tools/common/security/neb_sign.o \
$(OBJ_DIR)/tools/common/security/pemkey.o \
$(OBJ_DIR)/tools/common/host/hostfile.o



# ============================================================
# Key management (security/key-management)
# ============================================================
#
# Keys are organised by FILE FORMAT: every .ncfg is signed with the
# one Ed25519 pair under security/ncfg/keys/, and the code that
# generates it lives beside the key.  boot/ncfg/tools therefore holds
# no key material and no key-generation code - ncfg-sign links these
# objects and exposes them as `-keygen`.
#
# security/common/tools/ is the format-agnostic PEM pair writer
# shared by every per-format keygen (compiled as a bare object).

KEYMGMT_DIR       := $(ROOT)/security/key-management
KEYSEC_COMMON_DIR := $(KEYMGMT_DIR)/security/common
KEYSEC_NCFG_DIR   := $(KEYMGMT_DIR)/security/ncfg

KEYSEC_NCFG_SRC := \
$(wildcard $(KEYSEC_NCFG_DIR)/tools/*.c) \
$(wildcard $(KEYSEC_COMMON_DIR)/tools/*.c)

KEYSEC_NCFG_OBJ := \
$(patsubst $(KEYSEC_NCFG_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/ncfg/%.o,\
           $(filter $(KEYSEC_NCFG_DIR)/tools/%,$(KEYSEC_NCFG_SRC))) \
$(patsubst $(KEYSEC_COMMON_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/common/%.o,\
           $(filter $(KEYSEC_COMMON_DIR)/tools/%,$(KEYSEC_NCFG_SRC)))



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

MKNCFG     := $(BIN_DIR)/mkncfg
NCFG_EDIT  := $(BIN_DIR)/ncfg-edit
NCFG_VIEW  := $(BIN_DIR)/ncfg-view
NCFG_SIGN  := $(BIN_DIR)/ncfg-sign
NCFG_VERIFY := $(BIN_DIR)/ncfg-verify

NCFG_TOOL_BINS := $(MKNCFG) $(NCFG_EDIT) $(NCFG_VIEW) $(NCFG_SIGN) $(NCFG_VERIFY)



# ============================================================
# Targets
# ============================================================

.PHONY: all dirs clean rebuild test install config sign verify deploy

all: dirs $(LIB) $(NCFG_TOOL_BINS)

-include $(OBJ:.o=.d)
-include $(MKNCFG_OBJ:.o=.d)
-include $(NCFG_EDIT_OBJ:.o=.d)
-include $(NCFG_VIEW_OBJ:.o=.d)
-include $(NCFG_SIGN_OBJ:.o=.d)
-include $(NCFG_VERIFY_OBJ:.o=.d)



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
# Compile library objects (libncfg.a, host)
# ============================================================

$(OBJ_DIR)/src/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Build libncfg.a
# ============================================================

$(LIB): $(OBJ)
	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Compile NCFG host tool objects
# ============================================================
#
# One rule per tool, each adding ONLY that tool's private include
# directory (plus the security/key-management keygen header for the tool
# that can generate keys).  Every tool has its own header with
# distinct names, so a shared include path on HOST_CFLAGS would
# cross-wire them silently.

$(OBJ_DIR)/tools/mkncfg/src/%.o: $(TOOLS_DIR)/mkncfg/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/mkncfg/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/ncfg-edit/src/%.o: $(TOOLS_DIR)/ncfg-edit/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/ncfg-edit/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/ncfg-view/src/%.o: $(TOOLS_DIR)/ncfg-view/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/ncfg-view/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/ncfg-sign/src/%.o: $(TOOLS_DIR)/ncfg-sign/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/ncfg-sign/include \
	-I$(KEYSEC_NCFG_DIR)/tools \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/ncfg-verify/src/%.o: $(TOOLS_DIR)/ncfg-verify/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/ncfg-verify/include \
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
# archive, no copy into boot/ncfg.

$(OBJ_DIR)/keymgmt/security/ncfg/%.o: $(KEYSEC_NCFG_DIR)/tools/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(KEYSEC_NCFG_DIR)/tools \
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
# Build NCFG host tools
# ============================================================
#
# mkncfg / ncfg-edit / ncfg-view link libncfg.a so the editor and
# the loader share one implementation of the parser/validator.
# ncfg-sign additionally links libncfg.a (structural gate + CRC
# refresh before signing) plus the keygen objects; ncfg-verify links
# libnebcrypto.a so its default check IS the bootloader's verifier.

$(MKNCFG): $(MKNCFG_OBJ) $(LIB)
	$(CC) \
	$^ \
	-o $@

$(NCFG_EDIT): $(NCFG_EDIT_OBJ) $(LIB)
	$(CC) \
	$^ \
	-o $@

$(NCFG_VIEW): $(NCFG_VIEW_OBJ) $(LIB)
	$(CC) \
	$^ \
	-o $@

$(NCFG_SIGN): $(NCFG_SIGN_OBJ) $(KEYSEC_NCFG_OBJ) $(NCFGSIGN_COMMON) $(LIB)
	$(CC) \
	$(NCFG_SIGN_OBJ) \
	$(KEYSEC_NCFG_OBJ) \
	$(NCFGSIGN_COMMON) \
	$(LIB) \
	-lcrypto \
	-o $@

$(NCFG_VERIFY): $(NCFG_VERIFY_OBJ) $(NCFGVERIFY_COMMON) $(CRYPTO_LIB) $(BOOTSEC_LIB)
	$(CC) \
	$(NCFG_VERIFY_OBJ) \
	$(NCFGVERIFY_COMMON) \
	$(CRYPTO_LIB) $(BOOTSEC_LIB) \
	-lcrypto \
	-o $@



# ============================================================
# Master test suite (single compiled C binary)
# ============================================================
#
# boot/ncfg/tests/test_ncfg.c is the one NCFG test entry point.  It runs
# the libncfg/libnebcrypto checks in-process and then exercises the real
# tool binaries in boot/ncfg/build/bin (mkncfg, ncfg-sign, ncfg-verify,
# ncfg-edit, ncfg-view) as child processes, with positive and negative
# cases for each.

MASTER_TEST_SRC := $(ROOT)/boot/ncfg/tests/test_ncfg.c
MASTER_TEST_BIN := $(INSTALL_TESTS)/test_ncfg

$(MASTER_TEST_BIN): $(MASTER_TEST_SRC) $(NCFGSIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB)
	@mkdir -p $(dir $@)
	$(CC) \
	$(filter-out -MMD -MP,$(HOST_CFLAGS)) \
	-I$(SRC_DIR) \
	-DNCFG_BINDIR=\"$(BIN_DIR)\" \
	-DNCFG_SECKEYDIR=\"$(KEYSEC_NCFG_DIR)/keys\" \
	$< \
	$(NCFGSIGN_COMMON) \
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
	@echo "Installing NCFG tools..."
	cp $(MKNCFG) $(INSTALL_TOOLS)/mkncfg
	cp $(NCFG_EDIT) $(INSTALL_TOOLS)/ncfg-edit
	cp $(NCFG_VIEW) $(INSTALL_TOOLS)/ncfg-view
	cp $(NCFG_SIGN) $(INSTALL_TOOLS)/ncfg-sign
	cp $(NCFG_VERIFY) $(INSTALL_TOOLS)/ncfg-verify
	@echo "NCFG install complete."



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
# Signing key (per format - security/ncfg/keys/)
# ============================================================

NCFG_KEY ?= $(KEYSEC_NCFG_DIR)/keys/signing.priv.pem



# ============================================================
# Configuration generation (boot.ini -> boot.ncfg)
# ============================================================
#
# boot.ini is only written when it does not exist, so hand edits
# survive `make config`.  Boot.fail is marked MUTABLE: the loader
# increments it in place on every failed boot, and that key's strings
# live in the mutable region that ncfg-sign leaves CRC32-only.

NCFG_INI  := $(BUILD_DIR)/boot.ini
NCFG_FILE := $(BUILD_DIR)/boot.ncfg

$(NCFG_INI):
	@mkdir -p $(BUILD_DIR)
	printf '[Boot]\nfail = 0\nboot = normal\nspecial = \n' > $@

$(NCFG_FILE): $(NCFG_INI) $(MKNCFG)
	$(MKNCFG) $(NCFG_INI) $(NCFG_FILE) --mutable Boot.fail

config: $(NCFG_FILE)



# ============================================================
# Sign boot.ncfg (appends NEB_SIG_BLOCK, idempotent)
# ============================================================
#
# Any mkncfg rebuild or ncfg-edit save rewrites the file without a
# signature block, so the configuration must be (re)signed after the
# last edit and before deployment.  `all` is a prerequisite so the
# signer (and, through verify, the verifier that links
# libnebcrypto.a) is always rebuilt when the boot-chain verifier or
# the keys change.

sign: all config
	$(NCFG_SIGN) -in $(NCFG_FILE) -key $(NCFG_KEY)



# ============================================================
# Verify boot.ncfg (structure + signature)
# ============================================================

verify: sign
	$(MKNCFG) --info $(NCFG_FILE)
	$(NCFG_VIEW) --crc $(NCFG_FILE)
	$(NCFG_VERIFY) $(NCFG_FILE)



# ============================================================
# Deploy NCFG to EFI partition
#
# Auto-detects GUID from nebulon.nbt (priority-1 entry), generates +
# signs + verifies the configuration, then copies it to
# EFI/NEBULON/Configuration/{GUID}.ncfg.
# ============================================================

NBT_TOOL  := $(ROOT)/tools/mknbt
NBT_FILE  := $(ROOT)/boot/nbt/nebulon.nbt
IMG      ?= $(ROOT)/vm/nebulon.img

deploy: verify
	@echo "Deploying NCFG..."
	@if [ ! -f $(NBT_FILE) ]; then \
		echo "Error: $(NBT_FILE) not found. Build NBT first."; \
		exit 1; \
	fi
	@GUID=$$($(NBT_TOOL) list $(NBT_FILE) 2>/dev/null | \
	 awk '/^ID/ { gsub(/[[:space:]]/, "", $$3); print $$3; exit }'); \
	if [ -z "$$GUID" ]; then \
		echo "Error: Could not detect GUID from NBT."; \
		exit 1; \
	fi; \
	echo "  GUID: $$GUID"; \
	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	sudo mkdir -p $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/Configuration; \
	sudo cp -f $(NCFG_FILE) "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/Configuration/{$${GUID}}.ncfg"; \
	echo "  Deployed: EFI/NEBULON/Configuration/{$${GUID}}.ncfg"; \
	sync; \
	sudo umount $(ROOT)/boot/build/mnt_efi; \
	sudo losetup -d "$${LOOP_DEV}"



# ============================================================
# Unified NCFG CLI: one executable with format subcommands.
# Existing operation implementations are linked as renamed entrypoints.
# Legacy build/bin names are symlink aliases for existing test harnesses;
# install exports only the unified executable.
# ============================================================

UNIFIED_TOOL := $(BIN_DIR)/ncfg

$(OBJ_DIR)/tools/mkncfg/src/mkncfg.o: $(TOOLS_DIR)/mkncfg/src/mkncfg.c $(ROOT)/boot/ncfg/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=ncfg_cmd_build -I$(TOOLS_DIR)/mkncfg/include -c $< -o $@

$(OBJ_DIR)/tools/ncfg-edit/src/ncfg_edit.o: $(TOOLS_DIR)/ncfg-edit/src/ncfg_edit.c $(ROOT)/boot/ncfg/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=ncfg_cmd_edit -I$(TOOLS_DIR)/ncfg-edit/include -c $< -o $@

$(OBJ_DIR)/tools/ncfg-view/src/ncfg_view.o: $(TOOLS_DIR)/ncfg-view/src/ncfg_view.c $(ROOT)/boot/ncfg/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=ncfg_cmd_view -I$(TOOLS_DIR)/ncfg-view/include -c $< -o $@

$(OBJ_DIR)/tools/ncfg-sign/src/ncfg_sign.o: $(TOOLS_DIR)/ncfg-sign/src/ncfg_sign.c $(ROOT)/boot/ncfg/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=ncfg_cmd_sign -I$(TOOLS_DIR)/ncfg-sign/include -c $< -o $@

$(OBJ_DIR)/tools/ncfg-verify/src/ncfg_verify.o: $(TOOLS_DIR)/ncfg-verify/src/ncfg_verify.c $(ROOT)/boot/ncfg/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=ncfg_cmd_verify -I$(TOOLS_DIR)/ncfg-verify/include -c $< -o $@

$(UNIFIED_TOOL): $(MKNCFG_OBJ) $(NCFG_EDIT_OBJ) $(NCFG_VIEW_OBJ) $(NCFG_SIGN_OBJ) $(NCFG_VERIFY_OBJ) $(KEYSEC_NCFG_OBJ) $(NCFGSIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB) $(TOOLS_DIR)/ncfg/main.c
	$(CC) $(TOOLS_DIR)/ncfg/main.c $(MKNCFG_OBJ) $(NCFG_EDIT_OBJ) $(NCFG_VIEW_OBJ) $(NCFG_SIGN_OBJ) $(NCFG_VERIFY_OBJ) $(KEYSEC_NCFG_OBJ) $(NCFGSIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB) -lcrypto -o $@

all: $(UNIFIED_TOOL)

$(BIN_DIR)/mkncfg: $(UNIFIED_TOOL)
	ln -sf ncfg $@

$(BIN_DIR)/ncfg-edit: $(UNIFIED_TOOL)
	ln -sf ncfg $@

$(BIN_DIR)/ncfg-view: $(UNIFIED_TOOL)
	ln -sf ncfg $@

$(BIN_DIR)/ncfg-sign: $(UNIFIED_TOOL)
	ln -sf ncfg $@

$(BIN_DIR)/ncfg-verify: $(UNIFIED_TOOL)
	ln -sf ncfg $@

install: all
	@echo "Installing unified NCFG tool..."
	install -m 0755 $(UNIFIED_TOOL) $(INSTALL_TOOLS)/ncfg
	@echo "NCFG install complete."

# Extra private key-generation header for the unified NCFG signer.
$(OBJ_DIR)/tools/ncfg-sign/src/ncfg_sign.o: $(TOOLS_DIR)/ncfg-sign/src/ncfg_sign.c $(ROOT)/boot/ncfg/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=ncfg_cmd_sign -I$(TOOLS_DIR)/ncfg-sign/include -I$(KEYSEC_NCFG_DIR)/tools -c $< -o $@
