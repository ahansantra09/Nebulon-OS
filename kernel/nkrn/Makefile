# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# NKRN
#
# Output:
# build/
#
# Version:
# 1.0.0
# ============================================================


MODULE_NAME := nkrn


CC := gcc
AR := ar


# ============================================================
# EFI Runtime Build Flags
# Used by libnkrn.a
# ============================================================

EFI_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-fpic \
-fshort-wchar \
-mno-red-zone \
-fno-stack-protector \
-fno-stack-check \
-Iinclude



# ============================================================
# Host Tool Build Flags
# Used by mknkrn
# ============================================================

HOST_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-Iinclude \
-Itools/mknkrn



# ============================================================
# Directories
# ============================================================

BUILD_DIR := build

OBJ_DIR := $(BUILD_DIR)/obj
BIN_DIR := $(BUILD_DIR)/bin
LIB_DIR := $(BUILD_DIR)/lib
BAK_DIR := $(BUILD_DIR)/bak



# ============================================================
# Runtime Library Sources
# ============================================================

SRC := $(shell find src -type f -name "*.c")

OBJ := $(patsubst %.c,$(OBJ_DIR)/%.o,$(SRC))



# ============================================================
# mknkrn Sources
# ============================================================

MKNKRN_SRC := $(shell find tools/mknkrn -type f -name "*.c")

MKNKRN_OBJ := $(patsubst %.c,$(OBJ_DIR)/%.o,$(MKNKRN_SRC))



# ============================================================
# Output
# ============================================================

LIB := $(LIB_DIR)/lib$(MODULE_NAME).a

MKNKRN := $(BIN_DIR)/mknkrn



# ============================================================
# Targets
# ============================================================

.PHONY: all dirs clean rebuild backup



all: dirs $(LIB) $(MKNKRN)

-include $(OBJ:.o=.d)
-include $(MKNKRN_OBJ:.o=.d)



# ============================================================
# Create directories
# ============================================================

dirs:
	mkdir -p $(OBJ_DIR)
	mkdir -p $(BIN_DIR)
	mkdir -p $(LIB_DIR)
	mkdir -p $(BAK_DIR)



# ============================================================
# Compile EFI runtime objects
# ============================================================

$(OBJ_DIR)/src/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(EFI_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Compile mknkrn host objects
# ============================================================

$(OBJ_DIR)/tools/mknkrn/%.o: tools/mknkrn/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Build libnkrn.a
# ============================================================

$(LIB): $(OBJ)
	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Build mknkrn tool
# ============================================================

$(MKNKRN): $(MKNKRN_OBJ)
	$(CC) \
	$(MKNKRN_OBJ) \
	-o $@



# ============================================================
# Backup
# ============================================================

backup:
	@if [ -d "$(BUILD_DIR)" ]; then \
	TIME=$$(date +%Y%m%d_%H%M%S); \
	mkdir -p $(BAK_DIR)/$$TIME; \
	cp -r $(BUILD_DIR)/* $(BAK_DIR)/$$TIME/ 2>/dev/null || true; \
	fi



# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(OBJ_DIR)
	rm -rf $(BIN_DIR)
	rm -rf $(LIB_DIR)



# ============================================================
# Full rebuild
# ============================================================

rebuild: backup clean all
