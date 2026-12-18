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
OBJ := $(OBJ_DIR)/nvtx.o $(OBJ_DIR)/nvtx_service.o $(OBJ_DIR)/nvtx_builtin.o
TOOLS := $(BIN_DIR)/nvtxdump $(BIN_DIR)/nvtx_builder $(BIN_DIR)/nvtx_extractor $(BIN_DIR)/nvtxcodes
TEST := $(TEST_DIR)/test_nvtx

.PHONY: all dirs tools test clean list
all: $(CRYPTO_LIB) $(LIB) tools

dirs:
	@mkdir -p $(OBJ_DIR) $(LIB_DIR) $(BIN_DIR) $(TEST_DIR)

$(OBJ_DIR)/nvtx.o: src/nvtx.c include/nvtx.h include/nvtx_format.h | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/nvtx_service.o: src/nvtx_service.c include/nvtx_service.h include/nvtx.h include/nvtx_format.h | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/nvtx_builtin.o: src/nvtx_builtin.c include/nvtx_builtin.h include/nvtx_service.h include/nvtx.h | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(CRYPTO_LIB): ../crypto/Makefile ../crypto/encryption/src/hkdf.c ../crypto/encryption/include/hkdf.h ../crypto/verification/src/sha256.c
	$(MAKE) -C ../crypto all

$(LIB): $(OBJ) | $(CRYPTO_LIB) dirs
	$(AR) rcs $@ $^

$(BIN_DIR)/nvtxdump: tools/nvtxdump.c include/nvtx_builtin.h include/nvtx_service.h $(LIB) | dirs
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
	  $(BIN_DIR)/nvtx_builder -o "$tmp/export.nvtx" -e BOOT0001 -s INFO -c NBLD -S boot -t init_start -m 'XML & <message> "quoted"'; \
	  $(BIN_DIR)/nvtxdump "$tmp/export.nvtx" > "$tmp/export.xml"; \
	  grep -Fq '<Events>' "$tmp/export.xml"; \
	  grep -Fq '<Event xmlns="http://schemas.microsoft.com/win/2004/08/events/event">' "$tmp/export.xml"; \
	  grep -Fq '<EventID>1</EventID>' "$tmp/export.xml"; \
	  grep -Fq '<Data Name="Message">XML &amp; &lt;message&gt; &quot;quoted&quot;</Data>' "$tmp/export.xml"; \
	  grep -Fq '</Events>' "$tmp/export.xml"; \
	  ! grep -Fq '<NVTXLog>' "$tmp/export.xml"; \
	  echo "NVTX tool and Windows Event XML export tests passed"

list:
	@printf '%s\n' 'NVTX sources:' src/nvtx.c src/nvtx_service.c src/nvtx_builtin.c 'Headers:' include/nvtx.h include/nvtx_format.h include/nvtx_service.h include/nvtx_builtin.h 'Tools:' $(TOOLS) 'Tests:' tests/test_nvtx.c

clean:
	rm -rf $(BUILD_DIR)
