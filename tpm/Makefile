# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# TPM (host-side software virtual TPM emulator)
#
# Output:
# build/
#
# Version:
# 1.0.0
# ============================================================
#
# Builds the host tool:
#
#   tpm.virtual   status / add key / list key / unwrap key
#
# plus the master test suite (tests/test_tpm_virtual).  Host-only:
# links OpenSSL for Ed25519 keygen, HKDF-SHA256, AES-256-GCM and
# RAND_bytes.  This is a SOFTWARE emulator - see tpm/spec.md; it is
# not a hardware TPM and does not modify the boot chain.
#
# Repository root, derived from this Makefile's location.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)

CC       ?= cc
BUILD    := $(ROOT)/tpm/build
OBJ_DIR  := $(BUILD)/obj
BIN_DIR  := $(BUILD)/tools
TEST_DIR := $(BUILD)/tests

CFLAGS   += -std=c17 -Wall -Wextra -Werror -O2 \
            -D_POSIX_C_SOURCE=200809L
CPPFLAGS += -I$(ROOT)/tpm/include

LIB_SRC  := $(wildcard $(ROOT)/tpm/src/*.c)
LIB_OBJ  := $(patsubst $(ROOT)/tpm/src/%.c,$(OBJ_DIR)/tpm/src/%.o,$(LIB_SRC))

TOOL_SRC := $(wildcard $(ROOT)/tpm/tools/tpm.virtual/src/*.c)
TOOL_OBJ := $(patsubst $(ROOT)/tpm/tools/tpm.virtual/src/%.c,\
               $(OBJ_DIR)/tpm.virtual/%.o,$(TOOL_SRC))

TEST_SRC := $(ROOT)/tpm/tests/test_tpm_virtual.c

TOOLBIN  := $(BIN_DIR)/tpm.virtual
TESTBIN  := $(TEST_DIR)/test_tpm_virtual

LDLIBS  += -lcrypto

.PHONY: all tools test install clean

all: tools

tools: $(TOOLBIN)

$(OBJ_DIR)/tpm/src/%.o: $(ROOT)/tpm/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(OBJ_DIR)/tpm.virtual/%.o: $(ROOT)/tpm/tools/tpm.virtual/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) \
	    -I$(ROOT)/tpm/tools/tpm.virtual/include -c $< -o $@

$(TOOLBIN): $(TOOL_OBJ) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TESTBIN): $(TEST_SRC) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) \
	    -I$(ROOT)/tpm/tools/tpm.virtual/include \
	    -DTPM_BINDIR='"$(BIN_DIR)"' \
	    $(TEST_SRC) $(LIB_OBJ) -o $@ $(LDLIBS)

# Master suite: build it, then run it.  The binary is also copied
# into the repository-root tests/ directory (binaries only there,
# sources stay in this module).
test: tools $(TESTBIN)
	$(TESTBIN)
	@mkdir -p $(ROOT)/tests
	cp -f $(TESTBIN) $(ROOT)/tests/test_tpm_virtual

install: tools
	@mkdir -p $(ROOT)/tools
	cp -f $(TOOLBIN) $(ROOT)/tools/tpm.virtual

clean:
	rm -rf $(BUILD)
