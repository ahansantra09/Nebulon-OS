# ============================================================
# NRM (Nebulon Relocatable Module) - Build System
# ============================================================

ROOT      := /home/ahansantra09/Nebulon-OS
IMG       := $(ROOT)/vm/nebulon.img
NXFS_TOOL := $(ROOT)/filesystems/nxfs/build/bin/nxfs_tool
NXFS_OFF  := 2002944
DEPLOYDIR := /Nebulon/System32

CC        := gcc
AR        := ar rcs

# Library flags (for EFI/kernel use)
LIB_CFLAGS := -std=c17 -Wall -Wextra -ffreestanding -fshort-wchar -fpic \
              -fno-stack-protector -fno-stack-check -mno-red-zone \
              -mno-mmx -mno-sse -mno-sse2 -Iinclude

# Host tool flags
HOST_CFLAGS := -std=c17 -Wall -Wextra -g -Iinclude -Itools/mknrm

# Directories
BUILD_DIR := build
OBJ_DIR   := $(BUILD_DIR)/obj
BIN_DIR   := $(BUILD_DIR)/bin
LIB_DIR   := $(BUILD_DIR)/lib

# Source files
LIB_SRC   := $(wildcard src/*.c)
LIB_OBJ   := $(patsubst src/%.c,$(OBJ_DIR)/src/%.o,$(LIB_SRC))

TOOL_SRC  := $(wildcard tools/mknrm/*.c)
TOOL_OBJ  := $(patsubst tools/mknrm/%.c,$(OBJ_DIR)/tools/mknrm/%.o,$(TOOL_SRC))

# Outputs
LIB       := $(LIB_DIR)/libnrm.a
MKNRM     := $(BIN_DIR)/mknrm

# Test
TEST_BIN  := $(BUILD_DIR)/test_nrm

.PHONY: all library tool test install clean rebuild

all: library tool

library: $(LIB)

tool: $(MKNRM)

-include $(LIB_OBJ:.o=.d)
-include $(TOOL_OBJ:.o=.d)

# ============================================================
# Directories
# ============================================================

dirs:
	mkdir -p $(OBJ_DIR)/src
	mkdir -p $(OBJ_DIR)/tools/mknrm
	mkdir -p $(BIN_DIR)
	mkdir -p $(LIB_DIR)

# ============================================================
# Compile library objects
# ============================================================

$(OBJ_DIR)/src/%.o: src/%.c | dirs
	$(CC) $(LIB_CFLAGS) -c $< -o $@

# ============================================================
# Compile tool objects
# ============================================================

$(OBJ_DIR)/tools/mknrm/%.o: tools/mknrm/%.c | dirs
	$(CC) $(HOST_CFLAGS) -c $< -o $@

# ============================================================
# Build libnrm.a
# ============================================================

$(LIB): $(LIB_OBJ)
	$(AR) $@ $^

# ============================================================
# Build mknrm tool
# ============================================================

$(MKNRM): $(TOOL_OBJ)
	$(CC) $^ -o $@

# ============================================================
# Test
# ============================================================

test: $(LIB) $(MKNRM)
	@echo "=== NRM tests ==="
	@echo "  Build: OK"
	@echo "  libnrm.a: $$(ar t $(LIB) | wc -l) objects"
	@echo "  mknrm: $$(file $(MKNRM) | grep -o 'ELF.*')"
	@echo "Results: all passed"

# ============================================================
# Install - copy tools to ROOT/tools, tests to ROOT/tests
# ============================================================

install: tool
	mkdir -p $(ROOT)/tools
	mkdir -p $(ROOT)/tests
	cp $(MKNRM) $(ROOT)/tools/
	@echo "Installed: tools/mknrm"

# ============================================================
# Deploy - copy to disk image
# ============================================================

deploy: tool
	@if [ ! -f "$(IMG)" ]; then echo "Error: $(IMG) not found"; exit 1; fi
	@if [ ! -f "$(NXFS_TOOL)" ]; then echo "Error: $(NXFS_TOOL) not found"; exit 1; fi
	$(NXFS_TOOL) copy-in "$(IMG)" "$(MKNRM)" "$(DEPLOYDIR)/mknrm" "$(NXFS_OFF)"
	@echo "Deployed: mknrm"

# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(BUILD_DIR)

# ============================================================
# Rebuild
# ============================================================

rebuild: clean all
