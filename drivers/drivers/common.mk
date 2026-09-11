# Common Makefile for all .nbdrv drivers
# Include this from each driver's Makefile with: include ../../common.mk
ROOT      := /home/ahansantra09/Nebulon-OS
NBDRV     := $(ROOT)/drivers/nbdrv
NBDRV_INC := $(NBDRV)/include
IMG       := $(ROOT)/vm/nebulon.img
NXFS_TOOL := $(ROOT)/filesystems/nxfs/build/bin/nxfs_tool
NXFS_OFF  := 2002944
DEPLOYDIR := /N/Windows/System32/drivers

CC       := gcc
CFLAGS   := -std=c17 -Wall -Wextra -Werror -fpie -fPIC \
            -I$(NBDRV_INC) -Iinclude -g -O2
LDFLAGS  := -shared -T $(NBDRV)/driver.ld -nostdlib

BUILD    := $(CURDIR)/build
OBJ_DIR  := $(BUILD)/obj

# Auto-detect sources from src/ directory
SRCS     := $(wildcard src/*.c)
OBJS     := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(SRCS))

# Driver name defaults to directory name
DRV_NAME := $(notdir $(CURDIR))
TARGET   := $(BUILD)/$(DRV_NAME).nbdrv

.PHONY: all clean install

all: $(TARGET)

$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

$(OBJ_DIR)/%.o: src/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS)
	mkdir -p $(BUILD)
	$(CC) $(LDFLAGS) $^ -L$(NBDRV)/build/lib -lnbdrv -o $@
	@echo "Built: $@"

clean:
	rm -rf $(BUILD)

install: $(TARGET)
	@if [ ! -f "$(IMG)" ]; then echo "Error: $(IMG) not found"; exit 1; fi
	@if [ ! -f "$(NXFS_TOOL)" ]; then echo "Error: $(NXFS_TOOL) not found"; exit 1; fi
	$(NXFS_TOOL) copy-in "$(IMG)" "$(TARGET)" "$(DEPLOYDIR)/$(DRV_NAME).nbdrv" "$(NXFS_OFF)"
	@echo "Installed: $(DRV_NAME).nbdrv"
