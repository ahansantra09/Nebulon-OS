# ============================================================
# Nebulon Engineering Standard Build System
# Module Makefile
#
# Module:
# NXFS (Nebulon Extended File System)
#
# Output:
# build/
#
# Version:
# 1.0.0.0
# ============================================================


ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)


CC = gcc
AR = ar
CFLAGS = -Wall -Wextra -Werror -g -O2 -I$(ROOT)/filesystems/nxfs/include
LDFLAGS = -pthread

ifdef COVERAGE
  CFLAGS += --coverage
  LDFLAGS += --coverage
endif


SRCDIR    := $(ROOT)/filesystems/nxfs/src
BUILDDIR  := $(ROOT)/filesystems/nxfs/build
OBJ_DIR   := $(BUILDDIR)/obj
LIBDIR    := $(BUILDDIR)/lib
BINDIR    := $(BUILDDIR)/bin
TOOLDIR   := $(ROOT)/filesystems/nxfs/tools
TESTDIR   := $(ROOT)/filesystems/nxfs/tests

INSTALL_TOOLS := $(ROOT)/tools
INSTALL_TESTS := $(ROOT)/tests

IMG ?= $(ROOT)/vm/Nebulon.img


# ============================================================
# Source Files (library)
# ============================================================

LIB_SRCS = \
	$(SRCDIR)/block/block.c \
	$(SRCDIR)/block/sata.c \
	$(SRCDIR)/block/nvme.c \
	$(SRCDIR)/volume/nvl.c \
	$(SRCDIR)/core/nmt.c \
	$(SRCDIR)/core/nxfs.c \
	$(SRCDIR)/core/checksum.c \
	$(SRCDIR)/core/bitmap.c \
	$(SRCDIR)/core/file.c \
	$(SRCDIR)/core/dir.c \
	$(SRCDIR)/core/index.c \
	$(SRCDIR)/core/lock.c \
	$(SRCDIR)/core/compress.c \
	$(SRCDIR)/core/encrypt.c \
	$(SRCDIR)/journal/njn.c \
	$(SRCDIR)/journal/recovery.c \
	$(SRCDIR)/journal/usn.c \
	$(SRCDIR)/security/nacl.c \
	$(SRCDIR)/security/security.c \
	$(SRCDIR)/quota/nqt.c \
	$(SRCDIR)/quota/quota.c \
	$(SRCDIR)/cache/cache.c \
	$(SRCDIR)/index/nix.c \
	$(SRCDIR)/index/indexing.c \
	$(SRCDIR)/snapshot/nsp.c \
	$(SRCDIR)/snapshot/snapshot.c \
	$(SRCDIR)/volume/volume.c \
	$(SRCDIR)/volume/format.c \
	$(SRCDIR)/repair/repair.c \
	$(SRCDIR)/benchmark/benchmark.c

LIB_OBJS = $(patsubst $(SRCDIR)/%.c,$(OBJ_DIR)/%.o,$(LIB_SRCS))
LIB_DEPS = $(LIB_OBJS:.o=.d)

FILE_BACKEND = $(TOOLDIR)/file_backend.c


# ============================================================
# Tools
# ============================================================

TOOLS = nxfs_tool


# ============================================================
# Test Sources
# ============================================================

TEST_FW_SRCS = \
	$(TESTDIR)/framework/test.c \
	$(TESTDIR)/tools/test_volume.c \
	$(TESTDIR)/validators/fs_validator.c \
	$(TESTDIR)/nxfs_test_main.c

TEST_SUITE_SRCS = \
	$(TESTDIR)/unit/test_bitmap.c \
	$(TESTDIR)/unit/test_checksum.c \
	$(TESTDIR)/unit/test_compress.c \
	$(TESTDIR)/unit/test_encrypt.c \
	$(TESTDIR)/unit/test_lock.c \
	$(TESTDIR)/unit/test_nmt.c \
	$(TESTDIR)/unit/test_njn.c \
	$(TESTDIR)/unit/test_nxfs.c \
	$(TESTDIR)/unit/test_file.c \
	$(TESTDIR)/unit/test_dir.c \
	$(TESTDIR)/unit/test_index.c \
	$(TESTDIR)/unit/test_nix.c \
	$(TESTDIR)/unit/test_nqt.c \
	$(TESTDIR)/unit/test_nacl.c \
	$(TESTDIR)/unit/test_security.c \
	$(TESTDIR)/unit/test_nsp.c \
	$(TESTDIR)/unit/test_snapshot.c \
	$(TESTDIR)/unit/test_usn.c \
	$(TESTDIR)/unit/test_repair.c \
	$(TESTDIR)/unit/test_volume.c \
	$(TESTDIR)/unit/test_nvl.c \
	$(TESTDIR)/integration/test_mount_unmount.c \
	$(TESTDIR)/integration/test_file_lifecycle.c \
	$(TESTDIR)/integration/test_directory_ops.c \
	$(TESTDIR)/integration/test_data_integrity.c \
	$(TESTDIR)/integration/test_multi_file.c \
	$(TESTDIR)/integration/test_rename.c \
	$(TESTDIR)/integration/test_hardlink.c \
	$(TESTDIR)/integration/test_ea.c \
	$(TESTDIR)/integration/test_symlink.c \
	$(TESTDIR)/integration/test_sparse.c \
	$(TESTDIR)/integration/test_object_id.c \
	$(TESTDIR)/integration/test_reparse.c \
	$(TESTDIR)/integration/test_defrag.c \
	$(TESTDIR)/stress/test_stress.c \
	$(TESTDIR)/performance/test_perf.c \
	$(TESTDIR)/performance/test_perf_extended.c \
	$(TESTDIR)/fuzz/test_fuzz.c \
	$(TESTDIR)/fuzz/test_fuzz_extended.c \
	$(TESTDIR)/crash/test_crash.c \
	$(TESTDIR)/crash/test_crash_extended.c \
	$(TESTDIR)/soak/test_soak.c \
	$(TESTDIR)/security/test_security.c \
	$(TESTDIR)/workloads/test_workloads.c \
	$(TESTDIR)/workloads/test_workloads_extended.c

