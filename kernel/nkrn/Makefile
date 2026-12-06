# NKRN format library and unified host utility.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
CC := gcc
AR := ar
IMG := $(ROOT)/vm/nebulon.img
NXFS_TOOL := $(ROOT)/filesystems/nxfs/build/bin/nxfs_tool
NXFS_OFF := 2002944
DEPLOYDIR := /Nebulon/System32
BUILD_DIR := $(ROOT)/kernel/nkrn/build
OBJ_DIR := $(BUILD_DIR)/obj
BIN_DIR := $(BUILD_DIR)/bin
LIB_DIR := $(BUILD_DIR)/lib
LIB := $(LIB_DIR)/libnkrn.a
NKRN_TOOL := $(BIN_DIR)/nkrn
MKNKRN := $(BIN_DIR)/mknkrn
HOST_COMMON := $(ROOT)/security/host
CRYPTO_DIR := $(ROOT)/security/crypto
BOOTSEC_DIR := $(ROOT)/boot/security
CRYPTO_LIB := $(CRYPTO_DIR)/build/lib/libnebcrypto.a
BOOTSEC_LIB := $(BOOTSEC_DIR)/build/lib/libnebbootsec.a
EFI_CFLAGS := -std=c17 -Wall -Wextra -g -fpic -fshort-wchar -mno-red-zone -fno-stack-protector -fno-stack-check -I$(ROOT)/kernel/nkrn/include
HOST_CFLAGS := -std=c17 -Wall -Wextra -Werror -g -I$(ROOT)/kernel/nkrn/include -I$(ROOT)/kernel/nkrn/tools/mknkrn -I$(HOST_COMMON)/include/security -I$(HOST_COMMON)/include/host -I$(BOOTSEC_DIR)/verification/include -I$(CRYPTO_DIR)/verification/include -I$(ROOT)/boot/security/encryption/include
LIB_SRC := $(wildcard $(ROOT)/kernel/nkrn/src/*.c)
LIB_OBJ := $(patsubst $(ROOT)/kernel/nkrn/src/%.c,$(OBJ_DIR)/src/%.o,$(LIB_SRC))
BUILDER_SRC := $(filter-out $(ROOT)/kernel/nkrn/tools/mknkrn/cli.c,$(wildcard $(ROOT)/kernel/nkrn/tools/mknkrn/*.c))
BUILDER_OBJ := $(patsubst $(ROOT)/kernel/nkrn/tools/mknkrn/%.c,$(OBJ_DIR)/tools/mknkrn/%.o,$(BUILDER_SRC))
BUILDER_MAIN_OBJ := $(OBJ_DIR)/tools/mknkrn/cli.o
SIGN_MAIN_OBJ := $(OBJ_DIR)/tools/nkrn/sign.o
DISPATCH_OBJ := $(OBJ_DIR)/tools/nkrn/dispatch.o
HOST_SIGN_SRC := $(HOST_COMMON)/src/security/neb_sign.c $(HOST_COMMON)/src/security/pemkey.c $(HOST_COMMON)/src/host/hostfile.c

.PHONY: all library tool signing-tool test install deploy clean rebuild list
all: library tool
library: $(LIB)
tool: $(NKRN_TOOL) $(MKNKRN)
signing-tool: $(NKRN_TOOL)

dirs:
	mkdir -p $(OBJ_DIR)/src $(OBJ_DIR)/tools/mknkrn $(OBJ_DIR)/tools/nkrn $(BIN_DIR) $(LIB_DIR)

$(OBJ_DIR)/src/%.o: $(ROOT)/kernel/nkrn/src/%.c | dirs
	$(CC) $(EFI_CFLAGS) -c $< -o $@
$(OBJ_DIR)/tools/mknkrn/%.o: $(ROOT)/kernel/nkrn/tools/mknkrn/%.c | dirs
	$(CC) $(HOST_CFLAGS) -c $< -o $@
$(BUILDER_MAIN_OBJ): $(ROOT)/kernel/nkrn/tools/mknkrn/cli.c | dirs
	$(CC) $(HOST_CFLAGS) -Dmain=nkrn_cmd_build -c $< -o $@
$(SIGN_MAIN_OBJ): $(ROOT)/kernel/nkrn/tools/nkrn/main.c | dirs
	$(CC) $(HOST_CFLAGS) -Dmain=nkrn_cmd_signverify -c $< -o $@
$(DISPATCH_OBJ): $(ROOT)/kernel/nkrn/tools/nkrn/dispatch.c | dirs
	$(CC) $(HOST_CFLAGS) -c $< -o $@

$(LIB): $(LIB_OBJ) | dirs
	$(AR) rcs $@ $^
$(CRYPTO_LIB):
	$(MAKE) -C $(CRYPTO_DIR) all
$(BOOTSEC_LIB): $(CRYPTO_LIB)
	$(MAKE) -C $(BOOTSEC_DIR) all

# One real executable; mknkrn is only a compatibility symlink.
$(NKRN_TOOL): $(BUILDER_OBJ) $(BUILDER_MAIN_OBJ) $(SIGN_MAIN_OBJ) $(DISPATCH_OBJ) $(HOST_SIGN_SRC) $(BOOTSEC_LIB) $(CRYPTO_LIB) | dirs
	$(CC) $(HOST_CFLAGS) $(BUILDER_OBJ) $(BUILDER_MAIN_OBJ) $(SIGN_MAIN_OBJ) $(DISPATCH_OBJ) $(HOST_SIGN_SRC) $(BOOTSEC_LIB) $(CRYPTO_LIB) -lcrypto -o $@
$(MKNKRN): $(NKRN_TOOL)
	ln -sf nkrn $@

test: $(LIB) $(NKRN_TOOL) $(MKNKRN)
	@echo "NKRN library and unified nkrn tool built"
	@if [ -f "$(ROOT)/kernel/file/nbkrnl/build/kernel.elf" ]; then $(NKRN_TOOL) build "$(ROOT)/kernel/file/nbkrnl/build/kernel.elf" /tmp/test_nkrn.nkrn; else echo "No test kernel ELF available; build smoke test passed"; fi
install: tool
	mkdir -p $(ROOT)/tools $(ROOT)/tests
	install -m 0755 $(NKRN_TOOL) $(ROOT)/tools/nkrn
deploy: tool
	@test -f "$(IMG)" || { echo "Error: $(IMG) not found"; exit 1; }
	@test -f "$(NXFS_TOOL)" || { echo "Error: $(NXFS_TOOL) not found"; exit 1; }
	$(NXFS_TOOL) copy-in "$(IMG)" "$(NKRN_TOOL)" "$(DEPLOYDIR)/nkrn" "$(NXFS_OFF)"
list:
	@printf '%s\n' '$(LIB)' '$(NKRN_TOOL)' 'compatibility alias: $(MKNKRN)'
clean:
	rm -rf $(BUILD_DIR)
rebuild: clean all
