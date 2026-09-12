# ============================================================
# Nebulon Security Module - Build System
#
# Targets:
#   make            Build library + tools + tests
#   make test       Run tests
#   make install    Copy binaries to root tools/ and tests/
#   make deploy     Mount EFI, sign all .nvtx files, unmount
#   make clean      Remove build artifacts
#
# Output:
#   build/
#     lib/libnebcrypto.a
#     tools/sign, verify, keygen, test_signing
#
# Installed:
#   ../tools/sign, verify, keygen
#   ../tests/test_signing
#
# Version: 3.0.0.0
# ============================================================

ROOT    := /home/ahansantra09/Nebulon-OS
CC       = gcc
CFLAGS   = -std=gnu99 -Wall -Wextra -Wpedantic -O2
CFLAGS  += -I$(ROOT)/security/include

OPENSSL_CFLAGS = $(shell pkg-config --cflags openssl 2>/dev/null)
OPENSSL_LIBS   = $(shell pkg-config --libs openssl 2>/dev/null || echo "-lssl -lcrypto")

BUILD_DIR  = $(ROOT)/security/build
OBJ_DIR    = $(BUILD_DIR)/obj
LIB_DIR    = $(BUILD_DIR)/lib
TOOL_DIR   = $(BUILD_DIR)/tools
SRC_DIR    = $(ROOT)/security/src
TOOL_SRC   = $(ROOT)/security/tools

INSTALL_TOOLS = $(ROOT)/tools
INSTALL_TESTS = $(ROOT)/tests

# Deploy: boot image and mount point
IMG         ?= $(ROOT)/vm/nebulon.img
MOUNT_POINT := $(ROOT)/vm/mnt
SIGN_TOOL   := $(TOOL_DIR)/sign

# Library objects
OBJS = $(OBJ_DIR)/neb_sign.o $(OBJ_DIR)/neb_key_table.o \
       $(OBJ_DIR)/neb_aead.o $(OBJ_DIR)/neb_tpm.o \
       $(OBJ_DIR)/neb_x509.o $(OBJ_DIR)/neb_crl.o \
       $(OBJ_DIR)/neb_timestamp.o $(OBJ_DIR)/neb_audit.o

LIB_STATIC = $(LIB_DIR)/libnebcrypto.a

.PHONY: all build clean install test dirs

all: build

build: dirs $(LIB_STATIC) $(TOOL_DIR)/sign $(TOOL_DIR)/verify $(TOOL_DIR)/keygen $(TOOL_DIR)/test_signing $(TOOL_DIR)/test_gov
	@echo "Build complete."

dirs:
	@mkdir -p $(OBJ_DIR) $(LIB_DIR) $(TOOL_DIR)

# ============================================================
# Library
# ============================================================

$(OBJ_DIR)/neb_sign.o: $(SRC_DIR)/neb_sign.c $(ROOT)/security/include/neb_sign.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_key_table.o: $(SRC_DIR)/neb_key_table.c $(ROOT)/security/include/neb_key_table.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_aead.o: $(SRC_DIR)/neb_aead.c $(ROOT)/security/include/neb_aead.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_tpm.o: $(SRC_DIR)/neb_tpm.c $(ROOT)/security/include/neb_tpm.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_x509.o: $(SRC_DIR)/neb_x509.c $(ROOT)/security/include/neb_x509.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_crl.o: $(SRC_DIR)/neb_crl.c $(ROOT)/security/include/neb_crl.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_timestamp.o: $(SRC_DIR)/neb_timestamp.c $(ROOT)/security/include/neb_timestamp.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) -c $< -o $@

$(OBJ_DIR)/neb_audit.o: $(SRC_DIR)/neb_audit.c $(ROOT)/security/include/neb_audit.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) -c $< -o $@

$(LIB_STATIC): $(OBJS)
	ar rcs $@ $^
	@echo "Built $@"

# ============================================================
# Tools
# ============================================================

$(TOOL_DIR)/sign: $(TOOL_SRC)/neb_sign_tool.c $(LIB_STATIC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) $< -o $@ -L$(LIB_DIR) -lnebcrypto $(OPENSSL_LIBS)
	@echo "Built $@"

$(TOOL_DIR)/verify: $(TOOL_SRC)/neb_verify_tool.c $(LIB_STATIC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) $< -o $@ -L$(LIB_DIR) -lnebcrypto $(OPENSSL_LIBS)
	@echo "Built $@"

$(TOOL_DIR)/keygen: $(TOOL_SRC)/neb_keygen.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) $< -o $@ $(OPENSSL_LIBS)
	@echo "Built $@"

# ============================================================
# Tests
# ============================================================

$(TOOL_DIR)/test_signing: $(TOOL_SRC)/test_signing.c $(LIB_STATIC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) $< -o $@ -L$(LIB_DIR) -lnebcrypto $(OPENSSL_LIBS)
	@echo "Built $@"

$(TOOL_DIR)/test_gov: $(TOOL_SRC)/test_gov.c $(LIB_STATIC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) $< -o $@ -L$(LIB_DIR) -lnebcrypto $(OPENSSL_LIBS)
	@echo "Built $@"

test: $(TOOL_DIR)/test_signing $(TOOL_DIR)/test_gov
	@echo "Running tests..."
	@$(TOOL_DIR)/test_signing
	@$(TOOL_DIR)/test_gov

# ============================================================
# Install
#
# Copies binaries to:
#   ../tools/    sign, verify, keygen
#   ../tests/    test_signing
# ============================================================

