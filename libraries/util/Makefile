ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
CC ?= gcc
AR ?= ar
SRC_DIR := $(ROOT)/libraries/util/src
INC_DIR := $(ROOT)/libraries/util/include
BUILD_DIR := $(ROOT)/libraries/util/build
OBJ_DIR := $(BUILD_DIR)/obj
LIB_DIR := $(BUILD_DIR)/lib
TARGET := $(LIB_DIR)/libutil.a
SOURCES := $(wildcard $(SRC_DIR)/*.c)
OBJECTS := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/%.o,$(SOURCES))
CFLAGS := -std=c17 -Wall -Wextra -Wpedantic -O2 -MMD -MP -I$(INC_DIR)
.PHONY: all dirs clean rebuild list test
all: $(TARGET)
dirs:
	mkdir -p $(OBJ_DIR) $(LIB_DIR)
$(TARGET): $(OBJECTS) | dirs
	$(AR) rcs $@ $(OBJECTS)
$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
-include $(OBJECTS:.o=.d)
list:
	@printf '%s\n' '$(SOURCES)' '$(TARGET)'
test: all
	@echo "libutil.a build check passed"
clean:
	rm -rf $(BUILD_DIR)
rebuild: clean all
