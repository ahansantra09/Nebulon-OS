# NVTX logger build
CC ?= cc
AR ?= ar
CFLAGS ?= -O2
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -Iinclude -I../crypto/verification/include -I../crypto/encryption/include
CRYPTO_LIB := ../crypto/build/lib/libnebcrypto.a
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
all: $(CRYPTO_LIB) $(LIB) tools

dirs:
	@mkdir -p $(OBJ_DIR) $(LIB_DIR) $(BIN_DIR) $(TEST_DIR)

$(OBJ): src/nvtx.c include/nvtx.h include/nvtx_format.h | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(CRYPTO_LIB): ../crypto/Makefile ../crypto/encryption/src/hkdf.c ../crypto/encryption/include/hkdf.h ../crypto/verification/src/sha256.c
	$(MAKE) -C ../crypto all

$(LIB): $(OBJ) | $(CRYPTO_LIB) dirs
	$(AR) rcs $@ $^

$(BIN_DIR)/nvtxdump: tools/nvtxdump.c $(LIB) | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -L$(LIB_DIR) -lnvtx $(CRYPTO_LIB) -o $@

$(BIN_DIR)/nvtx_builder: tools/nvtx_builder.c $(LIB) | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -L$(LIB_DIR) -lnvtx $(CRYPTO_LIB) -o $@

$(BIN_DIR)/nvtx_extractor: tools/nvtx_extractor.c $(LIB) | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -L$(LIB_DIR) -lnvtx $(CRYPTO_LIB) -o $@

$(BIN_DIR)/nvtxcodes: tools/nvtxcodes.c | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -o $@

$(TEST): tests/test_nvtx.c $(LIB) $(CRYPTO_LIB) | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -L$(LIB_DIR) -lnvtx $(CRYPTO_LIB) -o $@

tools: $(TOOLS)
test: $(TEST) $(BIN_DIR)/nvtxcodes $(BIN_DIR)/nvtx_builder $(BIN_DIR)/nvtx_extractor $(BIN_DIR)/nvtxdump
	$(TEST)
	$(BIN_DIR)/nvtxcodes validate event-codes.csv
	$(BIN_DIR)/nvtxcodes check-duplicates event-codes.csv
	@tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT; \
	  printf 'NVTX' > "$tmp/corrupt.nvtx"; \
	  before=$(sha256sum "$tmp/corrupt.nvtx"); \
	  if $(BIN_DIR)/nvtx_builder -o "$tmp/corrupt.nvtx" -e BOOT0001 -m test >/dev/null 2>&1; then \
	    echo "builder unexpectedly accepted a corrupt log"; exit 1; \
	  fi; \
	  after=$(sha256sum "$tmp/corrupt.nvtx"); \
	  test "$before" = "$after"; \
	  printf 'preserve-me' > "$tmp/output.csv"; \
	  if $(BIN_DIR)/nvtx_extractor "$tmp/corrupt.nvtx" "$tmp/output.csv" >/dev/null 2>&1; then \
	    echo "extractor unexpectedly accepted a corrupt log"; exit 1; \
	  fi; \
	  test "$(cat "$tmp/output.csv")" = "preserve-me"; \
	  echo "NVTX tool safety tests passed"

list:
	@printf '%s\n' 'NVTX source:' src/nvtx.c 'Headers:' include/nvtx.h include/nvtx_format.h 'Tools:' $(TOOLS) 'Tests:' tests/test_nvtx.c

clean:
	rm -rf $(BUILD_DIR)
