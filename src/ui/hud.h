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
    HUD_DRAWER_RESOURCES,
    HUD_DRAWER_CONSTRUCTION
} HudDrawerTab;

typedef enum {
    ESC_TAB_REGIONS = 0,
    ESC_TAB_POWERS,
    ESC_TAB_EVENTS
} EscalationTab;

#define HUD_MAX_TOASTS 5

typedef struct {
    char event_type[24];
    char text[256];
    float timer;
} HudToast;

typedef struct {
    bool paused;
    int speed; /* 1..5 */
    MapMode map_mode;
    HudDrawerTab active_drawer;

    bool escalation_open;
    EscalationTab escalation_tab;
    int escalation_scroll;

    bool at_war;
    bool war_open;
    int war_scroll;

    int selected_unit_ids[64];
    int selected_unit_count;

    int diplo_scroll;
    int army_scroll;
    int army_subtab;          /* 0 = Divisions, 1 = Training Queue, 2 = Templates */
    int training_scroll;
    int construction_scroll;
    int selected_template_id;

    char status_msg[96];
    float status_timer;

    int last_seen_event_id;
    bool modal_active;
    char modal_title[48];
    char modal_body[256];
    char modal_date[32];
    HudToast toasts[HUD_MAX_TOASTS];

    bool return_to_menu;
    bool save_requested;
    bool quit_requested;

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
void hud_sync_events(HudState *hud, const WorldSnapshot *world, bool initial_load);
bool hud_update_and_draw(HudState *hud,
                         HoIDB *db,
                         const WorldSnapshot *world,
                         int hovered_province_id,
                         int *selected_province_id,
                         Camera2D *camera);

#endif
