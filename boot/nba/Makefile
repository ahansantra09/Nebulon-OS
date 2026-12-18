# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# NBA (Nebulon Boot Animation, format v2.0)
#
# Output:
# build/
#
# Version:
# 2.0.0
# ============================================================
#
# The loader side of NBA (decode + play from a buffer) is compiled by
# boot/nebuloader's Makefile directly - nebuloader/src/nba.c - which
# LINKS libnba.a built here (the same arrangement boot/.nba had).
# The library therefore stays host-compiled but freestanding-safe:
# no printf, no allocation in nba_validate/nba_error.
#
# Tools: mknba (encoder), nba-gen (synthetic fixtures), nba-view
# (inspect), nba-sign (Ed25519, appends NEB_SIG_BLOCK), nba-verify
# (boot trust anchor, or explicit key).


# Repository root, derived from this Makefile's location so the
# build works from any checkout path.
#
#   <root>/boot/nba/Makefile  ->  <root>
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)


# The recursion rule for crypto's libnebcrypto.a lives between the
# variable blocks below, so name the default goal explicitly instead
# of relying on rule order.
.DEFAULT_GOAL := all


MODULE_NAME := nba


CC := gcc
AR := ar


# ============================================================
# Host Tool Build Flags
# Used by libnba.a, the NBA host tools and the master test.
#
# Host crypto (Ed25519 signing, PEM keys, file helpers) lives once
# in crypto/security/host/ - the same sources nbm-sign links - and
# is compiled straight into the NBA binaries here.  Single
# implementation, no copies in boot/nba/tools/ (mirrors how
# boot/ncfg/Makefile does it).
# ============================================================

HOST_COMMON_DIR := $(ROOT)/crypto/security/host

HOST_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-Werror \
-g \
-MMD \
-MP \
-I$(ROOT)/boot/nba/include \
-I$(ROOT)/boot/nba/tools/common/include \
-I$(ROOT)/crypto/verification/include \
-I$(ROOT)/boot/crypto/verification/include \
-I$(ROOT)/boot/crypto/encryption/include \
-I$(HOST_COMMON_DIR)/include/security \
-I$(HOST_COMMON_DIR)/include/host



# ============================================================
# Directories
# ============================================================

SRC_DIR   := $(ROOT)/boot/nba/src
TOOLS_DIR := $(ROOT)/boot/nba/tools

BUILD_DIR := $(ROOT)/boot/nba/build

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
# NBA host tools (boot/nba/tools/nba/commands/<command>)
# ============================================================
#
# Each tool is a real, multi-file folder split into include/ (its
# private headers) + src/:
#
#   mknba      build .nba from PNG frames   (cli.c + mknba.c)
#   nba-gen    synthetic .nba fixtures      (cli.c + nba_gen.c)
#   nba-view   inspect .nba                 (cli.c + nba_view.c)
#   nba-sign   sign .nba (Ed25519, appends NEB_SIG_BLOCK)
#   nba-verify verify .nba (boot trust anchor, or explicit key)
#
# Shared support (tool version string) lives in tools/common;
# shared host crypto is compiled from crypto/security/host (above).

