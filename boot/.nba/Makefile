# ============================================================================
# Makefile - Nebulon Boot Animation (NBA) Bundle Tools
#
# Phase 2.0 - NBA v2 with dirty rectangles and RLE compression
# ============================================================================

# Module name
MODULE_NAME = nba

# Compiler settings
CC = gcc
AR = ar
HOST_CFLAGS = -std=c17 -Wall -Wextra -Werror -g -MMD -MP

# Source discovery
SRC_DIR = src
TOOLS_DIR = tools

# Find all C source files
SRC_SOURCES := $(wildcard $(SRC_DIR)/*.c)
TOOL_SOURCES := $(TOOLS_DIR)/mknba.c
TEST_SOURCES := $(TOOLS_DIR)/test_nba_gen.c

# Build directories
BUILD_DIR = build
OBJ_DIR = $(BUILD_DIR)/obj
BIN_DIR = $(BUILD_DIR)/bin
LIB_DIR = $(BUILD_DIR)/lib

# Object files (library)
SRC_OBJS = $(patsubst $(SRC_DIR)/%.c, $(OBJ_DIR)/%.o, $(SRC_SOURCES))

# Tool binary
MKNBA_BIN = $(BIN_DIR)/mknba
TEST_BIN = $(BIN_DIR)/test_nba_gen

# Libraries
LIB_NBA = $(LIB_DIR)/libnba.a

# Include paths
INCLUDES = -Iinclude -Isrc

# Dependency files
DEPS = $(SRC_OBJS:.o=.d)

# ============================================================================
# TARGETS
# ============================================================================

.PHONY: all dirs clean rebuild

all: dirs $(LIB_NBA) $(MKNBA_BIN) $(TEST_BIN)
	@echo ""
	@echo "============================================"
	@echo "Nebulon Boot Animation Tools v2.0"
	@echo "============================================"
	@echo "Library: $(LIB_NBA)"
	@echo "Builder: $(MKNBA_BIN)"
	@echo "Tester:  $(TEST_BIN)"
	@echo "============================================"
	@echo ""

# Create build directories
dirs:
	@mkdir -p $(OBJ_DIR) $(BIN_DIR) $(LIB_DIR)

# Clean build
clean:
	@echo "Cleaning build..."
	rm -rf $(BUILD_DIR)
	@echo "Clean complete."

# Rebuild from scratch
rebuild: clean all

# ============================================================================
# LIBRARY
# ============================================================================

# Compile library source files
$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@echo "  CC    $<"
	@$(CC) $(HOST_CFLAGS) $(INCLUDES) -c $< -o $@

# Create static library
$(LIB_NBA): $(SRC_OBJS)
	@echo "  AR    $@"
	@$(AR) rcs $@ $^
	@echo "Library built: $@"

# ============================================================================
# TOOLS
# ============================================================================

# Build mknba (encoder)
$(MKNBA_BIN): $(TOOLS_DIR)/mknba.c $(LIB_NBA)
	@echo "  LINK  $@"
	@$(CC) $(HOST_CFLAGS) $(INCLUDES) $< -L$(LIB_DIR) -lnba -lpng16 -lz -o $@
	@echo "Builder built: $@"

# Build test generator
$(TEST_BIN): $(TOOLS_DIR)/test_nba_gen.c $(LIB_NBA)
	@echo "  LINK  $@"
	@$(CC) $(HOST_CFLAGS) $(INCLUDES) $< -L$(LIB_DIR) -lnba -lz -lm -o $@
	@echo "Test generator built: $@"

# ============================================================================
# INCLUDE DEPENDENCY FILES
# ============================================================================

-include $(DEPS)
