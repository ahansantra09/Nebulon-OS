ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../../../..)
CC := gcc
CFLAGS := -std=c17 -Wall -Wextra -O2 \
  -I$(ROOT)/boot/nbm/tools/common/include/security \
  -I$(ROOT)/boot/nbm/tools/common/include/host \
  -I$(ROOT)/boot/nbm/security/include \
  -I$(ROOT)/boot/nbm/security/src

BUILD := build
BIN := $(BUILD)/bin
SIGNER := $(BIN)/neb-sign-file
VERIFIER := $(BIN)/neb-verify-file

HOST_COMMON := \
  $(ROOT)/boot/nbm/tools/common/src/security/neb_sign.c \
  $(ROOT)/boot/nbm/tools/common/src/security/pemkey.c \
  $(ROOT)/boot/nbm/tools/common/src/host/hostfile.c
VERIFY_COMMON := \
  $(ROOT)/boot/nbm/security/src/neb_verify.c \
  $(ROOT)/boot/nbm/security/src/ed25519.c \
  $(ROOT)/boot/nbm/security/src/sha256.c \
  $(ROOT)/boot/nbm/security/src/sha512.c \
  $(ROOT)/boot/nbm/tools/common/src/host/hostfile.c

.PHONY: all clean
all: $(SIGNER) $(VERIFIER)

$(BIN):
	mkdir -p $@

$(SIGNER): host-tools/neb-sign-file.c $(HOST_COMMON) | $(BIN)
	$(CC) $(CFLAGS) $^ -lcrypto -o $@

$(VERIFIER): host-tools/neb-verify-file.c $(VERIFY_COMMON) | $(BIN)
	$(CC) $(CFLAGS) $^ -o $@

clean:
	rm -rf $(BUILD)
