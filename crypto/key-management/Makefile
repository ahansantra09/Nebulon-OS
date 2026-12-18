ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
CC ?= gcc
BUILD := $(ROOT)/crypto/key-management/build
BIN := $(BUILD)/bin/nebkey
TEST := $(BUILD)/tests/test_nebkey
PEM := $(ROOT)/crypto/key-management/security/common/tools/pem.c
NBKM := $(ROOT)/crypto/key-management/encryption/nbm/tools/nbkm_keyfile.c
ENC := $(ROOT)/crypto/encryption/host/src/encryption/neb_encryption.c
SRC := $(ROOT)/crypto/key-management/tools/nebkey.c
INCLUDES := -I$(ROOT)/crypto/key-management/security/common/tools \
 -I$(ROOT)/crypto/key-management/encryption/nbm/tools \
 -I$(ROOT)/crypto/encryption/host/include/encryption
CFLAGS := -std=c17 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 $(INCLUDES)
LDLIBS := -lcrypto

.PHONY: all test clean list
all: $(BIN)

$(BIN): $(SRC) $(PEM) $(NBKM) $(ENC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(SRC) $(PEM) $(NBKM) $(ENC) $(LDLIBS) -o $@

$(TEST): tests/test_nebkey.sh $(BIN)
	@mkdir -p $(dir $@)
	cp $< $@
	chmod +x $@

test: $(TEST)
	$(TEST) $(BIN)

list:
	@printf '%s\n' '$(SRC)' '$(PEM)' '$(NBKM)' '$(ENC)' '$(BIN)' '$(TEST)'

clean:
	rm -rf $(BUILD)
