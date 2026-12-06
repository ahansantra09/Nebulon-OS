ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
CC ?= gcc
AR ?= ar
BUILD_DIR := $(ROOT)/boot/security/build
OBJ_DIR := $(BUILD_DIR)/obj
LIB_DIR := $(BUILD_DIR)/lib
TARGET := $(LIB_DIR)/libnebbootsec.a
CRYPTO_DIR := $(ROOT)/security/crypto
SEC_DIR := $(ROOT)/boot/security/verification
ENC_DIR := $(ROOT)/boot/security/encryption
CRYPTO_LIB := $(CRYPTO_DIR)/build/lib/libnebcrypto.a
SOURCES := $(SEC_DIR)/src/neb_verify.c $(ENC_DIR)/src/neb_enc_boot.c
OBJECTS := $(patsubst $(ROOT)/boot/security/%.c,$(OBJ_DIR)/%.o,$(SOURCES))
CFLAGS := -std=c17 -Wall -Wextra -g -MMD -MP -fpic -fshort-wchar -mno-red-zone -fno-stack-protector -fno-stack-check -ffreestanding -I$(SEC_DIR)/include -I$(SEC_DIR)/src -I$(ENC_DIR)/include -I$(CRYPTO_DIR)/verification/include -I$(CRYPTO_DIR)/verification/src -I$(CRYPTO_DIR)/encryption/include
.PHONY: all dirs clean rebuild list
all: $(TARGET)
dirs:
	mkdir -p $(OBJ_DIR) $(LIB_DIR)
$(CRYPTO_LIB):
	$(MAKE) -C $(CRYPTO_DIR) all
$(TARGET): $(OBJECTS) $(CRYPTO_LIB) | dirs
	$(AR) rcs $@ $(OBJECTS)
$(OBJ_DIR)/%.o: $(ROOT)/boot/security/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
-include $(OBJECTS:.o=.d)
list:
	@printf '%s\n' '$(SOURCES)' '$(TARGET)' 'depends on $(CRYPTO_LIB)'
clean:
	rm -rf $(BUILD_DIR)
rebuild: clean all
