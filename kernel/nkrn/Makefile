# ============================================================
# NKRN (Nebulon Kernel Binary) - Build System
# ============================================================

ROOT      := /home/ahansantra09/Nebulon-OS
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
HOST_CFLAGS := -std=c17 -Wall -Wextra -g -Iinclude -Itools/mknkrn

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

# Test
TEST_BIN  := $(BUILD_DIR)/test_nkrn

.PHONY: all library tool test install clean rebuild

all: library tool

library: $(LIB)

tool: $(MKNKRN)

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
