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
# Encrypts all NBM modules and nebuloader.efi using AES-256-GCM.
# Keys are stored in TPM NVRAM.
#
# Usage: make encrypt
# ============================================================

.PHONY: encrypt

encrypt: $(TOOL_DIR)/encrypt
	@echo "Encrypting all components..."
	@FOUND=0; \
	for f in $(ROOT)/boot/nbm/build/bin/*.nbm; do \
		if [ -f "$$f" ]; then \
			echo "  Encrypting $$(basename $$f)"; \
			"$(TOOL_DIR)" encrypt "$$f" "$$f.enc"; \
			if [ $$? -eq 0 ]; then \
				mv "$$f.enc" "$$f"; \
				FOUND=$$((FOUND + 1)); \
			fi; \
		fi; \
	done; \
	if [ -f "$(ROOT)/boot/nebuloader/build/nebuloader.efi" ]; then \
		echo "  Encrypting nebuloader.efi"; \
		"$(TOOL_DIR)" encrypt "$(ROOT)/boot/nebuloader/build/nebuloader.efi" "$(ROOT)/boot/nebuloader/build/nebuloader.efi.enc"; \
		if [ $$? -eq 0 ]; then \
			mv "$(ROOT)/boot/nebuloader/build/nebuloader.efi.enc" "$(ROOT)/boot/nebuloader/build/nebuloader.efi"; \
			FOUND=$$((FOUND + 1)); \
		fi; \
	fi; \
	echo "Encrypted $$FOUND file(s)"

# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(BUILD_DIR)
	@echo "Cleaned build/"
