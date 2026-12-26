#ifndef HOI_MENU_H
#define HOI_MENU_H

#include "ui/map_render.h"
#include "ui/saves.h"

typedef enum {
    MENU_TITLE = 0,
    MENU_GAME_HUB,
    MENU_NATION_SELECT
} MenuScreen;

typedef enum {
    MENU_ACTION_NONE = 0,
    MENU_ACTION_QUIT,
    MENU_ACTION_LOAD_SAVE,
    MENU_ACTION_NEW_GAME
} MenuAction;

typedef struct {
    MenuScreen screen;
    SaveEntry saves[SAVES_MAX_COUNT];
    int save_count;
    int save_scroll;

    DbNation preview_nations[MAP_MAX_NATIONS];
    DbNationEconomy preview_econs[MAP_MAX_NATIONS];
    int preview_nation_count;
    int selected_nation_id;

    WorldSnapshot bg_world;
    MapGeometry bg_geo;
    bool bg_loaded;

    char err_msg[128];
} MenuState;

int menu_init(MenuState *menu);
void menu_refresh_saves(MenuState *menu);
MenuAction menu_update_and_draw(MenuState *menu,
                                char *out_save_path,
                                size_t path_sz,
                                int *out_nation_id,
                                char *out_nation_tag,
                                size_t tag_sz);

#endif
