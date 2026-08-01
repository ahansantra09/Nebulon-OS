# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# NBM
#
# Output:
# build/
#
# Version:
# 1.1.2
# ============================================================


MODULE_NAME := nbm


CC := gcc
AR := ar



# ============================================================
# EFI Runtime Build Flags
# Used by libnbm.a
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
-Iinclude \
-I../gnu-efi/inc



# ============================================================
# Host Tool Build Flags
# Used by mknbm
# ============================================================

HOST_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-Iinclude \
-Itools/mknbm \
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
# Runtime Library Sources
# ============================================================

SRC := $(shell find src -type f -name "*.c")

OBJ := $(patsubst %.c,$(OBJ_DIR)/%.o,$(SRC))



# ============================================================
# mknbm Sources
# ============================================================

MKNBM_SRC := $(shell find tools/mknbm -type f -name "*.c")

MKNBM_OBJ := $(patsubst %.c,$(OBJ_DIR)/%.o,$(MKNBM_SRC))



# ============================================================
# Output
# ============================================================

LIB := $(LIB_DIR)/lib$(MODULE_NAME).a

MKNBM := $(BIN_DIR)/mknbm



# ============================================================
# Targets
# ============================================================

.PHONY: all dirs clean rebuild backup



all: dirs $(LIB) $(MKNBM)

-include $(OBJ:.o=.d)
-include $(MKNBM_OBJ:.o=.d)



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
# Compile mknbm host objects
# ============================================================

$(OBJ_DIR)/tools/mknbm/%.o: tools/mknbm/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Build libnbm.a
# ============================================================

$(LIB): $(OBJ)
	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Build mknbm tool
# ============================================================

$(MKNBM): $(MKNBM_OBJ)
	$(CC) \
	$(MKNBM_OBJ) \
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
