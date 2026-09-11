# ============================================================
# NRM (Nebulon Relocatable Module) - Build System
# ============================================================

CC              := gcc
HOST_CC         := gcc
AR              := ar rcs

# Library flags (for EFI/kernel use)
LIB_CFLAGS      := -ffreestanding -fshort-wchar -fpic -fno-stack-protector \
                   -fno-stack-check -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
                   -std=c17 -Wall -Wextra -Iinclude

# Host tool flags
TOOL_CFLAGS     := -std=c17 -Wall -Wextra -Iinclude -Itools/mknrm -O2

# Directories
SRC_DIR         := src
INC_DIR         := include
TOOL_DIR        := tools/mknrm
BUILD_DIR       := build
OBJ_DIR         := $(BUILD_DIR)/obj
LIB_DIR         := $(BUILD_DIR)/lib
BIN_DIR         := $(BUILD_DIR)/bin

# Source files
LIB_SOURCES     := $(wildcard $(SRC_DIR)/*.c)
LIB_OBJECTS     := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/src/%.o,$(LIB_SOURCES))

TOOL_SOURCES    := $(wildcard $(TOOL_DIR)/*.c)
TOOL_OBJECTS    := $(patsubst $(TOOL_DIR)/%.c,$(OBJ_DIR)/tools/mknrm/%.o,$(TOOL_SOURCES))

# Targets
LIB_TARGET      := $(LIB_DIR)/libnrm.a
TOOL_TARGET     := $(BIN_DIR)/mknrm

.PHONY: all library tool clean rebuild backup

all: library tool

library: $(LIB_TARGET)

tool: $(TOOL_TARGET)

$(LIB_TARGET): $(LIB_OBJECTS)
	@mkdir -p $(LIB_DIR)
	$(AR) rcs $@ $^

$(TOOL_TARGET): $(TOOL_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(HOST_CC) $(TOOL_CFLAGS) -o $@ $^

$(OBJ_DIR)/src/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(OBJ_DIR)/src
	$(CC) $(LIB_CFLAGS) -c $< -o $@

$(OBJ_DIR)/tools/mknrm/%.o: $(TOOL_DIR)/%.c
	@mkdir -p $(OBJ_DIR)/tools/mknrm
	$(HOST_CC) $(TOOL_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD_DIR)/obj $(BUILD_DIR)/lib $(BUILD_DIR)/bin

rebuild: clean all

backup:
	@mkdir -p $(BUILD_DIR)/bak
	@cp -r $(SRC_DIR) $(BUILD_DIR)/bak/src_$(shell date +%Y%m%d_%H%M%S)
	@cp -r $(INC_DIR) $(BUILD_DIR)/bak/inc_$(shell date +%Y%m%d_%H%M%S)
	@cp -r $(TOOL_DIR) $(BUILD_DIR)/bak/tool_$(shell date +%Y%m%d_%H%M%S)
	@echo "Backup complete: $(BUILD_DIR)/bak/"
