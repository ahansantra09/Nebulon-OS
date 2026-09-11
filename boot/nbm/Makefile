# ============================================================
# Nebulon Engineering Standard Build System
#
# Module:
# NBM
#
# Output:
# build/
#
# Version:
# 1.2.0
# ============================================================


ROOT := /home/ahansantra09/Nebulon-OS


# Build mode: debug or release (default: release)
BUILD_MODE ?= release


MODULE_NAME := nbm


CC := gcc
AR := ar



# ============================================================
# EFI Runtime Build Flags
# Used by libnbm.a
# ============================================================

EFI_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-fpic \
-fshort-wchar \
-mno-red-zone \
-fno-stack-protector \
-fno-stack-check \
-I$(ROOT)/boot/nbm/include \
-I$(ROOT)/boot/gnu-efi/inc



# ============================================================
# Host Tool Build Flags
# Used by mknbm
# ============================================================

HOST_CFLAGS := \
-std=c17 \
-Wall \
-Wextra \
-g \
-MMD \
-MP \
-I$(ROOT)/boot/nbm/include \
-I$(ROOT)/boot/nbm/tools/mknbm \
-I$(ROOT)/boot/gnu-efi/inc



# ============================================================
# NBM Module Build Flags
# Used by Nebulon_OS.c and Recovery.c
# ============================================================

NBM_MODULE_CFLAGS := \
-ffreestanding \
-fno-stack-protector \
-fshort-wchar \
-nostdlib \
-mno-red-zone \
-mno-mmx \
-mno-sse \
-mno-sse2 \
-maccumulate-outgoing-args \
-fno-asynchronous-unwind-tables \
-fno-unwind-tables \
-fno-exceptions \
-fno-plt \
-fcf-protection=none \
-fno-pie \
-fpic \
-I$(ROOT)/boot/nbm/include \
-I$(ROOT)/boot/gnu-efi/inc \
-I$(ROOT)/security

ifeq ($(BUILD_MODE),debug)
  NBM_MODULE_CFLAGS += -DNEBULON_DEBUG=1
endif



# ============================================================
# Directories
# ============================================================

SRC_DIR   := $(ROOT)/boot/nbm/src
TOOLS_DIR := $(ROOT)/boot/nbm/tools

BUILD_DIR := $(ROOT)/boot/nbm/build

OBJ_DIR := $(BUILD_DIR)/obj
BIN_DIR := $(BUILD_DIR)/bin
LIB_DIR := $(BUILD_DIR)/lib
BAK_DIR := $(BUILD_DIR)/bak

INSTALL_TOOLS := $(ROOT)/tools
INSTALL_TESTS := $(ROOT)/tests



# ============================================================
# Runtime Library Sources
# ============================================================

SRC := $(shell find $(SRC_DIR) -type f -name "*.c")

OBJ := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/src/%.o,$(SRC))



# ============================================================
# mknbm Sources
# ============================================================

MKNBM_SRC := $(shell find $(TOOLS_DIR)/mknbm -type f -name "*.c")

MKNBM_OBJ := $(patsubst $(TOOLS_DIR)/mknbm/%.c,$(OBJ_DIR)/tools/mknbm/%.o,$(MKNBM_SRC))



# ============================================================
# NBM Module Sources
# ============================================================

NBM_MODULES := Nebulon_OS Recovery

NBM_ELF := $(patsubst %,$(OBJ_DIR)/%.elf,$(NBM_MODULES))

NBM_BIN := $(patsubst %,$(BIN_DIR)/%.nbm,$(NBM_MODULES))



# ============================================================
# Output
# ============================================================

LIB    := $(LIB_DIR)/lib$(MODULE_NAME).a
MKNBM  := $(BIN_DIR)/mknbm



# ============================================================
# Targets
# ============================================================

.PHONY: all dirs clean rebuild backup deploy modules install

all: dirs $(LIB) $(MKNBM) modules

-include $(OBJ:.o=.d)
-include $(MKNBM_OBJ:.o=.d)



# ============================================================
# Create directories
# ============================================================

dirs:
	mkdir -p $(OBJ_DIR)
	mkdir -p $(BIN_DIR)
	mkdir -p $(LIB_DIR)
	mkdir -p $(BAK_DIR)
	mkdir -p $(INSTALL_TOOLS)
	mkdir -p $(INSTALL_TESTS)



# ============================================================
# Compile EFI runtime objects
# ============================================================

