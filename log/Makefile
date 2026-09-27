# ============================================================
# Nebulon Engineering Standard Build System
# Module Makefile
#
# Module:
# NVTX Logger
#
# Output:
# build/
#
# Version:
# 4.0.0.0
# ============================================================


ROOT := /home/ahansantra09/Nebulon-OS


CC      = gcc
CFLAGS  = -std=gnu99 -Wall -Wextra -Wpedantic -O2
CFLAGS += -I$(ROOT)/log/include

TOOLS_INC = -I$(ROOT)/log/include

BUILD_DIR = $(ROOT)/log/build
OBJ_DIR   = $(BUILD_DIR)/obj
LIB_DIR   = $(BUILD_DIR)/lib
TOOL_DIR  = $(BUILD_DIR)/tools

SRC_DIR := $(ROOT)/log/src

NVTX_OBJ = $(OBJ_DIR)/nvtx.o
LIB_STATIC = $(LIB_DIR)/libnvtx.a

INSTALL_TOOLS := $(ROOT)/tools
INSTALL_TESTS := $(ROOT)/tests


.PHONY: all clean tools reset install deploy list

all: dirs $(LIB_STATIC) tools

dirs:
	@mkdir -p $(OBJ_DIR) $(LIB_DIR) $(TOOL_DIR)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c $(ROOT)/log/include/nvtx.h $(ROOT)/log/include/nvtx_format.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(LIB_STATIC): $(NVTX_OBJ)
	ar rcs $@ $<
	@echo "Built $@"

tools: $(TOOL_DIR)/nvtxdump $(TOOL_DIR)/nvtx_builder $(TOOL_DIR)/nvtx_extractor $(TOOL_DIR)/nvtxcodes

$(TOOL_DIR)/nvtxdump: $(ROOT)/log/tools/nvtxdump.c $(LIB_STATIC)
	@mkdir -p $(TOOL_DIR)
	$(CC) $(CFLAGS) $(TOOLS_INC) $< -L$(LIB_DIR) -lnvtx -o $@

$(TOOL_DIR)/nvtx_builder: $(ROOT)/log/tools/nvtx_builder.c $(LIB_STATIC)
	@mkdir -p $(TOOL_DIR)
	$(CC) $(CFLAGS) $(TOOLS_INC) $< -L$(LIB_DIR) -lnvtx -o $@

$(TOOL_DIR)/nvtx_extractor: $(ROOT)/log/tools/nvtx_extractor.c $(LIB_STATIC)
	@mkdir -p $(TOOL_DIR)
	$(CC) $(CFLAGS) $(TOOLS_INC) $< -L$(LIB_DIR) -lnvtx -o $@

$(TOOL_DIR)/nvtxcodes: $(ROOT)/log/tools/nvtxcodes.c
	@mkdir -p $(TOOL_DIR)
	$(CC) $(CFLAGS) $(TOOLS_INC) $< -o $@


# ============================================================
# Install tools to Nebulon-OS root
# ============================================================

install: all
	@echo "Installing NVTX tools..."
	cp $(TOOL_DIR)/nvtxdump $(INSTALL_TOOLS)/nvtxdump
	cp $(TOOL_DIR)/nvtx_builder $(INSTALL_TOOLS)/nvtx_builder
	cp $(TOOL_DIR)/nvtx_extractor $(INSTALL_TOOLS)/nvtx_extractor
	cp $(TOOL_DIR)/nvtxcodes $(INSTALL_TOOLS)/nvtxcodes
	@echo "NVTX install complete."


# ============================================================
# Reset Boot.nvtx on EFI partition
# ============================================================

reset:
	@echo "Resetting Boot.nvtx on EFI partition..."
	@if [ -d /boot/efi ]; then \
		rm -f /boot/efi/EFI/nebulon/Boot.nvtx; \
		echo "Removed /boot/efi/EFI/nebulon/Boot.nvtx"; \
	elif [ -d /boot ]; then \
		rm -f /boot/EFI/nebulon/Boot.nvtx; \
		echo "Removed /boot/EFI/nebulon/Boot.nvtx"; \
	else \
		echo "No EFI partition found at /boot/efi or /boot"; \
	fi


# ============================================================
# Deploy Boot.nvtx to EFI partition
# ============================================================

IMG ?= $(ROOT)/vm/nebulon.img

deploy: all install
	@echo "Deploying Boot.nvtx..."
	@LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	sudo mkdir -p $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/log; \
	sudo python3 -c "\
import struct, time, os; \
hdr = bytearray(4096); \
hdr[0:4] = b'NVTX'; \
struct.pack_into('<H', hdr, 4, 4); \
struct.pack_into('<H', hdr, 6, 0); \
struct.pack_into('<H', hdr, 8, 4096); \
hdr[0x0C] = 0; hdr[0x0D] = 0; hdr[0x0E] = 4; \
now = int(time.time() * 1000000); \
struct.pack_into('<Q', hdr, 0x10, now); \
struct.pack_into('<Q', hdr, 0x18, now); \
hdr[0x20:0x30] = os.urandom(16); \
hdr[0x30:0x40] = os.urandom(16); \
hdr[0x40:0x50] = os.urandom(16); \
struct.pack_into('<Q', hdr, 0x50, 0); \
struct.pack_into('<I', hdr, 0x58, 0); \
struct.pack_into('<I', hdr, 0x5C, 0); \
struct.pack_into('<I', hdr, 0x60, 4096); \
struct.pack_into('<I', hdr, 0x64, 4096); \
struct.pack_into('<I', hdr, 0x68, 4096); \
struct.pack_into('<I', hdr, 0x70, 0); \
hdr[0x80:0x90] = b'NEBBOOT\x00\x00\x00\x00\x00\x00\x00\x00\x00'; \
import binascii; \
crc = binascii.crc32(hdr) & 0xFFFFFFFF; \
struct.pack_into('<I', hdr, 0x70, crc); \
open('$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/log/Boot.nvtx', 'wb').write(hdr)"; \
	echo "Deployed: EFI/NEBULON/log/Boot.nvtx"; \
	sync; \
	sudo umount $(ROOT)/boot/build/mnt_efi; \
	sudo losetup -d "$${LOOP_DEV}"


# ============================================================
# List recent boot log from EFI partition
# ============================================================

list: all
	@echo "Reading boot log from EFI partition..."
	@LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	if [ -f $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/log/Boot.nvtx ]; then \
		sudo cp $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/log/Boot.nvtx /tmp/Boot.nvtx; \
		sudo chmod 644 /tmp/Boot.nvtx; \
		sudo umount $(ROOT)/boot/build/mnt_efi; \
		sudo losetup -d "$${LOOP_DEV}"; \
		$(TOOL_DIR)/nvtxdump /tmp/Boot.nvtx -v; \
		sudo rm -f /tmp/Boot.nvtx; \
	else \
		echo "No Boot.nvtx found on EFI partition"; \
		sudo umount $(ROOT)/boot/build/mnt_efi; \
		sudo losetup -d "$${LOOP_DEV}"; \
	fi

clean:
	rm -rf $(BUILD_DIR)