MKNBA_SRC     := $(wildcard $(TOOLS_DIR)/nba/commands/build/src/*.c)
NBAGEN_SRC    := $(wildcard $(TOOLS_DIR)/nba/commands/generate/src/*.c)
NBA_VIEW_SRC  := $(wildcard $(TOOLS_DIR)/nba/commands/view/src/*.c)
NBA_SIGN_SRC  := $(wildcard $(TOOLS_DIR)/nba/commands/sign/src/*.c)
NBA_VERIFY_SRC := $(wildcard $(TOOLS_DIR)/nba/commands/verify/src/*.c)

MKNBA_OBJ     := $(patsubst $(TOOLS_DIR)/nba/commands/build/src/%.c,$(OBJ_DIR)/tools/nba/commands/build/src/%.o,$(MKNBA_SRC))
NBAGEN_OBJ    := $(patsubst $(TOOLS_DIR)/nba/commands/generate/src/%.c,$(OBJ_DIR)/tools/nba/commands/generate/src/%.o,$(NBAGEN_SRC))
NBA_VIEW_OBJ  := $(patsubst $(TOOLS_DIR)/nba/commands/view/src/%.c,$(OBJ_DIR)/tools/nba/commands/view/src/%.o,$(NBA_VIEW_SRC))
NBA_SIGN_OBJ  := $(patsubst $(TOOLS_DIR)/nba/commands/sign/src/%.c,$(OBJ_DIR)/tools/nba/commands/sign/src/%.o,$(NBA_SIGN_SRC))
NBA_VERIFY_OBJ := $(patsubst $(TOOLS_DIR)/nba/commands/verify/src/%.c,$(OBJ_DIR)/tools/nba/commands/verify/src/%.o,$(NBA_VERIFY_SRC))



# ============================================================
# Shared host tool support objects (from crypto/security/host)
# ============================================================
#
# The exact subset each tool links - nothing unused in any binary.
# No intermediate archive anywhere in the link.

NBASIGN_COMMON := \
$(OBJ_DIR)/tools/nba/common/security/neb_sign.o \
$(OBJ_DIR)/tools/nba/common/security/pemkey.o \
$(OBJ_DIR)/tools/nba/common/host/hostfile.o

NBAVERIFY_COMMON := \
$(OBJ_DIR)/tools/nba/common/security/neb_sign.o \
$(OBJ_DIR)/tools/nba/common/security/pemkey.o \
$(OBJ_DIR)/tools/nba/common/host/hostfile.o



# ============================================================
# Key management (crypto/key-management)
# ============================================================
#
# Publisher trust identities are separate by role, but the generator is
# universal. All format signers call the one shared PEM writer; nebkey is
# the canonical operator interface.
KEYMGMT_DIR       := $(ROOT)/crypto/key-management
KEYSEC_COMMON_DIR := $(KEYMGMT_DIR)/security/common
KEYSEC_NBA_DIR    := $(KEYMGMT_DIR)/security/nba

KEYSEC_NBA_SRC := $(wildcard $(KEYSEC_COMMON_DIR)/tools/*.c)
KEYSEC_NBA_OBJ := $(patsubst $(KEYSEC_COMMON_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/common/%.o,$(KEYSEC_NBA_SRC))




# ============================================================
# Shared boot crypto is owned by crypto.
# ============================================================

CRYPTO_SRC_DIR := $(ROOT)/crypto
CRYPTO_LIB := $(CRYPTO_SRC_DIR)/build/lib/libnebcrypto.a
BOOTSEC_SRC_DIR := $(ROOT)/boot/crypto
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

UNIFIED_TOOL := $(BIN_DIR)/nba
MKNBA      := $(UNIFIED_TOOL)
NBA_GEN    := $(UNIFIED_TOOL)
NBA_VIEW   := $(UNIFIED_TOOL)
NBA_SIGN   := $(UNIFIED_TOOL)
NBA_VERIFY := $(UNIFIED_TOOL)

NBA_TOOL_BINS := $(UNIFIED_TOOL)



# ============================================================
# Targets
# ============================================================

.PHONY: all dirs clean test sign verify splash

all: dirs libs tools files

-include $(OBJ:.o=.d)
-include $(MKNBA_OBJ:.o=.d)
-include $(NBAGEN_OBJ:.o=.d)
-include $(NBA_VIEW_OBJ:.o=.d)
-include $(NBA_SIGN_OBJ:.o=.d)
-include $(NBA_VERIFY_OBJ:.o=.d)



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
# Compile library objects (libnba.a, host, freestanding-safe)
# ============================================================

$(OBJ_DIR)/src/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Build libnba.a
# ============================================================

$(LIB): $(OBJ) | dirs
	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Compile NBA host tool objects
# ============================================================
#
# One rule per tool, each adding ONLY that tool's private include
# directory (plus the crypto/key-management keygen header for the tool
# that can generate keys).  Every tool has its own header with
# distinct names, so a shared include path on HOST_CFLAGS would
# cross-wire them silently.

$(OBJ_DIR)/tools/nba/commands/build/src/%.o: $(TOOLS_DIR)/nba/commands/build/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba/commands/build/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nba/commands/generate/src/%.o: $(TOOLS_DIR)/nba/commands/generate/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba/commands/generate/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nba/commands/view/src/%.o: $(TOOLS_DIR)/nba/commands/view/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba/commands/view/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nba/commands/sign/src/%.o: $(TOOLS_DIR)/nba/commands/sign/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba/commands/sign/include \
	-I$(KEYSEC_NBA_DIR)/tools \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nba/commands/verify/src/%.o: $(TOOLS_DIR)/nba/commands/verify/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba/commands/verify/include \
	-c $< \
	-o $@



# ============================================================
# Compile shared host tool objects (crypto/security/host)
# ============================================================

$(OBJ_DIR)/tools/nba/common/%.o: $(HOST_COMMON_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Compile key-management objects (crypto/key-management)
# ============================================================
#
# The keygen objects live under crypto/key-management/security/<fmt>/tools
# and are compiled straight into the tool that exposes them - no
# archive, no copy into boot/nba.

$(OBJ_DIR)/keymgmt/security/nba/%.o: $(KEYSEC_NBA_DIR)/tools/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(KEYSEC_NBA_DIR)/tools \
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
# Master test suite (single compiled C binary)
# ============================================================
#
# boot/nba/tests/test_nba.c is the one NBA test entry point.  It runs
# the libnba/libnebcrypto checks in-process and then exercises the
# real tool binaries in boot/nba/build/bin (mknba, nba-gen,
# nba-view, nba-sign, nba-verify) as child processes, with positive
# and negative cases for each.

MASTER_TEST_SRC := $(ROOT)/boot/nba/tests/test_nba.c
MASTER_TEST_BIN := $(INSTALL_TESTS)/test_nba

$(MASTER_TEST_BIN): $(MASTER_TEST_SRC) $(NBASIGN_COMMON) $(LIB) $(BOOTSEC_LIB) $(CRYPTO_LIB)
	@mkdir -p $(dir $@)
	$(CC) \
	$(filter-out -MMD -MP,$(HOST_CFLAGS)) \
	-I$(SRC_DIR) \
	-DNBA_BINDIR=\"$(BIN_DIR)\" \
	-DNBA_SECKEYDIR=\"$(KEYSEC_NBA_DIR)/keys\" \
	-DNBA_FRAMES_DIR=\"$(ROOT)/boot/nba/files/frames\" \
	$< \
	$(NBASIGN_COMMON) \
	$(LIB) \
	$(BOOTSEC_LIB) $(CRYPTO_LIB) \
	-lcrypto \
	-o $@

test: all $(MASTER_TEST_BIN)
	TMPDIR=/tmp $(MASTER_TEST_BIN)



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

# ============================================================
# Signing key (per format - security/nba/keys/)
# ============================================================

NBA_KEY ?= $(KEYSEC_NBA_DIR)/keys/signing.priv.pem



# ============================================================
# Splash generation (files/ -> build/splash.nba)
# ============================================================
#
# Same recipe as deploy.sh: full-resolution frames, 60-frame
# keyframes, 32px tiles, structural self-check after writing.

SPLASH_DIR := $(ROOT)/boot/nba/files
SPLASH     := $(BUILD_DIR)/splash.nba

splash: $(UNIFIED_TOOL) $(LIB)
	$(MKNBA) build $(SPLASH_DIR) $(SPLASH) \
	--keyframe-interval 60 \
	--tile-size 32 \
	--verify



# ============================================================
# Sign build/splash.nba (appends NEB_SIG_BLOCK, idempotent)
# ============================================================
#
# Any mknba rebuild rewrites the file without a signature block, so
# the splash must be (re)signed after the last rebuild and before
# deployment/embedding.  Checked-in splash assets that are real NBA
# images are signed too; Git-LFS pointer stubs are skipped with a
# message (pull them with `git lfs pull` first).

# ============================================================
# Verify signed splash (structure + signature)
# ============================================================

# ============================================================
# Deploy splash to EFI partition
#
# Auto-detects the first partition of nebulon.img and copies the
# signed splash as EFI/NEBULON/display - the file path
# NbaDisplayShow() reads.
# ============================================================

IMG ?= $(ROOT)/vm/nebulon.img

# ============================================================
# Unified NBA CLI: one executable with format subcommands.
# Existing operation implementations are linked as renamed entrypoints.
# The build/bin directory contains exactly one host executable: nba.
# ============================================================

UNIFIED_TOOL := $(BIN_DIR)/nba

$(OBJ_DIR)/tools/nba/commands/build/src/mknba.o: $(TOOLS_DIR)/nba/commands/build/src/mknba.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_build -I$(TOOLS_DIR)/nba/commands/build/include -c $< -o $@

$(OBJ_DIR)/tools/nba/commands/generate/src/nba_gen.o: $(TOOLS_DIR)/nba/commands/generate/src/nba_gen.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_generate -I$(TOOLS_DIR)/nba/commands/generate/include -c $< -o $@

$(OBJ_DIR)/tools/nba/commands/view/src/nba_view.o: $(TOOLS_DIR)/nba/commands/view/src/nba_view.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_view -I$(TOOLS_DIR)/nba/commands/view/include -c $< -o $@


$(OBJ_DIR)/tools/nba/commands/verify/src/nba_verify.o: $(TOOLS_DIR)/nba/commands/verify/src/nba_verify.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_verify -I$(TOOLS_DIR)/nba/commands/verify/include -c $< -o $@

$(UNIFIED_TOOL): $(MKNBA_OBJ) $(NBAGEN_OBJ) $(NBA_VIEW_OBJ) $(NBA_SIGN_OBJ) $(NBA_VERIFY_OBJ) $(KEYSEC_NBA_OBJ) $(NBASIGN_COMMON) $(LIB) $(BOOTSEC_LIB) $(CRYPTO_LIB) $(TOOLS_DIR)/nba/main.c
	$(CC) $(TOOLS_DIR)/nba/main.c $(MKNBA_OBJ) $(NBAGEN_OBJ) $(NBA_VIEW_OBJ) $(NBA_SIGN_OBJ) $(NBA_VERIFY_OBJ) $(KEYSEC_NBA_OBJ) $(NBASIGN_COMMON) $(LIB) $(BOOTSEC_LIB) $(CRYPTO_LIB) -lpng16 -lz -lm -lcrypto -o $@


# Extra private key-generation header for the unified NBA signer.
$(OBJ_DIR)/tools/nba/commands/sign/src/nba_sign.o: $(TOOLS_DIR)/nba/commands/sign/src/nba_sign.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_sign -I$(TOOLS_DIR)/nba/commands/sign/include -I$(KEYSEC_NBA_DIR)/tools -I$(KEYSEC_COMMON_DIR)/tools -c $< -o $@

# ------------------------------------------------------------
# Standard targets
# ------------------------------------------------------------
.PHONY: libs tools files artifacts sign verify list help

libs: $(LIB) $(BOOTSEC_LIB) $(CRYPTO_LIB)

tools: $(UNIFIED_TOOL)
	@set -eu; mkdir -p "$(ROOT)/tools"; tmp="$(ROOT)/tools/.nba.tmp.$$$$"; \
	  trap 'rm -f "$$tmp"' EXIT; install -m 0755 "$(UNIFIED_TOOL)" "$$tmp"; \
	  mv -f "$$tmp" "$(ROOT)/tools/nba"; \
	  rm -f "$(ROOT)/tools/mknba" "$(ROOT)/tools/nba-gen" "$(ROOT)/tools/nba-view" "$(ROOT)/tools/nba-sign" "$(ROOT)/tools/nba-verify"

files: splash
	@set -eu; mkdir -p "$(ROOT)/boot/nba/files"; \
	  tmp="$(ROOT)/boot/nba/files/.splash.nba.tmp.$$"; cp "$(SPLASH)" "$tmp"; mv -f "$tmp" "$(ROOT)/boot/nba/files/splash.nba"
artifacts: files

INPUT ?=
NBA_KEY ?= $(KEYSEC_NBA_DIR)/keys/signing.priv.pem

sign: tools
	@test -n "$(INPUT)" -a -f "$(INPUT)" || { echo "Usage: make sign INPUT=<one .nba file> [NBA_KEY=<private-key>]"; exit 2; }
	@test "$(words $(INPUT))" -eq 1 || { echo "sign accepts exactly one input"; exit 2; }
	"$(ROOT)/tools/nba" sign -in "$(INPUT)" -key "$(NBA_KEY)"

verify: tools
	@test -n "$(INPUT)" -a -f "$(INPUT)" || { echo "Usage: make verify INPUT=<one .nba file>"; exit 2; }
	@test "$(words $(INPUT))" -eq 1 || { echo "verify accepts exactly one input"; exit 2; }
	@if "$(ROOT)/tools/nba" verify "$(INPUT)" >/dev/null 2>&1; then echo YES; else echo NO; exit 1; fi

list:
	@printf '%s\n' 'all dirs libs tools files test sign verify clean list help'

help: list
	@echo 'sign/verify require INPUT=<one .nba file>; signing is in-place.'
