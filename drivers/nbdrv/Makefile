# ================================================================
#  nbdrv - Nebulon Driver Framework
#
#  Builds: libnbdrv.a, mknbdrv, dumpnbdrv, tests
# ================================================================

ROOT      := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
TOOLS_DIR := $(CURDIR)/tools
BUILD     := $(CURDIR)/build
OBJ_DIR   := $(BUILD)/obj
BIN_DIR   := $(BUILD)/bin
LIB_DIR   := $(BUILD)/lib

CC        := gcc
CFLAGS    := -std=c17 -Wall -Wextra -Werror -I$(CURDIR)/include -g -O2
HOST_COMMON := $(ROOT)/security/host
CRYPTO_DIR := $(ROOT)/security/crypto
BOOTSEC_DIR := $(ROOT)/boot/security
CRYPTO_LIB := $(CRYPTO_DIR)/build/lib/libnebcrypto.a
BOOTSEC_LIB := $(BOOTSEC_DIR)/build/lib/libnebbootsec.a
HOST_SIGN_SRC := $(TOOLS_DIR)/nbdrv.c $(HOST_COMMON)/src/security/neb_sign.c $(HOST_COMMON)/src/security/pemkey.c $(HOST_COMMON)/src/host/hostfile.c
HOST_SIGN_CFLAGS := -std=c17 -Wall -Wextra -Werror -g -I$(CURDIR)/include \
                    -I$(HOST_COMMON)/include/security -I$(HOST_COMMON)/include/host \
                    -I$(BOOTSEC_DIR)/verification/include \
                    -I$(CRYPTO_DIR)/verification/include
AR        := ar
ARFLAGS   := rcs

# Framework sources
FW_SRCS   := src/source.c src/device.c src/io.c src/queue.c \
             src/interrupt.c src/dma.c src/power.c src/utils.c \
             src/refcount.c src/device_stack.c src/io_manager.c \
             src/pnp.c src/driver_registry.c
FW_OBJS   := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(FW_SRCS))
FW_LIB    := $(LIB_DIR)/libnbdrv.a

# Tools
MK_TOOL   := $(BIN_DIR)/mknbdrv
DUMP_TOOL := $(BIN_DIR)/dumpnbdrv
SIGN_TOOL := $(BIN_DIR)/nbdrv

# Tests
TEST_FMT  := $(BUILD)/test_nbdrv_format
TEST_FW   := $(BUILD)/test_nbdrv

.PHONY: all clean install test tools

all: $(FW_LIB) tools
	@echo "nbdrv: all built"
	@echo "  libnbdrv.a  $(FW_LIB)"
	@echo "  mknbdrv     $(MK_TOOL)"
	@echo "  dumpnbdrv   $(DUMP_TOOL)"

# ---- Framework library ----
$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

$(LIB_DIR):
	mkdir -p $(LIB_DIR)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(OBJ_DIR)/%.o: src/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(FW_LIB): $(FW_OBJS) | $(LIB_DIR)
	$(AR) $(ARFLAGS) $@ $(FW_OBJS)
	@echo "Built: $@"

# ---- Tools ----
tools: $(MK_TOOL) $(DUMP_TOOL) $(SIGN_TOOL)

$(MK_TOOL): $(TOOLS_DIR)/mknbdrv.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ $< -lm
	@echo "Built: $@"

$(DUMP_TOOL): $(TOOLS_DIR)/dumpnbdrv.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ $< -lm
	@echo "Built: $@"

$(CRYPTO_LIB):
	$(MAKE) -C $(CRYPTO_DIR) all

$(BOOTSEC_LIB): $(CRYPTO_LIB)
	$(MAKE) -C $(BOOTSEC_DIR) all

$(SIGN_TOOL): $(HOST_SIGN_SRC) $(BOOTSEC_LIB) $(CRYPTO_LIB) | $(BIN_DIR)
	$(CC) $(HOST_SIGN_CFLAGS) $(HOST_SIGN_SRC) $(BOOTSEC_LIB) $(CRYPTO_LIB) -lcrypto -o $@
	@echo "Built: $@"

# ---- Tests ----
test: test-format test-framework

test-format: $(FW_LIB)
	$(CC) $(CFLAGS) -I$(CURDIR)/include tests/test_nbdrv_format.c -o $(TEST_FMT)
	$(TEST_FMT)

test-framework: $(FW_LIB)
	$(CC) $(CFLAGS) tests/test_nbdrv.c -L$(LIB_DIR) -lnbdrv -o $(TEST_FW)
	$(TEST_FW)

# ---- Install ----
install: $(FW_LIB) tools
	cp $(FW_LIB) $(ROOT)/tools/
	cp $(MK_TOOL) $(ROOT)/tools/
	cp $(DUMP_TOOL) $(ROOT)/tools/
	@echo "Installed: libnbdrv.a, mknbdrv, dumpnbdrv -> $(ROOT)/tools/"

# ---- Clean ----
clean:
	rm -rf $(BUILD)
