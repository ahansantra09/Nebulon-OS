SCRIPT_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
NKRN_DIR  := $(SCRIPT_DIR)../../nkrn
ROOT_DIR  := $(SCRIPT_DIR)../../..
BUILD_DIR := $(SCRIPT_DIR)build
CORE_DIR  := $(SCRIPT_DIR)core
OUTPUT    := $(SCRIPT_DIR)nbkrnl.nkrn
LINKER    := $(SCRIPT_DIR)linker.ld

CC       := gcc
MKNKRN   := $(NKRN_DIR)/build/bin/nkrn
CFLAGS   := -ffreestanding -nostdlib -fno-stack-protector -fpie -mno-red-zone \
            -mno-sse -mno-sse2 -fno-asynchronous-unwind-tables -fno-exceptions \
            -c -Wall -Wextra -Werror -O2 \
            -I$(NKRN_DIR)/include -I$(ROOT_DIR)/drivers/nbdrv/include
LDFLAGS  := -T $(LINKER) -nostdlib -pie -z max-page-size=0x1000 --no-dynamic-linker

IMG       := $(ROOT_DIR)/vm/nebulon.img
NXFS_TOOL := $(ROOT_DIR)/filesystems/nxfs/build/bin/nxfs_tool
NXFS_OFF  := 2099200
DEPLOY    := /Nebulon/System32/nbkrnl.nkrn

SRCS := $(CORE_DIR)/kmain.c \
        $(CORE_DIR)/kprint.c \
        $(CORE_DIR)/kpool.c \
        $(CORE_DIR)/drv_load.c \
        $(CORE_DIR)/drv_subsys.c \
        $(CORE_DIR)/idt_stub.S

OBJS := $(patsubst $(CORE_DIR)/%.c,$(BUILD_DIR)/obj/%.o,$(filter %.c,$(SRCS)))
OBJS += $(patsubst $(CORE_DIR)/%.S,$(BUILD_DIR)/obj/%.o,$(filter %.S,$(SRCS)))

.PHONY: all clean deploy

all: $(OUTPUT)

$(BUILD_DIR)/obj:
	mkdir -p $(BUILD_DIR)/obj

$(BUILD_DIR)/obj/%.o: $(CORE_DIR)/%.c | $(BUILD_DIR)/obj
	$(CC) $(CFLAGS) $< -o $@

$(BUILD_DIR)/obj/%.o: $(CORE_DIR)/%.S | $(BUILD_DIR)/obj
	$(CC) $(CFLAGS) $< -o $@

$(BUILD_DIR)/kernel.elf: $(OBJS)
	ld $(LDFLAGS) $^ -o $@

$(OUTPUT): $(BUILD_DIR)/kernel.elf
	@if [ ! -f $(MKNKRN) ]; then \
		echo "[KERNEL] Building mknkrn..."; \
		$(MAKE) -C $(NKRN_DIR); \
	fi
	$(MKNKRN) build $< $@
	@echo "[KERNEL] Built: $@"

clean:
	rm -rf $(BUILD_DIR) $(OUTPUT)

deploy: $(OUTPUT)
	@if [ ! -f "$(IMG)" ]; then \
		echo "[KERNEL] Error: $(IMG) not found"; exit 1; fi
	@if [ ! -f "$(NXFS_TOOL)" ]; then \
		echo "[KERNEL] Error: nxfs_tool not found"; exit 1; fi
	$(NXFS_TOOL) copy-in $(IMG) $< "$(DEPLOY)" $(NXFS_OFF)
	@echo "[KERNEL] Deployed to $(DEPLOY)"
