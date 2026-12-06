ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
CC ?= gcc
AR ?= ar
BUILD_DIR := $(ROOT)/security/crypto/build
OBJ_DIR := $(BUILD_DIR)/obj
LIB_DIR := $(BUILD_DIR)/lib
TARGET := $(LIB_DIR)/libnebcrypto.a
TEST_DIR := $(BUILD_DIR)/tests
GCM_TEST := $(TEST_DIR)/test_gcm
SEC_DIR := $(ROOT)/security/crypto/verification
ENC_DIR := $(ROOT)/security/crypto/encryption
SOURCES := $(SEC_DIR)/src/ed25519.c $(SEC_DIR)/src/sha256.c $(SEC_DIR)/src/sha512.c $(SEC_DIR)/src/neb_verify.c $(ENC_DIR)/src/aes256.c $(ENC_DIR)/src/gcm.c $(ENC_DIR)/src/hkdf.c $(ENC_DIR)/src/neb_enc_boot.c
OBJECTS := $(patsubst $(ROOT)/security/crypto/%.c,$(OBJ_DIR)/%.o,$(SOURCES))
CFLAGS := -std=c17 -Wall -Wextra -g -MMD -MP -fpic -fshort-wchar -mno-red-zone -fno-stack-protector -fno-stack-check -ffreestanding -I$(SEC_DIR)/include -I$(SEC_DIR)/src -I$(ENC_DIR)/include
.PHONY: all dirs clean rebuild list test
all: $(TARGET)
dirs:
	mkdir -p $(OBJ_DIR) $(LIB_DIR)
$(TARGET): $(OBJECTS) | dirs
	$(AR) rcs $@ $(OBJECTS)
$(OBJ_DIR)/%.o: $(ROOT)/security/crypto/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
-include $(OBJECTS:.o=.d)
test: $(GCM_TEST)
	$(GCM_TEST)
$(GCM_TEST): $(ENC_DIR)/tests/test_gcm.c $(ENC_DIR)/src/gcm.c $(ENC_DIR)/src/aes256.c | dirs
	@mkdir -p $(TEST_DIR)
	$(CC) -std=c17 -Wall -Wextra -I$(ENC_DIR)/include $^ -o $@
list:
	@printf '%s\n' '$(SOURCES)' '$(TARGET)'
clean:
	rm -rf $(BUILD_DIR)
rebuild: clean all
