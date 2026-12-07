# ================================================================
#  Common Makefile for all .nbdrv drivers
#
#  Per-driver Makefile should contain only:
#    include ../../common.mk
#
#  The driver name is taken from the directory name.
#  Sources are auto-discovered from src/.
#  Output goes to build/<name>.nbdrv.
# ================================================================

ROOT      := $(abspath $(dir $(abspath $(lastword $(MAKEFILE_LIST))))/../..)
NBDRV     := $(ROOT)/drivers/nbdrv
NBDRV_INC := $(NBDRV)/include

MK_TOOL   := $(NBDRV)/build/bin/nbdrv
DUMP_TOOL := $(NBDRV)/build/bin/nbdrv

CC        := gcc
CFLAGS    := -std=c17 -Wall -Wextra -Werror -fpie -fPIC \
             -fno-asynchronous-unwind-tables -fno-unwind-tables \
             -I$(NBDRV_INC) -Iinclude -g -O2
LDFLAGS   := -shared -T $(NBDRV)/driver.ld -nostdlib -Wl,--no-eh-frame-hdr

BUILD     := $(CURDIR)/build
OBJ_DIR   := $(BUILD)/obj

# Auto-detect sources
SRCS      := $(wildcard src/*.c)
OBJS      := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(SRCS))

# Driver name from directory
DRV_NAME  := $(notdir $(CURDIR))
ELF       := $(BUILD)/$(DRV_NAME).elf
TARGET    := $(BUILD)/$(DRV_NAME).nbdrv

.PHONY: all clean dump

all: $(TARGET)

$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

$(OBJ_DIR)/%.o: src/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(ELF): $(OBJS)
	mkdir -p $(BUILD)
	$(CC) $(LDFLAGS) $^ -L$(NBDRV)/build/lib -lnbdrv -o $@

$(TARGET): $(ELF) $(MK_TOOL)
	$(MK_TOOL) build -i $< -o $@ \
		--name $(DRV_NAME) \
		--version 1.0.0 \
		--vendor "Nebulon-OS" \
		--flag pnp --flag power --flag dynamic
	@echo "Built: $(DRV_NAME).nbdrv"

dump: $(TARGET) $(DUMP_TOOL)
	$(DUMP_TOOL) dump $(TARGET) --verify

clean:
	rm -rf $(BUILD)
