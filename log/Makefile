# NVTX logger build
CC ?= cc
AR ?= ar
CFLAGS ?= -O2
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -Iinclude
CFLAGS += -std=c17 -Wall -Wextra -Wpedantic -Werror

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj
LIB_DIR := $(BUILD_DIR)/lib
BIN_DIR := $(BUILD_DIR)/bin
TEST_DIR := $(BUILD_DIR)/tests
LIB := $(LIB_DIR)/libnvtx.a
OBJ := $(OBJ_DIR)/nvtx.o
TOOLS := $(BIN_DIR)/nvtxdump $(BIN_DIR)/nvtx_builder $(BIN_DIR)/nvtx_extractor $(BIN_DIR)/nvtxcodes
TEST := $(TEST_DIR)/test_nvtx

.PHONY: all dirs tools test clean list
all: $(LIB) tools

dirs:
	@mkdir -p $(OBJ_DIR) $(LIB_DIR) $(BIN_DIR) $(TEST_DIR)

$(OBJ): src/nvtx.c include/nvtx.h include/nvtx_format.h | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(LIB): $(OBJ) | dirs
	$(AR) rcs $@ $^

$(BIN_DIR)/nvtxdump: tools/nvtxdump.c $(LIB) | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -L$(LIB_DIR) -lnvtx -o $@

$(BIN_DIR)/nvtx_builder: tools/nvtx_builder.c $(LIB) | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -L$(LIB_DIR) -lnvtx -o $@

$(BIN_DIR)/nvtx_extractor: tools/nvtx_extractor.c $(LIB) | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -L$(LIB_DIR) -lnvtx -o $@

$(BIN_DIR)/nvtxcodes: tools/nvtxcodes.c | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -o $@

$(TEST): tests/test_nvtx.c $(LIB) | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -L$(LIB_DIR) -lnvtx -o $@

tools: $(TOOLS)
test: $(TEST) $(BIN_DIR)/nvtxcodes
	$(TEST)
	$(BIN_DIR)/nvtxcodes validate event-codes.csv
	$(BIN_DIR)/nvtxcodes check-duplicates event-codes.csv
	@awk -F, 'NR > 1 && NF > 1 { code=$1; if (code !~ /^([A-Z][A-Z][A-Z][A-Z][0-9][0-9][0-9][0-9]|[A-Z][A-Z][A-Z]_[0-9][0-9][0-9][0-9])$/) { print "invalid event code at line " NR ": " code; bad=1 } if (seen[code]++) { print "duplicate event code: " code; bad=1 } } END { exit bad }' event-codes.csv

list:
	@printf '%s\n' 'NVTX source:' src/nvtx.c 'Headers:' include/nvtx.h include/nvtx_format.h 'Tools:' $(TOOLS) 'Tests:' tests/test_nvtx.c

clean:
	rm -rf $(BUILD_DIR)
