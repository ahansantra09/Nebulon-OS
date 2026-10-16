# ============================================================
# Nebulon Engineering Standard Build System
# Module Makefile
#
# Module:
# NBT Manager
#
# Output:
# ./build/
#
# Version:
# 1.0.1.0
# ============================================================


ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)


MODULE_NAME := nbt


CC := gcc
AR := ar


CFLAGS := \
    -std=c17 \
    -Wall \
    -Wextra \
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
# Directories
# ============================================================

SRC_DIR   := $(ROOT)/boot/nbt/src
TOOLS_DIR := $(ROOT)/boot/nbt/tools

BUILD_DIR := $(ROOT)/boot/nbt/build

OBJ_DIR := $(BUILD_DIR)/obj
BIN_DIR := $(BUILD_DIR)/bin
LIB_DIR := $(BUILD_DIR)/lib
BAK_DIR := $(BUILD_DIR)/bak

INSTALL_TOOLS := $(ROOT)/tools
INSTALL_TESTS := $(ROOT)/tests



# ============================================================
# Source Discovery
# ============================================================


# Library sources

SRC := $(shell find $(SRC_DIR) \
	-type f \
	-name "*.c")


OBJ := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/%.o,$(SRC))



# Tools

TOOL_SRC := $(shell find $(TOOLS_DIR) \
	-type f \
	-name "*.c" \
	! -name "test*.c" \
	! -name "test.c")


TOOL_OBJ := $(patsubst $(TOOLS_DIR)/%.c,$(OBJ_DIR)/tools/%.o,$(TOOL_SRC))



# Tests

TEST_SRC := $(shell find $(TOOLS_DIR) \
	-type f \
	-name "*.c" \
	\( -name "test*.c" -o -name "test.c" \))


TEST_OBJ := $(patsubst $(TOOLS_DIR)/%.c,$(OBJ_DIR)/tools/%.o,$(TEST_SRC))



# ============================================================
# Output Files
# ============================================================


LIB := $(LIB_DIR)/lib$(MODULE_NAME).a


NBT_TEST := $(BIN_DIR)/nbt_test


BINARIES := \
	$(BIN_DIR)/mknbt \
	$(NBT_TEST)



# ============================================================
# Main Targets
# ============================================================


.PHONY: all clean rebuild backup test dirs deploy verify install



all: dirs $(LIB) $(BINARIES)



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
# Compile Rule
# ============================================================


$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c

	mkdir -p $(dir $@)

	$(CC) $(CFLAGS) \
	-c $< \
	-o $@


$(OBJ_DIR)/tools/%.o: $(TOOLS_DIR)/%.c

	mkdir -p $(dir $@)

	$(CC) $(CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Static Library
# ============================================================


$(LIB): $(OBJ)

	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Tools
# ============================================================


$(BIN_DIR)/mknbt: \
	$(OBJ_DIR)/tools/mknbt.o \
	$(LIB)

	$(CC) \
	$^ \
	-o $@



# ============================================================
# Test Runner
# ============================================================


$(NBT_TEST): $(TEST_OBJ) $(LIB)

	$(CC) \
	$(TEST_OBJ) \
	$(LIB) \
	-o $@



# ============================================================
# Run Tests
# ============================================================


test: all

	@echo ""
	@echo "================================"
	@echo " Nebulon NBT Test Suite"
	@echo "================================"
	@echo ""

	$(NBT_TEST)



# ============================================================
# Install tools and tests to Nebulon-OS root
# ============================================================


install: all

	@echo "Installing NBT tools..."
	cp $(BIN_DIR)/mknbt $(INSTALL_TOOLS)/mknbt

	@echo "Installing NBT tests..."
	cp $(NBT_TEST) $(INSTALL_TESTS)/nbt_test

	@echo "NBT install complete."



# ============================================================
# Backup
# ============================================================


backup:

	@if [ -d "$(BUILD_DIR)" ]; then \
		TIME=$$(date +%Y%m%d_%H%M%S); \
		mkdir -p $(BAK_DIR)/$$TIME; \
		mv $(BUILD_DIR)/* $(BAK_DIR)/$$TIME/ 2>/dev/null || true; \
	fi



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


rebuild:

	$(MAKE) backup

	$(MAKE) clean

	$(MAKE) all



# ============================================================
# Verify nebulon.nbt
# ============================================================


verify: all

	$(BIN_DIR)/mknbt list $(ROOT)/boot/nbt/nebulon.nbt



# ============================================================
# Deploy nebulon.nbt to disk image
#
# Auto-detects partition 2 GUID from disk image and updates
# the NBT entry ID to match before deploying.
# ============================================================


IMG ?= $(ROOT)/vm/nebulon.img


deploy: verify

	@echo "Deploying nebulon.nbt..."

	@if [ ! -f $(ROOT)/boot/nbt/nebulon.nbt ]; then \
		echo "Error: nebulon.nbt not found. Create it first with mknbt."; \
		exit 1; \
	fi

	@echo "  Auto-detecting partition 2 GUID..."
	GUID=$$($(BIN_DIR)/mknbt update $(ROOT)/boot/nbt/nebulon.nbt --index 0 --id 2 --disk "$(IMG)" 2>&1 | \
	 awk '/Updated GUID/ { gsub(/.*: /, ""); gsub(/\n/, ""); print; exit }'); \
	$(BIN_DIR)/mknbt update $(ROOT)/boot/nbt/nebulon.nbt --index 0 --nbm "manifest/{$${GUID}}.nbm"; \
	echo "  NBM path: manifest/{$${GUID}}.nbm"; \
	$(BIN_DIR)/mknbt list $(ROOT)/boot/nbt/nebulon.nbt

	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	sudo cp -f $(ROOT)/boot/nbt/nebulon.nbt $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/nebulon.nbt; \
	echo "Deployed: EFI/NEBULON/nebulon.nbt"; \
	sync; \
	sudo umount $(ROOT)/boot/build/mnt_efi; \
	sudo losetup -d "$${LOOP_DEV}"
