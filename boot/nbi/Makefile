ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
CC ?= gcc
AR ?= ar
CFLAGS := -std=c17 -Wall -Wextra -Werror -O2 -I$(ROOT)/boot/nbi/include
SRC := $(ROOT)/boot/nbi/src/nbi_validate.c
OBJ := $(ROOT)/boot/nbi/build/nbi_validate.o
LIB := $(ROOT)/boot/nbi/build/lib/libnbi.a
TOOL := $(ROOT)/boot/nbi/build/bin/nbi
TEST := $(ROOT)/boot/nbi/build/bin/test_nbi
.PHONY: all dirs libs tools files test clean list help
.DEFAULT_GOAL := all
all: dirs libs tools files
dirs:
	@mkdir -p $(ROOT)/boot/nbi/build/lib $(ROOT)/boot/nbi/build/bin $(ROOT)/boot/nbi/build/obj
$(OBJ): $(SRC) $(ROOT)/boot/nbi/include/nbi.h
	$(CC) $(CFLAGS) -c $< -o $@
$(LIB): $(OBJ)
	$(AR) rcs $@ $^
$(TOOL): $(ROOT)/boot/nbi/tools/nbi/main.c $(LIB)
	$(CC) $(CFLAGS) $< $(LIB) -o $@
$(TEST): $(ROOT)/boot/nbi/tests/test_nbi.c $(LIB)
	$(CC) $(CFLAGS) $< $(LIB) -o $@
libs: $(LIB)
tools: $(TOOL)
files: 
test: all $(TEST)
	$(TEST)
clean:
	rm -rf $(ROOT)/boot/nbi/build
list:
	@printf '%s\n' 'all dirs libs tools files test clean list help'
help: list
	@echo 'NBI v1 still-image format; tools: nbi validate|info <file.nbi>'
