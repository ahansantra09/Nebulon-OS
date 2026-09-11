CC      ?= gcc
AR      ?= ar
CFLAGS  := -Wall -Wextra -O2 -std=c11 -Iinclude

SRCDIR  := src
OBJDIR  := build/obj
LIBDIR  := build/lib

TARGET  := $(LIBDIR)/libnebulon_util.a

SRCS    := $(wildcard $(SRCDIR)/*.c)
OBJS    := $(patsubst $(SRCDIR)/%.c,$(OBJDIR)/%.o,$(SRCS))

.PHONY: all clean rebuild

all: $(TARGET)

$(TARGET): $(OBJS) | $(LIBDIR)
	$(AR) rcs $@ $^

$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR):
	mkdir -p $(OBJDIR)

$(LIBDIR):
	mkdir -p $(LIBDIR)

clean:
	rm -rf build

rebuild: clean all
