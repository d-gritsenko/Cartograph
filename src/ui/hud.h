#ifndef HOI_HUD_H
#define HOI_HUD_H

#include "db/db.h"
#include "ui/map_render.h"
#include <stdbool.h>

typedef enum {
    HUD_DRAWER_NONE = 0,
    HUD_DRAWER_DIPLOMACY,
    HUD_DRAWER_PRODUCTION,
    HUD_DRAWER_ARMY,
    HUD_DRAWER_EVENTS
} HudDrawerTab;

typedef struct {
    bool paused;
    int speed; /* 1..5 */
    MapMode map_mode;
    HudDrawerTab active_drawer;

    int selected_unit_ids[64];
    int selected_unit_count;

    int diplo_scroll;
    int army_scroll;

    char status_msg[96];
    float status_timer;

    /* Read-only data loaded for player drawers */
    DbDiplomacy diplomacy[32];
    int diplomacy_count;
    DbProductionLine production[32];
    int production_count;
} HudState;

void hud_init(HudState *hud);
bool hud_wants_mouse(const HudState *hud, Vector2 mouse_pos, int screen_w, int screen_h,
                     int selected_province_id);
void hud_select_province_units(HudState *hud, const WorldSnapshot *world, int province_id);
bool hud_update_and_draw(HudState *hud,
                         HoIDB *db,
                         const WorldSnapshot *world,
                         int hovered_province_id,
                         int *selected_province_id,
                         Camera2D *camera);

#endif
