# ============================================================
# Nebulon Encryption Module - Build System
#
# AES-256-GCM encryption for proprietary binaries.
#
# Targets:
#   make            Build library + tools + tests
#   make test       Run tests
#   make clean      Remove build artifacts
#
# Output:
#   build/
#     lib/libnebenc.a       (encryption library)
#     tools/encrypt         (encryption CLI)
#     tools/decrypt         (decryption CLI)
#     tools/test_encryption (test suite)
# ============================================================

ROOT    := /home/ahansantra09/Nebulon-OS
CC       = gcc
CFLAGS   = -std=gnu99 -Wall -Wextra -Wpedantic -O2
CFLAGS  += -I$(ROOT)/encryption/include

OPENSSL_CFLAGS = $(shell pkg-config --cflags openssl 2>/dev/null)
OPENSSL_LIBS   = $(shell pkg-config --libs openssl 2>/dev/null || echo "-lssl -lcrypto")

BUILD_DIR  = $(ROOT)/encryption/build
OBJ_DIR    = $(BUILD_DIR)/obj
LIB_DIR    = $(BUILD_DIR)/lib
TOOL_DIR   = $(BUILD_DIR)/tools
SRC_DIR    = $(ROOT)/encryption/src
TOOL_SRC   = $(ROOT)/encryption/tools
INC_DIR    = $(ROOT)/encryption/include
INSTALL_TOOLS = $(ROOT)/tools
INSTALL_TESTS = $(ROOT)/tests

OBJS = $(OBJ_DIR)/neb_encryption.o
LIB_STATIC = $(LIB_DIR)/libnebenc.a

.PHONY: all build clean test dirs

all: build

build: dirs $(LIB_STATIC) $(TOOL_DIR)/encrypt $(TOOL_DIR)/decrypt $(TOOL_DIR)/test_encryption
	@echo "Build complete."

dirs:
	@mkdir -p $(OBJ_DIR) $(LIB_DIR) $(TOOL_DIR)

# ============================================================
# Library
# ============================================================

$(OBJ_DIR)/neb_encryption.o: $(SRC_DIR)/neb_encryption.c $(INC_DIR)/neb_encryption.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) -c $< -o $@
	@echo "Built $@"

$(LIB_STATIC): $(OBJS)
	ar rcs $@ $^
	@echo "Built $@"

# ============================================================
# Tools
# ============================================================

$(TOOL_DIR)/encrypt: $(TOOL_SRC)/encrypt.c $(LIB_STATIC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) $< -o $@ -L$(LIB_DIR) -lnebenc $(OPENSSL_LIBS)
	@echo "Built $@"

$(TOOL_DIR)/decrypt: $(TOOL_SRC)/decrypt.c $(LIB_STATIC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) $< -o $@ -L$(LIB_DIR) -lnebenc $(OPENSSL_LIBS)
	@echo "Built $@"

# ============================================================
# Tests
# ============================================================

$(TOOL_DIR)/test_encryption: $(TOOL_SRC)/test_encryption.c $(LIB_STATIC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OPENSSL_CFLAGS) $< -o $@ -L$(LIB_DIR) -lnebenc $(OPENSSL_LIBS)
	@echo "Built $@"

test: $(TOOL_DIR)/test_encryption
	@echo "Running encryption tests..."
	@$(TOOL_DIR)/test_encryption

# ============================================================
# Encrypt
#
# Mounts the EFI partition from the boot image, encrypts
# nebuloader.efi and all .nbm modules with AES-256-GCM in-place.
# Does NOT encrypt BOOTX64.EFI (it is the root of trust).
#
# Usage:
#   make encrypt                    encrypt on default image
#   make encrypt IMG=/path/to.img   encrypt on custom image
#
# Requires: sudo (for losetup, mount, umount)
# ============================================================

IMG         ?= $(ROOT)/vm/nebulon.img
MOUNT_POINT := $(ROOT)/vm/mnt
ENCRYPT_TOOL := $(TOOL_DIR)/encrypt
ENCRYPT_KEY  := $(ROOT)/security/keys/encryption.key

.PHONY: encrypt

encrypt: $(TOOL_DIR)/encrypt
	@echo "Encrypting EFI partition on $(IMG)..."
	@LOOP=$$(sudo losetup -Pf --show "$(IMG)"); \
	PART="$${LOOP}p1"; \
	mkdir -p "$(MOUNT_POINT)"; \
	sudo mount "$${PART}" "$(MOUNT_POINT)"; \
	echo "Mounted $${PART}"; \
	FOUND=0; \
	if [ -f "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi" ]; then \
		MAGIC=$$(sudo xxd -l 4 -p "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi"); \
		if [ "$$MAGIC" = "4e42454e" ]; then \
			echo "  Skipping: nebuloader.efi (already encrypted)"; \
		else \
			echo "  Encrypting: nebuloader.efi"; \
			sudo "$(ENCRYPT_TOOL)" --key "$(ENCRYPT_KEY)" "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi" "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi.tmp"; \
			if [ $$? -eq 0 ]; then \
				sudo mv "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi.tmp" "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi"; \
				FOUND=$$((FOUND + 1)); \
			else \
				rm -f "$(MOUNT_POINT)/EFI/NEBULON/nebuloader.efi.tmp"; \
				echo "    FAILED — skipping nebuloader.efi"; \
			fi; \
		fi; \
	fi; \
	for f in $$(sudo find "$(MOUNT_POINT)" -name '*.nbm' -type f 2>/dev/null); do \
		MAGIC=$$(sudo xxd -l 4 -p "$$f"); \
		if [ "$$MAGIC" = "4e42454e" ]; then \
			echo "  Skipping: $$(basename $$f) (already encrypted)"; \
			continue; \
		fi; \
		echo "  Encrypting: $$(basename $$f)"; \
		sudo "$(ENCRYPT_TOOL)" --key "$(ENCRYPT_KEY)" "$$f" "$${f}.tmp"; \
		if [ $$? -eq 0 ]; then \
			sudo mv "$${f}.tmp" "$$f"; \
			FOUND=$$((FOUND + 1)); \
		else \
			rm -f "$${f}.tmp"; \
			echo "    FAILED — skipping $$(basename $$f)"; \
		fi; \
	done; \
	echo "Encrypted $$FOUND file(s) total"; \
	sync; \
	sudo umount "$(MOUNT_POINT)"; \
	sudo losetup -d "$${LOOP}"; \
	echo "Done."

# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(BUILD_DIR)
	@echo "Cleaned build/"

install: build
	@echo "Installing encryption tools..."
	cp $(TOOL_DIR)/encrypt $(INSTALL_TOOLS)/encrypt
	cp $(TOOL_DIR)/decrypt $(INSTALL_TOOLS)/decrypt
	cp $(TOOL_DIR)/test_encryption $(INSTALL_TESTS)/test_encryption
	@echo "Encryption tools installed."
