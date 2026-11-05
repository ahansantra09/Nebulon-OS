# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# VM (host-side VM disk image, FUSE partition mount, software vTPM)
#
# Output:
# build/
#
# Version:
# 1.0.0
# ============================================================
#
# Builds the three host tools:
#
#   mkvmimg  create/verify/inspect vm/Nebulon.img (GPT, sparse)
#   vmfs     mount the image's EFI partition as a real directory
#            (FUSE): ls / cp / rm / mkdir / mv / df just work
#   tpm      software virtual TPM: key add / key list / key remove
#            and verify (NOT a hardware TPM)
#
# plus all three master test suites (tests/test_vm, tests/test_vmfs,
# tests/test_tpm).  Host-only: no freestanding code, links OpenSSL
# for random GUIDs (mkvmimg) and Ed25519 keygen (tpm), and libfuse3
# for vmfs.  Everything except the vmfs mount operates on the raw
# image file directly through vm/src/vmfat.c; SYSTEM is never
# formatted, mounted or written.
# ============================================================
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

# FUSE (vmfs only).
FUSE_CFLAGS := $(shell pkg-config --cflags fuse3)
FUSE_LIBS   := $(shell pkg-config --libs fuse3)
FUSE_CFLAGS += -D_FILE_OFFSET_BITS=64

# Image core (mkvmimg, vmfs and the VM suites link this).
LIB_SRC  := $(wildcard $(ROOT)/vm/src/*.c)
LIB_SRC  := $(filter-out %/vtpm.c,$(LIB_SRC))
LIB_OBJ  := $(patsubst $(ROOT)/vm/src/%.c,$(OBJ_DIR)/vm/src/%.o,$(LIB_SRC))

# Software virtual TPM core (tpm tool + its suite link this).
VTPM_SRC := $(ROOT)/vm/src/vtpm.c
VTPM_OBJ := $(OBJ_DIR)/vm/src/vtpm.o

MKVMIMG_SRC := $(wildcard $(ROOT)/vm/tools/mkvmimg/src/*.c)
MKVMIMG_OBJ := $(patsubst $(ROOT)/vm/tools/mkvmimg/src/%.c,\
                 $(OBJ_DIR)/mkvmimg/%.o,$(MKVMIMG_SRC))

VMFS_SRC := $(wildcard $(ROOT)/vm/tools/vmfs/src/*.c)
VMFS_OBJ := $(patsubst $(ROOT)/vm/tools/vmfs/src/%.c,\
              $(OBJ_DIR)/vmfs/%.o,$(VMFS_SRC))

TPM_SRC := $(wildcard $(ROOT)/vm/tools/tpm/src/*.c)
TPM_OBJ := $(patsubst $(ROOT)/vm/tools/tpm/src/%.c,\
             $(OBJ_DIR)/tpm/%.o,$(TPM_SRC))

TEST_SRC      := $(ROOT)/vm/tests/test_vm.c
VMFS_TEST_SRC := $(ROOT)/vm/tests/test_vmfs.c
TPM_TEST_SRC  := $(ROOT)/vm/tests/test_tpm.c

MKVMIMG     := $(BIN_DIR)/mkvmimg
VMFSBIN     := $(BIN_DIR)/vmfs
TPMBIN      := $(BIN_DIR)/tpm
TESTBIN     := $(TEST_DIR)/test_vm
VMFSTESTBIN := $(TEST_DIR)/test_vmfs
TPMTESTBIN  := $(TEST_DIR)/test_tpm

LDLIBS  += -lcrypto

.PHONY: all tools test image install clean

all: tools

tools: $(MKVMIMG) $(VMFSBIN) $(TPMBIN)

$(OBJ_DIR)/vm/src/%.o: $(ROOT)/vm/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(OBJ_DIR)/mkvmimg/%.o: $(ROOT)/vm/tools/mkvmimg/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(ROOT)/vm/tools/mkvmimg/include \
	    -c $< -o $@

$(OBJ_DIR)/vmfs/%.o: $(ROOT)/vm/tools/vmfs/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(FUSE_CFLAGS) \
	    -I$(ROOT)/vm/tools/vmfs/include \
	    -c $< -o $@

$(OBJ_DIR)/tpm/%.o: $(ROOT)/vm/tools/tpm/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(ROOT)/vm/tools/tpm/include \
	    -c $< -o $@

$(MKVMIMG): $(MKVMIMG_OBJ) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(VMFSBIN): $(VMFS_OBJ) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(FUSE_LIBS) $(LDLIBS)

$(TPMBIN): $(TPM_OBJ) $(VTPM_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TESTBIN): $(TEST_SRC) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) \
	    -I$(ROOT)/vm/tools/mkvmimg/include \
	    -DVM_BINDIR='"$(BIN_DIR)"' \
	    $(TEST_SRC) $(LIB_OBJ) -o $@ $(LDLIBS)

$(VMFSTESTBIN): $(VMFS_TEST_SRC) $(LIB_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) \
	    -I$(ROOT)/vm/tools/mkvmimg/include \
	    -DVM_BINDIR='"$(BIN_DIR)"' \
	    $(VMFS_TEST_SRC) $(LIB_OBJ) -o $@ $(LDLIBS)

$(TPMTESTBIN): $(TPM_TEST_SRC) $(VTPM_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) \
	    -DTPM_BINDIR='"$(BIN_DIR)"' \
	    $(TPM_TEST_SRC) $(VTPM_OBJ) -o $@ $(LDLIBS)

# Master suites: build them, then run them.  The binaries are also
# copied into the repository-root tests/ directory (binaries only
# there, sources stay in this module).
test: tools $(TESTBIN) $(VMFSTESTBIN) $(TPMTESTBIN)
	$(TESTBIN)
	$(VMFSTESTBIN)
	$(TPMTESTBIN)
	@mkdir -p $(ROOT)/tests
	cp -f $(TESTBIN) $(ROOT)/tests/test_vm
	cp -f $(VMFSTESTBIN) $(ROOT)/tests/test_vmfs
	cp -f $(TPMTESTBIN) $(ROOT)/tests/test_tpm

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
	cp -f $(VMFSBIN) $(ROOT)/tools/vmfs
	cp -f $(TPMBIN) $(ROOT)/tools/tpm

clean:
	rm -rf $(BUILD)
