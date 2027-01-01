CC      := gcc
CFLAGS  := -std=c11 -Wall -Wextra -O2 -Isrc
SQLITE_LIBS := -lsqlite3
RAYLIB_CFLAGS := $(shell pkg-config --cflags raylib 2>/dev/null || echo "-I/usr/local/include")
RAYLIB_LIBS   := $(shell pkg-config --libs raylib 2>/dev/null || echo "-L/usr/local/lib -lraylib -lGL -lm -lpthread -ldl -lrt -lX11")

BUILD_DIR := build
DB_OBJS   := $(BUILD_DIR)/db.o $(BUILD_DIR)/naval.o
ENG_OBJS  := $(BUILD_DIR)/engine.o
UI_OBJS   := $(BUILD_DIR)/saves.o $(BUILD_DIR)/i18n.o $(BUILD_DIR)/icons.o $(BUILD_DIR)/map_render.o $(BUILD_DIR)/navy_panel.o $(BUILD_DIR)/menu.o $(BUILD_DIR)/hud.o $(BUILD_DIR)/app.o $(BUILD_DIR)/main.o
APP_BIN   := $(BUILD_DIR)/cartograph
TEST_DB   := $(BUILD_DIR)/test_db
TEST_MAP  := $(BUILD_DIR)/test_map
TEST_ENG  := $(BUILD_DIR)/test_engine
TEST_NAVY := $(BUILD_DIR)/test_navy
TEST_PORTS := $(BUILD_DIR)/test_ports

.PHONY: all test run clean

all: $(APP_BIN) $(TEST_DB) $(TEST_MAP) $(TEST_ENG) $(TEST_NAVY) $(TEST_PORTS)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/db.o: src/db/db.c src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/naval.o: src/db/naval.c src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/navy_panel.o: src/ui/navy_panel.c src/ui/navy_panel.h src/ui/formation_strip.h src/ui/hud.h src/ui/map_render.h src/engine/engine.h src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/engine.o: src/engine/engine.c src/engine/engine.h src/engine/naval_routes.h src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/saves.o: src/ui/saves.c src/ui/saves.h src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/i18n.o: src/ui/i18n.c src/ui/i18n.h src/ui/saves.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/icons.o: src/ui/icons.c src/ui/icons.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/map_render.o: src/ui/map_render.c src/ui/map_render.h src/ui/i18n.h src/engine/naval_routes.h src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/menu.o: src/ui/menu.c src/ui/menu.h src/ui/saves.h src/ui/i18n.h src/ui/icons.h src/ui/map_render.h src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/hud.o: src/ui/hud.c src/ui/navy_panel.h src/ui/formation_strip.h src/ui/hud.h src/ui/i18n.h src/ui/icons.h src/ui/map_render.h src/engine/engine.h src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/app.o: src/ui/app.c src/ui/navy_panel.h src/ui/app.h src/ui/menu.h src/ui/saves.h src/ui/i18n.h src/ui/hud.h src/ui/map_render.h src/engine/engine.h src/db/db.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -c $< -o $@

$(BUILD_DIR)/main.o: src/main.c src/ui/app.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -c $< -o $@

$(APP_BIN): $(DB_OBJS) $(ENG_OBJS) $(UI_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $^ -o $@ $(SQLITE_LIBS) $(RAYLIB_LIBS)

$(TEST_DB): tests/test_db.c $(DB_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $^ -o $@ $(SQLITE_LIBS)

$(TEST_MAP): tests/test_map.c $(DB_OBJS) $(ENG_OBJS) $(BUILD_DIR)/saves.o $(BUILD_DIR)/i18n.o $(BUILD_DIR)/map_render.o $(BUILD_DIR)/navy_panel.o | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) $^ -o $@ $(SQLITE_LIBS) $(RAYLIB_LIBS)

$(TEST_ENG): tests/test_engine.c $(DB_OBJS) $(ENG_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $^ -o $@ $(SQLITE_LIBS)

$(TEST_NAVY): tests/test_navy.c $(DB_OBJS) $(ENG_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $^ -o $@ $(SQLITE_LIBS) -lm

$(TEST_PORTS): tests/test_ports.c $(DB_OBJS) $(ENG_OBJS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $^ -o $@ $(SQLITE_LIBS) -lm

run: $(APP_BIN)
	./$(APP_BIN)

test: $(TEST_DB) $(TEST_MAP) $(TEST_ENG) $(TEST_NAVY) $(TEST_PORTS)
	./$(TEST_DB)
	./$(TEST_MAP)
	./$(TEST_ENG)
	./$(TEST_NAVY)
	./$(TEST_PORTS)

clean:
	rm -rf $(BUILD_DIR)
