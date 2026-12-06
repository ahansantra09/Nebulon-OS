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


# The recursion rule for security/crypto's libnebcrypto.a lives between the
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
# in boot/nbm/tools/common/ - the same sources nbm-sign links - and
# is compiled straight into the NBA binaries here.  Single
# implementation, no copies in boot/nba/tools/ (mirrors how
# boot/ncfg/Makefile does it).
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
-I$(ROOT)/boot/nba/include \
-I$(ROOT)/boot/nba/tools/common/include \
-I$(ROOT)/security/crypto/verification/include \
-I$(ROOT)/boot/security/verification/include \
-I$(ROOT)/boot/security/encryption/include \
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
# NBA host tools (boot/nba/tools/<tool>)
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
# shared host crypto is compiled from boot/nbm/tools/common (above).

MKNBA_SRC     := $(wildcard $(TOOLS_DIR)/mknba/src/*.c)
NBAGEN_SRC    := $(wildcard $(TOOLS_DIR)/nba-gen/src/*.c)
NBA_VIEW_SRC  := $(wildcard $(TOOLS_DIR)/nba-view/src/*.c)
NBA_SIGN_SRC  := $(wildcard $(TOOLS_DIR)/nba-sign/src/*.c)
NBA_VERIFY_SRC := $(wildcard $(TOOLS_DIR)/nba-verify/src/*.c)

MKNBA_OBJ     := $(patsubst $(TOOLS_DIR)/mknba/src/%.c,$(OBJ_DIR)/tools/mknba/src/%.o,$(MKNBA_SRC))
NBAGEN_OBJ    := $(patsubst $(TOOLS_DIR)/nba-gen/src/%.c,$(OBJ_DIR)/tools/nba-gen/src/%.o,$(NBAGEN_SRC))
NBA_VIEW_OBJ  := $(patsubst $(TOOLS_DIR)/nba-view/src/%.c,$(OBJ_DIR)/tools/nba-view/src/%.o,$(NBA_VIEW_SRC))
NBA_SIGN_OBJ  := $(patsubst $(TOOLS_DIR)/nba-sign/src/%.c,$(OBJ_DIR)/tools/nba-sign/src/%.o,$(NBA_SIGN_SRC))
NBA_VERIFY_OBJ := $(patsubst $(TOOLS_DIR)/nba-verify/src/%.c,$(OBJ_DIR)/tools/nba-verify/src/%.o,$(NBA_VERIFY_SRC))



# ============================================================
# Shared host tool support objects (from boot/nbm/tools/common)
# ============================================================
#
# The exact subset each tool links - nothing unused in any binary.
# No intermediate archive anywhere in the link.

NBASIGN_COMMON := \
$(OBJ_DIR)/tools/common/security/neb_sign.o \
$(OBJ_DIR)/tools/common/security/pemkey.o \
$(OBJ_DIR)/tools/common/host/hostfile.o

NBAVERIFY_COMMON := \
$(OBJ_DIR)/tools/common/security/neb_sign.o \
$(OBJ_DIR)/tools/common/security/pemkey.o \
$(OBJ_DIR)/tools/common/host/hostfile.o



# ============================================================
# Key management (security/key-management)
# ============================================================
#
# Keys are organised by FILE FORMAT: every .nba is signed with the
# one Ed25519 pair under security/nba/keys/, and the code that
# generates it lives beside the key.  boot/nba/tools therefore holds
# no key material and no key-generation code - nba-sign links these
# objects and exposes them as `-keygen`.
#
# security/common/tools/ is the format-agnostic PEM pair writer
# shared by every per-format keygen (compiled as a bare object).

KEYMGMT_DIR       := $(ROOT)/security/key-management
KEYSEC_COMMON_DIR := $(KEYMGMT_DIR)/security/common
KEYSEC_NBA_DIR    := $(KEYMGMT_DIR)/security/nba

KEYSEC_NBA_SRC := \
$(wildcard $(KEYSEC_NBA_DIR)/tools/*.c) \
$(wildcard $(KEYSEC_COMMON_DIR)/tools/*.c)

KEYSEC_NBA_OBJ := \
$(patsubst $(KEYSEC_NBA_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/nba/%.o,\
           $(filter $(KEYSEC_NBA_DIR)/tools/%,$(KEYSEC_NBA_SRC))) \
$(patsubst $(KEYSEC_COMMON_DIR)/tools/%.c,$(OBJ_DIR)/keymgmt/security/common/%.o,\
           $(filter $(KEYSEC_COMMON_DIR)/tools/%,$(KEYSEC_NBA_SRC)))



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

MKNBA      := $(BIN_DIR)/mknba
NBA_GEN    := $(BIN_DIR)/nba-gen
NBA_VIEW   := $(BIN_DIR)/nba-view
NBA_SIGN   := $(BIN_DIR)/nba-sign
NBA_VERIFY := $(BIN_DIR)/nba-verify

NBA_TOOL_BINS := $(MKNBA) $(NBA_GEN) $(NBA_VIEW) $(NBA_SIGN) $(NBA_VERIFY)



# ============================================================
# Targets
# ============================================================

.PHONY: all dirs clean rebuild test install sign verify splash deploy

all: dirs $(LIB) $(NBA_TOOL_BINS)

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

$(LIB): $(OBJ)
	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Compile NBA host tool objects
# ============================================================
#
# One rule per tool, each adding ONLY that tool's private include
# directory (plus the security/key-management keygen header for the tool
# that can generate keys).  Every tool has its own header with
# distinct names, so a shared include path on HOST_CFLAGS would
# cross-wire them silently.

$(OBJ_DIR)/tools/mknba/src/%.o: $(TOOLS_DIR)/mknba/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/mknba/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nba-gen/src/%.o: $(TOOLS_DIR)/nba-gen/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba-gen/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nba-view/src/%.o: $(TOOLS_DIR)/nba-view/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba-view/include \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nba-sign/src/%.o: $(TOOLS_DIR)/nba-sign/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba-sign/include \
	-I$(KEYSEC_NBA_DIR)/tools \
	-c $< \
	-o $@

$(OBJ_DIR)/tools/nba-verify/src/%.o: $(TOOLS_DIR)/nba-verify/src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-I$(TOOLS_DIR)/nba-verify/include \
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
# The keygen objects live under security/key-management/security/<fmt>/tools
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
# Build NBA host tools
# ============================================================
#
# mknba / nba-gen / nba-view link libnba.a (validator + error
# strings).  mknba additionally needs libpng16 + zlib for the PNG
# decode path; nba-gen needs zlib + libm for its synthetic encoder.
# nba-sign links libnba.a (structural gate before hashing) plus the
# keygen objects; nba-verify links libnebcrypto.a so its default
# check IS the bootloader's verifier - no libnba.a: it checks the
# signature, not the file.

$(MKNBA): $(MKNBA_OBJ) $(LIB)
	$(CC) \
	$(MKNBA_OBJ) \
	$(LIB) \
	-lpng16 \
	-lz \
	-o $@

$(NBA_GEN): $(NBAGEN_OBJ) $(LIB)
	$(CC) \
	$(NBAGEN_OBJ) \
	$(LIB) \
	-lz \
	-lm \
	-o $@

$(NBA_VIEW): $(NBA_VIEW_OBJ) $(LIB)
	$(CC) \
	$^ \
	-o $@

$(NBA_SIGN): $(NBA_SIGN_OBJ) $(KEYSEC_NBA_OBJ) $(NBASIGN_COMMON) $(LIB)
	$(CC) \
	$(NBA_SIGN_OBJ) \
	$(KEYSEC_NBA_OBJ) \
	$(NBASIGN_COMMON) \
	$(LIB) \
	-lcrypto \
	-o $@

$(NBA_VERIFY): $(NBA_VERIFY_OBJ) $(NBAVERIFY_COMMON) $(CRYPTO_LIB) $(BOOTSEC_LIB)
	$(CC) \
	$(NBA_VERIFY_OBJ) \
	$(NBAVERIFY_COMMON) \
	$(CRYPTO_LIB) $(BOOTSEC_LIB) \
	-lcrypto \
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

$(MASTER_TEST_BIN): $(MASTER_TEST_SRC) $(NBASIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB)
	@mkdir -p $(dir $@)
	$(CC) \
	$(filter-out -MMD -MP,$(HOST_CFLAGS)) \
	-I$(SRC_DIR) \
	-DNBA_BINDIR=\"$(BIN_DIR)\" \
	-DNBA_SECKEYDIR=\"$(KEYSEC_NBA_DIR)/keys\" \
	-DNBA_FRAMES_DIR=\"$(ROOT)/boot/nba/Boot_Screen/frames\" \
	$< \
	$(NBASIGN_COMMON) \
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
	@echo "Installing NBA tools..."
	cp $(MKNBA) $(INSTALL_TOOLS)/mknba
	cp $(NBA_GEN) $(INSTALL_TOOLS)/nba-gen
	cp $(NBA_VIEW) $(INSTALL_TOOLS)/nba-view
	cp $(NBA_SIGN) $(INSTALL_TOOLS)/nba-sign
	cp $(NBA_VERIFY) $(INSTALL_TOOLS)/nba-verify
	@echo "NBA install complete."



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
# Signing key (per format - security/nba/keys/)
# ============================================================

NBA_KEY ?= $(KEYSEC_NBA_DIR)/keys/signing.priv.pem



# ============================================================
# Splash generation (Boot_Screen -> build/splash.nba)
# ============================================================
#
# Same recipe as deploy.sh: full-resolution frames, 60-frame
# keyframes, 32px tiles, structural self-check after writing.

SPLASH_DIR := $(ROOT)/boot/nba/Boot_Screen
SPLASH     := $(BUILD_DIR)/splash.nba

splash: all
	$(MKNBA) $(SPLASH_DIR) $(SPLASH) \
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

sign: splash
	$(NBA_SIGN) -in $(SPLASH) -key $(NBA_KEY)
	@for f in $(ROOT)/boot/nba/*.nba; do \
		[ -f "$$f" ] || continue; \
		if [ "`head -c 4 "$$f"`" = "NBA2" ]; then \
			echo "signing $$f"; \
			$(NBA_SIGN) -in "$$f" -key $(NBA_KEY) || exit 1; \
		else \
			echo "skipping $$f (not an NBA image - Git LFS pointer?)"; \
		fi; \
	done



# ============================================================
# Verify signed splash (structure + signature)
# ============================================================

verify: sign
	$(NBA_VIEW) $(SPLASH)
	$(NBA_VERIFY) $(SPLASH)



# ============================================================
# Deploy splash to EFI partition
#
# Auto-detects the first partition of nebulon.img and copies the
# signed splash as EFI/NEBULON/display - the file path
# NbaDisplayShow() reads.
# ============================================================

IMG ?= $(ROOT)/vm/nebulon.img

deploy: verify
	@echo "Deploying NBA splash..."
	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	sudo mkdir -p $(ROOT)/boot/build/mnt_efi/EFI/NEBULON; \
	sudo cp -f $(SPLASH) "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/display"; \
	echo "  Deployed: EFI/NEBULON/display"; \
	sync; \
	sudo umount $(ROOT)/boot/build/mnt_efi; \
	sudo losetup -d "$${LOOP_DEV}"



# ============================================================
# Unified NBA CLI: one executable with format subcommands.
# Existing operation implementations are linked as renamed entrypoints.
# Legacy build/bin names are symlink aliases for existing test harnesses;
# install exports only the unified executable.
# ============================================================

UNIFIED_TOOL := $(BIN_DIR)/nba

$(OBJ_DIR)/tools/mknba/src/mknba.o: $(TOOLS_DIR)/mknba/src/mknba.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_build -I$(TOOLS_DIR)/mknba/include -c $< -o $@

$(OBJ_DIR)/tools/nba-gen/src/nba_gen.o: $(TOOLS_DIR)/nba-gen/src/nba_gen.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_generate -I$(TOOLS_DIR)/nba-gen/include -c $< -o $@

$(OBJ_DIR)/tools/nba-view/src/nba_view.o: $(TOOLS_DIR)/nba-view/src/nba_view.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_view -I$(TOOLS_DIR)/nba-view/include -c $< -o $@

$(OBJ_DIR)/tools/nba-sign/src/nba_sign.o: $(TOOLS_DIR)/nba-sign/src/nba_sign.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_sign -I$(TOOLS_DIR)/nba-sign/include -c $< -o $@

$(OBJ_DIR)/tools/nba-verify/src/nba_verify.o: $(TOOLS_DIR)/nba-verify/src/nba_verify.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_verify -I$(TOOLS_DIR)/nba-verify/include -c $< -o $@

$(UNIFIED_TOOL): $(MKNBA_OBJ) $(NBAGEN_OBJ) $(NBA_VIEW_OBJ) $(NBA_SIGN_OBJ) $(NBA_VERIFY_OBJ) $(KEYSEC_NBA_OBJ) $(NBASIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB) $(TOOLS_DIR)/nba/main.c
	$(CC) $(TOOLS_DIR)/nba/main.c $(MKNBA_OBJ) $(NBAGEN_OBJ) $(NBA_VIEW_OBJ) $(NBA_SIGN_OBJ) $(NBA_VERIFY_OBJ) $(KEYSEC_NBA_OBJ) $(NBASIGN_COMMON) $(LIB) $(CRYPTO_LIB) $(BOOTSEC_LIB) -lpng16 -lz -lm -lcrypto -o $@

all: $(UNIFIED_TOOL)

$(BIN_DIR)/mknba: $(UNIFIED_TOOL)
	ln -sf nba $@

$(BIN_DIR)/nba-gen: $(UNIFIED_TOOL)
	ln -sf nba $@

$(BIN_DIR)/nba-view: $(UNIFIED_TOOL)
	ln -sf nba $@

$(BIN_DIR)/nba-sign: $(UNIFIED_TOOL)
	ln -sf nba $@

$(BIN_DIR)/nba-verify: $(UNIFIED_TOOL)
	ln -sf nba $@

install: all
	@echo "Installing unified NBA tool..."
	install -m 0755 $(UNIFIED_TOOL) $(INSTALL_TOOLS)/nba
	@echo "NBA install complete."

# Extra private key-generation header for the unified NBA signer.
$(OBJ_DIR)/tools/nba-sign/src/nba_sign.o: $(TOOLS_DIR)/nba-sign/src/nba_sign.c $(ROOT)/boot/nba/Makefile
	@mkdir -p $(dir $@)
	$(CC) $(HOST_CFLAGS) -Dmain=nba_cmd_sign -I$(TOOLS_DIR)/nba-sign/include -I$(KEYSEC_NBA_DIR)/tools -c $< -o $@
