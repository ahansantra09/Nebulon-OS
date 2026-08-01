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
# 1.0.0.0
# ============================================================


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
    -Iinclude \
    -I../gnu-efi/inc


# ============================================================
# Directories
# ============================================================

BUILD_DIR := build

OBJ_DIR := $(BUILD_DIR)/obj
BIN_DIR := $(BUILD_DIR)/bin
LIB_DIR := $(BUILD_DIR)/lib
BAK_DIR := $(BUILD_DIR)/bak



# ============================================================
# Source Discovery
# ============================================================


# Library sources

SRC := $(shell find src \
	-type f \
	-name "*.c")


OBJ := $(SRC:%.c=$(OBJ_DIR)/%.o)



# Tools

TOOL_SRC := $(shell find tools \
	-type f \
	-name "*.c" \
	! -name "test*.c" \
	! -name "test.c")


TOOL_OBJ := $(TOOL_SRC:%.c=$(OBJ_DIR)/%.o)



# Tests

TEST_SRC := $(shell find tools \
	-type f \
	-name "*.c" \
	-name "test*.c" \
	-o -name "test.c")


TEST_OBJ := $(TEST_SRC:%.c=$(OBJ_DIR)/%.o)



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


.PHONY: all clean rebuild backup test dirs



all: dirs $(LIB) $(BINARIES)



# ============================================================
# Directory Creation
# ============================================================


dirs:
	mkdir -p $(OBJ_DIR)
	mkdir -p $(BIN_DIR)
	mkdir -p $(LIB_DIR)



# ============================================================
# Compile Rule
# ============================================================


$(OBJ_DIR)/%.o: %.c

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

	./$(NBT_TEST)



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
