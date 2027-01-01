#ifndef HOI_HUD_H
#define HOI_HUD_H

#include "db/db.h"
#include "ui/map_render.h"
#include <stdbool.h>

typedef enum {
    HUD_DRAWER_NONE = 0,
    HUD_DRAWER_DECISIONS,
    HUD_DRAWER_MARKET,
    HUD_DRAWER_DIPLOMACY,
    HUD_DRAWER_PRODUCTION,
    HUD_DRAWER_ARMY,
    HUD_DRAWER_NAVY,
    HUD_DRAWER_AIR,
    HUD_DRAWER_RESOURCES,
    HUD_DRAWER_CONSTRUCTION,
    HUD_DRAWER_RESEARCH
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
    int speed;
    MapMode map_mode;
    MapSeaZone selected_sea_zone;
    MapSeaZone selected_fleet_zone;
    int selected_fleet_movement_id;
    int selected_fleet_port_id;
    int selected_ship_ids[MAP_MAX_NAVAL_SHIPS];
    int selected_ship_count;
    int selected_task_force_id;
    int naval_ship_scroll;
    int naval_force_scroll;
    int naval_force_count;
    bool admiral_popup;
    bool naval_panel_opening;
    bool sea_selection_changed;
    int selected_naval_battle_id;
    char map_tooltip[256];
    HudDrawerTab active_drawer;

    bool escalation_open;
    EscalationTab escalation_tab;
    int escalation_scroll;

    bool at_war;
    bool war_open;
    int war_scroll;

    int selected_unit_ids[64];
    int selected_unit_count;
    int frontline_pick_army_id;

    int diplo_scroll;
    int market_scroll;
    int market_resource;
    int army_scroll;
    int army_subtab;
    int training_scroll;
    int construction_scroll;
    char active_build_type[16];
    int selected_template_id;

    char status_msg[256];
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
    bool observer_mode;
    bool capitulation_prompted;

    DbDiplomacy diplomacy[32];
    int diplomacy_count;
    DbProductionLine production[32];
    int production_count;
} HudState;

void hud_init(HudState *hud);
bool hud_wants_mouse(const HudState *hud, Vector2 mouse_pos, int screen_w, int screen_h,
                     int selected_province_id);
void hud_select_province_units(HudState *hud, const WorldSnapshot *world, int province_id);
void hud_set_army_frontline(int army_id, int target_nation_id);
void hud_step_army_autoplans(HoIDB *db, int nation_id, HudState *hud);
void hud_sync_events(HudState *hud, const WorldSnapshot *world, bool initial_load);
bool hud_update_and_draw(HudState *hud,
                         HoIDB *db,
                         const WorldSnapshot *world,
                         int hovered_province_id,
                         int *selected_province_id,
                         Camera2D *camera);

#endif
