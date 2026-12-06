# NBDRV framework and unified host utility.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
TOOLS_DIR := $(ROOT)/drivers/nbdrv/tools
BUILD := $(ROOT)/drivers/nbdrv/build
OBJ_DIR := $(BUILD)/obj
BIN_DIR := $(BUILD)/bin
LIB_DIR := $(BUILD)/lib
CC := gcc
AR := ar
CFLAGS := -std=c17 -Wall -Wextra -Werror -I$(ROOT)/drivers/nbdrv/include -g -O2
HOST_COMMON := $(ROOT)/security/host
CRYPTO_DIR := $(ROOT)/security/crypto
BOOTSEC_DIR := $(ROOT)/boot/security
CRYPTO_LIB := $(CRYPTO_DIR)/build/lib/libnebcrypto.a
BOOTSEC_LIB := $(BOOTSEC_DIR)/build/lib/libnebbootsec.a
HOST_SIGN_CFLAGS := $(CFLAGS) -I$(HOST_COMMON)/include/security -I$(HOST_COMMON)/include/host -I$(BOOTSEC_DIR)/verification/include -I$(CRYPTO_DIR)/verification/include
HOST_SIGN_SRC := $(HOST_COMMON)/src/security/neb_sign.c $(HOST_COMMON)/src/security/pemkey.c $(HOST_COMMON)/src/host/hostfile.c
FW_SRCS := $(wildcard $(ROOT)/drivers/nbdrv/src/*.c)
FW_OBJS := $(patsubst $(ROOT)/drivers/nbdrv/src/%.c,$(OBJ_DIR)/framework/%.o,$(FW_SRCS))
FW_LIB := $(LIB_DIR)/libnbdrv.a
NBDRV_TOOL := $(BIN_DIR)/nbdrv
MK_TOOL := $(BIN_DIR)/mknbdrv
DUMP_TOOL := $(BIN_DIR)/dumpnbdrv
BUILD_OBJ := $(OBJ_DIR)/tools/mknbdrv.o
DUMP_OBJ := $(OBJ_DIR)/tools/dumpnbdrv.o
SIGN_OBJ := $(OBJ_DIR)/tools/nbdrv_sign.o
DISPATCH_OBJ := $(OBJ_DIR)/tools/nbdrv_main.o
TEST_FMT := $(BUILD)/test_nbdrv_format
TEST_FW := $(BUILD)/test_nbdrv

.PHONY: all clean install test tools test-format test-framework list rebuild
all: $(FW_LIB) tools
tools: $(NBDRV_TOOL) $(MK_TOOL) $(DUMP_TOOL)
dirs:
	mkdir -p $(OBJ_DIR)/framework $(OBJ_DIR)/tools $(BIN_DIR) $(LIB_DIR)
$(OBJ_DIR)/framework/%.o: $(ROOT)/drivers/nbdrv/src/%.c | dirs
	$(CC) $(CFLAGS) -c $< -o $@
$(FW_LIB): $(FW_OBJS) | dirs
	$(AR) rcs $@ $^
$(BUILD_OBJ): $(TOOLS_DIR)/mknbdrv.c | dirs
	$(CC) $(CFLAGS) -Dmain=nbdrv_cmd_build -c $< -o $@
$(DUMP_OBJ): $(TOOLS_DIR)/dumpnbdrv.c | dirs
	$(CC) $(CFLAGS) -Dmain=nbdrv_cmd_dump -c $< -o $@
$(SIGN_OBJ): $(TOOLS_DIR)/nbdrv.c | dirs
	$(CC) $(HOST_SIGN_CFLAGS) -Dmain=nbdrv_cmd_signverify -c $< -o $@
$(DISPATCH_OBJ): $(TOOLS_DIR)/nbdrv_main.c | dirs
	$(CC) $(CFLAGS) -c $< -o $@
$(CRYPTO_LIB):
	$(MAKE) -C $(CRYPTO_DIR) all
$(BOOTSEC_LIB): $(CRYPTO_LIB)
	$(MAKE) -C $(BOOTSEC_DIR) all

# Only nbdrv is linked. Historic command names are compatibility symlinks.
$(NBDRV_TOOL): $(BUILD_OBJ) $(DUMP_OBJ) $(SIGN_OBJ) $(DISPATCH_OBJ) $(HOST_SIGN_SRC) $(BOOTSEC_LIB) $(CRYPTO_LIB) | dirs
	$(CC) $(HOST_SIGN_CFLAGS) $(BUILD_OBJ) $(DUMP_OBJ) $(SIGN_OBJ) $(DISPATCH_OBJ) $(HOST_SIGN_SRC) $(BOOTSEC_LIB) $(CRYPTO_LIB) -lm -lcrypto -o $@
$(MK_TOOL): $(NBDRV_TOOL)
	ln -sf nbdrv $@
$(DUMP_TOOL): $(NBDRV_TOOL)
	ln -sf nbdrv $@

test: test-format test-framework
test-format: $(FW_LIB)
	$(CC) $(CFLAGS) -I$(ROOT)/drivers/nbdrv/include $(ROOT)/drivers/nbdrv/tests/test_nbdrv_format.c -o $(TEST_FMT)
	$(TEST_FMT)
test-framework: $(FW_LIB)
	$(CC) $(CFLAGS) $(ROOT)/drivers/nbdrv/tests/test_nbdrv.c -L$(LIB_DIR) -lnbdrv -o $(TEST_FW)
	$(TEST_FW)
install: $(FW_LIB) $(NBDRV_TOOL)
	mkdir -p $(ROOT)/tools
	install -m 0644 $(FW_LIB) $(ROOT)/tools/libnbdrv.a
	install -m 0755 $(NBDRV_TOOL) $(ROOT)/tools/nbdrv
list:
	@printf '%s\n' '$(FW_LIB)' '$(NBDRV_TOOL)' 'compatibility aliases: $(MK_TOOL) $(DUMP_TOOL)'
clean:
	rm -rf $(BUILD)
rebuild: clean all
