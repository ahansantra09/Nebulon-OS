ROOT      := /home/ahansantra09/Nebulon-OS
NBDRV     := $(ROOT)/drivers/nbdrv
NBDRV_INC := $(NBDRV)/include
CC       := gcc
CFLAGS   := -std=c17 -Wall -Wextra -Werror -fpie -fPIC \
            -I$(NBDRV_INC) -Iinclude -g -O2
LDFLAGS  := -shared -T $(NBDRV)/driver.ld -nostdlib
BUILD    := $(CURDIR)/build
OBJ_DIR  := $(BUILD)/obj
SRCS     := $(wildcard src/*.c)
OBJS     := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(SRCS))
DRV_NAME := $(notdir $(CURDIR))
TARGET   := $(BUILD)/$(DRV_NAME).nbdrv
.PHONY: all clean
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
