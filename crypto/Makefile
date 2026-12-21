ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
CC ?= gcc
AR ?= ar
BUILD_DIR := $(ROOT)/crypto/build
OBJ_DIR := $(BUILD_DIR)/obj
LIB_DIR := $(BUILD_DIR)/lib
TARGET := $(LIB_DIR)/libnebcrypto.a
TEST_DIR := $(ROOT)/tests
CRYPTO_TEST := $(TEST_DIR)/test_crypto
CRYPTO_OPENSSL_TEST := $(TEST_DIR)/test_crypto_openssl
SEC_DIR := $(ROOT)/crypto/verification
ENC_DIR := $(ROOT)/crypto/encryption
SOURCES := $(SEC_DIR)/src/ed25519.c $(SEC_DIR)/src/sha256.c $(SEC_DIR)/src/sha512.c $(ENC_DIR)/src/aes256.c $(ENC_DIR)/src/gcm.c $(ENC_DIR)/src/hkdf.c $(ENC_DIR)/src/nbde.c
OBJECTS := $(patsubst $(ROOT)/crypto/%.c,$(OBJ_DIR)/%.o,$(SOURCES))
CFLAGS := -std=c17 -Wall -Wextra -Werror -g -MMD -MP -fpic -fshort-wchar -mno-red-zone -fno-stack-protector -fno-stack-check -ffreestanding -I$(SEC_DIR)/include -I$(SEC_DIR)/src -I$(ENC_DIR)/include

.PHONY: all dirs clean rebuild list test
all: $(TARGET)

dirs:
	mkdir -p $(OBJ_DIR) $(LIB_DIR) $(TEST_DIR)

$(TARGET): $(OBJECTS) | dirs
	$(AR) rcs $@ $(OBJECTS)

# AES-GCM is on the boot-critical path: the freestanding implementation
# processes every 16-byte block while authenticating/decrypting an NBM.
# Optimize only these two hot primitives; leave the rest of the debug build
# and all Nebuloader compilation flags unchanged.
$(OBJ_DIR)/encryption/src/aes256.o: $(ENC_DIR)/src/aes256.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O2 -c $< -o $@

$(OBJ_DIR)/encryption/src/gcm.o: $(ENC_DIR)/src/gcm.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O2 -c $< -o $@

# The NBA verifier hashes the signed animation with SHA-256, while Ed25519
# verification hashes its message with SHA-512. Apply conservative, portable
# -O1 to both hot hash transforms. This uses no CPU-specific instructions,
# preserves the same algorithms and signature format, and works on older x86-64 CPUs.
$(OBJ_DIR)/verification/src/sha256.o: $(SEC_DIR)/src/sha256.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O1 -c $< -o $@

$(OBJ_DIR)/verification/src/sha512.o: $(SEC_DIR)/src/sha512.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O1 -c $< -o $@

# Ed25519 verification is dominated by portable field and scalar arithmetic.
# Compile this verification-only implementation with conservative -O1; no ISA
# extensions, signing code, verification shortcuts, or algorithm changes.
$(OBJ_DIR)/verification/src/ed25519.o: $(SEC_DIR)/src/ed25519.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O1 -c $< -o $@

$(OBJ_DIR)/%.o: $(ROOT)/crypto/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

-include $(OBJECTS:.o=.d)

# One consolidated executable tests every shared cryptographic primitive.
$(CRYPTO_TEST): $(ROOT)/crypto/tests/test_crypto.c $(SOURCES) $(wildcard $(SEC_DIR)/include/*.h) $(wildcard $(ENC_DIR)/include/*.h)
	@mkdir -p $(TEST_DIR)
	$(CC) -std=c17 -Wall -Wextra -Werror -I$(SEC_DIR)/include -I$(ENC_DIR)/include \
		$(ROOT)/crypto/tests/test_crypto.c $(SOURCES) -o $@

$(CRYPTO_OPENSSL_TEST): $(ROOT)/crypto/tests/test_crypto_openssl.c $(ENC_DIR)/src/aes256.c $(ENC_DIR)/src/gcm.c $(ENC_DIR)/include/aes256.h $(ENC_DIR)/include/gcm.h
	@mkdir -p $(TEST_DIR)
	$(CC) -std=c17 -Wall -Wextra -Werror -I$(ENC_DIR)/include \
		$(ROOT)/crypto/tests/test_crypto_openssl.c $(ENC_DIR)/src/aes256.c $(ENC_DIR)/src/gcm.c -lcrypto -o $@

test: $(CRYPTO_TEST) $(CRYPTO_OPENSSL_TEST)
	$(CRYPTO_TEST)
	$(CRYPTO_OPENSSL_TEST)

list:
	@printf '%s\n' '$(SOURCES)' '$(TARGET)' '$(CRYPTO_TEST)' '$(CRYPTO_OPENSSL_TEST)'

clean:
	rm -rf $(BUILD_DIR)
	rm -f $(CRYPTO_TEST) $(CRYPTO_OPENSSL_TEST)

rebuild: clean all
