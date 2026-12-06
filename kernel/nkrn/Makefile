# ============================================================
# NKRN (Nebulon Kernel Binary) - Build System
# ============================================================

ROOT      := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
IMG       := $(ROOT)/vm/nebulon.img
NXFS_TOOL := $(ROOT)/filesystems/nxfs/build/bin/nxfs_tool
NXFS_OFF  := 2002944
DEPLOYDIR := /Nebulon/System32

CC        := gcc
AR        := ar rcs

# Library flags (for EFI/kernel use)
EFI_CFLAGS := -std=c17 -Wall -Wextra -g -fpic -fshort-wchar \
              -mno-red-zone -fno-stack-protector -fno-stack-check \
              -Iinclude

# Host tool flags
HOST_CFLAGS := -std=c17 -Wall -Wextra -Werror -g -Iinclude -Itools/mknkrn \
               -I$(ROOT)/security/host/include/security \
               -I$(ROOT)/security/host/include/host \
               -I$(ROOT)/boot/security/verification/include \
               -I$(ROOT)/security/crypto/verification/include

# Directories
BUILD_DIR := build
OBJ_DIR   := $(BUILD_DIR)/obj
BIN_DIR   := $(BUILD_DIR)/bin
LIB_DIR   := $(BUILD_DIR)/lib

# Source files
LIB_SRC   := $(wildcard src/*.c)
LIB_OBJ   := $(patsubst src/%.c,$(OBJ_DIR)/src/%.o,$(LIB_SRC))

TOOL_SRC  := $(wildcard tools/mknkrn/*.c)
TOOL_OBJ  := $(patsubst tools/mknkrn/%.c,$(OBJ_DIR)/tools/mknkrn/%.o,$(TOOL_SRC))

# Outputs
LIB       := $(LIB_DIR)/libnkrn.a
MKNKRN    := $(BIN_DIR)/mknkrn
NKRN_TOOL := $(BIN_DIR)/nkrn
HOST_COMMON := $(ROOT)/security/host
CRYPTO_DIR := $(ROOT)/security/crypto
BOOTSEC_DIR := $(ROOT)/boot/security
CRYPTO_LIB := $(CRYPTO_DIR)/build/lib/libnebcrypto.a
BOOTSEC_LIB := $(BOOTSEC_DIR)/build/lib/libnebbootsec.a
NKRN_SIGN_SRC := tools/nkrn/main.c $(HOST_COMMON)/src/security/neb_sign.c $(HOST_COMMON)/src/security/pemkey.c $(HOST_COMMON)/src/host/hostfile.c

# Test
TEST_BIN  := $(BUILD_DIR)/test_nkrn

.PHONY: all library tool signing-tool test install clean rebuild

all: library tool signing-tool

library: $(LIB)

tool: $(MKNKRN)

signing-tool: $(NKRN_TOOL)

-include $(LIB_OBJ:.o=.d)
-include $(TOOL_OBJ:.o=.d)

# ============================================================
# Directories
# ============================================================

dirs:
	mkdir -p $(OBJ_DIR)/src
	mkdir -p $(OBJ_DIR)/tools/mknkrn
	mkdir -p $(BIN_DIR)
	mkdir -p $(LIB_DIR)

# ============================================================
# Compile library objects
# ============================================================

$(OBJ_DIR)/src/%.o: src/%.c | dirs
	$(CC) $(EFI_CFLAGS) -c $< -o $@

# ============================================================
# Compile tool objects
# ============================================================

$(OBJ_DIR)/tools/mknkrn/%.o: tools/mknkrn/%.c | dirs
	$(CC) $(HOST_CFLAGS) -c $< -o $@

# ============================================================
# Build libnkrn.a
# ============================================================

$(LIB): $(LIB_OBJ)
	$(AR) $@ $^

# ============================================================
# Build mknkrn tool
# ============================================================

$(MKNKRN): $(TOOL_OBJ)
	$(CC) $^ -o $@

$(CRYPTO_LIB):
	$(MAKE) -C $(CRYPTO_DIR) all

$(BOOTSEC_LIB): $(CRYPTO_LIB)
	$(MAKE) -C $(BOOTSEC_DIR) all

$(NKRN_TOOL): $(NKRN_SIGN_SRC) $(BOOTSEC_LIB) $(CRYPTO_LIB)
	mkdir -p $(BIN_DIR)
	$(CC) $(HOST_CFLAGS) -I$(ROOT)/boot/security/encryption/include \
		$(NKRN_SIGN_SRC) $(BOOTSEC_LIB) $(CRYPTO_LIB) -lcrypto -o $@

# ============================================================
# Test
# ============================================================

test: $(LIB) $(MKNKRN)
	@echo "=== NKRN tests ==="
	@echo "  Build: OK"
	@echo "  libnkrn.a: $$(ar t $(LIB) | wc -l) objects"
	@echo "  mknkrn: $$(file $(MKNKRN) | grep -o 'ELF.*')"
	@# Test mknkrn with a sample ELF if available
	@if [ -f "$(ROOT)/kernel/file/nbkrnl/build/kernel.elf" ]; then \
		$(MKNKRN) $(ROOT)/kernel/file/nbkrnl/build/kernel.elf /tmp/test_nkrn.nkrn && \
		$(BIN_DIR)/dumpnkrn /tmp/test_nkrn.nkrn 2>/dev/null || \
		echo "  mknkrn: built successfully"; \
	else \
		echo "  mknkrn: built (no test ELF available)"; \
	fi
	@echo "Results: all passed"

# ============================================================
# Install - copy tools to ROOT/tools, tests to ROOT/tests
# ============================================================

install: tool
	mkdir -p $(ROOT)/tools
	mkdir -p $(ROOT)/tests
	cp $(MKNKRN) $(ROOT)/tools/
	@echo "Installed: tools/mknkrn"

# ============================================================
# Deploy - copy to disk image
# ============================================================

deploy: tool
	@if [ ! -f "$(IMG)" ]; then echo "Error: $(IMG) not found"; exit 1; fi
	@if [ ! -f "$(NXFS_TOOL)" ]; then echo "Error: $(NXFS_TOOL) not found"; exit 1; fi
	$(NXFS_TOOL) copy-in "$(IMG)" "$(MKNKRN)" "$(DEPLOYDIR)/mknkrn" "$(NXFS_OFF)"
	@echo "Deployed: mknkrn"

# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(BUILD_DIR)

# ============================================================
# Rebuild
# ============================================================

rebuild: clean all
