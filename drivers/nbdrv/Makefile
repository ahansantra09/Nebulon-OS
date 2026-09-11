ROOT := /home/ahansantra09/Nebulon-OS

CC      := gcc
CFLAGS  := -std=c17 -Wall -Wextra -Werror -I$(CURDIR)/include -g -O2
AR      := ar
ARFLAGS := rcs

BUILD   := $(CURDIR)/build
OBJ_DIR := $(BUILD)/obj
LIB_DIR := $(BUILD)/lib

SRCS    := src/source.c src/device.c src/io.c src/queue.c \
           src/interrupt.c src/dma.c src/power.c src/utils.c \
           src/refcount.c src/device_stack.c src/io_manager.c \
           src/pnp.c src/driver_registry.c
OBJS    := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(SRCS))
LIB     := $(LIB_DIR)/libnbdrv.a

.PHONY: all clean install test

all: $(LIB)

$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

$(LIB_DIR):
	mkdir -p $(LIB_DIR)

$(OBJ_DIR)/%.o: src/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(LIB): $(OBJS) | $(LIB_DIR)
	$(AR) $(ARFLAGS) $@ $(OBJS)
	@echo "Built: $@"

install: $(LIB)
	cp $(LIB) $(ROOT)/tools/
	@echo "Installed: $(ROOT)/tools/libnbdrv.a"

clean:
	rm -rf $(BUILD)

test: $(LIB)
	$(CC) $(CFLAGS) -I$(CURDIR)/include tests/test_nbdrv.c -L$(LIB_DIR) -lnbdrv -o $(BUILD)/test_nbdrv
	$(BUILD)/test_nbdrv
