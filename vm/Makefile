# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# VM (host-side VM disk image + deferred job queue)
#
# Output:
# build/
#
# Version:
# 1.0.0
# ============================================================
#
# Builds the two host tools:
#
#   mkvmimg  create/verify/inspect vm/Nebulon.img (GPT, sparse)
#   job      deferred job queue: queue / push / list / clear
#
# plus the master test suite (tests/test_vm).  Host-only: no
# freestanding code, links OpenSSL for SHA-256 (job) and random
# GUIDs (mkvmimg).  Nothing here ever mounts a partition; the EFI
# FAT32 volume is written through vm/src/vmfat.c directly inside
# the image file.
#
# Repository root, derived from this Makefile's location.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)

CC       ?= cc
BUILD    := $(ROOT)/vm/build
OBJ_DIR  := $(BUILD)/obj
BIN_DIR  := $(BUILD)/tools
TEST_DIR := $(BUILD)/tests

CFLAGS   += -std=c17 -Wall -Wextra -Werror -O2 \
            -D_POSIX_C_SOURCE=200809L
CPPFLAGS += -I$(ROOT)/vm/include

LIB_SRC  := $(wildcard $(ROOT)/vm/src/*.c)
LIB_OBJ  := $(patsubst $(ROOT)/vm/src/%.c,$(OBJ_DIR)/vm/src/%.o,$(LIB_SRC))

MKVMIMG_SRC := $(wildcard $(ROOT)/vm/tools/mkvmimg/src/*.c)
MKVMIMG_OBJ := $(patsubst $(ROOT)/vm/tools/mkvmimg/src/%.c,\
                 $(OBJ_DIR)/mkvmimg/%.o,$(MKVMIMG_SRC))

JOB_SRC := $(wildcard $(ROOT)/vm/tools/job/src/*.c)
JOB_OBJ := $(patsubst $(ROOT)/vm/tools/job/src/%.c,\
             $(OBJ_DIR)/job/%.o,$(JOB_SRC))

TEST_SRC := $(ROOT)/vm/tests/test_vm.c

MKVMIMG := $(BIN_DIR)/mkvmimg
JOBBIN  := $(BIN_DIR)/job
TESTBIN := $(TEST_DIR)/test_vm

LDLIBS  += -lcrypto

.PHONY: all tools test image install clean

all: tools

tools: $(MKVMIMG) $(JOBBIN)

$(OBJ_DIR)/vm/src/%.o: $(ROOT)/vm/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(OBJ_DIR)/mkvmimg/%.o: $(ROOT)/vm/tools/mkvmimg/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(ROOT)/vm/tools/mkvmimg/include \
	    -c $< -o $@

$(OBJ_DIR)/job/%.o: $(ROOT)/vm/tools/job/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(ROOT)/vm/tools/job/include \
	    -c $< -o $@

$(MKVMIMG): $(MKVMIMG_OBJ) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(JOBBIN): $(JOB_OBJ) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TESTBIN): $(TEST_SRC) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) \
	    -I$(ROOT)/vm/tools/mkvmimg/include \
	    -I$(ROOT)/vm/tools/job/include \
	    -DVM_BINDIR='"$(BIN_DIR)"' \
	    $(TEST_SRC) $(LIB_OBJ) -o $@ $(LDLIBS)

# Master suite: build it, then run it.  The binary is also copied
# into the repository-root tests/ directory (binaries only there,
# sources stay in this module).
test: tools $(TESTBIN)
	$(TESTBIN)
	@mkdir -p $(ROOT)/tests
	cp -f $(TESTBIN) $(ROOT)/tests/test_vm

# Create the repository VM image if it does not exist yet (sparse;
# never recreated implicitly, because that would discard files
# already pushed into the EFI partition).
IMAGE := $(ROOT)/vm/Nebulon.img

image: tools
	@mkdir -p $(ROOT)/vm
	@if [ -f $(IMAGE) ]; then \
	    echo "$(IMAGE) already exists (use mkvmimg verify to check)"; \
	else \
	    $(MKVMIMG) create $(IMAGE); \
	fi

install: tools
	@mkdir -p $(ROOT)/tools
	cp -f $(MKVMIMG) $(ROOT)/tools/mkvmimg
	cp -f $(JOBBIN) $(ROOT)/tools/job

clean:
	rm -rf $(BUILD)
