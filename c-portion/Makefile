CC = gcc
CFLAGS = -Wall -Wextra -g -Iinclude -MMD -MP

SRC_DIR = src
BUILD_DIR = build
TARGET = cbench

SRCS = $(wildcard $(SRC_DIR)/*.c)
OBJS = $(patsubst $(SRC_DIR)/%.c, $(BUILD_DIR)/%.o, $(SRCS))
DEPS = $(OBJS:.o=.d)

all: $(TARGET)

optimized:
	$(MAKE) BUILD_DIR="$(BUILD_DIR)/optimized" TARGET="$(BUILD_DIR)/optimized/cbench" CFLAGS="$(CFLAGS) -O3" all

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c Makefile | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR):
	mkdir -p $@

-include $(DEPS)

clean:
	rm -rf $(BUILD_DIR) $(TARGET)

.PHONY: all clean optimized
