CC      := gcc
CFLAGS  := -std=c11 -Wall -Wextra -O2 -Isrc
LDFLAGS := -lsqlite3

BUILD_DIR := build
DB_SRCS   := src/db/db.c
DB_OBJS   := $(BUILD_DIR)/db.o
TEST_BIN  := $(BUILD_DIR)/test_db

.PHONY: all test clean

all: $(TEST_BIN)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/db.o: src/db/db.c src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TEST_BIN): tests/test_db.c $(DB_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -rf $(BUILD_DIR)