$(OBJ_DIR)/src/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(EFI_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Compile mknbm host objects
# ============================================================

$(OBJ_DIR)/tools/mknbm/%.o: $(TOOLS_DIR)/mknbm/%.c
	@mkdir -p $(dir $@)
	$(CC) \
	$(HOST_CFLAGS) \
	-c $< \
	-o $@



# ============================================================
# Build libnbm.a
# ============================================================

$(LIB): $(OBJ)
	$(AR) rcs \
	$@ \
	$(OBJ)



# ============================================================
# Build mknbm tool
# ============================================================

$(MKNBM): $(MKNBM_OBJ)
	$(CC) \
	$(MKNBM_OBJ) \
	-o $@



# ============================================================
# Build NBM modules (Nebulon_OS, Recovery)
# ============================================================

modules: $(NBM_BIN)

$(OBJ_DIR)/uefi_wrap.o: $(ROOT)/boot/nbm/uefi_wrap.S
	@mkdir -p $(dir $@)
	gcc -ffreestanding -fno-stack-protector -nostdlib -mno-red-zone \
		-c $< -o $@

$(OBJ_DIR)/%.o: $(ROOT)/boot/nbm/%.c
	@mkdir -p $(dir $@)
	gcc $(NBM_MODULE_CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.elf: $(OBJ_DIR)/%.o $(OBJ_DIR)/uefi_wrap.o
	ld -Ttext=0x100000 -e nbm_main $^ -o $@

SEC_OBJ_DIR := $(ROOT)/boot/nebuloader/build/obj
SEC_OBJS := $(SEC_OBJ_DIR)/neb_verify.o $(SEC_OBJ_DIR)/ed25519.o $(SEC_OBJ_DIR)/sha256.o $(SEC_OBJ_DIR)/sha512.o

$(OBJ_DIR)/libc_shim.o: $(ROOT)/boot/nbm/libc_shim.c
	@mkdir -p $(dir $@)
	gcc -ffreestanding -fno-stack-protector -mno-red-zone -mno-sse -mno-mmx -c $< -o $@

$(OBJ_DIR)/Recovery.elf: $(OBJ_DIR)/Recovery.o $(OBJ_DIR)/uefi_wrap.o $(OBJ_DIR)/libc_shim.o $(SEC_OBJS)
	ld -Ttext=0x100000 -e nbm_main $^ -o $@

$(BIN_DIR)/%.nbm: $(OBJ_DIR)/%.elf $(MKNBM)
	$(MKNBM) $< $@



# ============================================================
# Install tools and tests to Nebulon-OS root
# ============================================================

install: all
	@echo "Installing NBM tools..."
	cp $(MKNBM) $(INSTALL_TOOLS)/mknbm
	@echo "NBM install complete."



# ============================================================
# Backup
# ============================================================

backup:
	@if [ -d "$(BUILD_DIR)" ]; then \
	TIME=$$(date +%Y%m%d_%H%M%S); \
	mkdir -p $(BAK_DIR)/$$TIME; \
	cp -r $(BUILD_DIR)/* $(BAK_DIR)/$$TIME/ 2>/dev/null || true; \
	fi



# ============================================================
# Clean
# ============================================================

clean:
	rm -rf $(OBJ_DIR)
	rm -rf $(BIN_DIR)
	rm -rf $(LIB_DIR)



# ============================================================
# Full rebuild
# ============================================================

rebuild: backup clean all



# ============================================================
# Deploy NBM modules to disk image
#
# Auto-detects partition 2 GUID from NBT and renames
# .nbm files to {guid}.nbm before deploying.
# ============================================================


IMG ?= $(ROOT)/vm/nebulon.img

NBT_TOOL := $(ROOT)/tools/mknbt
NBT_FILE := $(ROOT)/boot/nbt/nebulon.nbt


deploy: modules

	@echo "Deploying NBM modules..."

	@echo "  Auto-detecting partition GUID from NBT..."
	GUID=$$($(NBT_TOOL) list "$(NBT_FILE)" 2>/dev/null | \
	 awk '/^ID/ { gsub(/[[:space:]]/, "", $$3); print $$3; exit }'); \
	if [ -z "$$GUID" ]; then \
		echo "Error: Could not detect GUID from NBT."; \
		exit 1; \
	fi; \
	echo "  GUID: $$GUID"; \
	LOOP_DEV=$$(sudo losetup -Pf --show "$(IMG)"); \
	PARTITION="$${LOOP_DEV}p1"; \
	mkdir -p $(ROOT)/boot/build/mnt_efi; \
	sudo mount "$${PARTITION}" $(ROOT)/boot/build/mnt_efi; \
	sudo mkdir -p $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/manifest; \
	sudo cp -f $(BIN_DIR)/Nebulon_OS.nbm "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/manifest/{$${GUID}}.nbm"; \
	sudo cp -f $(BIN_DIR)/Recovery.nbm "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/manifest/Recovery.nbm"; \
	echo "  Deployed: EFI/NEBULON/manifest/{$${GUID}}.nbm"; \
	echo "  Deployed: EFI/NEBULON/manifest/Recovery.nbm"; \
	sudo find $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/manifest/ -name "*.nbm" ! -name "{$${GUID}}.nbm" ! -name "Recovery.nbm" -exec sudo rm -f {} +; \
	sudo find $(ROOT)/boot/build/mnt_efi/EFI/NEBULON/Configuration/ -name "*.ncfg" ! -name "{$${GUID}}.ncfg" -exec sudo rm -f {} +; \
	sync; \
	sudo umount $(ROOT)/boot/build/mnt_efi; \
	sudo losetup -d "$${LOOP_DEV}"; \
	rm -f $(OBJ_DIR)/Nebulon_OS.o $(OBJ_DIR)/Nebulon_OS.elf $(OBJ_DIR)/Recovery.o $(OBJ_DIR)/Recovery.elf $(OBJ_DIR)/uefi_wrap.o; \
	echo "All NBM modules built and deployed."