install: build
	@mkdir -p $(INSTALL_TOOLS) $(INSTALL_TESTS)
	cp $(TOOL_DIR)/sign       $(INSTALL_TOOLS)/sign
	cp $(TOOL_DIR)/verify     $(INSTALL_TOOLS)/verify_signature
	cp $(TOOL_DIR)/keygen     $(INSTALL_TOOLS)/keygen
	cp $(TOOL_DIR)/test_signing $(INSTALL_TESTS)/test_signing
	cp $(TOOL_DIR)/test_gov   $(INSTALL_TESTS)/test_gov
	@echo "Installed to $(INSTALL_TOOLS)/ and $(INSTALL_TESTS)/"

# ============================================================
# Deploy
#
# Mounts the EFI partition from the boot image via loop,
# signs all .nvtx, .nbm, .nbt, .ncfg files and nebuloader.efi in-place.
# Does NOT sign BOOTX64.EFI (it is the root of trust).
#
# Usage:
#   make deploy                    sign on default image
#   make deploy IMG=/path/to.img   sign on custom image
#
# Requires: sudo (for losetup, mount, umount)
# ============================================================

.PHONY: deploy

deploy: $(SIGN_TOOL)
	@echo "Deploying signatures on $(IMG)..."
	@LOOP=$$(sudo losetup -Pf --show "$(IMG)"); \
	PART="$${LOOP}p1"; \
	mkdir -p "$(MOUNT_POINT)"; \
	sudo mount "$${PART}" "$(MOUNT_POINT)"; \
	echo "Mounted $${PART}"; \
	FOUND=0; \
	if [ -f "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi" ]; then \
		echo "  Signing (full): nebuloader.efi"; \
		sudo "$(SIGN_TOOL)" -in "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi" --verify; \
		if [ $$? -eq 0 ]; then FOUND=$$((FOUND + 1)); fi; \
	fi; \
	for f in $$(sudo find "$(MOUNT_POINT)" -name '*.nvtx' -type f 2>/dev/null); do \
		echo "  Signing (nvtx header): $$f"; \
		sudo "$(SIGN_TOOL)" -in "$$f" --nvtx; \
		if [ $$? -eq 0 ]; then FOUND=$$((FOUND + 1)); fi; \
	done; \
	for f in $$(sudo find "$(MOUNT_POINT)" -name '*.nbm' -type f 2>/dev/null); do \
		echo "  Signing (full): $$f"; \
		sudo "$(SIGN_TOOL)" -in "$$f"; \
		if [ $$? -eq 0 ]; then FOUND=$$((FOUND + 1)); fi; \
	done; \
	for f in $$(sudo find "$(MOUNT_POINT)" -name '*.nbt' -type f 2>/dev/null); do \
		echo "  Signing (full): $$f"; \
		sudo "$(SIGN_TOOL)" -in "$$f"; \
		if [ $$? -eq 0 ]; then FOUND=$$((FOUND + 1)); fi; \
	done; \
	for f in $$(sudo find "$(MOUNT_POINT)" -name '*.ncfg' -type f 2>/dev/null); do \
		echo "  Signing (ncfg mutable): $$f"; \
		sudo "$(SIGN_TOOL)" -in "$$f" --ncfg; \
		if [ $$? -eq 0 ]; then FOUND=$$((FOUND + 1)); fi; \
	done; \
	echo "Signed $$FOUND file(s) total"; \
	sync; \
	sudo umount "$(MOUNT_POINT)"; \
	sudo losetup -d "$${LOOP}"; \
	echo "Done."

# ============================================================
# Sign
#
# Signs all component files in the build tree (not on disk).
# Run this after building all components, before deploying.
#
# Signs: nebulon.nbt, *.nbm, boot.ncfg, nebuloader.efi
# Does NOT sign BOOTX64.EFI (root of trust).
#
# Usage: make sign
# ============================================================

.PHONY: sign

sign: $(SIGN_TOOL)
	@echo "Signing all components..."
	@FOUND=0; \
	if [ -f "$(ROOT)/boot/nbt/nebulon.nbt" ]; then \
		echo "  Signing nebulon.nbt"; \
		"$(SIGN_TOOL)" -in "$(ROOT)/boot/nbt/nebulon.nbt"; \
		FOUND=$$((FOUND + 1)); \
	fi; \
	for f in $(ROOT)/boot/nbm/build/bin/*.nbm; do \
		if [ -f "$$f" ]; then \
			echo "  Signing $$(basename $$f)"; \
			"$(SIGN_TOOL)" -in "$$f"; \
			FOUND=$$((FOUND + 1)); \
		fi; \
	done; \
	if [ -f "$(ROOT)/boot/ncfg/build/boot.ncfg" ]; then \
		echo "  Signing boot.ncfg"; \
		"$(SIGN_TOOL)" -in "$(ROOT)/boot/ncfg/build/boot.ncfg" --ncfg; \
		FOUND=$$((FOUND + 1)); \
	fi; \
	for f in $(ROOT)/boot/nvtx/build/bin/*.nvtx; do \
		if [ -f "$$f" ]; then \
			echo "  Signing $$(basename $$f)"; \
			"$(SIGN_TOOL)" -in "$$f" --nvtx; \
			FOUND=$$((FOUND + 1)); \
		fi; \
	done; \
	if [ -f "$(ROOT)/boot/nebuloader/build/nebuloader.efi" ]; then \
		echo "  Signing nebuloader.efi"; \
		"$(SIGN_TOOL)" -in "$(ROOT)/boot/nebuloader/build/nebuloader.efi"; \
		FOUND=$$((FOUND + 1)); \
	fi; \
	echo "Signed $$FOUND file(s)"


# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(BUILD_DIR)
	@echo "Cleaned build/"
