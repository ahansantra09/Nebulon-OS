ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
CC ?= gcc
AR ?= ar
CFLAGS := -std=c17 -Wall -Wextra -Werror -O2 -I$(ROOT)/boot/nbs/include
SRC := $(ROOT)/boot/nbs/src/nbs_validate.c
OBJ := $(ROOT)/boot/nbs/build/nbs_validate.o
LIB := $(ROOT)/boot/nbs/build/lib/libnbs.a
TOOL := $(ROOT)/boot/nbs/build/bin/nbs
TEST := $(ROOT)/boot/nbs/build/bin/test_nbs
.PHONY: all dirs libs tools files test clean list help
.DEFAULT_GOAL := all
all: dirs libs tools files
dirs:
	@mkdir -p $(ROOT)/boot/nbs/build/lib $(ROOT)/boot/nbs/build/bin $(ROOT)/boot/nbs/build/obj
$(OBJ): $(SRC) $(ROOT)/boot/nbs/include/nbs.h
	$(CC) $(CFLAGS) -c $< -o $@
$(LIB): $(OBJ)
	$(AR) rcs $@ $^
$(TOOL): $(ROOT)/boot/nbs/tools/nbs/main.c $(LIB)
	$(CC) $(CFLAGS) $< $(LIB) -o $@
$(TEST): $(ROOT)/boot/nbs/tests/test_nbs.c $(LIB)
	$(CC) $(CFLAGS) $< $(LIB) -o $@
libs: $(LIB)
tools: $(TOOL)
files:
test: all $(TEST)
	$(TEST)
clean:
	rm -rf $(ROOT)/boot/nbs/build
list:
	@printf '%s\n' 'all dirs libs tools files test clean list help'
help: list
	@echo 'NBS v1 boot-audio format; tools: nbs validate|info <file.nbs>'