TEST_ALL_SRCS = $(TEST_FW_SRCS) $(TEST_SUITE_SRCS)
TEST_BIN = $(BINDIR)/nxfs_test


# ============================================================
# Main Targets
# ============================================================

.PHONY: all clean library tools test test-build install deploy reset coverage dirs

all: dirs library tools


dirs:
	@mkdir -p $(OBJ_DIR) $(LIBDIR) $(BINDIR)


# ============================================================
# Library
# ============================================================

library: $(LIBDIR)/libnxfs.a

$(LIBDIR)/libnxfs.a: $(LIB_OBJS)
	$(AR) rcs $@ $^
	@echo "Built $@"

$(OBJ_DIR)/%.o: $(SRCDIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@


# ============================================================
# Tools
# ============================================================

tools: $(patsubst %,$(BINDIR)/%,$(TOOLS))

$(BINDIR)/nxfs_tool: $(TOOLDIR)/nxfs_tool/nxfs_tool.c $(FILE_BACKEND) $(LIBDIR)/libnxfs.a
	$(CC) $(CFLAGS) $< $(FILE_BACKEND) -L$(LIBDIR) -lnxfs -o $@


# ============================================================
# Tests
# ============================================================

test: $(TEST_BIN)
	$(TEST_BIN) $(TEST_ARGS)

test-build: $(TEST_BIN)

$(TEST_BIN): $(TEST_ALL_SRCS) $(FILE_BACKEND) $(LIBDIR)/libnxfs.a
	$(CC) $(CFLAGS) -I$(TESTDIR) $(TEST_ALL_SRCS) $(FILE_BACKEND) -L$(LIBDIR) -lnxfs -o $@


# ============================================================
# Install tools to Nebulon-OS root
# ============================================================

install: all
	@echo "Installing NXFS tool and tests..."
	cp $(BINDIR)/nxfs_tool $(INSTALL_TOOLS)/nxfs_tool
	cp $(BINDIR)/nxfs_test $(INSTALL_TESTS)/nxfs_test
	@echo "NXFS install complete."


# ============================================================
# Deploy: format partition 2 as NXFS
# ============================================================

deploy: install
	@echo "Deploying NXFS to partition 2..."
	@if [ ! -f "$(IMG)" ]; then \
		echo "No VM image found at $(IMG), skipping deploy."; \
		exit 0; fi
	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p2"; \
	echo "Formatting $$PARTITION as NXFS..."; \
	sudo $(BINDIR)/nxfs_tool format -f -l "N:Data" "$$PARTITION"; \
	echo "Deployed: NXFS on partition 2"; \
	sudo losetup -d "$$LOOP_DEV"


# ============================================================
# Reset: clear NXFS partition
# ============================================================

reset:
	@echo "Resetting NXFS partition 2..."
	@if [ ! -f "$(IMG)" ]; then \
		echo "No VM image found at $(IMG), skipping reset."; \
		exit 0; fi
	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p2"; \
	echo "Zeroing $$PARTITION..."; \
	sudo dd if=/dev/zero of="$$PARTITION" bs=1M count=10 status=none; \
	echo "Reset complete."; \
	sudo losetup -d "$$LOOP_DEV"


# ============================================================
# Coverage
# ============================================================

coverage:
	@echo "Build with COVERAGE=1, run tests, then use lcov to generate report."
	@echo "  make test-build COVERAGE=1"
	@echo "  make test COVERAGE=1"
	@echo "  lcov --capture --directory build --output-file coverage.info"
	@echo "  lcov --remove coverage.info '/usr/*' '*/tests/*' -o coverage_filtered.info"
	@echo "  genhtml coverage_filtered.info --output-directory coverage_html"


# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(BUILDDIR)


-include $(LIB_DEPS)
