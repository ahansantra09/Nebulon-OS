ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
CC := gcc
BUILD_DIR := $(ROOT)/boot/nbde/build
BIN_DIR := $(BUILD_DIR)/bin
SRC := $(ROOT)/boot/nbde/tools/nbde.c
TOOL := $(BIN_DIR)/nbde
CFLAGS := -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror -O2
.PHONY: all clean rebuild list
all: $(TOOL)
$(TOOL): $(SRC)
	mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) $< -lcrypto -o $@
list:
	@printf '%s\\n' 'Source: $(SRC)' 'Universal tool: $(TOOL)' 'Commands: build, help'
clean:
	rm -rf $(BUILD_DIR)
rebuild: clean all
