# ============================================================
# Nebulon Engineering Standard Build System
# Module Makefile
#
# Module:
# NCFG Manager
#
# Output:
# ./build/
#
# Version:
# 1.0.1.0
# ============================================================


ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)


MODULE_NAME := ncfg


CC := gcc
AR := ar
HOST_CFLAGS := -std=c17 -Wall -Wextra -Werror -g -MMD -MP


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
# Source Discovery
# ============================================================

SRC_SOURCES := $(wildcard $(SRC_DIR)/*.c)

TOOL_SRC := \
	$(TOOLS_DIR)/mkncfg.c \
	$(TOOLS_DIR)/ncfg_edit.c \
	$(TOOLS_DIR)/ncfg_view.c

TEST_SRC := $(TOOLS_DIR)/test_ncfg.c


# ============================================================
# Object Files
# ============================================================

SRC_OBJS := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/%.o,$(SRC_SOURCES))


# ============================================================
# Output Files
# ============================================================

LIB_NCFG     := $(LIB_DIR)/libncfg.a
MKNCFG_BIN   := $(BIN_DIR)/mkncfg
NCFG_EDIT    := $(BIN_DIR)/ncfg_edit
NCFG_VIEW    := $(BIN_DIR)/ncfg_view
TEST_BIN     := $(BIN_DIR)/test_ncfg


# ============================================================
# Include Paths
# ============================================================

INCLUDES := -I$(ROOT)/boot/ncfg/include


# ============================================================
# Dependency Files
# ============================================================

DEPS := $(SRC_OBJS:.o=.d)


# ============================================================
# Targets
# ============================================================

.PHONY: all clean rebuild dirs install test deploy

all: dirs $(LIB_NCFG) $(MKNCFG_BIN) $(NCFG_EDIT) $(NCFG_VIEW) $(TEST_BIN)
	@echo ""
	@echo "============================================"
	@echo "Nebulon Configuration Library & Tools"
	@echo "============================================"
	@echo "Library: $(LIB_NCFG)"
	@echo "Builder: $(MKNCFG_BIN)"
	@echo "Editor:  $(NCFG_EDIT)"
	@echo "Viewer:  $(NCFG_VIEW)"
	@echo "Tests:   $(TEST_BIN)"
	@echo "============================================"
	@echo ""


# ============================================================
# Directory Creation
# ============================================================

dirs:
	@mkdir -p $(OBJ_DIR) $(BIN_DIR) $(LIB_DIR)
	@mkdir -p $(INSTALL_TOOLS) $(INSTALL_TESTS)


# ============================================================
# Library
# ============================================================

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@echo "  CC    $<"
	@$(CC) $(HOST_CFLAGS) $(INCLUDES) -c $< -o $@

$(LIB_NCFG): $(SRC_OBJS)
	@echo "  AR    $@"
	@$(AR) rcs $@ $^


# ============================================================
# Tools
# ============================================================

$(MKNCFG_BIN): $(TOOLS_DIR)/mkncfg.c $(LIB_NCFG)
	@echo "  LINK  $@"
	@$(CC) $(HOST_CFLAGS) $(INCLUDES) $< -L$(LIB_DIR) -lncfg -o $@

$(NCFG_EDIT): $(TOOLS_DIR)/ncfg_edit.c $(LIB_NCFG)
	@echo "  LINK  $@"
	@$(CC) $(HOST_CFLAGS) $(INCLUDES) $< -L$(LIB_DIR) -lncfg -o $@

$(NCFG_VIEW): $(TOOLS_DIR)/ncfg_view.c $(LIB_NCFG)
	@echo "  LINK  $@"
	@$(CC) $(HOST_CFLAGS) $(INCLUDES) $< -L$(LIB_DIR) -lncfg -o $@

$(TEST_BIN): $(TOOLS_DIR)/test_ncfg.c $(LIB_NCFG)
	@echo "  LINK  $@"
	@$(CC) $(HOST_CFLAGS) $(INCLUDES) $< -L$(LIB_DIR) -lncfg -o $@


# ============================================================
# Test
# ============================================================

test: all
	@echo ""
	@echo "============================================"
	@echo "Nebulon NCFG Test Suite"
	@echo "============================================"
	@echo ""
	$(TEST_BIN)


# ============================================================
# Install tools and tests to Nebulon-OS root
# ============================================================

install: all
	@echo "Installing NCFG tools..."
	cp $(MKNCFG_BIN) $(INSTALL_TOOLS)/mkncfg
	cp $(NCFG_EDIT)  $(INSTALL_TOOLS)/ncfg_edit
	cp $(NCFG_VIEW)  $(INSTALL_TOOLS)/ncfg_view
	@echo "Installing NCFG tests..."
	cp $(TEST_BIN) $(INSTALL_TESTS)/test_ncfg
	@echo "NCFG install complete."


# ============================================================
# Clean
# ============================================================

clean:
	@echo "Cleaning build..."
	rm -rf $(BUILD_DIR)
	@echo "Clean complete."


# ============================================================
# Rebuild
# ============================================================

rebuild: clean all


# ============================================================
# Deploy NCFG to EFI partition
#
# Auto-detects GUID from nebulon.nbt (priority-1 entry).
# Creates default NCFG with Boot.fail=0, Boot.boot=normal.
# ============================================================

NBT_TOOL  := $(ROOT)/tools/mknbt
NBT_FILE  := $(ROOT)/boot/nbt/nebulon.nbt
IMG      ?= $(ROOT)/vm/nebulon.img

deploy: all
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
	echo "[Boot]" > $(BUILD_DIR)/boot.ini; \
	echo "fail = 0" >> $(BUILD_DIR)/boot.ini; \
	echo "boot = normal" >> $(BUILD_DIR)/boot.ini; \
	echo "special = " >> $(BUILD_DIR)/boot.ini; \
	$(MKNCFG_BIN) $(BUILD_DIR)/boot.ini $(BUILD_DIR)/boot.ncfg; \
	echo "  NCFG: $$(wc -c < $(BUILD_DIR)/boot.ncfg) bytes"; \
	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	sudo mkdir -p $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/Configuration; \
	sudo cp -f $(BUILD_DIR)/boot.ncfg "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/Configuration/{$${GUID}}.ncfg"; \
	echo "  Deployed: EFI/NEBULON/Configuration/{$${GUID}}.ncfg"; \
	sync; \
	sudo umount $(ROOT)/boot/build/mnt_efi; \
	sudo losetup -d "$${LOOP_DEV}"


-include $(DEPS)
