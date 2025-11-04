# Compiler and flags
CC := gcc
CFLAGS := -std=c11 -Wall -Wextra -O2 -g -pthread \
          -Iinclude \
          -I../trap-based-user-context/include \
          -I../idt_patcher/include \
          -I../syscall_table_patcher/include

CFLAGS:=$(CFLAGS) -DCACHE_LINE_SIZE=$(shell getconf LEVEL1_DCACHE_LINESIZE) -DN_CPU=$(shell grep -c ^processor /proc/cpuinfo)

# Target program
#TARGET := ipi-module-test
TARGET := simple-ipi-test

# Source files
#SRCS := ipi-module-test.c
SRCS := simple-ipi-test.c
OBJS := $(SRCS:.c=.o)

# Default target
all: $(TARGET)

# Link step
$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

# Compile step
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Clean build files
clean:
	rm -f $(TARGET) $(OBJS)

# Phony targets
.PHONY: all clean
