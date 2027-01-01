#include "ui/formation_strip.h"
#include "ui/navy_panel.h"
#include "ui/hud.h"

#include "engine/engine.h"
#include "ui/i18n.h"
#include "ui/icons.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define HUD_TOP_H      (ui_s(52))
#define HUD_SUB_H      (ui_s(30))
#define HUD_BAR_TOTAL  (HUD_TOP_H + HUD_SUB_H)
#define INSP_W         (ui_s(414))
#define INSP_H         (ui_s(336))
#define DRAWER_W       (ui_s(446))
#define ESC_W          (ui_s(420))
#define ESC_H          (ui_s(400))

static const Color COL_BG_DARK    = {20, 23, 28, 242};
static const Color COL_BG_PANEL   = {26, 30, 37, 244};
static const Color COL_BG_PILL    = {30, 35, 43, 255};
static const Color COL_BG_CARD    = {31, 36, 44, 246};
static const Color COL_BG_BTN     = {36, 42, 51, 255};
static const Color COL_BG_BTN_HOV = {48, 56, 68, 255};
static const Color COL_BG_BTN_ACT = {64, 78, 98, 255};
static const Color COL_BORDER     = {52, 60, 72, 255};
static const Color COL_TEXT       = {216, 222, 233, 255};
static const Color COL_TEXT_DIM   = {140, 150, 165, 255};
static const Color COL_ACCENT     = {229, 192, 123, 255};
static const Color COL_GREEN      = {132, 178, 124, 255};
static const Color COL_RED        = {198, 92, 92, 255};
static const Color COL_ORANGE     = {214, 138, 72, 255};
static const Color COL_BLUE       = {110, 164, 212, 255};

static bool g_modal_block = false;
static char g_tooltip_text[256] = {0};

#define HUD_MAX_ARMIES 16
#define HUD_MAX_COMMANDERS 16
#define HUD_MAX_FRONTLINES 32

static const char *const ARMY_PALETTE[8] = {
    "#D4A843", "#5B9BD5", "#70AD47", "#C55A5A",
    "#9B72CF", "#E07B39", "#4FA6A6", "#B0B8C4"
};

static DbArmy g_armies[HUD_MAX_ARMIES];
static int g_army_count = 0;
static DbCommander g_commanders[HUD_MAX_COMMANDERS];
static int g_commander_count = 0;
static ArmyFrontline g_army_frontlines[HUD_MAX_FRONTLINES];
static int g_army_autoplan[HUD_MAX_FRONTLINES];
static int g_army_frontline_count = 0;

static void sync_army_frontline_after_assign(HoIDB *db, int nation_id, int army_id, HudState *hud) {
    sqlite3 *raw = db ? db_raw_handle(db) : NULL;
    if (raw && hud->selected_unit_count > 0) {
        sqlite3_stmt *s_clr = NULL;
        if (sqlite3_prepare_v2(raw,
                "UPDATE units SET target_province_id = NULL, move_progress = 0.0 WHERE id = ?1 AND nation_id = ?2;",
                -1, &s_clr, NULL) == SQLITE_OK) {
            for (int i = 0; i < hud->selected_unit_count; i++) {
                db_clear_unit_waypoints(raw, hud->selected_unit_ids[i]);
                sqlite3_reset(s_clr);
                sqlite3_bind_int(s_clr, 1, hud->selected_unit_ids[i]);
                sqlite3_bind_int(s_clr, 2, nation_id);
                sqlite3_step(s_clr);
            }
            sqlite3_finalize(s_clr);
        }
    }
    for (int fi = 0; fi < g_army_frontline_count; fi++) {
        if (g_army_frontlines[fi].army_id == army_id &&
            g_army_frontlines[fi].target_nation_id > 0) {
            if (g_army_autoplan[fi]) {
                engine_advance_army_frontline(db, nation_id, army_id,
                                              g_army_frontlines[fi].target_nation_id,
                                              hud->status_msg, sizeof(hud->status_msg));
            } else {
                engine_distribute_army_to_frontline(db, nation_id, army_id,
                                                    g_army_frontlines[fi].target_nation_id,
                                                    hud->status_msg, sizeof(hud->status_msg));
            }
            return;
        }
    }
}
static int g_army_nation_id = 0;
static HoIDB *g_last_db = NULL;
static int g_army_list_scroll = 0;
static int g_cmdr_popup_army_id = 0;
static int g_cmdr_popup_anchor_x = 0;
static int g_cmdr_popup_scroll = 0;

static int find_army_frontline_idx(int army_id) {
    for (int i = 0; i < g_army_frontline_count; i++) {
        if (g_army_frontlines[i].army_id == army_id) {
            return i;
        }
    }
    return -1;
}

static const char *army_color_hex_for_id(int army_id) {
    for (int i = 0; i < g_army_count; i++) {
        if (g_armies[i].id == army_id) {
            return g_armies[i].color_hex;
        }
    }
    return "#D4A843";
}

void hud_set_army_frontline(int army_id, int target_nation_id) {
    if (army_id <= 0) return;
    sqlite3 *raw = g_last_db ? db_raw_handle(g_last_db) : NULL;
    int idx = find_army_frontline_idx(army_id);
    if (target_nation_id <= 0) {
        if (idx >= 0) {
            for (int i = idx; i < g_army_frontline_count - 1; i++) {
                g_army_frontlines[i] = g_army_frontlines[i + 1];
                g_army_autoplan[i] = g_army_autoplan[i + 1];
            }
            g_army_frontline_count--;
            g_army_autoplan[g_army_frontline_count] = 0;
        }
        if (raw) {
            db_delete_army_frontline(raw, army_id);
        }
        return;
    }
    const char *hex = army_color_hex_for_id(army_id);
    if (idx >= 0) {
        if (g_army_frontlines[idx].target_nation_id != target_nation_id) {
            g_army_autoplan[idx] = 0;
        }
        g_army_frontlines[idx].target_nation_id = target_nation_id;
        snprintf(g_army_frontlines[idx].color_hex,
                 sizeof(g_army_frontlines[idx].color_hex), "%s", hex);
        if (raw && g_army_nation_id > 0) {
            db_upsert_army_frontline(raw, g_army_nation_id, army_id,
                                     target_nation_id, g_army_autoplan[idx]);
        }
        return;
    }
    if (g_army_frontline_count < HUD_MAX_FRONTLINES) {
        ArmyFrontline *fl = &g_army_frontlines[g_army_frontline_count];
        g_army_autoplan[g_army_frontline_count] = 0;
        g_army_frontline_count++;
        fl->army_id = army_id;
        fl->target_nation_id = target_nation_id;
        snprintf(fl->color_hex, sizeof(fl->color_hex), "%s", hex);
        if (raw && g_army_nation_id > 0) {
            db_upsert_army_frontline(raw, g_army_nation_id, army_id,
                                     target_nation_id, 0);
        }
    }
}

void hud_step_army_autoplans(HoIDB *db, int nation_id, HudState *hud) {
    if (!db || nation_id <= 0) return;
    g_last_db = db;
    sqlite3 *raw = db_raw_handle(db);
    for (int i = 0; i < g_army_frontline_count; i++) {
        if (!g_army_autoplan[i]) continue;
        char msg[96] = {0};
        int res = engine_advance_army_frontline(
            db, nation_id,
            g_army_frontlines[i].army_id,
            g_army_frontlines[i].target_nation_id,
            msg, (int)sizeof(msg));
        if (res == -1) {
            g_army_autoplan[i] = 0;
            if (raw) {
                db_upsert_army_frontline(raw, nation_id,
                                         g_army_frontlines[i].army_id,
                                         g_army_frontlines[i].target_nation_id, 0);
            }
            if (hud && msg[0] != '\0') {
                snprintf(hud->status_msg, sizeof(hud->status_msg), "%s", msg);
                hud->status_timer = 2.5f;
            }
        }
    }
}

static void refresh_army_cache(HoIDB *db, int nation_id) {
    g_army_count = 0;
    g_commander_count = 0;
    g_last_db = db;
    if (g_army_nation_id != nation_id) {
        g_cmdr_popup_army_id = 0;
        g_cmdr_popup_scroll = 0;
        g_army_frontline_count = 0;
        memset(g_army_autoplan, 0, sizeof(g_army_autoplan));
    }
    g_army_nation_id = nation_id;
    if (!db || nation_id <= 0) return;
    sqlite3 *raw = db_raw_handle(db);
    if (!raw) return;
    db_load_armies(raw, nation_id, g_armies, HUD_MAX_ARMIES, &g_army_count);
    db_load_commanders(raw, nation_id, g_commanders, HUD_MAX_COMMANDERS, &g_commander_count);
    DbArmyFrontline rows[HUD_MAX_FRONTLINES];
    int row_count = 0;
    if (db_load_army_frontlines(raw, nation_id, rows, HUD_MAX_FRONTLINES, &row_count) == 0) {
        g_army_frontline_count = 0;
        memset(g_army_autoplan, 0, sizeof(g_army_autoplan));
        for (int i = 0; i < row_count && g_army_frontline_count < HUD_MAX_FRONTLINES; i++) {
            ArmyFrontline *fl = &g_army_frontlines[g_army_frontline_count];
            fl->army_id = rows[i].army_id;
            fl->target_nation_id = rows[i].target_nation_id;
            const char *hex = army_color_hex_for_id(rows[i].army_id);
            snprintf(fl->color_hex, sizeof(fl->color_hex), "%s", hex);
            g_army_autoplan[g_army_frontline_count] = rows[i].autoplan ? 1 : 0;
            g_army_frontline_count++;
        }
    } else {
        for (int i = 0; i < g_army_frontline_count; i++) {
            const char *hex = army_color_hex_for_id(g_army_frontlines[i].army_id);
            snprintf(g_army_frontlines[i].color_hex,
                     sizeof(g_army_frontlines[i].color_hex), "%s", hex);
        }
    }
}

static const char *commander_short_name(const char *full_name) {
    if (!full_name || full_name[0] == '\0') return "GEN";
    const char *last_space = strrchr(full_name, ' ');
    if (last_space && last_space[1] != '\0') {
        return last_space + 1;
    }
    return full_name;
}

static const char *commander_trait_label(const DbCommander *cmdr) {
    if (!cmdr) return "";
    const char *n = cmdr->name;
    if (strstr(n, "Guderian"))    return i18n_t("Panzer Leader", "Танковый ас");
    if (strstr(n, "Rommel"))      return i18n_t("Ghost Division", "Дивизия-призрак");
    if (strstr(n, "Manstein"))    return i18n_t("Sickle Cut", "Серповидный удар");
    if (strstr(n, "Zhukov"))      return i18n_t("Marshal of Victory", "Маршал Победы");
    if (strstr(n, "Rokossovsky")) return i18n_t("Deep Battle", "Глубокий бой");
    if (strstr(n, "Timoshenko"))  return i18n_t("Mass Assault", "Массированный штурм");
    if (strstr(n, "de Gaulle") || strstr(n, "Gaulle"))
        return i18n_t("Armored Visionary", "Теоретик брони");
    if (strstr(n, "Gamelin"))     return i18n_t("Methodical", "Методичный штаб");
    if (strstr(n, "Montgomery"))  return i18n_t("Set-Piece Master", "Мастер методичной войны");
    if (strstr(n, "Wavell"))      return i18n_t("Desert Tactician", "Тактик пустыни");
    if (strstr(n, "Badoglio"))    return i18n_t("Old Guard", "Старая гвардия");
    if (strstr(n, "Graziani"))    return i18n_t("Colonial Veteran", "Колониальный ветеран");
    if (strstr(n, "Anders"))      return i18n_t("Cavalry Spirit", "Кавалерийский дух");
    if (strstr(n, "Rydz"))        return i18n_t("National Defender", "Защитник рубежей");

    double atk = cmdr->attack_bonus;
    double def = cmdr->defense_bonus;
    double spd = cmdr->speed_bonus;
    double sup = cmdr->supply_bonus;
    double best = atk;
    if (def > best) best = def;
    if (spd > best) best = spd;
    if (sup > best) best = sup;
    if (best <= 0.001) return i18n_t("Staff Officer", "Штабной офицер");
    if (spd >= atk && spd >= def && spd >= sup) return i18n_t("Blitzkrieg", "Блицкриг");
    if (atk >= def && atk >= sup) return i18n_t("Shock Tactician", "Штурмовой тактик");
    if (def >= sup) return i18n_t("Iron Wall", "Железная стена");
    return i18n_t("Quartermaster", "Мастер снабжения");
}

static bool create_new_army_with_selection(HudState *hud, HoIDB *db,
                                           int nation_id, bool assign_selected) {
    if (!db || nation_id <= 0) return false;
    sqlite3 *raw = db_raw_handle(db);
    if (!raw) return false;

    int next_num = 1;
    for (int num = 1; num <= HUD_MAX_ARMIES + 1; num++) {
        char cand[64];
        snprintf(cand, sizeof(cand), "%s %d", i18n_t("Army", "Армия"), num);
        bool used = false;
        for (int a = 0; a < g_army_count; a++) {
            if (strcmp(g_armies[a].name, cand) == 0) {
                used = true;
                break;
            }
        }
        if (!used) {
            next_num = num;
            break;
        }
    }
    char aname[64];
    snprintf(aname, sizeof(aname), "%s %d", i18n_t("Army", "Армия"), next_num);
    const char *acol = ARMY_PALETTE[(next_num - 1) % 8];
    int new_id = 0;
    if (db_create_army(raw, nation_id, aname, acol, &new_id) != 0) {
        return false;
    }
    int assigned = 0;
    if (assign_selected && hud->selected_unit_count > 0 && new_id > 0) {
        if (db_assign_units_to_army(raw, nation_id,
                                    hud->selected_unit_ids, hud->selected_unit_count,
                                    new_id) == 0) {
            assigned = hud->selected_unit_count;
        }
    }
    refresh_army_cache(db, nation_id);
    if (assigned > 0) {
        snprintf(hud->status_msg, sizeof(hud->status_msg),
                 i18n_t("Created %s (%d div.)", "Создана %s (%d див.)"),
                 aname, assigned);
    } else {
        snprintf(hud->status_msg, sizeof(hud->status_msg),
                 i18n_t("Created %s", "Создана %s"), aname);
    }
    hud->status_timer = 2.5f;
    return true;
}

static void select_army_units(HudState *hud, const WorldSnapshot *world, int army_id) {
    hud->selected_unit_count = 0;
    if (!world || army_id <= 0) return;
    for (int i = 0; i < world->unit_count && hud->selected_unit_count < 64; i++) {
        if (world->units[i].nation_id == world->player_nation.id &&
            world->units[i].army_id == army_id) {
            hud->selected_unit_ids[hud->selected_unit_count++] = world->units[i].id;
        }
    }
}

static Color army_color_for_id(int army_id) {
    for (int i = 0; i < g_army_count; i++) {
        if (g_armies[i].id == army_id) {
            return map_parse_hex_color(g_armies[i].color_hex);
        }
    }
    return COL_ACCENT;
}

static bool army_has_all_units_selected(const HudState *hud, const WorldSnapshot *world, int army_id) {
    int total = 0;
    int sel = 0;
    for (int i = 0; i < world->unit_count; i++) {
        if (world->units[i].nation_id == world->player_nation.id &&
            world->units[i].army_id == army_id) {
            total++;
            for (int k = 0; k < hud->selected_unit_count; k++) {
                if (hud->selected_unit_ids[k] == world->units[i].id) {
                    sel++;
                    break;
                }
            }
        }
    }
    return total > 0 && sel == total;
}

static Rectangle army_strip_rect(const HudState *hud, int screen_w, int screen_h,
                                 int selected_province_id) {
    int min_x=selected_province_id>0 ? ui_s(12)+INSP_W+ui_s(12) : ui_s(12);
    return formation_strip_bounds(g_army_count,hud && hud->selected_unit_count>0,min_x,screen_w,screen_h);
}

static Rectangle commander_popup_rect(const HudState *hud, int screen_w, int screen_h,
                                      int selected_province_id) {
    if (g_cmdr_popup_army_id <= 0) {
        return (Rectangle){0.0f, 0.0f, 0.0f, 0.0f};
    }
    Rectangle bar = army_strip_rect(hud, screen_w, screen_h, selected_province_id);
    if (bar.width <= 0.0f || bar.height <= 0.0f) {
        return (Rectangle){0.0f, 0.0f, 0.0f, 0.0f};
    }
    int w = ui_s(348);
    int hdr_h = ui_s(26);
    int none_h = ui_s(26);
    int row_h = ui_s(38);
    int pad = ui_s(6);
    int desired_h = hdr_h + none_h + g_commander_count * row_h + pad * 2 + ui_s(4);
    int max_h = (int)bar.y - HUD_BAR_TOTAL - ui_s(14);
    int cap_h = ui_s(340);
    if (max_h > cap_h) max_h = cap_h;
    if (max_h < ui_s(120)) max_h = ui_s(120);
    int h = desired_h > max_h ? max_h : desired_h;

    int x = g_cmdr_popup_anchor_x;
    if (x + w > screen_w - ui_s(12)) x = screen_w - w - ui_s(12);
    if (x < ui_s(12)) x = ui_s(12);
    int y = (int)bar.y - h - ui_s(6);
    if (y < HUD_BAR_TOTAL + ui_s(6)) y = HUD_BAR_TOTAL + ui_s(6);
    return (Rectangle){(float)x, (float)y, (float)w, (float)h};
}

static bool ui_button(Rectangle r, const char *label, bool active) {
    Vector2 m = GetMousePosition();
    bool hovered = !g_modal_block && CheckCollisionPointRec(m, r);
    Color bg = active ? COL_BG_BTN_ACT : (hovered ? COL_BG_BTN_HOV : COL_BG_BTN);
    Color border = active ? COL_ACCENT : COL_BORDER;

    DrawRectangleRec(r, bg);
    DrawRectangleLinesEx(r, 1.0f, border);

    int fs = r.height <= (float)ui_s(18) ? 10 : 12;
    int tw = ui_measure_text(label, fs);
    int tx = (int)(r.x + (r.width - (float)tw) * 0.5f);
    int ty = (int)(r.y + (r.height - (float)ui_s(fs < 11 ? 11 : fs)) * 0.5f);
    ui_draw_text(label, tx, ty, fs, active ? COL_ACCENT : COL_TEXT);

    return hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static void draw_stat_pill_colored(int *px, int y, HudIconType icon, const char *value,
                                   const char *tooltip, int min_w, Color val_col, Color border_col) {
    int fs = 12;
    int vw = ui_measure_text(value, fs);
    int isz = ui_s(16);
    int h = ui_s(28);
    int w = ui_s(25) + vw + ui_s(9);
    int mw = ui_s(min_w);
    if (w < mw) w = mw;

    Rectangle r = {(float)(*px), (float)y, (float)w, (float)h};
    Vector2 m = GetMousePosition();
    bool hov = !g_modal_block && CheckCollisionPointRec(m, r);

    DrawRectangleRec(r, hov ? COL_BG_BTN_HOV : COL_BG_PILL);
    DrawRectangleLinesEx(r, 1.0f, hov ? COL_ACCENT : border_col);
    draw_hud_icon(icon, r.x + (float)ui_s(5), r.y + (float)(h - isz) * 0.5f, (float)isz);
    ui_draw_text(value, (int)r.x + ui_s(25), (int)r.y + (h - ui_s(fs)) / 2, fs, val_col);

    if (hov && tooltip) {
        snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s", tooltip);
    }
    *px += w + ui_s(6);
}

static void draw_stat_pill(int *px, int y, HudIconType icon, const char *value,
                           const char *tooltip, int min_w) {
    draw_stat_pill_colored(px, y, icon, value, tooltip, min_w, COL_TEXT, COL_BORDER);
}

static Rectangle inspector_rect(int screen_h) {
    return (Rectangle){(float)ui_s(12), (float)(screen_h - INSP_H - ui_s(12)), (float)INSP_W, (float)INSP_H};
}

static Rectangle drawer_rect(int screen_h) {
    float max_h = (float)(screen_h - HUD_BAR_TOTAL - ui_s(24));
    float h = max_h < (float)ui_s(460) ? max_h : (float)ui_s(460);
    return (Rectangle){(float)ui_s(12), (float)(HUD_BAR_TOTAL + ui_s(10)), (float)DRAWER_W, h};
}

static Rectangle escalation_rect(int screen_w, int screen_h) {
    float max_h = (float)(screen_h - HUD_BAR_TOTAL - ui_s(30));
    float h = max_h < (float)ESC_H ? max_h : (float)ESC_H;
    return (Rectangle){(float)(screen_w - ESC_W - ui_s(12)), (float)(HUD_BAR_TOTAL + ui_s(8)), (float)ESC_W, h};
}

static int g_active_alert_count = 0;

static Rectangle alert_slot_rect(int slot_idx) {
    int sz = ui_s(42);
    int step = ui_s(48);
    int bx = ui_s(12) + DRAWER_W + ui_s(14);
    int by = HUD_BAR_TOTAL + ui_s(10);
    return (Rectangle){(float)(bx + slot_idx * step), (float)by, (float)sz, (float)sz};
}

static Rectangle war_popup_rect(int screen_w, int screen_h) {
    float max_w = (float)(screen_w - ui_s(40));
    float max_h = (float)(screen_h - HUD_BAR_TOTAL - ui_s(56));
    float w = max_w < (float)ui_s(820) ? max_w : (float)ui_s(820);
    float h = max_h < (float)ui_s(420) ? max_h : (float)ui_s(420);
    float x = ((float)screen_w - w) * 0.5f;
    float y = ((float)screen_h - h) * 0.5f;
    float min_y = (float)(HUD_BAR_TOTAL + ui_s(18));
    if (y < min_y) y = min_y;
    return (Rectangle){x, y, w, h};
}

void hud_init(HudState *hud) {
    memset(hud, 0, sizeof(*hud));
    hud->paused = true;
    hud->speed = 2;
    hud->map_mode = MAP_MODE_POLITICAL;
    hud->selected_sea_zone = MAP_SEA_NONE;
    hud->selected_fleet_zone = MAP_SEA_NONE;
    hud->active_drawer = HUD_DRAWER_NONE;
    hud->escalation_open = false;
    hud->escalation_tab = ESC_TAB_REGIONS;
    hud->frontline_pick_army_id = 0;
    hud->observer_mode = false;
    hud->capitulation_prompted = false;
    g_cmdr_popup_army_id = 0;
    g_cmdr_popup_scroll = 0;
    g_army_nation_id = 0;
    g_last_db = NULL;
    g_army_frontline_count = 0;
    memset(g_army_autoplan, 0, sizeof(g_army_autoplan));
}

void hud_select_province_units(HudState *hud, const WorldSnapshot *world, int province_id) {
    hud->selected_unit_count = 0;
    if (!world || province_id <= 0) {
        return;
    }
    for (int i = 0; i < world->unit_count && hud->selected_unit_count < 64; i++) {
        if (world->units[i].province_id == province_id &&
            world->units[i].nation_id == world->player_nation.id) {
            hud->selected_unit_ids[hud->selected_unit_count++] = world->units[i].id;
        }
    }
}

static bool is_unit_selected(const HudState *hud, int unit_id) {
    for (int i = 0; i < hud->selected_unit_count; i++) {
        if (hud->selected_unit_ids[i] == unit_id) {
            return true;
        }
    }
    return false;
}

static Rectangle map_modes_rect(int screen_w, int screen_h) {
    int sz = ui_s(38);
    int gap = ui_s(6);
    int total_h = sz * 6 + gap * 5;
    int x = screen_w - sz - ui_s(12);
    int y = screen_h - ui_s(36) - total_h;
    return (Rectangle){(float)x, (float)y, (float)sz, (float)total_h};
}

bool hud_wants_mouse(const HudState *hud, Vector2 mouse_pos, int screen_w, int screen_h,
                     int selected_province_id) {
    if (hud->modal_active) return true;
    if (navy_panel_wants_mouse(hud,mouse_pos,screen_w,screen_h)) return true;
    if (CheckCollisionPointRec(mouse_pos, (Rectangle){0.0f, 0.0f, (float)screen_w, (float)HUD_BAR_TOTAL})) {
        return true;
    }
    if (CheckCollisionPointRec(mouse_pos, map_modes_rect(screen_w, screen_h))) {
        return true;
    }
    if (hud->escalation_open &&
        CheckCollisionPointRec(mouse_pos, escalation_rect(screen_w, screen_h))) {
        return true;
    }
    int alert_cnt = g_active_alert_count;
    if (hud->at_war && alert_cnt < 1) alert_cnt = 1;
    if (alert_cnt > 0) {
        Rectangle first = alert_slot_rect(0);
        int sz = ui_s(42);
        int step = ui_s(48);
        Rectangle strip = {first.x, first.y,
                           (float)((alert_cnt - 1) * step + sz), first.height};
        if (CheckCollisionPointRec(mouse_pos, strip)) {
            return true;
        }
    }
    if (hud->at_war && hud->war_open &&
        CheckCollisionPointRec(mouse_pos, war_popup_rect(screen_w, screen_h))) {
        return true;
    }
    if (hud->active_drawer != HUD_DRAWER_NONE &&
        CheckCollisionPointRec(mouse_pos, drawer_rect(screen_h))) {
        return true;
    }
    if (selected_province_id > 0 &&
        CheckCollisionPointRec(mouse_pos, inspector_rect(screen_h))) {
        return true;
    }
    if (!navy_view_active(hud) &&
        (g_army_count > 0 || hud->selected_unit_count > 0) &&
        CheckCollisionPointRec(mouse_pos, army_strip_rect(hud, screen_w, screen_h, selected_province_id))) {
        return true;
    }
    if (!navy_view_active(hud) && g_cmdr_popup_army_id > 0 &&
        CheckCollisionPointRec(mouse_pos, commander_popup_rect(hud, screen_w, screen_h, selected_province_id))) {
        return true;
    }
    return false;
}

static void format_manpower(int mp, char *buf, size_t sz) {
    if (mp >= 1000000) snprintf(buf, sz, "%.2fM", (double)mp / 1000000.0);
    else if (mp >= 1000) snprintf(buf, sz, "%.1fK", (double)mp / 1000.0);
    else snprintf(buf, sz, "%d", mp);
}

static void format_losses(int mp, char *buf, size_t sz) {
    if (mp >= 1000000) snprintf(buf, sz, "%.2fM", (double)mp / 1000000.0);
    else if (mp >= 1000) snprintf(buf, sz, "%.1fK", (double)mp / 1000.0);
    else snprintf(buf, sz, "%d", mp);
}

static const char *short_tpl_tag(const char *name) {
    if (strstr(name, "Panzer"))    return i18n_t("ARM", "ТНК");
    if (strstr(name, "Motorized")) return i18n_t("MOT", "МОТ");
    if (strstr(name, "Mountain"))  return i18n_t("MTN", "ГОР");
    if (strstr(name, "Garrison"))  return i18n_t("GAR", "ГАР");
    return i18n_t("INF", "ПЕХ");
}

static int count_controlled_provinces(const WorldSnapshot *world, int nation_id) {
    int count = 0;
    for (int i = 0; i < world->province_count; i++) {
        if (world->provinces[i].controller_id == nation_id) count++;
    }
    return count;
}

static Color escalation_color(double level) {
    if (level >= 70.0) return COL_RED;
    if (level >= 45.0) return COL_ORANGE;
    if (level >= 20.0) return COL_ACCENT;
    return COL_BLUE;
}

static void draw_top_bars(HudState *hud, const WorldSnapshot *world, int screen_w) {
    DrawRectangle(0, 0, screen_w, HUD_TOP_H, COL_BG_DARK);
    DrawLine(0, HUD_TOP_H - 1, screen_w, HUD_TOP_H - 1, COL_BORDER);

    Color nation_col = map_parse_hex_color(world->player_nation.color_hex);
    DrawRectangle(ui_s(10), ui_s(10), ui_s(8), ui_s(32), nation_col);
    DrawRectangleLines(ui_s(10), ui_s(10), ui_s(8), ui_s(32), COL_BORDER);

    char title_buf[128];
    snprintf(title_buf, sizeof(title_buf), "[%s] %s",
             world->player_nation.tag,
             i18n_nation_name(world->player_nation.tag, world->player_nation.name));
    ui_draw_text(title_buf, ui_s(26), ui_s(9), 14, COL_TEXT);

    char sub_buf[160];
    if (world->player_nation.leader_name[0] != '\0') {
        snprintf(sub_buf, sizeof(sub_buf), "%s • %s",
                 i18n_ideology(world->player_nation.ideology),
                 world->player_nation.leader_name);
    } else {
        snprintf(sub_buf, sizeof(sub_buf), "%s",
                 i18n_ideology(world->player_nation.ideology));
    }
    ui_draw_text(sub_buf, ui_s(26), ui_s(29), 11, COL_TEXT_DIM);

    int title_w = ui_measure_text(title_buf, 14);
    int sub_w = ui_measure_text(sub_buf, 11);
    int hdr_w = title_w > sub_w ? title_w : sub_w;
    Rectangle hdr_rect = {(float)ui_s(8), (float)ui_s(6), (float)(hdr_w + ui_s(26)), (float)ui_s(40)};
    bool hdr_hov = !g_modal_block && CheckCollisionPointRec(GetMousePosition(), hdr_rect);
    bool hdr_active = (hud->active_drawer == HUD_DRAWER_DIPLOMACY);
    if (hdr_hov || hdr_active) {
        DrawRectangleRec(hdr_rect, hdr_active ? (Color){44, 52, 66, 220} : (Color){36, 42, 54, 180});
        DrawRectangleLinesEx(hdr_rect, 1.0f, hdr_active ? COL_ACCENT : COL_BORDER);
        DrawRectangle(ui_s(10), ui_s(10), ui_s(8), ui_s(32), nation_col);
        DrawRectangleLines(ui_s(10), ui_s(10), ui_s(8), ui_s(32), COL_BORDER);
        ui_draw_text(title_buf, ui_s(26), ui_s(9), 14, COL_TEXT);
        ui_draw_text(sub_buf, ui_s(26), ui_s(29), 11, COL_TEXT_DIM);
    }
    if (hdr_hov) {
        if (world->player_nation.leader_name[0] != '\0' && world->player_nation.leader_title[0] != '\0') {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s — %s  |  %s",
                     world->player_nation.leader_title,
                     world->player_nation.leader_name,
                     i18n_t("Leader & Diplomacy", "Правитель и дипломатия"));
        } else {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                     i18n_t("Leader & Diplomacy", "Правитель и дипломатия"));
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            hud->active_drawer = hdr_active ? HUD_DRAWER_NONE : HUD_DRAWER_DIPLOMACY;
        }
    }

    int px = ui_s(26) + hdr_w + ui_s(20);
    if (px < ui_s(260)) px = ui_s(260);
    char buf[32];

    snprintf(buf, sizeof(buf), "%.0f", world->player_nation.political_power);
    draw_stat_pill(&px, ui_s(12), ICON_PP, buf,
                   i18n_t("Political Power (+1/day): Diplomacy, Factories, Recruitment",
                          "Полит. власть (+1/день): дипломатия, заводы, наём"), 64);

    double stab = world->player_nation.stability;
    Color stab_col = stab >= 70.0 ? COL_BLUE : (stab >= 45.0 ? COL_TEXT : (stab >= 25.0 ? COL_ORANGE : COL_RED));
    Color stab_bdr = stab >= 45.0 ? COL_BORDER : stab_col;
    char stab_tip[220];
    snprintf(stab_tip, sizeof(stab_tip),
             i18n_t("Stability: %.0f%% — Popular support for ruling party (war, food, morale)",
                    "Стабильность: %.0f%% — Поддержка правящей партии народом (война, еда, дух)"),
             stab);
    snprintf(buf, sizeof(buf), "%.0f%%", stab);
    draw_stat_pill_colored(&px, ui_s(12), ICON_STABILITY, buf, stab_tip, 62, stab_col, stab_bdr);

    double mor = world->player_nation.morale;
    const char *mor_state = mor >= 75.0 ? i18n_t("Surge", "Подъём")
                          : (mor >= 45.0 ? i18n_t("Stable", "Стабильно")
                          : (mor >= 20.0 ? i18n_t("Shaken", "Надлом")
                                         : i18n_t("Collapse", "Коллапс")));
    const char *mor_fx = mor >= 75.0 ? i18n_t("+15% ORG rec., +10% MIL", "+15% восст. ORG, +10% ВЗ")
                       : (mor >= 45.0 ? i18n_t("No bonuses/penalties", "Базовый режим (без штрафов)")
                       : (mor >= 20.0 ? i18n_t("-10% ORG, -10% CIV/MIL, -30% MP", "-10% ORG, -10% ГЗ/ВЗ, -30% резерв")
                                      : i18n_t("-25% Combat/CIV/MIL, auto-cap risk!", "-25% Бой/ГЗ/ВЗ, риск капитуляции!")));
    Color mor_col = mor >= 75.0 ? COL_GREEN
                  : (mor >= 45.0 ? COL_TEXT
                  : (mor >= 20.0 ? COL_ORANGE : COL_RED));
    Color mor_bdr = (mor >= 45.0 && mor < 75.0) ? COL_BORDER : mor_col;
    char mor_tip[256];
    snprintf(mor_tip, sizeof(mor_tip),
             i18n_t("Morale: %.0f%% [%s] (base %.0f%%) | %s",
                    "Боевой дух: %.0f%% [%s] (база %.0f%%) | %s"),
             mor, mor_state, world->player_nation.resolve_base, mor_fx);
    snprintf(buf, sizeof(buf), "%.0f%%", mor);
    draw_stat_pill_colored(&px, ui_s(12), ICON_MORALE, buf, mor_tip, 62, mor_col, mor_bdr);

    format_manpower(world->player_nation.manpower, buf, sizeof(buf));
    draw_stat_pill(&px, ui_s(12), ICON_MANPOWER, buf,
                   i18n_t("Manpower (+250/day): Reserve for divisions",
                          "Людские резервы (+250/день): нужны для дивизий"), 76);

    snprintf(buf, sizeof(buf), "%d", world->player_econ.factories_civ);
    draw_stat_pill(&px, ui_s(12), ICON_CIV_FACTORY, buf,
                   i18n_t("Civilian Factories: Budget & industry",
                          "Гражданские заводы: бюджет и экономика"), 54);

    snprintf(buf, sizeof(buf), "%d", world->player_econ.factories_mil);
    draw_stat_pill(&px, ui_s(12), ICON_MIL_FACTORY, buf,
                   i18n_t("Military Factories (see Production tab for assigned)",
                          "Военные заводы (занятость — во вкладке Производство)"), 54);

    bool is_fs = IsWindowFullscreen();
    int fs_pad = is_fs ? ui_s(34) : 0;
    int right_x = screen_w - ui_s(296) - fs_pad;
    if (right_x < px + ui_s(6)) right_x = px + ui_s(6);
    if (right_x + ui_s(284) + fs_pad <= screen_w) {
        ui_draw_text(world->game_date, right_x, ui_s(9), 15, hud->paused ? COL_ACCENT : COL_GREEN);
        int seas = engine_get_season(world->game_day);
        Color seas_col = (seas == 0) ? (Color){150, 200, 245, 255}
                       : (seas == 1) ? (Color){140, 198, 130, 255}
                       : (seas == 2) ? (Color){170, 222, 120, 255}
                       : (seas == 3) ? (Color){240, 210, 100, 255}
                       : (seas == 4) ? (Color){230, 180, 100, 255}
                                     : (Color){215, 135, 85, 255};
        const char *st_txt = hud->paused ? i18n_t("PAUSED", "ПАУЗА") : i18n_t("RUNNING", "ИДЁТ");
        ui_draw_text(st_txt, right_x, ui_s(29), 11, hud->paused ? COL_ACCENT : COL_GREEN);
        int st_w = ui_measure_text(st_txt, 11);
        const char *sn_txt = engine_season_name(world->game_day);
        int sn_x = right_x + st_w + ui_s(8);
        int sn_w = ui_measure_text(sn_txt, 11);
        ui_draw_text(sn_txt, sn_x, ui_s(29), 11, seas_col);
        Rectangle sn_r = {(float)sn_x, (float)ui_s(27), (float)sn_w, (float)ui_s(15)};
        if (!g_modal_block && CheckCollisionPointRec(GetMousePosition(), sn_r)) {
            if (seas == 0) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Winter: -20% speed, -15% attack (climate varies by region)",
                                "Зима: -20% скорость, -15% атака (зависит от региона)"));
            } else if (seas == 1) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Early Spring: -15% speed, -5% attack (climate varies by region)",
                                "Ранняя весна: -15% скорость, -5% атака (зависит от региона)"));
            } else if (seas == 2) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Late Spring: -5% speed, no attack penalty",
                                "Поздняя весна: -5% скорость, атака без штрафа"));
            } else if (seas == 3) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Summer: clear weather, no penalties",
                                "Лето: ясная погода, без штрафов"));
            } else if (seas == 4) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Early Autumn: -5% speed, no attack penalty",
                                "Ранняя осень: -5% скорость, атака без штрафа"));
            } else {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Late Autumn: -10% speed, -5% attack (climate varies by region)",
                                "Поздняя осень: -10% скорость, -5% атака (зависит от региона)"));
            }
        }

        float bx = (float)(right_x + ui_s(112));
        if (ui_button((Rectangle){bx, (float)ui_s(13), (float)ui_s(26), (float)ui_s(26)}, "||", hud->paused)) {
            hud->paused = !hud->paused;
        }
        bx += (float)ui_s(30);
        for (int s = 1; s <= 5; s++) {
            char sl[4];
            snprintf(sl, sizeof(sl), "%d", s);
            if (ui_button((Rectangle){bx, (float)ui_s(13), (float)ui_s(24), (float)ui_s(26)}, sl, !hud->paused && hud->speed == s)) {
                hud->speed = s;
                hud->paused = false;
            }
            bx += (float)ui_s(27);
        }
    }
    if (is_fs) {
        Rectangle close_r = {(float)(screen_w - ui_s(34)), (float)ui_s(13), (float)ui_s(26), (float)ui_s(26)};
        Vector2 m = GetMousePosition();
        bool chov = !g_modal_block && CheckCollisionPointRec(m, close_r);
        DrawRectangleRec(close_r, chov ? (Color){168, 48, 48, 255} : COL_BG_BTN);
        DrawRectangleLinesEx(close_r, 1.0f, chov ? COL_ACCENT : COL_RED);
        int cw = ui_measure_text("x", 13);
        ui_draw_text("x", (int)(close_r.x + (close_r.width - (float)cw) * 0.5f),
                     (int)(close_r.y + (close_r.height - (float)ui_s(13)) * 0.5f), 13, COL_TEXT);
        if (chov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                     i18n_t("Quit (F11 to exit fullscreen)",
                            "Выход (F11 — выход из полноэкранного)"));
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                hud->quit_requested = true;
            }
        }
    }

    DrawRectangle(0, HUD_TOP_H, screen_w, HUD_SUB_H, COL_BG_PANEL);
    DrawLine(0, HUD_BAR_TOTAL - 1, screen_w, HUD_BAR_TOTAL - 1, COL_BORDER);

    struct {
        HudDrawerTab tab;
        const char *en;
        const char *ru;
        int w;
    } tabs[] = {
        {HUD_DRAWER_DECISIONS,    "Decisions",    "Решения",       84},
        {HUD_DRAWER_MARKET,       "Market",       "Рынок",         74},
        {HUD_DRAWER_RESEARCH,     "Research",     "Исследования", 106},
        {HUD_DRAWER_RESOURCES,    "Resources",    "Ресурсы",       88},
        {HUD_DRAWER_CONSTRUCTION, "Construction", "Стройка",       86},
        {HUD_DRAWER_PRODUCTION,   "Production",   "Производство", 112},
        {HUD_DRAWER_ARMY,         "Army",         "Армия",         74},
        {HUD_DRAWER_NAVY,         "Navy",         "Флот",          68},
        {HUD_DRAWER_AIR,          "Air",          "Авиация",       82}
    };
    float tx = (float)ui_s(10);
    for (int i = 0; i < 9; i++) {
        float bw = (float)ui_s(tabs[i].w);
        if (ui_button((Rectangle){tx, (float)(HUD_TOP_H + ui_s(4)), bw, (float)ui_s(22)},
                      i18n_t(tabs[i].en, tabs[i].ru), (tabs[i].tab==HUD_DRAWER_NAVY ? navy_view_active(hud) : hud->active_drawer == tabs[i].tab))) {
            if (tabs[i].tab==HUD_DRAWER_NAVY) {
                bool close=navy_view_active(hud); navy_clear_selection(hud);
                hud->active_drawer=close ? HUD_DRAWER_NONE : HUD_DRAWER_NAVY;
            } else {
                hud->active_drawer=(hud->active_drawer==tabs[i].tab) ? HUD_DRAWER_NONE : tabs[i].tab;
                navy_clear_selection(hud);
            }
        }
        tx += bw + (float)ui_s(6);
    }

    Rectangle esc_btn = {(float)(screen_w - ui_s(122)), (float)(HUD_TOP_H + ui_s(3)), (float)ui_s(112), (float)ui_s(24)};
    Vector2 m = GetMousePosition();
    bool esc_hov = !g_modal_block && CheckCollisionPointRec(m, esc_btn);
    Color esc_col = escalation_color(world->global_escalation);
    DrawRectangleRec(esc_btn, hud->escalation_open ? (Color){70, 36, 36, 255} : (esc_hov ? COL_BG_BTN_HOV : COL_BG_PILL));
    DrawRectangleLinesEx(esc_btn, hud->escalation_open ? 1.5f : 1.0f, hud->escalation_open ? COL_ACCENT : esc_col);
    draw_hud_icon(ICON_ESCALATION, esc_btn.x + (float)ui_s(6), esc_btn.y + (float)ui_s(4), (float)ui_s(16));
    char ebuf[24];
    snprintf(ebuf, sizeof(ebuf), "%s %.0f%%", i18n_t("ESC", "ЭСК"), world->global_escalation);
    ui_draw_text(ebuf, (int)esc_btn.x + ui_s(26), (int)esc_btn.y + (ui_s(24) - ui_s(12)) / 2, 12, esc_col);
    if (esc_hov) {
        snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                 i18n_t("Escalation / Threats & Event Log",
                        "Эскалация / угрозы и журнал событий"));
    }
    if (esc_hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        hud->escalation_open = !hud->escalation_open;
    }

    float sx_btn = esc_btn.x - (float)ui_s(170);
    if (sx_btn > tx + (float)ui_s(8)) {
        if (ui_button((Rectangle){sx_btn, (float)(HUD_TOP_H + ui_s(4)), (float)ui_s(88), (float)ui_s(22)},
                      i18n_t("Save", "Сохранить"), false)) {
            hud->save_requested = true;
        }
        if (ui_button((Rectangle){sx_btn + (float)ui_s(94), (float)(HUD_TOP_H + ui_s(4)), (float)ui_s(68), (float)ui_s(22)},
                      i18n_t("Menu", "Меню"), false)) {
            hud->return_to_menu = true;
        }
    }
}

static void draw_map_mode_icon(MapMode mode, Rectangle r, Color col) {
    float cx = r.x + r.width * 0.5f;
    float cy = r.y + r.height * 0.5f;
    float s = r.width * 0.30f;

    switch (mode) {
        case MAP_MODE_POLITICAL: {
            float pole_x = cx - s * 0.45f;
            DrawLineEx((Vector2){pole_x, cy + s * 0.95f}, (Vector2){pole_x, cy - s * 0.90f}, 2.0f, col);
            DrawRectangle((int)pole_x, (int)(cy - s * 0.85f), (int)(s * 1.15f), (int)(s * 0.78f), col);
            break;
        }
        case MAP_MODE_SUPPLY: {
            Rectangle box = {cx - s * 0.78f, cy - s * 0.65f, s * 1.56f, s * 1.30f};
            DrawRectangleLinesEx(box, 1.8f, col);
            DrawLineEx((Vector2){box.x, cy}, (Vector2){box.x + box.width, cy}, 1.5f, col);
            DrawLineEx((Vector2){cx, box.y}, (Vector2){cx, box.y + box.height}, 1.5f, col);
            break;
        }
        case MAP_MODE_ESCALATION: {
            Vector2 top = {cx, cy - s * 0.85f};
            Vector2 left = {cx - s * 0.90f, cy + s * 0.72f};
            Vector2 right = {cx + s * 0.90f, cy + s * 0.72f};
            DrawTriangleLines(top, left, right, col);
            DrawLineEx((Vector2){cx, cy - s * 0.28f}, (Vector2){cx, cy + s * 0.22f}, 2.0f, col);
            DrawCircle((int)cx, (int)(cy + s * 0.48f), 1.6f, col);
            break;
        }
        case MAP_MODE_RESOURCES: {
            DrawPoly((Vector2){cx, cy}, 4, s * 0.88f, 0.0f, col);
            DrawPoly((Vector2){cx, cy}, 4, s * 0.42f, 0.0f, COL_BG_DARK);
            break;
        }
        case MAP_MODE_NAVY: {
            DrawCircleLines((int)cx, (int)(cy - s * 0.56f), s * 0.20f, col);
            DrawLineEx((Vector2){cx, cy - s * 0.36f}, (Vector2){cx, cy + s * 0.68f}, 1.8f, col);
            DrawLineEx((Vector2){cx - s * 0.44f, cy - s * 0.14f}, (Vector2){cx + s * 0.44f, cy - s * 0.14f}, 1.6f, col);
            DrawLineEx((Vector2){cx - s * 0.58f, cy + s * 0.30f}, (Vector2){cx, cy + s * 0.70f}, 1.8f, col);
            DrawLineEx((Vector2){cx + s * 0.58f, cy + s * 0.30f}, (Vector2){cx, cy + s * 0.70f}, 1.8f, col);
            break;
        }
        case MAP_MODE_AIR: {
            DrawLineEx((Vector2){cx, cy - s * 0.78f}, (Vector2){cx, cy + s * 0.72f}, 2.0f, col);
            DrawLineEx((Vector2){cx - s * 0.80f, cy - s * 0.05f}, (Vector2){cx + s * 0.80f, cy - s * 0.05f}, 2.0f, col);
            DrawLineEx((Vector2){cx - s * 0.38f, cy + s * 0.55f}, (Vector2){cx + s * 0.38f, cy + s * 0.55f}, 1.6f, col);
            break;
        }
    }
}

static void draw_map_mode_rail(HudState *hud, int screen_w, int screen_h) {
    Rectangle rail = map_modes_rect(screen_w, screen_h);
    int sz = ui_s(38);
    int gap = ui_s(6);
    Vector2 m = GetMousePosition();
    MapMode modes[6] = {
        MAP_MODE_POLITICAL,
        MAP_MODE_SUPPLY,
        MAP_MODE_ESCALATION,
        MAP_MODE_RESOURCES,
        MAP_MODE_NAVY,
        MAP_MODE_AIR
    };

    for (int i = 0; i < 6; i++) {
        Rectangle r = {rail.x, rail.y + (float)(i * (sz + gap)), (float)sz, (float)sz};
        bool active = (hud->map_mode == modes[i]);
        bool hov = !g_modal_block && CheckCollisionPointRec(m, r);
        Color bg = active ? COL_BG_BTN_ACT : (hov ? COL_BG_BTN_HOV : COL_BG_PANEL);
        Color border = active ? COL_ACCENT : (hov ? COL_TEXT_DIM : COL_BORDER);
        Color icon_col = active ? COL_ACCENT : (hov ? COL_TEXT : COL_TEXT_DIM);

        DrawRectangleRec(r, bg);
        DrawRectangleLinesEx(r, active ? 1.8f : 1.0f, border);
        draw_map_mode_icon(modes[i], r, icon_col);

        if (hov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s", i18n_map_mode_name(modes[i]));
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                hud->map_mode = modes[i];
            }
        }
    }
}

static int draw_wrapped_text(const char *text, int x, int y, int max_w, int font_sz, Color col) {
    char line[256];
    const char *p = text;
    while (*p) {
        int len = 0;
        int last_space = -1;
        while (p[len] && len < (int)sizeof(line) - 1) {
            line[len] = p[len];
            line[len + 1] = '\0';
            if (p[len] == ' ') last_space = len;
            if (ui_measure_text(line, font_sz) > max_w) break;
            len++;
        }
        if (p[len] == '\0') {
            ui_draw_text(p, x, y, font_sz, col);
            y += ui_s(font_sz + 3);
            break;
        }
        int cut = (last_space > 0) ? last_space : (len > 0 ? len : 1);
        memcpy(line, p, (size_t)cut);
        line[cut] = '\0';
        ui_draw_text(line, x, y, font_sz, col);
        y += ui_s(font_sz + 3);
        p += cut;
        while (*p == ' ') p++;
    }
    return y;
}

static void draw_progress_bar(Rectangle r, double value, double max_val, Color fill) {
    float pct = max_val > 0.0 ? (float)(value / max_val) : 0.0f;
    if (pct < 0.0f) pct = 0.0f;
    if (pct > 1.0f) pct = 1.0f;
    DrawRectangleRec(r, (Color){16, 19, 24, 255});
    DrawRectangle((int)r.x + 1, (int)r.y + 1, (int)((r.width - 2.0f) * pct), (int)r.height - 2, fill);
    DrawRectangleLinesEx(r, 1.0f, COL_BORDER);
}

static void draw_escalation_dropdown(HudState *hud,
                                     const WorldSnapshot *world,
                                     int screen_w,
                                     int screen_h,
                                     int *selected_province_id,
                                     Camera2D *camera) {
    if (!hud->escalation_open) return;

    Rectangle r = escalation_rect(screen_w, screen_h);
    DrawRectangleRec(r, COL_BG_PANEL);
    DrawRectangleLinesEx(r, 1.5f, COL_ACCENT);

    int x = (int)r.x + ui_s(12);
    int y = (int)r.y + ui_s(10);
    int w = (int)r.width - ui_s(24);

    ui_draw_text(i18n_t("ESCALATION / THREATS", "ЭСКАЛАЦИЯ / УГРОЗЫ"), x, y + ui_s(2), 13, COL_ACCENT);
    if (ui_button((Rectangle){(float)(x + w - ui_s(24)), (float)y, (float)ui_s(24), (float)ui_s(20)}, "x", false)) {
        hud->escalation_open = false;
        return;
    }
    y += ui_s(28);
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += ui_s(8);

    float tw = ((float)w - (float)ui_s(12)) / 3.0f;
    if (ui_button((Rectangle){(float)x, (float)y, tw, (float)ui_s(22)},
                  i18n_t("Regions", "Регионы"), hud->escalation_tab == ESC_TAB_REGIONS)) {
        hud->escalation_tab = ESC_TAB_REGIONS;
        hud->escalation_scroll = 0;
    }
    if (ui_button((Rectangle){(float)x + tw + (float)ui_s(6), (float)y, tw, (float)ui_s(22)},
                  i18n_t("Powers", "Державы"), hud->escalation_tab == ESC_TAB_POWERS)) {
        hud->escalation_tab = ESC_TAB_POWERS;
        hud->escalation_scroll = 0;
    }
    if (ui_button((Rectangle){(float)x + (tw + (float)ui_s(6)) * 2.0f, (float)y, tw, (float)ui_s(22)},
                  i18n_t("Events", "События"), hud->escalation_tab == ESC_TAB_EVENTS)) {
        hud->escalation_tab = ESC_TAB_EVENTS;
        hud->escalation_scroll = 0;
    }
    y += ui_s(30);
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += ui_s(10);

    int max_y = (int)(r.y + r.height - (float)ui_s(42));
    Vector2 mouse = GetMousePosition();
    float wheel = (!g_modal_block && CheckCollisionPointRec(mouse, r)) ? GetMouseWheelMove() : 0.0f;

    if (hud->escalation_tab == ESC_TAB_REGIONS) {
        for (int i = 0; i < world->escalation_region_count && y + ui_s(32) <= max_y; i++) {
            const DbEscalationRegion *reg = &world->escalation_regions[i];
            const char *rname = i18n_region_name(reg->code);
            ui_draw_text(rname, x, y + ui_s(2), 12, COL_TEXT);

            Rectangle bar = {(float)(x + ui_s(154)), (float)(y + ui_s(3)), (float)(w - ui_s(194)), (float)ui_s(12)};
            draw_progress_bar(bar, reg->level, 100.0, escalation_color(reg->level));

            char vbuf[16];
            snprintf(vbuf, sizeof(vbuf), "%.0f", reg->level);
            ui_draw_text(vbuf, x + w - ui_s(32), y + ui_s(2), 12, escalation_color(reg->level));
            y += ui_s(34);
        }

        DrawLine(x, max_y + ui_s(4), x + w, max_y + ui_s(4), COL_BORDER);
        bool is_esc_map = (hud->map_mode == MAP_MODE_ESCALATION);
        if (ui_button((Rectangle){(float)x, (float)(max_y + ui_s(10)), (float)w, (float)ui_s(24)},
                      is_esc_map ? i18n_t("• Escalation Map: ON", "• Карта эскалации: ВКЛ")
                                 : i18n_t("• Escalation Map: OFF", "• Карта эскалации: ВЫКЛ"),
                      is_esc_map)) {
            hud->map_mode = is_esc_map ? MAP_MODE_POLITICAL : MAP_MODE_ESCALATION;
        }
    } else if (hud->escalation_tab == ESC_TAB_POWERS) {
        int step_y = ui_s(26);
        if (wheel != 0.0f) hud->escalation_scroll -= (int)wheel * 2;
        int vis = (max_y - y) / (step_y > 1 ? step_y : 1);
        if (vis < 1) vis = 1;
        int max_sc = world->nation_threat_count > vis ? world->nation_threat_count - vis : 0;
        if (hud->escalation_scroll < 0) hud->escalation_scroll = 0;
        if (hud->escalation_scroll > max_sc) hud->escalation_scroll = max_sc;

        for (int i = hud->escalation_scroll; i < world->nation_threat_count && y + step_y - 2 <= max_y; i++) {
            const DbNationThreat *nt = &world->nation_threats[i];
            Rectangle row = {(float)(x - 3), (float)(y - 1), (float)(w + 6), (float)ui_s(22)};
            bool hov = !g_modal_block && CheckCollisionPointRec(mouse, row);
            if (hov) DrawRectangleRec(row, (Color){44, 52, 62, 185});

            Color sw = map_parse_hex_color(nt->color_hex);
            DrawRectangle(x, y + ui_s(4), ui_s(6), ui_s(12), sw);
            ui_draw_text(i18n_nation_short(nt->tag), x + ui_s(12), y + ui_s(4), 11, COL_TEXT);

            Rectangle bar = {(float)(x + ui_s(110)), (float)(y + ui_s(4)), (float)(w - ui_s(202)), (float)ui_s(12)};
            draw_progress_bar(bar, nt->threat_level, 100.0, escalation_color(nt->threat_level));

            char vbuf[32];
            snprintf(vbuf, sizeof(vbuf), "%3.0f (%+.0f)", nt->threat_level, nt->threat_delta);
            ui_draw_text(vbuf, x + w - ui_s(88), y + ui_s(4), 11, escalation_color(nt->threat_level));

            if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                const DbNation *n = world_find_nation(world, nt->nation_id);
                if (n) {
                    const DbProvince *cap = world_find_province(world, n->capital_province_id);
                    if (cap && camera) {
                        camera->target = (Vector2){(float)cap->center_x, (float)cap->center_y};
                        *selected_province_id = cap->id;
                    }
                }
            }
            y += step_y;
        }
        DrawLine(x, max_y + ui_s(4), x + w, max_y + ui_s(4), COL_BORDER);
        ui_draw_text(i18n_t("• Click nation to focus camera", "• Клик — фокус на страну"),
                     x, max_y + ui_s(14), 11, COL_TEXT_DIM);
    } else if (hud->escalation_tab == ESC_TAB_EVENTS) {
        if (wheel != 0.0f) hud->escalation_scroll -= (int)wheel * 2;
        int filtered[256];
        int fcnt = 0;
        for (int i = 0; i < world->event_count && fcnt < 256; i++) {
            const DbEvent *e = &world->events[i];
            if (strcmp(e->event_type, "BUILD") == 0 ||
                strcmp(e->event_type, "CONSTRUCTION") == 0 ||
                strcmp(e->event_type, "FACTORY") == 0 ||
                strcmp(e->event_type, "INFRA") == 0 ||
                strcmp(e->event_type, "RAIL") == 0 ||
                strcmp(e->event_type, "HUB") == 0) {
                continue;
            }
            if (strcmp(e->event_type, "RESEARCH") == 0 || strcmp(e->event_type, "DECISION") == 0) {
                if (world->player_nation.tag[0] == '\0' ||
                    strstr(e->description, world->player_nation.tag) == NULL) {
                    continue;
                }
            }
            filtered[fcnt++] = i;
        }
        int vis = 8;
        int max_sc = fcnt > vis ? fcnt - vis : 0;
        if (hud->escalation_scroll < 0) hud->escalation_scroll = 0;
        if (hud->escalation_scroll > max_sc) hud->escalation_scroll = max_sc;

        for (int fi = hud->escalation_scroll; fi < fcnt && y + ui_s(32) <= max_y; fi++) {
            const DbEvent *e = &world->events[filtered[fi]];
            char hdr[64];
            snprintf(hdr, sizeof(hdr), "%s %d [%s]",
                     i18n_t("Day", "День"), e->game_day, i18n_event_type(e->event_type));
            Color ec = COL_ACCENT;
            if (strcmp(e->event_type, "CAPITULATION") == 0 || strcmp(e->event_type, "WAR") == 0) ec = COL_RED;
            else if (strcmp(e->event_type, "ALLIANCE") == 0) ec = COL_BLUE;
            else if (strcmp(e->event_type, "CAPTURE") == 0) ec = COL_GREEN;

            ui_draw_text(hdr, x, y, 11, ec);
            y += ui_s(14);
            char desc_loc[256];
            i18n_format_event_desc(e->description, desc_loc, (int)sizeof(desc_loc));
            y = draw_wrapped_text(desc_loc, x, y, w, 11, COL_TEXT);
            y += ui_s(6);
        }
        DrawLine(x, max_y + ui_s(4), x + w, max_y + ui_s(4), COL_BORDER);
        ui_draw_text(i18n_t("• Scroll for full chronicle", "• Колесо мыши — прокрутка журнала"),
                     x, max_y + ui_s(14), 11, COL_TEXT_DIM);
    }
}

static bool draw_province_inspector(HudState *hud, HoIDB *db, const WorldSnapshot *world,
                                    int province_id, int screen_h) {
    const DbProvince *prov = world_find_province(world, province_id);
    if (!prov) return false;
    bool dirty = false;
    const DbNation *owner = world_find_nation(world, prov->owner_id);
    const DbNation *ctrl = world_find_nation(world, prov->controller_id);

    Rectangle r = inspector_rect(screen_h);
    DrawRectangleRec(r, COL_BG_PANEL);
    DrawRectangleLinesEx(r, 1.0f, COL_BORDER);

    int x = (int)r.x + ui_s(12);
    int y = (int)r.y + ui_s(10);
    int w = (int)r.width - ui_s(24);

    ui_draw_text(i18n_province_name(prov->name), x, y, 16, COL_ACCENT);
    const char *ter = i18n_terrain(prov->terrain);
    int tw = ui_measure_text(ter, 11);
    ui_draw_text(ter, x + w - tw, y + ui_s(3), 11, COL_TEXT_DIM);
    y += ui_s(23);

    DrawLine(x, y, x + w, y, COL_BORDER);
    y += ui_s(7);

    Color ctrl_col = ctrl ? map_parse_hex_color(ctrl->color_hex) : COL_TEXT_DIM;
    DrawRectangle(x, y + ui_s(2), ui_s(10), ui_s(10), ctrl_col);
    DrawRectangleLines(x, y + ui_s(2), ui_s(10), ui_s(10), COL_BORDER);

    char ctrl_line[128];
    if (prov->owner_id == prov->controller_id) {
        snprintf(ctrl_line, sizeof(ctrl_line), "%s: [%s] %s",
                 i18n_t("Controller", "Контроль"),
                 ctrl ? ctrl->tag : "?",
                 ctrl ? i18n_nation_name(ctrl->tag, ctrl->name) : "?");
    } else {
        snprintf(ctrl_line, sizeof(ctrl_line), "%s: [%s] (%s: %s)",
                 i18n_t("Occupied", "Оккуп."),
                 ctrl ? ctrl->tag : "?",
                 i18n_t("Owner", "Владелец"),
                 owner ? owner->tag : "?");
    }
    ui_draw_text(ctrl_line, x + ui_s(16), y, 12, COL_TEXT);
    y += ui_s(18);

    if (prov->controller_id == world->player_nation.id) {
        const DbProvinceSupply *ps = world_find_supply(world, prov->id);
        if (!ps || ps->hops < 0 || ps->ratio <= 0.001) {
            ui_draw_text(i18n_t("Supply: CUT OFF (Encircled)", "Снабжение: ОТРЕЗАНО (КОТЁЛ)"),
                         x, y, 11, COL_RED);
            y += ui_s(16);
        } else {
            int spct = (int)(ps->ratio * 100.0 + 0.5);
            Color scol = ps->ratio >= 0.85 ? COL_GREEN : (ps->ratio >= 0.50 ? COL_ACCENT : COL_ORANGE);
            char sline[128];
            snprintf(sline, sizeof(sline),
                     i18n_t("Supply: %d%% (use %.1f / %.1f)%s",
                            "Снабжение: %d%% (исп. %.1f / %.1f)%s"),
                     spct, ps->demand, ps->capacity,
                     prov->has_supply_hub ? i18n_t("  [HUB]", "  [ЦС]") : "");
            ui_draw_text(sline, x, y, 11, scol);
            y += ui_s(15);

            char rline[128];
            snprintf(rline, sizeof(rline),
                     i18n_t("Rail path: lvl %d • %d hop(s)%s",
                            "Путь ЖД: ур. %d • %d хоп.%s"),
                     ps->path_rail, ps->hops,
                     prov->id == world->player_nation.capital_province_id
                         ? i18n_t(" • Capital", " • Столица")
                         : (prov->has_supply_hub ? i18n_t(" • Supply Hub", " • Центр снабж.") : ""));
            ui_draw_text(rline, x, y, 10, COL_TEXT_DIM);
            y += ui_s(15);
        }
    }

    char vbuf[16];
    int ix = x;
    float isz = (float)ui_s(13);
    draw_hud_icon(ICON_CIV_FACTORY, (float)ix, (float)y, isz);
    snprintf(vbuf, sizeof(vbuf), "%d", prov->factories_civ);
    ui_draw_text(vbuf, ix + ui_s(16), y, 11, COL_TEXT); ix += ui_s(42);

    draw_hud_icon(ICON_MIL_FACTORY, (float)ix, (float)y, isz);
    snprintf(vbuf, sizeof(vbuf), "%d", prov->factories_mil);
    ui_draw_text(vbuf, ix + ui_s(16), y, 11, COL_TEXT); ix += ui_s(42);

    draw_hud_icon(ICON_RAW_MATERIALS, (float)ix, (float)y, isz);
    snprintf(vbuf, sizeof(vbuf), "%d", prov->steel + prov->rubber);
    ui_draw_text(vbuf, ix + ui_s(16), y, 11, COL_TEXT_DIM); ix += ui_s(46);

    draw_hud_icon(ICON_FUEL, (float)ix, (float)y, isz);
    snprintf(vbuf, sizeof(vbuf), "%d", prov->oil);
    ui_draw_text(vbuf, ix + ui_s(16), y, 11, COL_TEXT_DIM); ix += ui_s(40);

    draw_hud_icon(ICON_FOOD, (float)ix, (float)y, isz);
    snprintf(vbuf, sizeof(vbuf), "%d", db_province_food_yield(prov->terrain));
    ui_draw_text(vbuf, ix + ui_s(16), y, 11, COL_TEXT_DIM); ix += ui_s(38);

    draw_hud_icon(ICON_BUDGET, (float)ix, (float)y, isz);
    snprintf(vbuf, sizeof(vbuf), "+%d", db_province_budget_yield(prov->factories_civ, prov->terrain));
    ui_draw_text(vbuf, ix + ui_s(16), y, 11, COL_TEXT_DIM); ix += ui_s(48);

    draw_hud_icon(ICON_INFRA, (float)ix, (float)y, isz);
    snprintf(vbuf, sizeof(vbuf), "%d/5", prov->infrastructure);
    ui_draw_text(vbuf, ix + ui_s(16), y, 11, COL_TEXT);
    y += ui_s(19);

    if (prov->controller_id == world->player_nation.id) {
        float bgap = (float)ui_s(5);
        float bbw = ((float)w - bgap * 4.0f) / 5.0f;
        float bbh = (float)ui_s(18);
        if (ui_button((Rectangle){(float)x, (float)y, bbw, bbh},
                      i18n_t("+CIV", "+ГЗ"), false)) {
            engine_queue_construction(db, world->player_nation.id, prov->id, "CIV",
                                      hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
        if (ui_button((Rectangle){(float)x + (bbw + bgap) * 1.0f, (float)y, bbw, bbh},
                      i18n_t("+MIL", "+ВЗ"), false)) {
            engine_queue_construction(db, world->player_nation.id, prov->id, "MIL",
                                      hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
        if (ui_button((Rectangle){(float)x + (bbw + bgap) * 2.0f, (float)y, bbw, bbh},
                      i18n_t("+INF", "+ИНФ"), false)) {
            engine_queue_construction(db, world->player_nation.id, prov->id, "INFRA",
                                      hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
        if (ui_button((Rectangle){(float)x + (bbw + bgap) * 3.0f, (float)y, bbw, bbh},
                      i18n_t("+RAIL", "+ЖД"), false)) {
            engine_queue_rail_construction(db, world->player_nation.id, prov->id, 0,
                                           hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
        if (ui_button((Rectangle){(float)x + (bbw + bgap) * 4.0f, (float)y, bbw, bbh},
                      i18n_t("+HUB", "+ЦС"), false)) {
            engine_queue_construction(db, world->player_nation.id, prov->id, "HUB",
                                      hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
        y += ui_s(22);
    }

    DrawLine(x, y, x + w, y, COL_BORDER);
    y += ui_s(7);

    int mine_here = 0, sel_here = 0;
    for (int i = 0; i < world->unit_count; i++) {
        if (world->units[i].province_id == prov->id &&
            world->units[i].nation_id == world->player_nation.id) {
            mine_here++;
            if (is_unit_selected(hud, world->units[i].id)) sel_here++;
        }
    }
    char div_hdr[96];
    if (mine_here > 0) {
        snprintf(div_hdr, sizeof(div_hdr),
                 i18n_t("Divisions (%d/%d selected):", "Дивизии (выбрано %d/%d):"),
                 sel_here, mine_here);
    } else {
        snprintf(div_hdr, sizeof(div_hdr), "%s",
                 i18n_t("Divisions:", "Дивизии:"));
    }
    ui_draw_text(div_hdr, x, y, 11, COL_TEXT_DIM);
    if (mine_here > 0) {
        if (ui_button((Rectangle){(float)(x + w - ui_s(110)), (float)(y - ui_s(2)), (float)ui_s(50), (float)ui_s(16)},
                      i18n_t("All", "Все"), false)) {
            hud_select_province_units(hud, world, prov->id);
        }
        if (ui_button((Rectangle){(float)(x + w - ui_s(56)), (float)(y - ui_s(2)), (float)ui_s(56), (float)ui_s(16)},
                      i18n_t("Clear", "Снять"), false)) {
            hud->selected_unit_count = 0;
        }
    }
    y += ui_s(20);

    int intel = world_province_intel(world, prov->id);
    if (intel == 0) {
        ui_draw_text(i18n_t("Fog of War: no intelligence on divisions.",
                            "Туман войны: нет данных о дивизиях."),
                     x, y, 11, COL_TEXT_DIM);
        return dirty;
    }
    if (intel == 1) {
        int enemy_cnt = 0;
        for (int i = 0; i < world->unit_count; i++) {
            if (world->units[i].province_id == prov->id) {
                for (int e = 0; e < world->enemy_count; e++) {
                    if (world->enemy_ids[e] == world->units[i].nation_id) {
                        enemy_cnt++;
                        break;
                    }
                }
            }
        }
        char fbuf[128];
        if (enemy_cnt > 0) {
            snprintf(fbuf, sizeof(fbuf),
                     i18n_t("Border intel: ~%d enemy division(s) (composition hidden)",
                            "Разведка на границе: обнаружено див.: %d (состав скрыт)"),
                     enemy_cnt);
            ui_draw_text(fbuf, x, y, 11, COL_ORANGE);
        } else {
            ui_draw_text(i18n_t("Fog of War: division details hidden.",
                                "Туман войны: состав и численность скрыты."),
                         x, y, 11, COL_TEXT_DIM);
        }
        return dirty;
    }

    int shown = 0;
    Vector2 mouse = GetMousePosition();
    for (int i = 0; i < world->unit_count; i++) {
        const DbUnit *u = &world->units[i];
        if (u->province_id != prov->id) continue;
        if (y + ui_s(18) > (int)(r.y + r.height - (float)ui_s(8))) {
            ui_draw_text("...", x, y, 11, COL_TEXT_DIM);
            break;
        }

        const DbNation *un = world_find_nation(world, u->nation_id);
        bool mine = (u->nation_id == world->player_nation.id);
        bool sel = is_unit_selected(hud, u->id);
        Rectangle row = {(float)(x - ui_s(4)), (float)(y - 1), (float)(w + ui_s(8)), (float)ui_s(16)};
        bool row_hov = !g_modal_block && mine && CheckCollisionPointRec(mouse, row);

        if (sel) {
            DrawRectangleRec(row, (Color){44, 68, 52, 200});
            DrawRectangleLinesEx(row, 1.0f, COL_GREEN);
        } else if (row_hov) {
            DrawRectangleRec(row, (Color){44, 52, 62, 180});
        }
        if (row_hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            int found_idx = -1;
            for (int k = 0; k < hud->selected_unit_count; k++) {
                if (hud->selected_unit_ids[k] == u->id) { found_idx = k; break; }
            }
            if (found_idx >= 0) {
                for (int k = found_idx; k < hud->selected_unit_count - 1; k++) {
                    hud->selected_unit_ids[k] = hud->selected_unit_ids[k + 1];
                }
                hud->selected_unit_count--;
            } else if (hud->selected_unit_count < 64) {
                hud->selected_unit_ids[hud->selected_unit_count++] = u->id;
            }
            sel = (found_idx < 0);
        }

        int text_x = x;
        if (mine) {
            Rectangle cb = {(float)x, (float)(y + ui_s(2)), (float)ui_s(11), (float)ui_s(11)};
            DrawRectangleRec(cb, sel ? COL_GREEN : (Color){22, 26, 32, 255});
            DrawRectangleLinesEx(cb, 1.0f, sel ? COL_GREEN : COL_BORDER);
            text_x = x + ui_s(16);
        }

        const DbProvince *tgt = u->target_province_id > 0
                                    ? world_find_province(world, u->target_province_id)
                                    : NULL;
        int eq_pct = (int)(u->equip_ratio * 100.0 + 0.5);
        char uline[220];
        if (tgt) {
            snprintf(uline, sizeof(uline), "[%s] %s  %.0f/%.0f %d%% → %s",
                     un ? un->tag : "?", i18n_template_name(u->template_name),
                     u->hp, u->org, eq_pct, i18n_province_name(tgt->name));
        } else {
            snprintf(uline, sizeof(uline), "[%s] %s  HP:%.0f O:%.0f %s:%d%%%s",
                     un ? un->tag : "?", i18n_template_name(u->template_name),
                     u->hp, u->org,
                     i18n_t("EQ", "Осн"), eq_pct,
                     u->is_encircled ? i18n_t(" [ENC]", " [КОТЁЛ]") : "");
        }
        Color ucol = u->is_encircled ? COL_RED
                   : (eq_pct < 55 ? COL_ORANGE : (sel ? COL_GREEN : COL_TEXT));
        ui_draw_text(uline, text_x, y + ui_s(1), 10, ucol);
        y += ui_s(18);
        shown++;
    }
    if (shown == 0) ui_draw_text(i18n_t("None", "Нет"), x, y, 11, COL_TEXT_DIM);
    return dirty;
}

static void draw_resource_card(int x, int y, int w, int h,
                               HudIconType icon,
                               const char *title,
                               const char *main_val,
                               const char *detail_line,
                               const char *status_text,
                               Color status_col) {
    Rectangle card = {(float)x, (float)y, (float)w, (float)h};
    DrawRectangleRec(card, COL_BG_CARD);
    DrawRectangleLinesEx(card, 1.0f, COL_BORDER);
    DrawRectangle(x, y, ui_s(4), h, status_col);

    draw_hud_icon(icon, (float)(x + ui_s(14)), (float)(y + ui_s(14)), (float)ui_s(22));
    ui_draw_text(title, x + ui_s(44), y + ui_s(11), 14, COL_TEXT);

    int sw = ui_measure_text(status_text, 11);
    ui_draw_text(status_text, x + w - sw - ui_s(12), y + ui_s(14), 11, status_col);

    ui_draw_text(main_val, x + ui_s(44), y + ui_s(33), 17, COL_ACCENT);
    ui_draw_text(detail_line, x + ui_s(14), y + ui_s(61), 11, COL_TEXT_DIM);
}

static void lookup_diplomacy_for(const HudState *hud, const WorldSnapshot *world,
                                 int other_id, const char **out_rel, int *out_op) {
    *out_rel = "NEUTRAL";
    *out_op = 0;
    for (int i = 0; i < hud->diplomacy_count; i++) {
        const DbDiplomacy *d = &hud->diplomacy[i];
        if ((d->nation_a_id == world->player_nation.id && d->nation_b_id == other_id) ||
            (d->nation_b_id == world->player_nation.id && d->nation_a_id == other_id)) {
            *out_rel = d->relation_type;
            *out_op = d->opinion;
            return;
        }
    }
}

static void draw_naval_report(HudState *hud, const WorldSnapshot *world, int x, int *py, int w) {
    if (hud->selected_naval_battle_id <= 0) return;
    const DbNavalBattle *battle = NULL;
    for (int i = 0; i < world->naval_battle_count; i++) {
        if (world->naval_battles[i].id == hud->selected_naval_battle_id) {
            battle = &world->naval_battles[i]; break;
        }
    }
    if (!battle) { hud->selected_naval_battle_id = 0; return; }
    int y = *py, height = ui_s(116);
    Rectangle card = {(float)x, (float)y, (float)w, (float)height};
    DrawRectangleRec(card, (Color){42, 34, 32, 255});
    DrawRectangleLinesEx(card, 1.0f, COL_ACCENT);
    char line[256];
    snprintf(line, sizeof(line), i18n_t("Recent naval battle — day %d", "Недавний морской бой — день %d"), battle->game_day);
    ui_draw_text(line, x + ui_s(8), y + ui_s(6), 11, COL_ACCENT);
    if (ui_button((Rectangle){(float)(x + w - ui_s(25)), (float)(y + ui_s(3)),
                              (float)ui_s(21), (float)ui_s(18)}, "X", false)) hud->selected_naval_battle_id = 0;
    const int nations[] = {battle->nation_a, battle->nation_b};
    const int dd[] = {battle->a_dd, battle->b_dd}, bb[] = {battle->a_bb, battle->b_bb};
    const int dd_lost[] = {battle->a_dd_lost, battle->b_dd_lost};
    const int bb_lost[] = {battle->a_bb_lost, battle->b_bb_lost};
    for (int row = 0; row < 2; row++) {
        int side = battle->nation_b == world->player_nation.id ? 1 - row : row;
        const DbNation *nation = world_find_nation(world, nations[side]);
        int row_y = y + ui_s(27 + row * 40);
        snprintf(line, sizeof(line), "%s%s", nation ? i18n_nation_short(nation->tag) : "?",
            nations[side] == world->player_nation.id ? i18n_t(" (you)", " (вы)") : "");
        ui_draw_text(line, x + ui_s(8), row_y, 11, COL_TEXT);
        snprintf(line, sizeof(line),
            i18n_t("DD: %d → %d (-%d)  BB: %d → %d (-%d)",
                   "Эсм.: %d → %d (-%d)  Линк.: %d → %d (-%d)"),
            dd[side], dd[side] - dd_lost[side], dd_lost[side],
            bb[side], bb[side] - bb_lost[side], bb_lost[side]);
        ui_draw_text(line, x + ui_s(8), row_y + ui_s(16), 11, COL_TEXT_DIM);
    }
    *py += height + ui_s(8);
}

static bool draw_side_drawer(HudState *hud,
                             HoIDB *db,
                             const WorldSnapshot *world,
                             int screen_h,
                             int *selected_province_id,
                             Camera2D *camera) {
    if (hud->active_drawer == HUD_DRAWER_NONE) return false;
    bool dirty = false;
    Rectangle r = drawer_rect(screen_h);
    DrawRectangleRec(r, COL_BG_PANEL);
    DrawRectangleLinesEx(r, 1.0f, COL_BORDER);

    Vector2 mouse = GetMousePosition();
    float wheel = (!g_modal_block && CheckCollisionPointRec(mouse, r)) ? GetMouseWheelMove() : 0.0f;

    int x = (int)r.x + ui_s(12);
    int y = (int)r.y + ui_s(10);
    int w = (int)r.width - ui_s(24);
    int max_y = (int)(r.y + r.height - (float)ui_s(14));

    const char *title = "";
    switch (hud->active_drawer) {
        case HUD_DRAWER_DECISIONS:
            title = i18n_t("National Decisions", "Политические решения");
            break;
        case HUD_DRAWER_MARKET:
            title = i18n_t("Resource Market & Trade", "Рынок ресурсов и торговля");
            break;
        case HUD_DRAWER_DIPLOMACY:
            title = i18n_t("Leader & Diplomacy", "Правитель и дипломатия");
            break;
        case HUD_DRAWER_PRODUCTION:
            title = i18n_t("Military Production", "Военное производство");
            break;
        case HUD_DRAWER_ARMY:
            title = i18n_t("Army & Division Templates", "Армия и шаблоны дивизий");
            break;
        case HUD_DRAWER_NAVY:
            title = i18n_t("Navy & Dockyards", "Флот и верфи");
            break;
        case HUD_DRAWER_AIR:
            title = i18n_t("Aviation & Airfields", "Авиация и аэродромы");
            break;
        case HUD_DRAWER_RESOURCES:
            title = i18n_t("National Resources", "Ресурсы державы");
            break;
        case HUD_DRAWER_CONSTRUCTION:
            title = i18n_t("Construction Queue (0 PP, 0 Resources)",
                           "Очередь строительства (0 ПВ, без ресурсов)");
            break;
        case HUD_DRAWER_RESEARCH:
            title = i18n_t("Research Branches", "Ветки исследований");
            break;
        default: break;
    }
    ui_draw_text(title, x, y, 12, COL_ACCENT);
    y += ui_s(22);
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += ui_s(10);

    if (hud->active_drawer == HUD_DRAWER_DECISIONS) {
        sqlite3 *raw = db_raw_handle(db);
        static int g_dec_scroll = 0;
        static int g_dec_content_h = 0;
        int dec_clip_top = y;
        int dec_view_h = max_y - y;
        if (dec_view_h < ui_s(80)) dec_view_h = ui_s(80);
        int dec_max_sc = g_dec_content_h > dec_view_h ? g_dec_content_h - dec_view_h : 0;
        if (wheel != 0.0f) g_dec_scroll -= (int)(wheel * (float)ui_s(36));
        if (g_dec_scroll < 0) g_dec_scroll = 0;
        if (g_dec_scroll > dec_max_sc) g_dec_scroll = dec_max_sc;
        int dec_start_y = y - g_dec_scroll;
        y = dec_start_y;
        bool dec_old_modal = g_modal_block;
        Rectangle dec_clip_rec = {(float)x, (float)dec_clip_top, (float)w, (float)dec_view_h};
        if (!CheckCollisionPointRec(GetMousePosition(), dec_clip_rec)) g_modal_block = true;
        BeginScissorMode(x - ui_s(2), dec_clip_top, w + ui_s(4), dec_view_h);
        bool active = (raw && db_get_nation_decision_active(raw, world->player_nation.id, "CIVILIAN_RATION") != 0);
        bool can_afford = (world->player_nation.political_power >= 50.0);

        char hdr[128];
        snprintf(hdr, sizeof(hdr),
                 i18n_t("Political Power: %.0f  |  Stability: %.0f%%",
                        "Полит. власть: %.0f  |  Стабильность: %.0f%%"),
                 world->player_nation.political_power,
                 world->player_nation.stability);
        ui_draw_text(hdr, x, y, 11, COL_TEXT_DIM);
        y += ui_s(20);

        ui_draw_text(i18n_t("Conscription Law (75 PP)", "Закон о призыве (75 ПВ)"), x, y, 11, COL_ACCENT);
        y += ui_s(17);
        static const char *const c_codes[4] = {"VOLUNTEER", "LIMITED", "EXTENDED", "ALL_ADULTS"};
        static const char *const c_en[4] = {"Volunteer", "Limited", "Extended", "All Adults"};
        static const char *const c_ru[4] = {"Добров.", "Огранич.", "Расшир.", "Всеобщий"};
        static const char *const c_tip_en[4] = {
            "+150 mp/d | +5% build",
            "+250 mp/d | No penalties",
            "+450 mp/d | +10% train | -5% build (War or Auth.)",
            "+800 mp/d | +20% train | -15% build | -5% stab (War, morale >= 35%)"
        };
        static const char *const c_tip_ru[4] = {
            "+150 рез./д | +5% стройка",
            "+250 рез./д | Без штрафов",
            "+450 рез./д | +10% обуч. | -5% стройка (Война/Авт.)",
            "+800 рез./д | +20% обуч. | -15% стройка | -5% стаб. (Война, дух >= 35%)"
        };
        float lw4 = ((float)w - (float)ui_s(12)) / 4.0f;
        Vector2 dm = GetMousePosition();
        for (int li = 0; li < 4; li++) {
            Rectangle lb = {(float)x + (lw4 + (float)ui_s(4)) * (float)li, (float)y, lw4, (float)ui_s(22)};
            bool is_cur = (strcmp(world->player_nation.conscription_law, c_codes[li]) == 0);
            if (ui_button(lb, i18n_t(c_en[li], c_ru[li]), is_cur) && !is_cur) {
                engine_set_conscription_law(db, world->player_nation.id, c_codes[li],
                                            hud->status_msg, (int)sizeof(hud->status_msg));
                hud->status_timer = 3.0f;
                dirty = true;
            }
            if (!g_modal_block && CheckCollisionPointRec(dm, lb)) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s", i18n_t(c_tip_en[li], c_tip_ru[li]));
            }
        }
        y += ui_s(28);

        ui_draw_text(i18n_t("Economy Law (75 PP)", "Закон экономики (75 ПВ)"), x, y, 11, COL_ACCENT);
        y += ui_s(17);
        static const char *const e_codes[4] = {"CIVILIAN", "EARLY_MOB", "WAR_ECON", "TOTAL_MOB"};
        static const char *const e_en[4] = {"Civilian", "Early Mob.", "War Econ.", "Total Mob."};
        static const char *const e_ru[4] = {"Гражд.", "Ранняя м.", "Военная", "Тотальная"};
        static const char *const e_tip_en[4] = {
            "+10% CIV build | -10% MIL output",
            "+5% CIV build | 0% MIL (War or ESC >= 15%)",
            "+15% MIL build & output (War or Auth.)",
            "+25% MIL build & output | -25% mp | -10% stab (War)"
        };
        static const char *const e_tip_ru[4] = {
            "+10% стройка ГЗ | -10% выпуск ВЗ",
            "+5% стройка ГЗ | 0% ВЗ (Война/ЭСК >= 15%)",
            "+15% стройка и выпуск ВЗ (Война/Авт.)",
            "+25% стройка и выпуск ВЗ | -25% рез. | -10% стаб. (Война)"
        };
        for (int li = 0; li < 4; li++) {
            Rectangle lb = {(float)x + (lw4 + (float)ui_s(4)) * (float)li, (float)y, lw4, (float)ui_s(22)};
            bool is_cur = (strcmp(world->player_nation.economy_law, e_codes[li]) == 0);
            if (ui_button(lb, i18n_t(e_en[li], e_ru[li]), is_cur) && !is_cur) {
                engine_set_economy_law(db, world->player_nation.id, e_codes[li],
                                       hud->status_msg, (int)sizeof(hud->status_msg));
                hud->status_timer = 3.0f;
                dirty = true;
            }
            if (!g_modal_block && CheckCollisionPointRec(dm, lb)) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s", i18n_t(e_tip_en[li], e_tip_ru[li]));
            }
        }
        y += ui_s(28);
        DrawLine(x, y, x + w, y, COL_BORDER);
        y += ui_s(8);

        int ch = ui_s(76);
        Rectangle card = {(float)x, (float)y, (float)w, (float)ch};
        DrawRectangleRec(card, COL_BG_CARD);
        DrawRectangleLinesEx(card, 1.0f, active ? COL_GREEN : COL_BORDER);
        DrawRectangle(x, y, ui_s(4), ch, active ? COL_GREEN : COL_ACCENT);

        ui_draw_text(i18n_t("Civilian Rationing", "Голодомор гражданских"),
                     x + ui_s(12), y + ui_s(10), 12, COL_TEXT);
        ui_draw_text(i18n_t("-10% stability | -35% civilian food use",
                            "-10% стабильность | -35% расход еды гражданскими"),
                     x + ui_s(12), y + ui_s(30), 10, COL_TEXT_DIM);
        ui_draw_text(i18n_t("Cost: 50 PP", "Цена: 50 ПВ"),
                     x + ui_s(12), y + ui_s(50), 10,
                     active ? COL_TEXT_DIM : (can_afford ? COL_ACCENT : COL_RED));

        Rectangle act_r = {(float)(x + w - ui_s(122)), (float)(y + ui_s(25)),
                           (float)ui_s(112), (float)ui_s(26)};
        if (active) {
            int days_left = raw ? db_get_nation_decision_days_left(raw, world->player_nation.id, "CIVILIAN_RATION") : 0;
            char lbl[64];
            snprintf(lbl, sizeof(lbl), i18n_t("Active (%dd)", "Активно (%d дн.)"), days_left);
            int lw = ui_measure_text(lbl, 11);
            if ((float)(lw + ui_s(14)) > act_r.width) {
                act_r.width = (float)(lw + ui_s(14));
                act_r.x = (float)(x + w - ui_s(10)) - act_r.width;
            }
            DrawRectangleRec(act_r, (Color){38, 62, 42, 255});
            DrawRectangleLinesEx(act_r, 1.0f, COL_GREEN);
            ui_draw_text(lbl, (int)(act_r.x + (act_r.width - (float)lw) * 0.5f),
                         (int)(act_r.y + (act_r.height - (float)ui_s(11)) * 0.5f),
                         11, COL_GREEN);
        } else {
            if (ui_button(act_r, i18n_t("Enact", "Принять"), false)) {
                engine_enact_decision(db, world->player_nation.id, "CIVILIAN_RATION",
                                      hud->status_msg, (int)sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
        }
        y += ch + ui_s(10);

        if (strcmp(world->player_nation.tag, "SOV") == 0) {
            ui_draw_text(i18n_t("Agitprop (USSR)", "Агитпроп (СССР)"), x, y, 12, COL_ACCENT);
            y += ui_s(20);
            static const struct {
                const char *code;
                const char *name_en;
                const char *name_ru;
                const char *desc_en;
                const char *desc_ru;
                int cost;
            } sov_decs[4] = {
                {"AGIT_MOTHERLAND", "Motherland Calls!", "Родина-мать зовёт!",
                 "+20% morale, +10% stability (120d)", "+20% дух, +10% стабильность (120 дн.)", 40},
                {"AGIT_NOT_A_STEP", "Not One Step Back!", "Ни шагу назад!",
                 "+35% division defense (90d)", "+35% защита дивизий (90 дн.)", 50},
                {"AGIT_ALL_FOR_FRONT", "All for the Front!", "Всё для фронта!",
                 "+15% factory & construction output (120d)", "+15% пром. и стройка (120 дн.)", 45},
                {"AGIT_STAKHANOV", "Stakhanovite Movement", "Стахановское движение",
                 "+10% stability, +5% morale (120d)", "+10% стабильность, +5% дух (120 дн.)", 35}
            };
            for (int di = 0; di < 4; di++) {
                bool d_act = (raw && db_get_nation_decision_active(raw, world->player_nation.id, sov_decs[di].code) != 0);
                bool d_aff = (world->player_nation.political_power >= (double)sov_decs[di].cost);
                Rectangle dc = {(float)x, (float)y, (float)w, (float)ch};
                DrawRectangleRec(dc, COL_BG_CARD);
                DrawRectangleLinesEx(dc, 1.0f, d_act ? COL_GREEN : COL_BORDER);
                DrawRectangle(x, y, ui_s(4), ch, d_act ? COL_GREEN : COL_RED);
                ui_draw_text(i18n_t(sov_decs[di].name_en, sov_decs[di].name_ru),
                             x + ui_s(12), y + ui_s(10), 12, COL_TEXT);
                ui_draw_text(i18n_t(sov_decs[di].desc_en, sov_decs[di].desc_ru),
                             x + ui_s(12), y + ui_s(30), 10, COL_TEXT_DIM);
                char cbuf[48];
                snprintf(cbuf, sizeof(cbuf), i18n_t("Cost: %d PP", "Цена: %d ПВ"), sov_decs[di].cost);
                ui_draw_text(cbuf, x + ui_s(12), y + ui_s(50), 10,
                             d_act ? COL_TEXT_DIM : (d_aff ? COL_ACCENT : COL_RED));
                Rectangle db_r = {(float)(x + w - ui_s(122)), (float)(y + ui_s(25)),
                                  (float)ui_s(112), (float)ui_s(26)};
                if (d_act) {
                    int dl = raw ? db_get_nation_decision_days_left(raw, world->player_nation.id, sov_decs[di].code) : 0;
                    char dlbl[64];
                    snprintf(dlbl, sizeof(dlbl), i18n_t("Active (%dd)", "Активно (%d дн.)"), dl);
                    DrawRectangleRec(db_r, (Color){38, 62, 42, 255});
                    DrawRectangleLinesEx(db_r, 1.0f, COL_GREEN);
                    int dlw = ui_measure_text(dlbl, 11);
                    ui_draw_text(dlbl, (int)(db_r.x + (db_r.width - (float)dlw) * 0.5f),
                                 (int)(db_r.y + (db_r.height - (float)ui_s(11)) * 0.5f), 11, COL_GREEN);
                } else {
                    if (ui_button(db_r, i18n_t("Enact", "Принять"), false)) {
                        engine_enact_decision(db, world->player_nation.id, sov_decs[di].code,
                                              hud->status_msg, (int)sizeof(hud->status_msg));
                        hud->status_timer = 2.5f;
                        dirty = true;
                    }
                }
                y += ch + ui_s(8);
            }
        }
        g_dec_content_h = y - dec_start_y;
        EndScissorMode();
        g_modal_block = dec_old_modal;
    } else if (hud->active_drawer == HUD_DRAWER_MARKET) {
        sqlite3 *raw = db_raw_handle(db);
        static int g_mkt_day = -1;
        static int g_mkt_nid = -1;
        static DbTradeContract contracts[64];
        static int contract_count = 0;
        static DbTradeEmbargo embargoes[64];
        static int embargo_count = 0;
        if (raw && (g_mkt_day != world->game_day || g_mkt_nid != world->player_nation.id || dirty)) {
            contract_count = 0;
            embargo_count = 0;
            db_load_trade_contracts(raw, contracts, 64, &contract_count);
            db_load_embargoes(raw, embargoes, 64, &embargo_count);
            g_mkt_day = world->game_day;
            g_mkt_nid = world->player_nation.id;
        }

        char thdr[160];
        snprintf(thdr, sizeof(thdr),
                 i18n_t("Treasury: %.0f  |  RAW 1.0  •  FUEL 1.5  •  FOOD 0.8",
                        "Казна: %.0f  |  СЫРЬЁ 1.0  •  ТОПЛИВО 1.5  •  ЕДА 0.8"),
                 world->player_econ.budget_treasury);
        ui_draw_text(thdr, x, y, 11, COL_TEXT_DIM);
        y += ui_s(20);

        ui_draw_text(i18n_t("Active Contracts:", "Активные контракты:"), x, y, 11, COL_ACCENT);
        y += ui_s(17);

        int my_contracts[32];
        int my_contract_count = 0;
        for (int i = 0; i < contract_count && my_contract_count < 32; i++) {
            if (contracts[i].buyer_id == world->player_nation.id ||
                contracts[i].seller_id == world->player_nation.id) {
                my_contracts[my_contract_count++] = i;
            }
        }
        if (my_contract_count == 0) {
            ui_draw_text(i18n_t("No active trade contracts.", "Нет активных контрактов."),
                         x, y, 10, COL_TEXT_DIM);
            y += ui_s(18);
        } else {
            int shown = 0;
            for (int k = 0; k < my_contract_count && shown < 4; k++) {
                const DbTradeContract *c = &contracts[my_contracts[k]];
                bool is_buy = (c->buyer_id == world->player_nation.id);
                int other_id = is_buy ? c->seller_id : c->buyer_id;
                const DbNation *on = world_find_nation(world, other_id);
                const char *rname = strcmp(c->resource_type, "RAW") == 0
                                        ? i18n_t("RAW", "СЫРЬЁ")
                                        : (strcmp(c->resource_type, "FUEL") == 0
                                               ? i18n_t("FUEL", "ТОПЛИВО")
                                               : i18n_t("FOOD", "ЕДА"));
                Rectangle crow = {(float)x, (float)y, (float)w, (float)ui_s(21)};
                DrawRectangleRec(crow, COL_BG_CARD);
                DrawRectangleLinesEx(crow, 1.0f, COL_BORDER);
                DrawRectangle(x, y, ui_s(3), ui_s(21), is_buy ? COL_GREEN : COL_BLUE);

                char cln[128];
                snprintf(cln, sizeof(cln), "%s %s: %d %s (%.1f/d)",
                         is_buy ? i18n_t("BUY", "ИМПОРТ") : i18n_t("SELL", "ЭКСПОРТ"),
                         on ? i18n_nation_short(on->tag) : "?",
                         c->amount, rname,
                         (double)c->amount * c->price_per_unit);
                ui_draw_text(cln, x + ui_s(8), y + ui_s(5), 10, COL_TEXT);

                if (ui_button((Rectangle){(float)(x + w - ui_s(22)), (float)(y + ui_s(2)),
                                          (float)ui_s(20), (float)ui_s(17)}, "X", false)) {
                    engine_set_trade_contract(db, c->buyer_id, c->seller_id, c->resource_type, 0,
                                              hud->status_msg, (int)sizeof(hud->status_msg));
                    hud->status_timer = 2.5f;
                    dirty = true;
                }
                y += ui_s(24);
                shown++;
            }
            if (my_contract_count > shown) {
                char more[48];
                snprintf(more, sizeof(more), i18n_t("+%d more...", "и ещё %d..."),
                         my_contract_count - shown);
                ui_draw_text(more, x, y, 10, COL_TEXT_DIM);
                y += ui_s(14);
            }
        }

        DrawLine(x, y + ui_s(2), x + w, y + ui_s(2), COL_BORDER);
        y += ui_s(8);

        const char *res_codes[3] = {"RAW", "FUEL", "FOOD"};
        const char *res_en[3] = {"Raw", "Fuel", "Food"};
        const char *res_ru[3] = {"Сырьё", "Топливо", "Продовольствие"};
        int sel_res = hud->market_resource;
        if (sel_res < 0 || sel_res > 2) sel_res = 0;

        float rgap = (float)ui_s(6);
        float rw = ((float)w - rgap * 2.0f) / 3.0f;
        for (int rt = 0; rt < 3; rt++) {
            if (ui_button((Rectangle){(float)x + (float)rt * (rw + rgap),
                                      (float)y, rw, (float)ui_s(22)},
                          i18n_t(res_en[rt], res_ru[rt]), sel_res == rt)) {
                hud->market_resource = rt;
                hud->market_scroll = 0;
                sel_res = rt;
            }
        }
        y += ui_s(28);

        const char *res_code = res_codes[sel_res];
        int sup_indices[32];
        int sup_surplus[32];
        int sup_cur_amt[32];
        int sup_count = 0;
        static int g_surp_day = -1;
        static int g_surp_nid = -1;
        static int g_surp_res = -1;
        static int g_surp_vals[64];
        bool surp_refresh = (raw && (g_surp_day != world->game_day || g_surp_nid != world->player_nation.id || g_surp_res != sel_res || dirty));
        if (surp_refresh) {
            for (int si = 0; si < world->nation_count && si < 64; si++) {
                int s = 0;
                if (world->nations[si].id != world->player_nation.id && count_controlled_provinces(world, world->nations[si].id) > 0) {
                    db_get_nation_trade_surplus(raw, world->nations[si].id, res_code, &s);
                }
                g_surp_vals[si] = s;
            }
            g_surp_day = world->game_day;
            g_surp_nid = world->player_nation.id;
            g_surp_res = sel_res;
        }
        for (int i = 0; i < world->nation_count && sup_count < 32; i++) {
            const DbNation *n = &world->nations[i];
            if (n->id == world->player_nation.id) continue;
            if (count_controlled_provinces(world, n->id) <= 0) continue;

            int cur_amt = 0;
            for (int c = 0; c < contract_count; c++) {
                if (contracts[c].buyer_id == world->player_nation.id &&
                    contracts[c].seller_id == n->id &&
                    strcmp(contracts[c].resource_type, res_code) == 0) {
                    cur_amt = contracts[c].amount;
                    break;
                }
            }

            int surplus = (i < 64) ? g_surp_vals[i] : 0;
            if (surplus <= 0 && cur_amt <= 0) continue;

            sup_indices[sup_count] = i;
            sup_surplus[sup_count] = surplus;
            sup_cur_amt[sup_count] = cur_amt;
            sup_count++;
        }

        if (sup_count == 0) {
            ui_draw_text(i18n_t("No nations have a surplus of this resource.",
                                "Нет стран с профицитом этого ресурса."),
                         x, y + ui_s(4), 10, COL_TEXT_DIM);
        }

        int step_y = ui_s(30);
        if (wheel != 0.0f) hud->market_scroll -= (int)wheel * 2;
        int vis = (max_y - y) / (step_y > 1 ? step_y : 1);
        if (vis < 1) vis = 1;
        int max_sc = sup_count > vis ? sup_count - vis : 0;
        if (hud->market_scroll < 0) hud->market_scroll = 0;
        if (hud->market_scroll > max_sc) hud->market_scroll = max_sc;

        for (int idx = hud->market_scroll; idx < sup_count && y + ui_s(26) <= max_y; idx++) {
            const DbNation *n = &world->nations[sup_indices[idx]];
            int surplus = sup_surplus[idx];
            int cur_amt = sup_cur_amt[idx];
            const char *rel = "NEUTRAL";
            int op = 0;
            lookup_diplomacy_for(hud, world, n->id, &rel, &op);
            bool is_war = (strcmp(rel, "WAR") == 0);

            bool player_embargo = false;
            bool target_embargo = false;
            for (int e = 0; e < embargo_count; e++) {
                if (embargoes[e].issuer_id == world->player_nation.id &&
                    embargoes[e].target_id == n->id) {
                    player_embargo = true;
                }
                if (embargoes[e].issuer_id == n->id &&
                    embargoes[e].target_id == world->player_nation.id) {
                    target_embargo = true;
                }
            }
            bool is_embargo = (player_embargo || target_embargo);

            Rectangle row = {(float)x, (float)y, (float)w, (float)ui_s(25)};
            DrawRectangleRec(row, COL_BG_CARD);
            DrawRectangleLinesEx(row, 1.0f, is_war ? COL_RED : (is_embargo ? COL_ORANGE : COL_BORDER));

            Color sw = map_parse_hex_color(n->color_hex);
            DrawRectangle(x + ui_s(4), y + ui_s(5), ui_s(6), ui_s(15), sw);
            char nlbl[64];
            snprintf(nlbl, sizeof(nlbl), i18n_t("%s  Surp.: %d", "%s  Проф.: %d"),
                     i18n_nation_short(n->tag), surplus);
            ui_draw_text(nlbl, x + ui_s(14), y + ui_s(6), 11, COL_TEXT);

            Rectangle emb_btn = {(float)(x + w - ui_s(52)), (float)(y + ui_s(3)),
                                 (float)ui_s(48), (float)ui_s(19)};
            if (ui_button(emb_btn, i18n_t("Emb.", "Эмб."), player_embargo)) {
                engine_set_embargo(db, world->player_nation.id, n->id,
                                   player_embargo ? 0 : 1,
                                   hud->status_msg, (int)sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }

            int ctrl_right = x + w - ui_s(58);
            if (is_war) {
                const char *wt = i18n_t("WAR", "ВОЙНА");
                int wtw = ui_measure_text(wt, 10);
                ui_draw_text(wt, ctrl_right - wtw, y + ui_s(7), 10, COL_RED);
            } else if (is_embargo) {
                const char *et = target_embargo && !player_embargo
                                     ? i18n_t("EMBARGOED", "ПОД ЭМБАРГО")
                                     : i18n_t("EMBARGO", "ЭМБАРГО");
                int etw = ui_measure_text(et, 10);
                ui_draw_text(et, ctrl_right - etw, y + ui_s(7), 10, COL_ORANGE);
            } else {
                Rectangle plus_r = {(float)(ctrl_right - ui_s(22)), (float)(y + ui_s(3)),
                                    (float)ui_s(22), (float)ui_s(19)};
                if (surplus > 0) {
                    if (ui_button(plus_r, "+", false)) {
                        engine_set_trade_contract(db, world->player_nation.id, n->id,
                                                  res_code, cur_amt + 1,
                                                  hud->status_msg, (int)sizeof(hud->status_msg));
                        hud->status_timer = 2.5f;
                        dirty = true;
                    }
                } else {
                    DrawRectangleRec(plus_r, COL_BG_DARK);
                    DrawRectangleLinesEx(plus_r, 1.0f, COL_BORDER);
                    int pw = ui_measure_text("+", 11);
                    ui_draw_text("+", (int)(plus_r.x + (plus_r.width - (float)pw) * 0.5f),
                                 (int)(plus_r.y + (plus_r.height - (float)ui_s(11)) * 0.5f),
                                 11, COL_TEXT_DIM);
                }
                char abuf[16];
                snprintf(abuf, sizeof(abuf), "%d", cur_amt);
                int aw = ui_measure_text(abuf, 11);
                ui_draw_text(abuf, (int)plus_r.x - ui_s(18) - aw / 2, y + ui_s(6), 11,
                             cur_amt > 0 ? COL_GREEN : COL_TEXT_DIM);
                float minus_x = plus_r.x - (float)ui_s(58);
                if (ui_button((Rectangle){minus_x, (float)(y + ui_s(3)),
                                          (float)ui_s(22), (float)ui_s(19)}, "-", cur_amt > 0) &&
                    cur_amt > 0) {
                    engine_set_trade_contract(db, world->player_nation.id, n->id,
                                              res_code, cur_amt - 1,
                                              hud->status_msg, (int)sizeof(hud->status_msg));
                    hud->status_timer = 2.5f;
                    dirty = true;
                }
            }
            y += step_y;
        }
    } else if (hud->active_drawer == HUD_DRAWER_DIPLOMACY) {
        Rectangle card = {(float)x, (float)y, (float)w, (float)ui_s(70)};
        DrawRectangleRec(card, COL_BG_DARK);
        DrawRectangleLinesEx(card, 1.0f, COL_BORDER);
        Color pcol = map_parse_hex_color(world->player_nation.color_hex);
        DrawRectangle(x + ui_s(8), y + ui_s(8), ui_s(14), ui_s(54), pcol);
        DrawRectangleLines(x + ui_s(8), y + ui_s(8), ui_s(14), ui_s(54), COL_BORDER);

        char phdr[128];
        snprintf(phdr, sizeof(phdr), "[%s] %s",
                 world->player_nation.tag,
                 i18n_nation_name(world->player_nation.tag, world->player_nation.name));
        ui_draw_text(phdr, x + ui_s(30), y + ui_s(8), 14, COL_TEXT);

        sqlite3 *d_raw = db_raw_handle(db);
        if (d_raw) {
            static int g_dp_day = -1;
            static int g_dp_nid = -1;
            static int g_dp_ships = 0;
            if (g_dp_day != world->game_day || g_dp_nid != world->player_nation.id || dirty) {
                DbFleet p_fl[16];
                int p_fcnt = 0;
                int p_dd = 0, p_bb = 0;
                db_load_fleets(d_raw, world->player_nation.id, p_fl, 16, &p_fcnt);
                for (int f = 0; f < p_fcnt; f++) {
                    p_dd += p_fl[f].destroyers;
                    p_bb += p_fl[f].battleships;
                }
                g_dp_ships = p_dd + p_bb;
                g_dp_day = world->game_day;
                g_dp_nid = world->player_nation.id;
            }
            char s_tot[64];
            snprintf(s_tot, sizeof(s_tot), i18n_t("Ships: %d", "Корабли: %d"), g_dp_ships);
            int stw = ui_measure_text(s_tot, 11);
            ui_draw_text(s_tot, x + w - stw - ui_s(10), y + ui_s(10), 11, COL_BLUE);
        }

        char plead[160];
        if (world->player_nation.leader_name[0] != '\0' && world->player_nation.leader_title[0] != '\0') {
            snprintf(plead, sizeof(plead), "%s — %s",
                     world->player_nation.leader_name,
                     world->player_nation.leader_title);
        } else if (world->player_nation.leader_name[0] != '\0') {
            snprintf(plead, sizeof(plead), "%s", world->player_nation.leader_name);
        } else {
            snprintf(plead, sizeof(plead), "%s", i18n_t("No leader data", "Нет данных о правителе"));
        }
        ui_draw_text(plead, x + ui_s(30), y + ui_s(29), 12, COL_ACCENT);

        char pinfo[180];
        snprintf(pinfo, sizeof(pinfo),
                 i18n_t("%s  |  PP: %.0f  |  Stab: %.0f%%  |  Morale: %.0f%%",
                        "%s  |  ПВ: %.0f  |  Стаб: %.0f%%  |  Дух: %.0f%%"),
                 i18n_ideology(world->player_nation.ideology),
                 world->player_nation.political_power,
                 world->player_nation.stability,
                 world->player_nation.morale);
        ui_draw_text(pinfo, x + ui_s(30), y + ui_s(49), 11, COL_TEXT_DIM);

        y += ui_s(78);
        ui_draw_text(i18n_t("Diplomacy (PP: War 20 | Ally 30 | Peace 40 | +Op 15)",
                            "Дипломатия (ПВ: Война 20 | Союз 30 | Мир 40 | +Отн 15)"),
                     x, y, 11, COL_TEXT_DIM);
        y += ui_s(18);
        DrawLine(x, y, x + w, y, COL_BORDER);
        y += ui_s(8);

        int other_ids[32];
        int other_count = 0;
        for (int i = 0; i < world->nation_count; i++) {
            if (world->nations[i].id != world->player_nation.id) other_ids[other_count++] = i;
        }
        int step_y = ui_s(36);
        if (wheel != 0.0f) hud->diplo_scroll -= (int)wheel * 2;
        int visible_rows = (max_y - y) / (step_y > 1 ? step_y : 1);
        if (visible_rows < 1) visible_rows = 1;
        int max_scroll = other_count > visible_rows ? other_count - visible_rows : 0;
        if (hud->diplo_scroll < 0) hud->diplo_scroll = 0;
        if (hud->diplo_scroll > max_scroll) hud->diplo_scroll = max_scroll;

        for (int idx = hud->diplo_scroll; idx < other_count && y + step_y - ui_s(2) <= max_y; idx++) {
            const DbNation *n = &world->nations[other_ids[idx]];
            int ctrl_cnt = count_controlled_provinces(world, n->id);
            const char *rel = "NEUTRAL";
            int op = 0;
            lookup_diplomacy_for(hud, world, n->id, &rel, &op);

            Color swatch = map_parse_hex_color(n->color_hex);
            DrawRectangle(x, y + ui_s(4), ui_s(8), ui_s(24), ctrl_cnt > 0 ? swatch : (Color){52, 56, 62, 255});

            char leader_line[140];
            leader_line[0] = '\0';
            if (n->leader_name[0] != '\0') {
                if (n->leader_title[0] != '\0') {
                    snprintf(leader_line, sizeof(leader_line), "%s • %s",
                             n->leader_name, n->leader_title);
                } else {
                    snprintf(leader_line, sizeof(leader_line), "%s", n->leader_name);
                }
            }

            if (ctrl_cnt == 0) {
                char info[128];
                snprintf(info, sizeof(info), "%s — %s",
                         i18n_nation_short(n->tag), i18n_t("DEFEATED", "КАПИТУЛИРОВАЛА"));
                ui_draw_text(info, x + ui_s(13), y + ui_s(3), 11, COL_TEXT_DIM);
                if (leader_line[0] != '\0') {
                    ui_draw_text(leader_line, x + ui_s(13), y + ui_s(18), 10, COL_TEXT_DIM);
                }
                y += step_y;
                continue;
            }

            Color rel_col = COL_TEXT_DIM;
            if (strcmp(rel, "WAR") == 0) rel_col = COL_RED;
            else if (strcmp(rel, "ALLIANCE") == 0) rel_col = COL_BLUE;

            char info[128];
            const char *badge = "";
            if (n->puppet_master_id > 0) badge = i18n_t(" [P]", " [МАР]");
            else if (engine_is_major_nation(db, n->id)) badge = i18n_t(" [M]", " [ВЕД]");
            snprintf(info, sizeof(info), "%s%s  %s (%+d)",
                     i18n_nation_short(n->tag), badge, i18n_relation(rel), op);
            ui_draw_text(info, x + ui_s(13), y + ui_s(3), 11, rel_col);
            if (leader_line[0] != '\0') {
                ui_draw_text(leader_line, x + ui_s(13), y + ui_s(18), 10, COL_TEXT_DIM);
            }

            float bx = (float)(x + w - ui_s(196));
            float bh = (float)ui_s(18);
            if (strcmp(rel, "WAR") == 0) {
                if (ui_button((Rectangle){bx, (float)y, (float)ui_s(60), bh}, i18n_t("WP", "БМ"), false)) {
                    engine_request_white_peace(db, world->player_nation.id, n->id,
                                               hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.5f;
                    dirty = true;
                }
            } else {
                if (ui_button((Rectangle){bx, (float)y, (float)ui_s(52), bh}, i18n_t("War", "Война"), false)) {
                    engine_set_diplomacy(db, world->player_nation.id, n->id, "WAR",
                                         hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
                if (strcmp(rel, "ALLIANCE") != 0) {
                    if (ui_button((Rectangle){bx + (float)ui_s(56), (float)y, (float)ui_s(52), bh}, i18n_t("Ally", "Союз"), false)) {
                        engine_set_diplomacy(db, world->player_nation.id, n->id, "ALLIANCE",
                                             hud->status_msg, sizeof(hud->status_msg));
                        hud->status_timer = 3.0f;
                        dirty = true;
                    }
                }
                if (ui_button((Rectangle){bx + (float)ui_s(112), (float)y, (float)ui_s(48), bh}, i18n_t("+Op", "+Отн"), false)) {
                    engine_set_diplomacy(db, world->player_nation.id, n->id, "IMPROVE",
                                         hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
            }
            if (ui_button((Rectangle){(float)(x + w - ui_s(30)), (float)y, (float)ui_s(30), bh}, i18n_t("Go", "→"), false)) {
                const DbProvince *cap = world_find_province(world, n->capital_province_id);
                if (cap && camera) {
                    camera->target = (Vector2){(float)cap->center_x, (float)cap->center_y};
                    *selected_province_id = cap->id;
                }
            }
            y += step_y;
        }
    } else if (hud->active_drawer == HUD_DRAWER_NAVY) {
        sqlite3 *raw = db_raw_handle(db);
        static int g_nv_day = -1;
        static int g_nv_nid = -1;
        static int tot_d = 0, asg_d = 0;
        static DbShipProduction sp[32];
        static int sp_cnt = 0;
        static double z_sup[4] = {0.5, 0.5, 0.5, 0.5};
        static const char *const z_codes[4] = {"CHANNEL", "NORTH_SEA", "BALTIC", "MED"};
        if (raw && (g_nv_day != world->game_day || g_nv_nid != world->player_nation.id || dirty || hud->sea_selection_changed)) {
            tot_d = 0; asg_d = 0;
            db_get_nation_dockyards(raw, world->player_nation.id, &tot_d, &asg_d);
            sp_cnt = 0;
            db_load_ship_production(raw, world->player_nation.id, sp, 32, &sp_cnt);
            for (int z = 0; z < 4; z++) {
                z_sup[z] = engine_naval_superiority(db, world->player_nation.id, z_codes[z]);
            }
            g_nv_day = world->game_day;
            g_nv_nid = world->player_nation.id;
        }
        int free_d = tot_d - asg_d;
        if (free_d < 0) free_d = 0;

        char hdr[128];
        snprintf(hdr, sizeof(hdr),
                 i18n_t("Dockyards: %d / %d  (Free: %d)",
                        "Верфи: %d / %d  (Свободно: %d)"),
                 asg_d, tot_d, free_d);
        ui_draw_text(hdr, x, y, 12, COL_ACCENT);
        y += ui_s(22);

        draw_naval_report(hud, world, x, &y, w);

        static const char *const z_en[4] = {"English Channel", "North Sea", "Baltic Sea", "Mediterranean"};
        static const char *const z_ru[4] = {"Ла-Манш", "Северное море", "Балтика", "Средиземное море"};
        static const char *const z_short_en[4] = {"Chan.", "N.Sea", "Balt.", "Med."};
        static const char *const z_short_ru[4] = {"Ла-Манш", "Сев.м.", "Балт.", "Сред.м."};
        static int g_split_from_z = -1;
        static int g_split_to_z = 1;
        static int g_split_dd = 0;
        static int g_split_bb = 0;
        static int g_navy_scroll = 0;

        int z_dd[4] = {0, 0, 0, 0};
        int z_bb[4] = {0, 0, 0, 0};
        int total_dd = 0;
        int total_bb = 0;
        for (int z = 0; z < 4; z++) {
            for (int f = 0; f < world->fleet_count; f++) {
                if (strcmp(world->fleets[f].sea_zone, z_codes[z]) == 0) {
                    z_dd[z] = world->fleets[f].destroyers;
                    z_bb[z] = world->fleets[f].battleships;
                    total_dd += world->fleets[f].destroyers;
                    total_bb += world->fleets[f].battleships;
                }
            }
        }

        int docked_dd=0,docked_bb=0;
        for (int f=0;f<world->naval_ship_count;f++) if (world->naval_ships[f].port_id>0) {
            if (strcmp(world->naval_ships[f].ship_type,"BATTLESHIP")==0) docked_bb++; else docked_dd++;
        }
        total_dd+=docked_dd; total_bb+=docked_bb;
        int transit_dd = 0, transit_bb = 0;
        for (int f = 0; f < world->fleet_movement_count; f++) {
            transit_dd += world->fleet_movements[f].destroyers;
            transit_bb += world->fleet_movements[f].battleships;
        }
        total_dd += transit_dd; total_bb += transit_bb;
        char tot_hdr[128];
        snprintf(tot_hdr, sizeof(tot_hdr),
                 i18n_t("Fleet: %d total  (DD: %d | BB: %d)",
                        "Флот: всего %d  (Эсм.: %d | Линк.: %d)"),
                 total_dd + total_bb, total_dd, total_bb);
        ui_draw_text(tot_hdr, x, y, 11, COL_BLUE);
        y += ui_s(18);

        if (docked_dd+docked_bb>0) {
            snprintf(tot_hdr,sizeof(tot_hdr),i18n_t("In port: BB %d | DD %d", "В портах: линкоры %d | эсминцы %d"),docked_bb,docked_dd);
            ui_draw_text(tot_hdr,x,y,11,COL_TEXT_DIM); y+=ui_s(18);
        }
        if (transit_dd + transit_bb > 0) {
            snprintf(tot_hdr,sizeof(tot_hdr),i18n_t("Underway: BB %d | DD %d", "В пути: линкоры %d | эсминцы %d"),transit_bb,transit_dd);
            ui_draw_text(tot_hdr,x,y,11,COL_TEXT_DIM); y += ui_s(18);
        }

        if (g_split_from_z >= 0 && g_split_from_z < 4) {
            if (g_split_dd > z_dd[g_split_from_z]) g_split_dd = z_dd[g_split_from_z];
            if (g_split_bb > z_bb[g_split_from_z]) g_split_bb = z_bb[g_split_from_z];
            if (g_split_dd < 0) g_split_dd = 0;
            if (g_split_bb < 0) g_split_bb = 0;
            if (z_dd[g_split_from_z] == 0 && z_bb[g_split_from_z] == 0) {
                g_split_from_z = -1;
            }
        }

        int ch = ui_s(56);
        int z_gap = ui_s(5);
        int split_h = (g_split_from_z >= 0) ? ui_s(124) : 0;
        int sh = ui_s(42);
        int q_gap = ui_s(4);
        int total_h = 4 * (ch + z_gap) + (split_h > 0 ? split_h + ui_s(8) : 0) + ui_s(26) + sp_cnt * (sh + q_gap);
        int view_h = max_y - y;
        if (view_h < ui_s(80)) view_h = ui_s(80);
        int max_scroll = total_h > view_h ? total_h - view_h : 0;
        if (hud->sea_selection_changed && hud->selected_sea_zone >= 0 &&
            hud->selected_sea_zone < MAP_SEA_COUNT) {
            g_navy_scroll = (int)hud->selected_sea_zone * (ch + z_gap);
            hud->sea_selection_changed = false;
        }
        if (wheel != 0.0f) {
            g_navy_scroll -= (int)(wheel * (float)ui_s(36));
        }
        if (g_navy_scroll < 0) g_navy_scroll = 0;
        if (g_navy_scroll > max_scroll) g_navy_scroll = max_scroll;

        int clip_top = y;
        int draw_y = y - g_navy_scroll;
        BeginScissorMode(x - ui_s(2), clip_top, w + ui_s(4), view_h);

        for (int z = 0; z < 4; z++) {
            int dd = z_dd[z];
            int bb = z_bb[z];
            double sup = z_sup[z];
            bool is_split_src = (g_split_from_z == z);
            bool is_selected = (hud->selected_sea_zone == (MapSeaZone)z);
            Rectangle card = {(float)x, (float)draw_y, (float)w, (float)ch};
            Rectangle title = {(float)x, (float)draw_y, (float)w, (float)ui_s(16)};
            if (!g_modal_block && draw_y >= clip_top && draw_y + ui_s(16) <= clip_top + view_h &&
                CheckCollisionPointRec(GetMousePosition(), title) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                hud->selected_sea_zone = (MapSeaZone)z;
                hud->selected_fleet_zone = MAP_SEA_NONE;
                hud->selected_fleet_movement_id = 0;
                hud->selected_naval_battle_id = 0;
                is_selected = true;
            }
            DrawRectangleRec(card, (is_split_src || is_selected) ? COL_BG_BTN_ACT : COL_BG_CARD);
            DrawRectangleLinesEx(card, is_selected ? 2.0f : 1.0f,
                                 (is_split_src || is_selected) ? COL_ACCENT : COL_BORDER);
            DrawRectangle(x, draw_y, ui_s(4), ch, sup >= 0.60 ? COL_BLUE : (sup <= 0.40 ? COL_RED : COL_ACCENT));

            char zhdr[128];
            snprintf(zhdr, sizeof(zhdr), "%s  |  %d%%", i18n_t(z_en[z], z_ru[z]), (int)(sup * 100.0 + 0.5));
            ui_draw_text(zhdr, x + ui_s(10), draw_y + ui_s(7), 11, COL_TEXT);

            char sbuf[96];
            snprintf(sbuf, sizeof(sbuf), i18n_t("DD: %d   BB: %d", "Эсм.: %d   Линк.: %d"), dd, bb);
            ui_draw_text(sbuf, x + ui_s(10), draw_y + ui_s(26), 11, COL_TEXT_DIM);

            bool in_clip = (draw_y + ui_s(16) >= clip_top && draw_y + ui_s(40) <= clip_top + view_h);
            if (ui_button((Rectangle){(float)(x + w - ui_s(194)), (float)(draw_y + ui_s(16)), (float)ui_s(58), (float)ui_s(24)},
                          i18n_t("+DD", "+Эсм"), false) && in_clip) {
                engine_queue_ship(db, world->player_nation.id, "DESTROYER", z_codes[z], free_d > 20 ? 20 : free_d,
                                  hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            if (ui_button((Rectangle){(float)(x + w - ui_s(132)), (float)(draw_y + ui_s(16)), (float)ui_s(58), (float)ui_s(24)},
                          i18n_t("+BB", "+Линк"), false) && in_clip) {
                engine_queue_ship(db, world->player_nation.id, "BATTLESHIP", z_codes[z], free_d > 8 ? 8 : free_d,
                                  hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            if (ui_button((Rectangle){(float)(x + w - ui_s(70)), (float)(draw_y + ui_s(16)), (float)ui_s(62), (float)ui_s(24)},
                          i18n_t("Split", "Делить"), is_split_src) && in_clip && (dd > 0 || bb > 0)) {
                if (is_split_src) {
                    g_split_from_z = -1;
                } else {
                    g_split_from_z = z;
                    g_split_to_z = (z + 1) % 4;
                    g_split_dd = (dd > 1) ? (dd / 2) : dd;
                    g_split_bb = (bb > 1) ? (bb / 2) : bb;
                }
            }
            draw_y += ch + z_gap;
        }

        if (g_split_from_z >= 0 && g_split_from_z < 4) {
            int fz = g_split_from_z;
            if (g_split_to_z == fz) g_split_to_z = (fz + 1) % 4;
            Rectangle pcard = {(float)x, (float)(draw_y + ui_s(2)), (float)w, (float)split_h};
            DrawRectangleRec(pcard, COL_BG_DARK);
            DrawRectangleLinesEx(pcard, 1.0f, COL_ACCENT);

            int py = draw_y + ui_s(8);
            char sphdr[128];
            snprintf(sphdr, sizeof(sphdr),
                     i18n_t("Split from %s →", "Разделить из %s →"),
                     i18n_t(z_en[fz], z_ru[fz]));
            ui_draw_text(sphdr, x + ui_s(8), py + ui_s(2), 11, COL_ACCENT);
            bool in_p = (py >= clip_top && py + ui_s(110) <= clip_top + view_h);
            if (ui_button((Rectangle){(float)(x + w - ui_s(28)), (float)py, (float)ui_s(22), (float)ui_s(18)}, "x", false) && in_p) {
                g_split_from_z = -1;
            }
            py += ui_s(22);

            float tzw = ((float)(w - ui_s(16)) - (float)ui_s(12)) / 3.0f;
            int col_i = 0;
            for (int tz = 0; tz < 4; tz++) {
                if (tz == fz) continue;
                bool sel_t = (g_split_to_z == tz);
                if (ui_button((Rectangle){(float)(x + ui_s(8)) + (tzw + (float)ui_s(6)) * (float)col_i, (float)py, tzw, (float)ui_s(20)},
                              i18n_t(z_short_en[tz], z_short_ru[tz]), sel_t) && in_p) {
                    g_split_to_z = tz;
                }
                col_i++;
            }
            py += ui_s(26);

            char ddbuf[48];
            snprintf(ddbuf, sizeof(ddbuf), i18n_t("DD: %d/%d", "Эсм.: %d/%d"), g_split_dd, z_dd[fz]);
            ui_draw_text(ddbuf, x + ui_s(8), py + ui_s(3), 11, COL_TEXT);
            if (ui_button((Rectangle){(float)(x + w - ui_s(160)), (float)py, (float)ui_s(28), (float)ui_s(20)}, "-", false) && in_p && g_split_dd > 0) g_split_dd--;
            if (ui_button((Rectangle){(float)(x + w - ui_s(128)), (float)py, (float)ui_s(28), (float)ui_s(20)}, "+", false) && in_p && g_split_dd < z_dd[fz]) g_split_dd++;
            if (ui_button((Rectangle){(float)(x + w - ui_s(96)), (float)py, (float)ui_s(38), (float)ui_s(20)}, "1/2", false) && in_p) g_split_dd = z_dd[fz] / 2;
            if (ui_button((Rectangle){(float)(x + w - ui_s(54)), (float)py, (float)ui_s(46), (float)ui_s(20)}, i18n_t("All", "Все"), false) && in_p) g_split_dd = z_dd[fz];
            py += ui_s(24);

            char bbbuf[48];
            snprintf(bbbuf, sizeof(bbbuf), i18n_t("BB: %d/%d", "Линк.: %d/%d"), g_split_bb, z_bb[fz]);
            ui_draw_text(bbbuf, x + ui_s(8), py + ui_s(3), 11, COL_TEXT);
            if (ui_button((Rectangle){(float)(x + w - ui_s(160)), (float)py, (float)ui_s(28), (float)ui_s(20)}, "-", false) && in_p && g_split_bb > 0) g_split_bb--;
            if (ui_button((Rectangle){(float)(x + w - ui_s(128)), (float)py, (float)ui_s(28), (float)ui_s(20)}, "+", false) && in_p && g_split_bb < z_bb[fz]) g_split_bb++;
            if (ui_button((Rectangle){(float)(x + w - ui_s(96)), (float)py, (float)ui_s(38), (float)ui_s(20)}, "1/2", false) && in_p) g_split_bb = z_bb[fz] / 2;
            if (ui_button((Rectangle){(float)(x + w - ui_s(54)), (float)py, (float)ui_s(46), (float)ui_s(20)}, i18n_t("All", "Все"), false) && in_p) g_split_bb = z_bb[fz];
            py += ui_s(24);

            bool can_send = (g_split_dd > 0 || g_split_bb > 0) && g_split_to_z != fz;
            if (ui_button((Rectangle){(float)(x + ui_s(8)), (float)py, (float)(w - ui_s(16)), (float)ui_s(22)},
                          i18n_t("Transfer Detachment", "Перебросить отряд"), can_send) && in_p && can_send) {
                engine_transfer_fleet(db, world->player_nation.id, z_codes[fz], z_codes[g_split_to_z],
                                      g_split_dd, g_split_bb, hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
                g_split_dd = 0;
                g_split_bb = 0;
                g_split_from_z = -1;
            }

            draw_y += split_h + ui_s(8);
        }

        ui_draw_text(i18n_t("Ship Queue", "Очередь постройки"), x, draw_y + ui_s(4), 12, COL_ACCENT);
        draw_y += ui_s(22);

        for (int i = 0; i < sp_cnt; i++) {
            bool is_dd = (strcmp(sp[i].ship_type, "DESTROYER") == 0);
            Rectangle sc = {(float)x, (float)draw_y, (float)w, (float)sh};
            DrawRectangleRec(sc, COL_BG_CARD);
            DrawRectangleLinesEx(sc, 1.0f, COL_BORDER);
            char lbl[96];
            snprintf(lbl, sizeof(lbl), "%s -> %s (%d)",
                     is_dd ? i18n_t("DD", "Эсм.") : i18n_t("BB", "Линк."),
                     sp[i].sea_zone, sp[i].dockyards_assigned);
            ui_draw_text(lbl, x + ui_s(8), draw_y + ui_s(6), 11, COL_TEXT);
            float pct = (sp[i].cost > 0.0) ? (float)(sp[i].progress / sp[i].cost) : 0.0f;
            if (pct > 1.0f) pct = 1.0f;
            DrawRectangle(x + ui_s(8), draw_y + ui_s(24), w - ui_s(110), ui_s(8), (Color){26, 30, 38, 255});
            DrawRectangle(x + ui_s(8), draw_y + ui_s(24), (int)((float)(w - ui_s(110)) * pct), ui_s(8), COL_BLUE);

            bool in_q = (draw_y + ui_s(10) >= clip_top && draw_y + ui_s(32) <= clip_top + view_h);
            if (ui_button((Rectangle){(float)(x + w - ui_s(94)), (float)(draw_y + ui_s(10)), (float)ui_s(24), (float)ui_s(22)}, "-", false) && in_q) {
                engine_adjust_ship_dockyards(db, world->player_nation.id, sp[i].id, -1, hud->status_msg, sizeof(hud->status_msg));
                dirty = true;
            }
            if (ui_button((Rectangle){(float)(x + w - ui_s(66)), (float)(draw_y + ui_s(10)), (float)ui_s(24), (float)ui_s(22)}, "+", false) && in_q) {
                engine_adjust_ship_dockyards(db, world->player_nation.id, sp[i].id, 1, hud->status_msg, sizeof(hud->status_msg));
                dirty = true;
            }
            if (ui_button((Rectangle){(float)(x + w - ui_s(38)), (float)(draw_y + ui_s(10)), (float)ui_s(28), (float)ui_s(22)}, "X", false) && in_q) {
                engine_cancel_ship_production(db, world->player_nation.id, sp[i].id, hud->status_msg, sizeof(hud->status_msg));
                dirty = true;
            }
            draw_y += sh + q_gap;
        }
        EndScissorMode();
    } else if (hud->active_drawer == HUD_DRAWER_AIR) {
        sqlite3 *raw = db_raw_handle(db);
        static int g_air_day = -1;
        static int g_air_nid = -1;
        static DbAirWing my_aw[16];
        static int my_acnt = 0;
        static double r_sup[4] = {0.5, 0.5, 0.5, 0.5};
        static int r_cap[4] = {0, 0, 0, 0};
        if (raw && (g_air_day != world->game_day || g_air_nid != world->player_nation.id || dirty)) {
            my_acnt = 0;
            db_load_air_wings(raw, world->player_nation.id, my_aw, 16, &my_acnt);
            for (int r = 1; r <= 4; r++) {
                r_sup[r - 1] = engine_air_superiority(db, world->player_nation.id, r);
                r_cap[r - 1] = db_get_nation_airfield_capacity(raw, world->player_nation.id, r);
            }
            g_air_day = world->game_day;
            g_air_nid = world->player_nation.id;
        }
        int r_f[4] = {0, 0, 0, 0}, r_c[4] = {0, 0, 0, 0}, r_s[4] = {0, 0, 0, 0};
        int tot_f = 0, tot_c = 0, tot_s = 0;
        for (int i = 0; i < my_acnt; i++) {
            int ri = my_aw[i].region_id - 1;
            if (ri >= 0 && ri < 4) {
                r_f[ri] = my_aw[i].fighters;
                r_c[ri] = my_aw[i].cas;
                r_s[ri] = my_aw[i].strat;
                tot_f += r_f[ri];
                tot_c += r_c[ri];
                tot_s += r_s[ri];
            }
        }
        char ahdr[144];
        snprintf(ahdr, sizeof(ahdr),
                 i18n_t("Air Force: %d total  (F:%d | C:%d | S:%d)",
                        "ВВС: всего %d  (И:%d | Ш:%d | С:%d)"),
                 tot_f + tot_c + tot_s, tot_f, tot_c, tot_s);
        ui_draw_text(ahdr, x, y, 12, COL_ACCENT);
        y += ui_s(18);
        char shdr[144];
        snprintf(shdr, sizeof(shdr),
                 i18n_t("Stockpile — F:%.0f  CAS:%.0f  STRAT:%.0f",
                        "Склад — И:%.0f  Ш:%.0f  С:%.0f"),
                 world->player_equip.fighters, world->player_equip.cas, world->player_equip.strat);
        ui_draw_text(shdr, x, y, 11, COL_TEXT_DIM);
        y += ui_s(20);

        static const char *const r_en[4] = {"West Europe", "Scandinavia", "Balkans / Med.", "East Europe"};
        static const char *const r_ru[4] = {"Зап. Европа", "Скандинавия", "Балканы / Сред.", "Вост. Европа"};
        static const char *const r_sh_en[4] = {"W.Eur", "Scand", "Balk.", "E.Eur"};
        static const char *const r_sh_ru[4] = {"Зап.", "Сканд.", "Балк.", "Вост."};
        static int g_asplit_from = -1;
        static int g_asplit_to = 0;
        static int g_asplit_f = 0, g_asplit_c = 0, g_asplit_s = 0;
        static int g_air_scroll = 0;
        if (g_asplit_from >= 0 && g_asplit_from < 4) {
            if (g_asplit_f > r_f[g_asplit_from]) g_asplit_f = r_f[g_asplit_from];
            if (g_asplit_c > r_c[g_asplit_from]) g_asplit_c = r_c[g_asplit_from];
            if (g_asplit_s > r_s[g_asplit_from]) g_asplit_s = r_s[g_asplit_from];
            if (r_f[g_asplit_from] + r_c[g_asplit_from] + r_s[g_asplit_from] == 0) g_asplit_from = -1;
        }

        int ch = ui_s(62);
        int gap = ui_s(5);
        int sph = (g_asplit_from >= 0) ? ui_s(144) : 0;
        int total_h = 4 * (ch + gap) + (sph > 0 ? sph + ui_s(8) : 0);
        int view_h = max_y - y;
        if (view_h < ui_s(80)) view_h = ui_s(80);
        int max_sc = total_h > view_h ? total_h - view_h : 0;
        if (wheel != 0.0f) g_air_scroll -= (int)(wheel * (float)ui_s(36));
        if (g_air_scroll < 0) g_air_scroll = 0;
        if (g_air_scroll > max_sc) g_air_scroll = max_sc;
        int clip_top = y;
        int draw_y = y - g_air_scroll;
        bool old_m = g_modal_block;
        if (!CheckCollisionPointRec(GetMousePosition(), (Rectangle){(float)x, (float)clip_top, (float)w, (float)view_h})) g_modal_block = true;
        BeginScissorMode(x - ui_s(2), clip_top, w + ui_s(4), view_h);

        for (int r = 0; r < 4; r++) {
            int used = r_f[r] + r_c[r] + r_s[r];
            bool is_src = (g_asplit_from == r);
            Rectangle card = {(float)x, (float)draw_y, (float)w, (float)ch};
            DrawRectangleRec(card, is_src ? COL_BG_BTN_ACT : COL_BG_CARD);
            DrawRectangleLinesEx(card, 1.0f, is_src ? COL_ACCENT : COL_BORDER);
            DrawRectangle(x, draw_y, ui_s(4), ch, r_sup[r] >= 0.60 ? COL_GREEN : (r_sup[r] <= 0.40 ? COL_RED : COL_ACCENT));

            char rhdr[128];
            snprintf(rhdr, sizeof(rhdr), "%s  |  %d%%  |  %d/%d",
                     i18n_t(r_en[r], r_ru[r]), (int)(r_sup[r] * 100.0 + 0.5), used, r_cap[r]);
            ui_draw_text(rhdr, x + ui_s(10), draw_y + ui_s(7), 11, COL_TEXT);

            char rbuf[96];
            snprintf(rbuf, sizeof(rbuf), i18n_t("F:%d  CAS:%d  STR:%d", "И:%d  Ш:%d  С:%d"), r_f[r], r_c[r], r_s[r]);
            ui_draw_text(rbuf, x + ui_s(10), draw_y + ui_s(27), 11, COL_TEXT_DIM);

            if (ui_button((Rectangle){(float)(x + w - ui_s(216)), (float)(draw_y + ui_s(18)), (float)ui_s(48), (float)ui_s(24)}, i18n_t("+F", "+И"), false)) {
                engine_deploy_aircraft(db, world->player_nation.id, r + 1, "FIGHTER", 50, hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.0f; dirty = true;
            }
            if (ui_button((Rectangle){(float)(x + w - ui_s(164)), (float)(draw_y + ui_s(18)), (float)ui_s(48), (float)ui_s(24)}, i18n_t("+C", "+Ш"), false)) {
                engine_deploy_aircraft(db, world->player_nation.id, r + 1, "CAS", 50, hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.0f; dirty = true;
            }
            if (ui_button((Rectangle){(float)(x + w - ui_s(112)), (float)(draw_y + ui_s(18)), (float)ui_s(48), (float)ui_s(24)}, i18n_t("+S", "+С"), false)) {
                engine_deploy_aircraft(db, world->player_nation.id, r + 1, "STRAT", 25, hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.0f; dirty = true;
            }
            if (ui_button((Rectangle){(float)(x + w - ui_s(60)), (float)(draw_y + ui_s(18)), (float)ui_s(52), (float)ui_s(24)}, i18n_t("Split", "Дел."), is_src) && used > 0) {
                if (is_src) g_asplit_from = -1;
                else {
                    g_asplit_from = r;
                    g_asplit_to = (r + 1) % 4;
                    g_asplit_f = r_f[r] / 2;
                    g_asplit_c = r_c[r] / 2;
                    g_asplit_s = r_s[r] / 2;
                }
            }
            draw_y += ch + gap;
        }

        if (g_asplit_from >= 0 && g_asplit_from < 4) {
            int fr = g_asplit_from;
            if (g_asplit_to == fr) g_asplit_to = (fr + 1) % 4;
            DrawRectangleRec((Rectangle){(float)x, (float)(draw_y + ui_s(2)), (float)w, (float)sph}, COL_BG_DARK);
            DrawRectangleLinesEx((Rectangle){(float)x, (float)(draw_y + ui_s(2)), (float)w, (float)sph}, 1.0f, COL_ACCENT);
            int py = draw_y + ui_s(8);
            char sphdr[96];
            snprintf(sphdr, sizeof(sphdr), i18n_t("Transfer from %s →", "Переброска из %s →"), i18n_t(r_en[fr], r_ru[fr]));
            ui_draw_text(sphdr, x + ui_s(8), py + ui_s(2), 11, COL_ACCENT);
            if (ui_button((Rectangle){(float)(x + w - ui_s(28)), (float)py, (float)ui_s(22), (float)ui_s(18)}, "x", false)) g_asplit_from = -1;
            py += ui_s(22);

            float tw = ((float)(w - ui_s(16)) - (float)ui_s(12)) / 3.0f;
            int ci = 0;
            for (int tr = 0; tr < 4; tr++) {
                if (tr == fr) continue;
                if (ui_button((Rectangle){(float)(x + ui_s(8)) + (tw + (float)ui_s(6)) * (float)ci, (float)py, tw, (float)ui_s(20)}, i18n_t(r_sh_en[tr], r_sh_ru[tr]), g_asplit_to == tr)) {
                    g_asplit_to = tr;
                }
                ci++;
            }
            py += ui_s(24);
            int *pvals[3] = {&g_asplit_f, &g_asplit_c, &g_asplit_s};
            int pmax[3] = {r_f[fr], r_c[fr], r_s[fr]};
            const char *plbl_en[3] = {"F", "CAS", "STR"};
            const char *plbl_ru[3] = {"И", "Ш", "С"};
            for (int t = 0; t < 3; t++) {
                char lb[48];
                snprintf(lb, sizeof(lb), "%s: %d/%d", i18n_t(plbl_en[t], plbl_ru[t]), *pvals[t], pmax[t]);
                ui_draw_text(lb, x + ui_s(8), py + ui_s(3), 11, COL_TEXT);
                if (ui_button((Rectangle){(float)(x + w - ui_s(160)), (float)py, (float)ui_s(28), (float)ui_s(19)}, "-", false) && *pvals[t] > 0) { *pvals[t] -= 10; if (*pvals[t] < 0) *pvals[t] = 0; }
                if (ui_button((Rectangle){(float)(x + w - ui_s(128)), (float)py, (float)ui_s(28), (float)ui_s(19)}, "+", false) && *pvals[t] < pmax[t]) { *pvals[t] += 10; if (*pvals[t] > pmax[t]) *pvals[t] = pmax[t]; }
                if (ui_button((Rectangle){(float)(x + w - ui_s(96)), (float)py, (float)ui_s(38), (float)ui_s(19)}, "1/2", false)) *pvals[t] = pmax[t] / 2;
                if (ui_button((Rectangle){(float)(x + w - ui_s(54)), (float)py, (float)ui_s(46), (float)ui_s(19)}, i18n_t("All", "Все"), false)) *pvals[t] = pmax[t];
                py += ui_s(22);
            }
            bool can_s = (g_asplit_f > 0 || g_asplit_c > 0 || g_asplit_s > 0) && g_asplit_to != fr;
            if (ui_button((Rectangle){(float)(x + ui_s(8)), (float)py, (float)(w - ui_s(16)), (float)ui_s(21)}, i18n_t("Send Air Wing", "Перебросить"), can_s) && can_s) {
                engine_transfer_air_wing(db, world->player_nation.id, fr + 1, g_asplit_to + 1, g_asplit_f, g_asplit_c, g_asplit_s, hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f; dirty = true;
                g_asplit_f = g_asplit_c = g_asplit_s = 0;
                g_asplit_from = -1;
            }
        }
        EndScissorMode();
        g_modal_block = old_m;
    } else if (hud->active_drawer == HUD_DRAWER_PRODUCTION) {
        static int g_prod_scroll = 0;
        static int g_prod_content_h = 0;
        int prod_clip_top = y;
        int prod_view_h = max_y - y;
        if (prod_view_h < ui_s(80)) prod_view_h = ui_s(80);
        int prod_max_sc = g_prod_content_h > prod_view_h ? g_prod_content_h - prod_view_h : 0;
        if (wheel != 0.0f) g_prod_scroll -= (int)(wheel * (float)ui_s(36));
        if (g_prod_scroll < 0) g_prod_scroll = 0;
        if (g_prod_scroll > prod_max_sc) g_prod_scroll = prod_max_sc;
        int prod_start_y = y - g_prod_scroll;
        y = prod_start_y;
        bool prod_old_modal = g_modal_block;
        Rectangle prod_clip_rec = {(float)x, (float)prod_clip_top, (float)w, (float)prod_view_h};
        if (!CheckCollisionPointRec(GetMousePosition(), prod_clip_rec)) g_modal_block = true;
        BeginScissorMode(x - ui_s(2), prod_clip_top, w + ui_s(4), prod_view_h);
        int free_mil = world->player_econ.factories_mil - world->player_econ.assigned_mil_factories;
        if (free_mil < 0) free_mil = 0;

        char fac_hdr[128];
        snprintf(fac_hdr, sizeof(fac_hdr),
                 i18n_t("MIL Factories: %d / %d  (Free: %d)",
                        "Военные заводы: %d / %d  (Свободно: %d)"),
                 world->player_econ.assigned_mil_factories,
                 world->player_econ.factories_mil, free_mil);
        ui_draw_text(fac_hdr, x, y, 12, free_mil > 0 ? COL_ACCENT : COL_TEXT);
        y += ui_s(26);

        const char *eq_types[6] = {"INF_KIT", "TRUCK", "TANK", "FIGHTER", "CAS", "STRAT"};
        const char *eq_names_en[6] = {"Infantry Equipment", "Trucks", "Tanks", "Fighters", "CAS", "Strat. Bombers"};
        const char *eq_names_ru[6] = {"Пех. снаряжение", "Грузовики", "Танки", "Истребители", "Штурмовики", "Страт. бомб."};
        const char *eq_unit_en[6] = {"kits/day", "tr./day", "tanks/day", "ac/day", "ac/day", "ac/day"};
        const char *eq_unit_ru[6] = {"п.с./день", "гр./день", "тнк./день", "сам./день", "сам./день", "сам./день"};
        HudIconType eq_icons[6] = {ICON_INF_KIT, ICON_TRUCK, ICON_TANK, ICON_INF_KIT, ICON_TRUCK, ICON_TANK};
        double eq_stocks[6] = {
            world->player_equip.inf_kit,
            world->player_equip.trucks,
            world->player_equip.tanks,
            world->player_equip.fighters,
            world->player_equip.cas,
            world->player_equip.strat
        };
        Color eq_cols[6] = {COL_BLUE, COL_GREEN, COL_ORANGE, (Color){96, 194, 240, 255}, (Color){184, 214, 96, 255}, (Color){222, 134, 96, 255}};

        for (int e = 0; e < 6; e++) {
            int assigned = 0;
            double daily = 0.0;
            for (int i = 0; i < world->equip_prod_count; i++) {
                if (strcmp(world->equip_prod[i].equip_type, eq_types[e]) == 0) {
                    assigned = world->equip_prod[i].factories_assigned;
                    daily = world->equip_prod[i].daily_output;
                    break;
                }
            }

            int ch = ui_s(96);
            Rectangle card = {(float)x, (float)y, (float)w, (float)ch};
            DrawRectangleRec(card, COL_BG_CARD);
            DrawRectangleLinesEx(card, 1.0f, COL_BORDER);
            DrawRectangle(x, y, ui_s(4), ch, eq_cols[e]);

            draw_hud_icon(eq_icons[e], (float)(x + ui_s(12)), (float)(y + ui_s(10)), (float)ui_s(24));
            ui_draw_text(i18n_t(eq_names_en[e], eq_names_ru[e]),
                         x + ui_s(44), y + ui_s(11), 13, COL_TEXT);

            char stk_buf[64];
            snprintf(stk_buf, sizeof(stk_buf), "%s: %.0f",
                     i18n_t("Stock", "Склад"), eq_stocks[e]);
            int sw = ui_measure_text(stk_buf, 11);
            ui_draw_text(stk_buf, x + w - sw - ui_s(12), y + ui_s(13), 11, COL_TEXT_DIM);

            char out_buf[96];
            snprintf(out_buf, sizeof(out_buf), "+%.1f %s",
                     daily, i18n_t(eq_unit_en[e], eq_unit_ru[e]));
            ui_draw_text(out_buf, x + ui_s(44), y + ui_s(34), 14,
                         assigned > 0 ? COL_GREEN : COL_TEXT_DIM);

            int by = y + ui_s(62);
            float bh = (float)ui_s(22);
            float bx = (float)(x + ui_s(12));
            if (ui_button((Rectangle){bx, (float)by, (float)ui_s(34), bh}, "-5", false)) {
                engine_adjust_equip_production(db, world->player_nation.id, eq_types[e], -5,
                                               hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            bx += (float)ui_s(38);
            if (ui_button((Rectangle){bx, (float)by, (float)ui_s(28), bh}, "-", false)) {
                engine_adjust_equip_production(db, world->player_nation.id, eq_types[e], -1,
                                               hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            bx += (float)ui_s(34);
            char fac_lbl[32];
            snprintf(fac_lbl, sizeof(fac_lbl), "%d %s", assigned, i18n_t("MIL", "ВЗ"));
            int fw = ui_measure_text(fac_lbl, 12);
            ui_draw_text(fac_lbl, (int)bx + (ui_s(56) - fw) / 2, by + ui_s(5), 12, COL_ACCENT);
            bx += (float)ui_s(62);
            if (ui_button((Rectangle){bx, (float)by, (float)ui_s(28), bh}, "+", false)) {
                engine_adjust_equip_production(db, world->player_nation.id, eq_types[e], 1,
                                               hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            bx += (float)ui_s(32);
            if (ui_button((Rectangle){bx, (float)by, (float)ui_s(34), bh}, "+5", false)) {
                engine_adjust_equip_production(db, world->player_nation.id, eq_types[e], 5,
                                               hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }

            char per_buf[48];
            snprintf(per_buf, sizeof(per_buf), "(%.1f / %s)",
                     db_equip_output_per_factory(eq_types[e]), i18n_t("1 MIL", "1 ВЗ"));
            int pw = ui_measure_text(per_buf, 11);
            ui_draw_text(per_buf, x + w - pw - ui_s(12), by + ui_s(5), 11, COL_TEXT_DIM);

            y += ch + ui_s(10);
        }

        ui_draw_text(i18n_t("Tip: Stockpile supplies divisions & template editor.",
                            "Склад питает дивизии и редактор шаблонов."),
                     x, y + ui_s(6), 11, COL_TEXT_DIM);
        y += ui_s(24);
        g_prod_content_h = y - prod_start_y;
        EndScissorMode();
        g_modal_block = prod_old_modal;
    } else if (hud->active_drawer == HUD_DRAWER_ARMY) {
        float sub_gap = (float)ui_s(6);
        float sub_w = ((float)w - sub_gap * 2.0f) / 3.0f;
        char tr_lbl[48];
        if (world->training_count > 0) {
            snprintf(tr_lbl, sizeof(tr_lbl), "%s (%d)",
                     i18n_t("Training", "Обучение"), world->training_count);
        } else {
            snprintf(tr_lbl, sizeof(tr_lbl), "%s", i18n_t("Training", "Обучение"));
        }
        if (ui_button((Rectangle){(float)x, (float)y, sub_w, (float)ui_s(22)},
                      i18n_t("Divisions", "Дивизии"), hud->army_subtab == 0)) {
            hud->army_subtab = 0;
        }
        if (ui_button((Rectangle){(float)x + sub_w + sub_gap, (float)y, sub_w, (float)ui_s(22)},
                      tr_lbl, hud->army_subtab == 1)) {
            hud->army_subtab = 1;
        }
        if (ui_button((Rectangle){(float)x + (sub_w + sub_gap) * 2.0f, (float)y, sub_w, (float)ui_s(22)},
                      i18n_t("Templates", "Шаблоны"), hud->army_subtab == 2)) {
            hud->army_subtab = 2;
        }
        y += ui_s(30);

        if (hud->army_subtab == 2 && world->template_count > 0) {
            int sel_idx = 0;
            for (int t = 0; t < world->template_count; t++) {
                if (world->templates[t].id == hud->selected_template_id) {
                    sel_idx = t;
                    break;
                }
            }
            hud->selected_template_id = world->templates[sel_idx].id;

            float pill_gap = (float)ui_s(4);
            int pcnt = world->template_count < 5 ? world->template_count : 5;
            float pill_w = ((float)w - pill_gap * (float)(pcnt - 1)) / (float)pcnt;
            for (int t = 0; t < pcnt; t++) {
                bool act = (t == sel_idx);
                if (ui_button((Rectangle){(float)x + (float)t * (pill_w + pill_gap),
                                          (float)y, pill_w, (float)ui_s(22)},
                              short_tpl_tag(world->templates[t].name), act)) {
                    hud->selected_template_id = world->templates[t].id;
                    sel_idx = t;
                }
            }
            y += ui_s(30);

            const DbUnitTemplate *ut = &world->templates[sel_idx];
            ui_draw_text(i18n_template_name(ut->name), x, y, 14, COL_ACCENT);
            y += ui_s(22);

            int sc_h = ui_s(177);
            Rectangle scard = {(float)x, (float)y, (float)w, (float)sc_h};
            DrawRectangleRec(scard, COL_BG_CARD);
            DrawRectangleLinesEx(scard, 1.0f, COL_BORDER);

            int sx = x + ui_s(10);
            int sy = y + ui_s(9);
            int sw = w - ui_s(20);
            int bar_x = sx + ui_s(152);
            int bar_w = sw - ui_s(196);
            int val_x = sx + sw - ui_s(38);

            struct {
                const char *en;
                const char *ru;
                double val;
                double max_v;
                Color col;
                const char *fmt;
            } stats[] = {
                {"Soft Attack",  "Противопех. атака",   ut->soft_attack,  50.0,  COL_ORANGE, "%.1f"},
                {"Soft Defense", "Противопех. защита",  ut->soft_defense, 50.0,  COL_GREEN,  "%.1f"},
                {"Hard Attack",  "Противотанк. атака",  ut->hard_attack,  50.0,  COL_RED,    "%.1f"},
                {"Hard Defense", "Противотанк. защита", ut->hard_defense, 50.0,  COL_BLUE,   "%.1f"},
                {"Strength (HP)","Прочность",           ut->max_hp,      200.0,  COL_ACCENT, "%.1f"},
                {"Organization", "Организация",         ut->max_org,      80.0,  COL_TEXT,   "%.1f"},
                {"Speed",        "Скорость",            ut->speed,         1.45, COL_BLUE,   "%.2f"}
            };
            for (int s = 0; s < 7; s++) {
                ui_draw_text(i18n_t(stats[s].en, stats[s].ru), sx, sy, 11, COL_TEXT_DIM);
                draw_progress_bar((Rectangle){(float)bar_x, (float)(sy + ui_s(2)),
                                              (float)bar_w, (float)ui_s(9)},
                                  stats[s].val, stats[s].max_v, stats[s].col);
                char vb[16];
                snprintf(vb, sizeof(vb), stats[s].fmt, stats[s].val);
                ui_draw_text(vb, val_x, sy, 11, stats[s].col);
                sy += ui_s(23);
            }
            y += sc_h + ui_s(12);

            ui_draw_text(i18n_t("Required Equipment (adjust composition):",
                                "Необходимое снаряжение (состав):"),
                         x, y, 11, COL_TEXT_DIM);
            y += ui_s(20);

            struct {
                const char *code;
                const char *en;
                const char *ru;
                HudIconType icon;
                int val;
                int min_val;
                int max_val;
            } reqs[] = {
                {"INF_KIT", "Inf. Equipment",  "Пех. снаряжение", ICON_INF_KIT, ut->req_inf_kit, 200, 2000},
                {"TRUCK",   "Trucks",          "Грузовики",       ICON_TRUCK,   ut->req_truck,   0,   200},
                {"TANK",    "Tanks",           "Танки",           ICON_TANK,    ut->req_tank,    0,   200}
            };
            for (int q = 0; q < 3; q++) {
                int rh = ui_s(32);
                Rectangle rrow = {(float)x, (float)y, (float)w, (float)rh};
                DrawRectangleRec(rrow, COL_BG_CARD);
                DrawRectangleLinesEx(rrow, 1.0f, COL_BORDER);

                draw_hud_icon(reqs[q].icon, (float)(x + ui_s(8)), (float)(y + ui_s(7)), (float)ui_s(18));
                ui_draw_text(i18n_t(reqs[q].en, reqs[q].ru), x + ui_s(32), y + ui_s(9), 12, COL_TEXT);

                float bx = (float)(x + w - ui_s(122));
                bool can_dec = reqs[q].val > reqs[q].min_val;
                if (ui_button((Rectangle){bx, (float)(y + ui_s(5)), (float)ui_s(26), (float)ui_s(22)}, "-", can_dec) && can_dec) {
                    engine_adjust_template_equip(db, ut->id, reqs[q].code, -1,
                                                 hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 2.0f;
                    dirty = true;
                }
                char qb[24];
                snprintf(qb, sizeof(qb), "%d", reqs[q].val);
                int qw = ui_measure_text(qb, 12);
                ui_draw_text(qb, (int)(bx + (float)ui_s(30)) + (ui_s(56) - qw) / 2,
                             y + ui_s(9), 12, COL_ACCENT);
                bool can_inc = reqs[q].val < reqs[q].max_val;
                if (ui_button((Rectangle){bx + (float)ui_s(90), (float)(y + ui_s(5)), (float)ui_s(26), (float)ui_s(22)}, "+", can_inc) && can_inc) {
                    engine_adjust_template_equip(db, ut->id, reqs[q].code, 1,
                                                 hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 2.0f;
                    dirty = true;
                }
                y += rh + ui_s(6);
            }
        } else if (hud->army_subtab == 1) {
            ui_draw_text(i18n_t("Queue Division (10K MP + Gear, 0 PP):",
                                "Поставить в обучение (10K чел. + техника, 0 ПВ):"),
                         x, y, 11, COL_TEXT_DIM);
            y += ui_s(18);

            float pgap = (float)ui_s(4);
            int pcnt = world->template_count < 5 ? world->template_count : 5;
            float pw_btn = ((float)w - pgap * (float)(pcnt - 1)) / (float)pcnt;
            for (int t = 0; t < pcnt; t++) {
                const DbUnitTemplate *ut = &world->templates[t];
                char lbl[24];
                snprintf(lbl, sizeof(lbl), "+%s", short_tpl_tag(ut->name));
                Rectangle br = {(float)x + (float)t * (pw_btn + pgap), (float)y, pw_btn, (float)ui_s(22)};
                if (!g_modal_block && CheckCollisionPointRec(mouse, br)) {
                    snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                             i18n_t("%s | Need: 10K MP, %d kits, %d trk, %d tnk",
                                    "%s | Нужно: 10K чел., %d п.с., %d гр., %d тнк."),
                             i18n_template_name(ut->name),
                             ut->req_inf_kit, ut->req_truck, ut->req_tank);
                }
                if (ui_button(br, lbl, false)) {
                    engine_queue_training(db, world->player_nation.id, ut->id, *selected_province_id,
                                          hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
            }
            y += ui_s(28);

            char stk_line[160];
            snprintf(stk_line, sizeof(stk_line),
                     i18n_t("Stock: %.0f kits  •  %.0f trucks  •  %.0f tanks",
                            "Склад: %.0f п.с.  •  %.0f гр.  •  %.0f тнк."),
                     world->player_equip.inf_kit, world->player_equip.trucks, world->player_equip.tanks);
            ui_draw_text(stk_line, x, y, 11, COL_ACCENT);
            y += ui_s(18);
            DrawLine(x, y, x + w, y, COL_BORDER);
            y += ui_s(8);

            if (world->training_count == 0) {
                ui_draw_text(i18n_t("Queue is empty. Click +INF / +ARM above to train.",
                                    "Очередь пуста. Нажмите +ПЕХ / +ТНК выше."),
                             x, y + ui_s(10), 11, COL_TEXT_DIM);
            } else {
                int card_h = ui_s(78);
                int step_c = card_h + ui_s(8);
                int vis = (max_y - y) / (step_c > 1 ? step_c : 1);
                if (vis < 1) vis = 1;
                if (wheel != 0.0f) hud->training_scroll -= (int)wheel;
                int max_sc = world->training_count > vis ? world->training_count - vis : 0;
                if (hud->training_scroll < 0) hud->training_scroll = 0;
                if (hud->training_scroll > max_sc) hud->training_scroll = max_sc;

                for (int i = hud->training_scroll; i < world->training_count && y + card_h <= max_y; i++) {
                    const DbTrainingItem *it = &world->training_queue[i];
                    bool eq_ok = (it->alloc_inf_kit >= it->req_inf_kit &&
                                  it->alloc_truck >= it->req_truck &&
                                  it->alloc_tank >= it->req_tank);
                    bool can_deploy = eq_ok && (it->training_progress >= 20.0);

                    Color st_col = !eq_ok ? COL_ORANGE
                                 : (it->training_progress >= 100.0 ? COL_GREEN
                                 : (can_deploy ? COL_ACCENT : COL_BLUE));

                    Rectangle card = {(float)x, (float)y, (float)w, (float)card_h};
                    DrawRectangleRec(card, COL_BG_CARD);
                    DrawRectangleLinesEx(card, 1.0f, can_deploy ? st_col : COL_BORDER);
                    DrawRectangle(x, y, ui_s(4), card_h, st_col);

                    ui_draw_text(i18n_template_name(it->template_name),
                                 x + ui_s(10), y + ui_s(6), 12, COL_TEXT);

                    char st_txt[48];
                    if (!eq_ok) {
                        snprintf(st_txt, sizeof(st_txt), "%s", i18n_t("WAITING GEAR", "ЖДЁТ ТЕХНИКУ"));
                    } else if (it->training_progress >= 100.0) {
                        snprintf(st_txt, sizeof(st_txt), "%s", i18n_t("READY 100%", "ГОТОВА 100%"));
                    } else if (can_deploy) {
                        snprintf(st_txt, sizeof(st_txt), i18n_t("TRAIN %.0f%% (OK)", "КМБ %.0f%%"),
                                 it->training_progress);
                    } else {
                        snprintf(st_txt, sizeof(st_txt), i18n_t("TRAINING %.0f%%", "ОБУЧЕНИЕ %.0f%%"),
                                 it->training_progress);
                    }
                    int stw = ui_measure_text(st_txt, 10);
                    ui_draw_text(st_txt, x + w - stw - ui_s(10), y + ui_s(7), 10, st_col);

                    char eq_ln[128];
                    snprintf(eq_ln, sizeof(eq_ln),
                             i18n_t("K:%d/%d  Tr:%d/%d  Tk:%d/%d",
                                    "П.с.:%d/%d  Гр.:%d/%d  Тнк.:%d/%d"),
                             it->alloc_inf_kit, it->req_inf_kit,
                             it->alloc_truck, it->req_truck,
                             it->alloc_tank, it->req_tank);
                    ui_draw_text(eq_ln, x + ui_s(10), y + ui_s(26), 10,
                                 eq_ok ? COL_TEXT_DIM : COL_ORANGE);

                    int bx = x + ui_s(10);
                    int bw = w - ui_s(146);
                    int by = y + ui_s(50);
                    Rectangle pbar = {(float)bx, (float)by, (float)bw, (float)ui_s(12)};
                    draw_progress_bar(pbar, it->training_progress, 100.0, st_col);
                    int mark_x = bx + (int)((float)bw * 0.20f);
                    DrawLine(mark_x, by - 2, mark_x, by + ui_s(14), COL_ACCENT);

                    Rectangle dep_r = {(float)(x + w - ui_s(128)), (float)(y + ui_s(45)),
                                       (float)ui_s(90), (float)ui_s(22)};
                    if (ui_button(dep_r, i18n_t("Deploy", "Развернуть"), can_deploy)) {
                        int out_pid = 0, out_uid = 0;
                        if (engine_deploy_training(db, world->player_nation.id, it->id,
                                                   *selected_province_id, &out_pid, &out_uid,
                                                   hud->status_msg, sizeof(hud->status_msg)) == 0) {
                            if (out_pid > 0) *selected_province_id = out_pid;
                            if (out_uid > 0) {
                                hud->selected_unit_ids[0] = out_uid;
                                hud->selected_unit_count = 1;
                            }
                            if (out_pid > 0 && camera) {
                                const DbProvince *dp = world_find_province(world, out_pid);
                                if (dp) {
                                    camera->target = (Vector2){(float)dp->center_x, (float)dp->center_y};
                                }
                            }
                            dirty = true;
                        }
                        hud->status_timer = 3.5f;
                    }
                    Rectangle can_r = {(float)(x + w - ui_s(34)), (float)(y + ui_s(45)),
                                       (float)ui_s(24), (float)ui_s(22)};
                    if (ui_button(can_r, "X", false)) {
                        engine_cancel_training(db, world->player_nation.id, it->id,
                                               hud->status_msg, sizeof(hud->status_msg));
                        hud->status_timer = 2.5f;
                        dirty = true;
                    }

                    y += step_c;
                }
            }
        } else {
            sqlite3 *raw = db_raw_handle(db);
            ui_draw_text(i18n_t("Armies:", "Армии:"), x, y + ui_s(3), 11, COL_ACCENT);
            if (ui_button((Rectangle){(float)(x + w - ui_s(88)), (float)y, (float)ui_s(88), (float)ui_s(19)},
                          i18n_t("+ Army", "+ Армия"), false) && raw) {
                if (create_new_army_with_selection(hud, db, world->player_nation.id, false)) {
                    dirty = true;
                }
            }
            y += ui_s(24);

            if (g_army_count == 0) {
                ui_draw_text(i18n_t("No armies yet. Click '+ Army' to create one.",
                                    "Армий нет. Нажмите «+ Армия», чтобы создать."),
                             x, y + ui_s(2), 10, COL_TEXT_DIM);
                y += ui_s(18);
            } else {
                int a_row_h = ui_s(40);
                int a_gap = ui_s(4);
                int a_step = a_row_h + a_gap;
                int a_vis = 3;
                if (g_army_count < a_vis) a_vis = g_army_count;
                int a_box_h = a_vis * a_step - a_gap;
                Rectangle a_area = {(float)x, (float)y, (float)w, (float)a_box_h};
                if (!g_modal_block && CheckCollisionPointRec(mouse, a_area) && wheel != 0.0f) {
                    g_army_list_scroll -= (int)wheel;
                    wheel = 0.0f;
                }
                int a_max_sc = g_army_count > a_vis ? g_army_count - a_vis : 0;
                if (g_army_list_scroll < 0) g_army_list_scroll = 0;
                if (g_army_list_scroll > a_max_sc) g_army_list_scroll = a_max_sc;

                for (int ai = g_army_list_scroll; ai < g_army_count && ai < g_army_list_scroll + a_vis; ai++) {
                    const DbArmy *army = &g_armies[ai];
                    Color acol = map_parse_hex_color(army->color_hex);
                    bool all_sel = army_has_all_units_selected(hud, world, army->id);

                    Rectangle card = {(float)x, (float)y, (float)w, (float)a_row_h};
                    DrawRectangleRec(card, COL_BG_CARD);
                    DrawRectangleLinesEx(card, 1.0f, all_sel ? COL_GREEN : COL_BORDER);
                    DrawRectangle(x, y, ui_s(4), a_row_h, acol);

                    Rectangle sel_area = {(float)(x + ui_s(4)), (float)y, (float)(w - ui_s(144)), (float)ui_s(20)};
                    if (!g_modal_block && CheckCollisionPointRec(mouse, sel_area)) {
                        DrawRectangleRec(sel_area, (Color){44, 52, 62, 160});
                        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                            select_army_units(hud, world, army->id);
                        }
                    }

                    char ahdr[96];
                    snprintf(ahdr, sizeof(ahdr), "%s (%d)", army->name, army->unit_count);
                    ui_draw_text(ahdr, x + ui_s(10), y + ui_s(4), 11, all_sel ? COL_GREEN : COL_TEXT);

                    char cbtn_lbl[72];
                    if (army->commander_id > 0 && army->commander_name[0] != '\0') {
                        snprintf(cbtn_lbl, sizeof(cbtn_lbl), "%s", army->commander_name);
                    } else {
                        snprintf(cbtn_lbl, sizeof(cbtn_lbl), "%s", i18n_t("No cmdr", "Без ком."));
                    }
                    Rectangle cbtn = {(float)(x + ui_s(10)), (float)(y + ui_s(20)),
                                      (float)(w - ui_s(154)), (float)ui_s(16)};
                    if (!g_modal_block && CheckCollisionPointRec(mouse, cbtn)) {
                        if (army->commander_id > 0) {
                            snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                                     "%s | ATK +%.0f%% DEF +%.0f%% SPD +%.0f%% SUP +%.0f%%",
                                     army->commander_name,
                                     army->attack_bonus * 100.0,
                                     army->defense_bonus * 100.0,
                                     army->speed_bonus * 100.0,
                                     army->supply_bonus * 100.0);
                        } else {
                            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                                     i18n_t("Click to assign commander", "Клик — назначить командующего"));
                        }
                    }
                    if (ui_button(cbtn, cbtn_lbl, army->commander_id > 0) && raw) {
                        int next_cmdr = 0;
                        if (g_commander_count > 0) {
                            int cur_idx = -1;
                            for (int c = 0; c < g_commander_count; c++) {
                                if (g_commanders[c].id == army->commander_id) {
                                    cur_idx = c;
                                    break;
                                }
                            }
                            for (int step = 1; step <= g_commander_count; step++) {
                                int cidx = (cur_idx + step);
                                if (cidx >= g_commander_count) {
                                    next_cmdr = 0;
                                    break;
                                }
                                int cid = g_commanders[cidx].id;
                                bool taken = false;
                                for (int aj = 0; aj < g_army_count; aj++) {
                                    if (g_armies[aj].id != army->id && g_armies[aj].commander_id == cid) {
                                        taken = true;
                                        break;
                                    }
                                }
                                if (!taken) {
                                    next_cmdr = cid;
                                    break;
                                }
                            }
                        }
                        if (db_assign_army_commander(raw, world->player_nation.id, army->id, next_cmdr) == 0) {
                            refresh_army_cache(db, world->player_nation.id);
                            dirty = true;
                        }
                    }

                    Rectangle abtn = {(float)(x + w - ui_s(134)), (float)(y + ui_s(10)),
                                      (float)ui_s(102), (float)ui_s(20)};
                    if (ui_button(abtn, i18n_t("Assign sel.", "Назн. выбр."), hud->selected_unit_count > 0) && raw) {
                        if (hud->selected_unit_count > 0) {
                            if (db_assign_units_to_army(raw, world->player_nation.id,
                                                        hud->selected_unit_ids, hud->selected_unit_count,
                                                        army->id) == 0) {
                                refresh_army_cache(db, world->player_nation.id);
                                snprintf(hud->status_msg, sizeof(hud->status_msg),
                                         i18n_t("Assigned %d div. to %s", "Назначено %d див. в %s"),
                                         hud->selected_unit_count, army->name);
                                sync_army_frontline_after_assign(db, world->player_nation.id, army->id, hud);
                                hud->status_timer = 2.5f;
                                dirty = true;
                            }
                        } else {
                            snprintf(hud->status_msg, sizeof(hud->status_msg), "%s",
                                     i18n_t("Select divisions on the map first",
                                            "Сначала выберите дивизии на карте"));
                            hud->status_timer = 2.5f;
                        }
                    }

                    Rectangle dbtn = {(float)(x + w - ui_s(26)), (float)(y + ui_s(10)),
                                      (float)ui_s(20), (float)ui_s(20)};
                    if (ui_button(dbtn, "X", false) && raw) {
                        if (db_delete_army(raw, world->player_nation.id, army->id) == 0) {
                            hud_set_army_frontline(army->id, 0);
                            refresh_army_cache(db, world->player_nation.id);
                            snprintf(hud->status_msg, sizeof(hud->status_msg), "%s",
                                     i18n_t("Army deleted", "Армия удалена"));
                            hud->status_timer = 2.0f;
                            dirty = true;
                        }
                    }

                    y += a_step;
                }
            }

            DrawLine(x, y + ui_s(2), x + w, y + ui_s(2), COL_BORDER);
            y += ui_s(8);

            ui_draw_text(i18n_t("Player Divisions (click to focus on map):",
                                "Дивизии игрока (клик — переход на карте):"), x, y, 11, COL_TEXT_DIM);
            y += ui_s(18);

            int my_indices[256];
            int my_count = 0;
            for (int i = 0; i < world->unit_count; i++) {
                if (world->units[i].nation_id == world->player_nation.id) my_indices[my_count++] = i;
            }
            int step_y = ui_s(18);
            if (wheel != 0.0f) hud->army_scroll -= (int)wheel * 2;
            int vis = (max_y - y) / (step_y > 1 ? step_y : 1);
            if (vis < 1) vis = 1;
            int max_sc = my_count > vis ? my_count - vis : 0;
            if (hud->army_scroll < 0) hud->army_scroll = 0;
            if (hud->army_scroll > max_sc) hud->army_scroll = max_sc;

            for (int k = hud->army_scroll; k < my_count && y + ui_s(17) <= max_y; k++) {
                const DbUnit *u = &world->units[my_indices[k]];
                const DbProvince *p = world_find_province(world, u->province_id);
                const DbProvince *t = u->target_province_id > 0
                                        ? world_find_province(world, u->target_province_id)
                                        : NULL;

                Rectangle row = {(float)(x - ui_s(3)), (float)(y - 1), (float)(w + ui_s(6)), (float)ui_s(16)};
                bool hov = !g_modal_block && CheckCollisionPointRec(mouse, row);
                if (hov) DrawRectangleRec(row, (Color){44, 52, 62, 180});
                if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && p) {
                    *selected_province_id = p->id;
                    hud->selected_unit_ids[0] = u->id;
                    hud->selected_unit_count = 1;
                    if (camera) camera->target = (Vector2){(float)p->center_x, (float)p->center_y};
                }

                int text_x = x;
                if (u->army_id > 0) {
                    DrawRectangle(x, y + ui_s(2), ui_s(3), ui_s(11), army_color_for_id(u->army_id));
                    text_x = x + ui_s(7);
                }

                char line[220];
                if (t) {
                    snprintf(line, sizeof(line), "#%d %s  %s → %s",
                             u->id, i18n_template_name(u->template_name),
                             p ? i18n_province_name(p->name) : "?", i18n_province_name(t->name));
                } else {
                    snprintf(line, sizeof(line), "#%d %s  @ %s%s",
                             u->id, i18n_template_name(u->template_name),
                             p ? i18n_province_name(p->name) : "?",
                             u->is_encircled ? i18n_t(" [ENC]", " [КОТЁЛ]") : "");
                }
                ui_draw_text(line, text_x, y + ui_s(1), 10, u->is_encircled ? COL_RED : COL_TEXT);
                y += step_y;
            }
        }
    } else if (hud->active_drawer == HUD_DRAWER_RESOURCES) {
        const DbNationEconomy *e = &world->player_econ;
        char main_v[48], detail[128];

        int raw_need = e->assigned_mil_factories;
        int raw_net = e->raw_materials - raw_need;
        snprintf(main_v, sizeof(main_v), "%d  (%+d)", e->raw_materials, raw_net);
        snprintf(detail, sizeof(detail), i18n_t(
            "Output: %d   |   Factories demand: %d   (Industry & gear)",
            "Добыча: %d   |   Расход заводов: %d   (Производство и стройка)"),
                 e->raw_materials, raw_need);
        draw_resource_card(x, y, w, ui_s(84), ICON_RAW_MATERIALS,
                           i18n_t("Raw Materials", "Сырьё"),
                           main_v, detail,
                           raw_net >= 0 ? i18n_t("SURPLUS", "ПРОФИЦИТ") : i18n_t("DEFICIT", "ДЕФИЦИТ"),
                           raw_net >= 0 ? COL_GREEN : COL_RED);
        y += ui_s(94);

        snprintf(main_v, sizeof(main_v), "%d", e->fuel);
        snprintf(detail, sizeof(detail), i18n_t(
            "Controlled oil fields output: %d   (Armor & motorized)",
            "Добыча нефти: %d   (Снабжение танков и моторизации)"),
                 e->fuel);
        draw_resource_card(x, y, w, ui_s(84), ICON_FUEL,
                           i18n_t("Fuel / Oil", "Топливо / Нефть"),
                           main_v, detail,
                           e->fuel >= 4 ? i18n_t("STABLE", "НОРМА") : i18n_t("LOW", "МАЛО"),
                           e->fuel >= 4 ? COL_GREEN : COL_ORANGE);
        y += ui_s(94);

        int food_net = e->food - e->food_demand;
        bool food_empty = (e->food_stock <= 0.001);
        bool food_reserve = (!food_empty && food_net < 0);
        snprintf(main_v, sizeof(main_v), "%+d  (%s: %.0f)",
                 food_net, i18n_t("stock", "запас"), e->food_stock);
        snprintf(detail, sizeof(detail), i18n_t(
            "Farms: %d   |   Army: %d   |   Starving days: %d",
            "Урожай: %d   |   Армия: %d   |   Дней без еды: %d"),
                 e->food, e->food_demand, world->player_nation.food_deficit_days);
        const char *food_status = food_empty ? i18n_t("FAMINE", "ГОЛОД")
                                : (food_reserve ? i18n_t("RESERVES", "ИЗ РЕЗЕРВА")
                                                : i18n_t("SURPLUS", "ПРОФИЦИТ"));
        Color food_col = food_empty ? COL_RED : (food_reserve ? COL_ACCENT : COL_GREEN);
        draw_resource_card(x, y, w, ui_s(84), ICON_FOOD,
                           i18n_t("Food", "Продовольствие"),
                           main_v, detail, food_status, food_col);
        y += ui_s(94);

        int bud_net = e->budget_income - e->army_upkeep;
        snprintf(main_v, sizeof(main_v), "%.0f  (%+d)", e->budget_treasury, bud_net);
        snprintf(detail, sizeof(detail), i18n_t(
            "Income: +%d   |   Army upkeep: -%d   (Saved to treasury daily)",
            "Доход: +%d   |   Армия: -%d   (Копится в казне каждый день)"),
                 e->budget_income, e->army_upkeep);
        draw_resource_card(x, y, w, ui_s(84), ICON_BUDGET,
                           i18n_t("Budget", "Бюджет"),
                           main_v, detail,
                           bud_net >= 0 ? i18n_t("PROFIT", "ПРОФИЦИТ") : i18n_t("DEFICIT", "ДЕФИЦИТ"),
                           bud_net >= 0 ? COL_ACCENT : COL_RED);
    } else if (hud->active_drawer == HUD_DRAWER_CONSTRUCTION) {
        char hdr[128];
        snprintf(hdr, sizeof(hdr),
                 i18n_t("Civilian Factories: %d  (max 10 CIV / project)",
                        "Гражданские фабрики: %d  (до 10 ГЗ на объект)"),
                 world->player_econ.factories_civ);
        ui_draw_text(hdr, x, y, 12, COL_ACCENT);
        y += ui_s(24);

        float bw3 = ((float)w - (float)ui_s(12)) / 3.0f;
        bool act_civ = (strcmp(hud->active_build_type, "CIV") == 0);
        bool act_mil = (strcmp(hud->active_build_type, "MIL") == 0);
        bool act_dock = (strcmp(hud->active_build_type, "DOCKYARD") == 0);
        bool act_port = (strcmp(hud->active_build_type, "PORT") == 0);
        bool act_airf = (strcmp(hud->active_build_type, "AIRFIELD") == 0);
        bool act_inf = (strcmp(hud->active_build_type, "INFRA") == 0);
        bool act_rail = (strcmp(hud->active_build_type, "RAIL") == 0);
        bool act_hub = (strcmp(hud->active_build_type, "HUB") == 0);

        if (ui_button((Rectangle){(float)x, (float)y, bw3, (float)ui_s(22)},
                      i18n_t("+CIV (1560)", "+ГЗ (1560)"), act_civ)) {
            snprintf(hud->active_build_type, sizeof(hud->active_build_type), "%s", act_civ ? "" : "CIV");
        }
        if (ui_button((Rectangle){(float)x + bw3 + (float)ui_s(6), (float)y, bw3, (float)ui_s(22)},
                      i18n_t("+MIL (1300)", "+ВЗ (1300)"), act_mil)) {
            snprintf(hud->active_build_type, sizeof(hud->active_build_type), "%s", act_mil ? "" : "MIL");
        }
        if (ui_button((Rectangle){(float)x + (bw3 + (float)ui_s(6)) * 2.0f, (float)y, bw3, (float)ui_s(22)},
                      i18n_t("+DOCK (1300)", "+Верфь (1300)"), act_dock)) {
            snprintf(hud->active_build_type, sizeof(hud->active_build_type), "%s", act_dock ? "" : "DOCKYARD");
        }
        y += ui_s(27);

        if (ui_button((Rectangle){(float)x, (float)y, bw3, (float)ui_s(22)},
                      i18n_t("+INF (910)", "+ИНФ (910)"), act_inf)) {
            snprintf(hud->active_build_type, sizeof(hud->active_build_type), "%s", act_inf ? "" : "INFRA");
        }
        if (ui_button((Rectangle){(float)x + bw3 + (float)ui_s(6), (float)y, bw3, (float)ui_s(22)},
                      i18n_t("+RAIL (130)", "+ЖД (130)"), act_rail)) {
            snprintf(hud->active_build_type, sizeof(hud->active_build_type), "%s", act_rail ? "" : "RAIL");
        }
        if (ui_button((Rectangle){(float)x + (bw3 + (float)ui_s(6)) * 2.0f, (float)y, bw3, (float)ui_s(22)},
                      i18n_t("+HUB (2340)", "+ЦС (2340)"), act_hub)) {
            snprintf(hud->active_build_type, sizeof(hud->active_build_type), "%s", act_hub ? "" : "HUB");
        }
        y += ui_s(27);

        if (ui_button((Rectangle){(float)x, (float)y, bw3, (float)ui_s(22)},
                      i18n_t("+PORT (2000)", "+Порт (2000)"), act_port)) {
            snprintf(hud->active_build_type, sizeof(hud->active_build_type), "%s", act_port ? "" : "PORT");
        }
        if (ui_button((Rectangle){(float)x + bw3 + (float)ui_s(6), (float)y, bw3, (float)ui_s(22)},
                      i18n_t("+AF (1000)", "+Аэр (1000)"), act_airf)) {
            snprintf(hud->active_build_type, sizeof(hud->active_build_type), "%s", act_airf ? "" : "AIRFIELD");
        }
        y += ui_s(28);

        if (hud->active_build_type[0] != '\0') {
            char bhint[128];
            snprintf(bhint, sizeof(bhint),
                     i18n_t("Build mode: %s — click a green province on the map",
                            "Режим стройки: %s — кликните зелёную провинцию на карте"),
                     hud->active_build_type);
            ui_draw_text(bhint, x, y + ui_s(2), 11, COL_GREEN);
            y += ui_s(20);
        } else {
            ui_draw_text(i18n_t("Select a building type above, then click a province.",
                                "Выберите тип постройки выше, затем кликните провинцию."),
                         x, y + ui_s(2), 11, COL_TEXT_DIM);
            y += ui_s(20);
        }
        DrawLine(x, y, x + w, y, COL_BORDER);
        y += ui_s(8);

        if (world->construction_count == 0) {
            ui_draw_text(i18n_t("Queue is empty. Build CIV/MIL/INF/RAIL/HUB above or in inspector.",
                                "Очередь пуста. Стройте ГЗ/ВЗ/ИНФ/ЖД/ЦС выше или в инспекторе."),
                         x, y + ui_s(10), 11, COL_TEXT_DIM);
        } else {
            int card_h = ui_s(58);
            int step_c = card_h + ui_s(8);
            int vis = (max_y - y) / (step_c > 1 ? step_c : 1);
            if (vis < 1) vis = 1;
            if (wheel != 0.0f) hud->construction_scroll -= (int)wheel;
            int max_sc = world->construction_count > vis ? world->construction_count - vis : 0;
            if (hud->construction_scroll < 0) hud->construction_scroll = 0;
            if (hud->construction_scroll > max_sc) hud->construction_scroll = max_sc;

            for (int i = hud->construction_scroll; i < world->construction_count && y + card_h <= max_y; i++) {
                const DbConstructionItem *it = &world->construction_queue[i];
                bool is_rail  = (strcmp(it->building_type, "RAIL") == 0);
                bool is_hub   = (strcmp(it->building_type, "HUB") == 0);
                bool is_infra = (strcmp(it->building_type, "INFRA") == 0);
                bool is_mil   = (strcmp(it->building_type, "MIL") == 0);
                bool is_dock  = (strcmp(it->building_type, "DOCKYARD") == 0);
                bool is_port  = (strcmp(it->building_type, "PORT") == 0);
                bool is_airf  = (strcmp(it->building_type, "AIRFIELD") == 0);
                Color bcol = is_airf ? (Color){142, 214, 168, 255}
                           : (is_port ? (Color){84, 192, 232, 255}
                           : (is_dock ? (Color){72, 138, 214, 255}
                           : (is_rail ? (Color){154, 186, 214, 255}
                           : (is_hub ? (Color){82, 186, 162, 255}
                           : (is_infra ? COL_BLUE
                           : (is_mil ? COL_GREEN : COL_ACCENT))))));
                HudIconType bicon = (is_port || is_dock || is_hub) ? ICON_HUB
                                  : (is_rail ? ICON_RAIL
                                  : (is_infra ? ICON_INFRA
                                  : (is_mil ? ICON_MIL_FACTORY : ICON_CIV_FACTORY)));

                Rectangle card = {(float)x, (float)y, (float)w, (float)card_h};
                DrawRectangleRec(card, COL_BG_CARD);
                DrawRectangleLinesEx(card, 1.0f, COL_BORDER);
                DrawRectangle(x, y, ui_s(4), card_h, bcol);

                draw_hud_icon(bicon, (float)(x + ui_s(10)), (float)(y + ui_s(7)), (float)ui_s(16));

                char title_ln[160];
                if (is_rail) {
                    snprintf(title_ln, sizeof(title_ln), "%s ↔ %s  —  %s",
                             i18n_province_name(it->province_name),
                             i18n_province_name(it->target_name),
                             i18n_t("Railway", "Ж/Д"));
                } else {
                    snprintf(title_ln, sizeof(title_ln), "%s  —  %s",
                             i18n_province_name(it->province_name),
                             is_airf ? i18n_t("Airfield", "Аэродром")
                                     : (is_port ? i18n_t("Naval Port", "Порт")
                                                : (is_dock ? i18n_t("Dockyard", "Верфь")
                                                           : (is_hub ? i18n_t("Supply Hub", "Центр снабжения")
                                                                     : (is_infra ? i18n_t("Infrastructure", "Инфраструктура")
                                                                                 : (is_mil ? i18n_t("MIL Factory", "Военный завод")
                                                                                           : i18n_t("CIV Factory", "Гражд. фабрика")))))));
                }
                ui_draw_text(title_ln, x + ui_s(32), y + ui_s(8), 12, COL_TEXT);

                char info_ln[64];
                if (it->assigned_civ > 0) {
                    double rate = (double)it->assigned_civ * (1.0 + (double)it->province_infra * 0.1);
                    double rem = it->cost - it->progress;
                    int days_left = rem > 0.0 ? (int)((rem + rate - 0.001) / rate) : 0;
                    if (days_left < 1) days_left = 1;
                    snprintf(info_ln, sizeof(info_ln),
                             i18n_t("%d CIV • ~%dd", "%d ГЗ • ~%d дн."),
                             it->assigned_civ, days_left);
                } else {
                    snprintf(info_ln, sizeof(info_ln), "%s", i18n_t("Queued", "В очереди"));
                }
                int iw = ui_measure_text(info_ln, 10);
                ui_draw_text(info_ln, x + w - iw - ui_s(36), y + ui_s(9), 10,
                             it->assigned_civ > 0 ? bcol : COL_TEXT_DIM);

                draw_progress_bar((Rectangle){(float)(x + ui_s(10)), (float)(y + ui_s(34)),
                                              (float)(w - ui_s(48)), (float)ui_s(11)},
                                  it->progress, it->cost, bcol);

                if (ui_button((Rectangle){(float)(x + w - ui_s(32)), (float)(y + ui_s(28)),
                                          (float)ui_s(24), (float)ui_s(20)}, "X", false)) {
                    engine_cancel_construction(db, world->player_nation.id, it->id,
                                               hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 2.0f;
                    dirty = true;
                }
                y += step_c;
            }
        }
    } else if (hud->active_drawer == HUD_DRAWER_RESEARCH) {
        sqlite3 *raw = db_raw_handle(db);
        static int g_res_day = -1;
        static int g_res_nid = -1;
        static DbNationTech techs[16];
        static int tech_count = 0;
        if (raw && (g_res_day != world->game_day || g_res_nid != world->player_nation.id || dirty)) {
            tech_count = 0;
            db_load_nation_techs(raw, world->player_nation.id, techs, 16, &tech_count);
            g_res_day = world->game_day;
            g_res_nid = world->player_nation.id;
        }

        struct {
            const char *code;
            const char *en_name;
            const char *ru_name;
            const char *en_bonus;
            const char *ru_bonus;
            Color col;
            int branch;
        } defs[] = {
            {"MIL_INF_KIT",    "Infantry Equipment",  "Пехотное снаряжение",    "+5% soft atk/def", "+5% пех. атк/защ", COL_BLUE,   0},
            {"MIL_TRUCK",      "Trucks",              "Грузовики",              "+3% speed",        "+3% скорость",     COL_GREEN,  0},
            {"MIL_TANK",       "Tanks",               "Танки",                  "+7% hard atk/def","+7% броне. атк/защ", COL_ORANGE, 0},
            {"INDUSTRY_SLOTS", "Industrial Dev.",     "Развитие промышленности","+2 slots",         "+2 слота",         COL_ACCENT, 1},
            {"INDUSTRY_EFF",   "Industrial Eff.",     "Индустр. эффективность", "+10% build speed", "+10% скорость",    COL_BLUE,   1},
            {"NAV_DD",         "Destroyers",          "Эсминцы (1..3)",         "+ctrl/+spd/+dmg",  "+контр/+скор/+урон", COL_BLUE, 2},
            {"NAV_BB",         "Battleships",         "Линкоры (1..3)",         "+dmg/+arm/+spd",   "+урон/+брон/+скор", COL_ORANGE, 2},
            {"AIR_FIGHTER",    "Fighters",            "Истребители (1..3)",     "+10% air pow",     "+10% возд. бой",    COL_BLUE, 3},
            {"AIR_CAS",        "Close Air Support",   "Штурмовики (1..3)",      "+10% CAS dmg",     "+10% штурм. урон",  COL_GREEN, 3},
            {"AIR_STRAT",      "Strat. Bombers",      "Страт. бомб. (1..3)",    "+10% bomb dmg",    "+10% бомб. урон",   COL_ORANGE, 3}
        };

        static int g_research_scroll = 0;
        int card_h = ui_s(56);
        int gap_y = ui_s(6);
        int hdr_h = ui_s(18);
        int branch_gap = ui_s(6);
        int total_h = 4 * hdr_h + 10 * (card_h + gap_y) + 3 * branch_gap;
        int view_h = max_y - y;
        if (view_h < ui_s(80)) view_h = ui_s(80);
        int max_scroll = total_h > view_h ? total_h - view_h : 0;
        if (wheel != 0.0f) {
            g_research_scroll -= (int)(wheel * (float)ui_s(36));
        }
        if (g_research_scroll < 0) g_research_scroll = 0;
        if (g_research_scroll > max_scroll) g_research_scroll = max_scroll;

        int active_slots = 0;
        for (int t = 0; t < tech_count; t++) {
            if (techs[t].progress > 0.0) active_slots++;
        }
        char slots_hdr[64];
        snprintf(slots_hdr, sizeof(slots_hdr), "%s: %d / 5",
                 i18n_t("Research slots", "Ячейки исследования"), active_slots);
        ui_draw_text(slots_hdr, x, y, 12, active_slots >= 5 ? COL_ORANGE : COL_ACCENT);
        y += ui_s(20);

        int clip_top = y;
        view_h = max_y - y;
        if (view_h < ui_s(80)) view_h = ui_s(80);
        max_scroll = total_h > view_h ? total_h - view_h : 0;
        if (g_research_scroll > max_scroll) g_research_scroll = max_scroll;
        int draw_y = y - g_research_scroll;
        BeginScissorMode(x - ui_s(2), clip_top, w + ui_s(4), view_h);

        for (int branch = 0; branch < 4; branch++) {
            ui_draw_text(branch == 0 ? i18n_t("Military Branch", "Военная ветка")
                       : (branch == 1 ? i18n_t("Industry Branch", "Промышленная ветка")
                       : (branch == 2 ? i18n_t("Naval Branch", "Флотская ветка")
                                      : i18n_t("Aviation Branch", "Авиационная ветка"))),
                         x, draw_y, 12, COL_ACCENT);
            draw_y += hdr_h;

            for (int d = 0; d < 10; d++) {
                if (defs[d].branch != branch) continue;
                int max_lvl = (strcmp(defs[d].code, "NAV_DD") == 0 ||
                               strcmp(defs[d].code, "NAV_BB") == 0 ||
                               strcmp(defs[d].code, "AIR_FIGHTER") == 0 ||
                               strcmp(defs[d].code, "AIR_CAS") == 0 ||
                               strcmp(defs[d].code, "AIR_STRAT") == 0) ? 3 : 5;
                int level = 0;
                double progress = 0.0;
                for (int t = 0; t < tech_count; t++) {
                    if (strcmp(techs[t].tech_code, defs[d].code) == 0) {
                        level = techs[t].level;
                        progress = techs[t].progress;
                        break;
                    }
                }

                Rectangle card = {(float)x, (float)draw_y, (float)w, (float)card_h};
                DrawRectangleRec(card, COL_BG_CARD);
                DrawRectangleLinesEx(card, 1.0f, COL_BORDER);
                DrawRectangle(x, draw_y, ui_s(4), card_h, defs[d].col);

                ui_draw_text(i18n_t(defs[d].en_name, defs[d].ru_name),
                             x + ui_s(10), draw_y + ui_s(6), 12, COL_TEXT);

                char lv_buf[32];
                snprintf(lv_buf, sizeof(lv_buf), "Lv %d/%d", level, max_lvl);
                int lv_w = ui_measure_text(lv_buf, 11);
                ui_draw_text(lv_buf, x + w - lv_w - ui_s(10), draw_y + ui_s(7), 11,
                             level >= max_lvl ? COL_GREEN : COL_ACCENT);

                ui_draw_text(i18n_t(defs[d].en_bonus, defs[d].ru_bonus),
                             x + ui_s(10), draw_y + ui_s(24), 10, COL_TEXT_DIM);

                if (progress > 0.0) {
                    Rectangle pbar = {(float)(x + ui_s(10)), (float)(draw_y + ui_s(41)),
                                      (float)(w - ui_s(132)), (float)ui_s(10)};
                    draw_progress_bar(pbar, progress, 100.0, defs[d].col);
                    char pbuf[16];
                    snprintf(pbuf, sizeof(pbuf), "%.0f%%", progress);
                    ui_draw_text(pbuf, x + w - ui_s(118), draw_y + ui_s(40), 10, defs[d].col);
                }

                Rectangle btn_r = {(float)(x + w - ui_s(96)), (float)(draw_y + ui_s(31)),
                                   (float)ui_s(88), (float)ui_s(21)};
                const char *btn_lbl = level >= max_lvl
                                          ? i18n_t("MAX", "МАКС")
                                          : (progress > 0.0 ? i18n_t("Active", "В работе")
                                                            : i18n_t("Research", "Исследовать"));
                bool in_clip = (btn_r.y >= (float)clip_top && btn_r.y + btn_r.height <= (float)(clip_top + view_h));
                bool slots_full = (active_slots >= 5 && progress <= 0.0 && level < max_lvl);
                if (slots_full) btn_lbl = i18n_t("No slots", "Нет ячеек");
                bool can_start = (raw != NULL && in_clip && level < max_lvl && progress <= 0.0 && active_slots < 5);
                if (ui_button(btn_r, btn_lbl, progress > 0.0) && can_start) {
                    if (engine_start_research(raw, world->player_nation.id, defs[d].code,
                                              hud->status_msg, (int)sizeof(hud->status_msg)) == 0) {
                        g_res_day = -1;
                        dirty = true;
                    }
                    hud->status_timer = 3.0f;
                }

                draw_y += card_h + gap_y;
            }
            if (branch < 3) draw_y += branch_gap;
        }
        EndScissorMode();
    }
    return dirty;
}

static bool is_build_event_type(const char *t) {
    if (!t) return false;
    return strcmp(t, "BUILD") == 0 ||
           strcmp(t, "CONSTRUCTION") == 0 ||
           strcmp(t, "FACTORY") == 0 ||
           strcmp(t, "INFRA") == 0 ||
           strcmp(t, "RAIL") == 0 ||
           strcmp(t, "HUB") == 0;
}

static bool is_global_news_event_type(const char *t) {
    if (!t) return false;
    return strcmp(t, "WAR") == 0 ||
           strcmp(t, "ALLIANCE") == 0 ||
           strcmp(t, "PEACE") == 0 ||
           strcmp(t, "EMBARGO") == 0 ||
           strcmp(t, "CAPITULATION") == 0;
}

static bool is_tag_word_char(char c) {
    return (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9');
}

static bool desc_mentions_player_tag(const char *desc, const char *tag) {
    if (!desc || !tag || tag[0] == '\0') return false;
    size_t tlen = strlen(tag);
    const char *p = desc;
    while ((p = strstr(p, tag)) != NULL) {
        bool left_ok = (p == desc) || !is_tag_word_char(*(p - 1));
        bool right_ok = !is_tag_word_char(p[tlen]);
        if (left_ok && right_ok) return true;
        p += 1;
    }
    return false;
}

static void push_toast(HudState *hud, const char *event_type, const char *text) {
    if (is_build_event_type(event_type)) return;
    for (int i = HUD_MAX_TOASTS - 1; i > 0; i--) {
        hud->toasts[i] = hud->toasts[i - 1];
    }
    snprintf(hud->toasts[0].event_type, sizeof(hud->toasts[0].event_type), "%s", event_type);
    snprintf(hud->toasts[0].text, sizeof(hud->toasts[0].text), "%s", text);
    hud->toasts[0].timer = strcmp(event_type, "CAPITULATION") == 0 ? 8.0f : 5.0f;
}

void hud_sync_events(HudState *hud, const WorldSnapshot *world, bool initial_load) {
    if (!hud || !world) return;
    hud->at_war = world->at_war;
    if (!hud->at_war) {
        hud->war_open = false;
    }
    if (world->event_count <= 0) return;
    int max_id = hud->last_seen_event_id;
    for (int i = 0; i < world->event_count; i++) {
        if (world->events[i].id > max_id) max_id = world->events[i].id;
    }
    if (initial_load) {
        hud->last_seen_event_id = max_id;
        return;
    }
    for (int i = world->event_count - 1; i >= 0; i--) {
        const DbEvent *e = &world->events[i];
        if (e->id <= hud->last_seen_event_id) continue;
        if (!is_build_event_type(e->event_type) &&
            (is_global_news_event_type(e->event_type) ||
             desc_mentions_player_tag(e->description, world->player_nation.tag))) {
            push_toast(hud, e->event_type, e->description);
        }
        if (strcmp(e->event_type, "CAPITULATION") == 0) {
            hud->modal_active = true;
            snprintf(hud->modal_title, sizeof(hud->modal_title), "%s",
                     i18n_t("CAPITULATION", "КАПИТУЛЯЦИЯ"));
            i18n_format_event_desc(e->description, hud->modal_body, (int)sizeof(hud->modal_body));
            snprintf(hud->modal_date, sizeof(hud->modal_date), "%s", world->game_date);
        }
    }
    hud->last_seen_event_id = max_id;
}

static void draw_event_toasts(const HudState *hud, int screen_w) {
    if (hud->escalation_open) return;
    int y = HUD_BAR_TOTAL + ui_s(12);
    int tw_box = ui_s(360);
    int x = screen_w - tw_box - ui_s(12);

    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        const HudToast *t = &hud->toasts[i];
        if (t->timer <= 0.0f) continue;
        Color accent = COL_ACCENT;
        if (strcmp(t->event_type, "CAPITULATION") == 0) accent = COL_RED;
        else if (strcmp(t->event_type, "WAR") == 0)     accent = COL_RED;
        else if (strcmp(t->event_type, "ALLIANCE") == 0) accent = COL_BLUE;
        else if (strcmp(t->event_type, "CAPTURE") == 0) accent = COL_GREEN;

        float alpha_f = t->timer < 1.0f ? t->timer : 1.0f;
        unsigned char a = (unsigned char)(238.0f * alpha_f);
        Rectangle r = {(float)x, (float)y, (float)tw_box, (float)ui_s(42)};
        DrawRectangleRec(r, (Color){24, 28, 35, a});
        DrawRectangle(x, y, ui_s(4), ui_s(42), (Color){accent.r, accent.g, accent.b, a});
        DrawRectangleLinesEx(r, 1.0f, (Color){COL_BORDER.r, COL_BORDER.g, COL_BORDER.b, a});

        ui_draw_text(i18n_event_type(t->event_type), x + ui_s(12), y + ui_s(6), 11, (Color){accent.r, accent.g, accent.b, a});
        char tdesc[256];
        i18n_format_event_desc(t->text, tdesc, (int)sizeof(tdesc));
        draw_wrapped_text(tdesc, x + ui_s(12), y + ui_s(20), tw_box - ui_s(20), 11, (Color){COL_TEXT.r, COL_TEXT.g, COL_TEXT.b, a});
        y += ui_s(50);
    }
}

static void draw_player_capitulation_modal(HudState *hud, const WorldSnapshot *world,
                                           int screen_w, int screen_h) {
    DrawRectangle(0, 0, screen_w, screen_h, (Color){0, 0, 0, 175});

    float mw = (float)ui_s(500);
    float mh = (float)ui_s(210);
    Rectangle box = {((float)screen_w - mw) * 0.5f, ((float)screen_h - mh) * 0.5f, mw, mh};
    DrawRectangleRec(box, (Color){24, 27, 34, 254});
    DrawRectangle((int)box.x, (int)box.y, (int)mw, ui_s(38), (Color){136, 38, 42, 255});
    DrawRectangleLinesEx(box, 2.0f, COL_ACCENT);

    const char *title = i18n_t("Your Nation Has Capitulated", "Ваша держава капитулировала");
    int tw = ui_measure_text(title, 16);
    ui_draw_text(title, (int)(box.x + (mw - (float)tw) * 0.5f),
                 (int)(box.y + (float)ui_s(11)), 16, COL_TEXT);

    char body[256];
    const char *nname = i18n_nation_name(world->player_nation.tag, world->player_nation.name);
    if (world->player_nation.leader_name[0] != '\0') {
        snprintf(body, sizeof(body),
                 i18n_t("%s (%s) has lost control of all provinces.",
                        "%s (%s) потеряла контроль над всеми провинциями."),
                 nname, world->player_nation.leader_name);
    } else {
        snprintf(body, sizeof(body),
                 i18n_t("%s has lost control of all provinces.",
                        "%s потеряла контроль над всеми провинциями."),
                 nname);
    }
    draw_wrapped_text(body, (int)box.x + ui_s(24), (int)box.y + ui_s(66),
                      (int)mw - ui_s(48), 13, COL_TEXT);

    const char *sub = i18n_t("Choose to return to the main menu or continue observing.",
                             "Вы можете вернуться в главное меню или остаться наблюдателем.");
    draw_wrapped_text(sub, (int)box.x + ui_s(24), (int)box.y + ui_s(108),
                      (int)mw - ui_s(48), 11, COL_TEXT_DIM);

    float bw = (float)ui_s(170);
    float bh = (float)ui_s(32);
    float gap = (float)ui_s(24);
    float bx = box.x + (mw - bw * 2.0f - gap) * 0.5f;
    float by = box.y + mh - (float)ui_s(50);

    if (ui_button((Rectangle){bx, by, bw, bh},
                  i18n_t("Return to Menu", "Выйти в меню"), false)) {
        hud->return_to_menu = true;
        hud->modal_active = false;
    }
    if (ui_button((Rectangle){bx + bw + gap, by, bw, bh},
                  i18n_t("Observe", "Наблюдатель"), true)) {
        hud->observer_mode = true;
        hud->modal_active = false;
        hud->paused = false;
    }
}

static void draw_capitulation_modal(HudState *hud, int screen_w, int screen_h) {
    if (!hud->modal_active) return;
    DrawRectangle(0, 0, screen_w, screen_h, (Color){0, 0, 0, 150});

    float mw = (float)ui_s(460);
    float mh = (float)ui_s(180);
    Rectangle box = {((float)screen_w - mw) * 0.5f, ((float)screen_h - mh) * 0.5f, mw, mh};
    DrawRectangleRec(box, (Color){24, 27, 34, 252});
    DrawRectangle((int)box.x, (int)box.y, (int)mw, ui_s(34), (Color){128, 42, 46, 255});
    DrawRectangleLinesEx(box, 2.0f, COL_ACCENT);

    int tw = ui_measure_text(hud->modal_title, 16);
    ui_draw_text(hud->modal_title, (int)(box.x + (mw - (float)tw) * 0.5f), (int)(box.y + (float)ui_s(9)), 16, COL_TEXT);

    if (hud->modal_date[0] != '\0') {
        int dw = ui_measure_text(hud->modal_date, 11);
        ui_draw_text(hud->modal_date, (int)(box.x + (mw - (float)dw) * 0.5f), (int)(box.y + (float)ui_s(46)), 11, COL_ACCENT);
    }

    int bw = ui_measure_text(hud->modal_body, 14);
    if (bw <= (int)mw - ui_s(32)) {
        ui_draw_text(hud->modal_body, (int)(box.x + (mw - (float)bw) * 0.5f), (int)(box.y + (float)ui_s(76)), 14, COL_TEXT);
    } else {
        draw_wrapped_text(hud->modal_body, (int)box.x + ui_s(20), (int)box.y + ui_s(68), (int)mw - ui_s(40), 13, COL_TEXT);
    }

    float ok_w = (float)ui_s(120);
    float ok_h = (float)ui_s(30);
    Rectangle ok_btn = {box.x + (mw - ok_w) * 0.5f, box.y + mh - (float)ui_s(46), ok_w, ok_h};
    if (ui_button(ok_btn, i18n_t("OK", "Понятно"), true) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_ESCAPE)) {
        hud->modal_active = false;
    }
}

static void draw_status_banner(const HudState *hud, int screen_w) {
    char banner[256] = {0};
    Color col = COL_TEXT;

    if (hud->status_timer > 0.0f && hud->status_msg[0] != '\0') {
        snprintf(banner, sizeof(banner), "%s", hud->status_msg);
        col = COL_ACCENT;
    } else if (hud->frontline_pick_army_id > 0) {
        snprintf(banner, sizeof(banner), "%s",
                 i18n_t("Frontline mode: click a foreign province (Esc to cancel)",
                        "Линия фронта: кликните по чужой провинции (Esc — отмена)"));
        col = COL_ACCENT;
    } else if (hud->selected_unit_count > 0) {
        snprintf(banner, sizeof(banner), i18n_t(
            "Selected %d division(s) — Right-click adjacent province to move/attack",
            "Выбрано дивизий: %d — ПКМ по соседней провинции для приказа"),
                 hud->selected_unit_count);
        col = COL_GREEN;
    } else {
        return;
    }

    int tw = ui_measure_text(banner, 12);
    int bx = (screen_w - tw) / 2;
    int by = HUD_BAR_TOTAL + ui_s(10);
    DrawRectangle(bx - ui_s(12), by - ui_s(4), tw + ui_s(24), ui_s(24), COL_BG_PANEL);
    DrawRectangleLines(bx - ui_s(12), by - ui_s(4), tw + ui_s(24), ui_s(24), COL_BORDER);
    ui_draw_text(banner, bx, by, 12, col);
}

static bool draw_commander_popup(HudState *hud, HoIDB *db, const WorldSnapshot *world,
                                 int screen_w, int screen_h, int selected_province_id,
                                 bool toggled_this_frame) {
    if (g_cmdr_popup_army_id <= 0) return false;
    int army_idx = -1;
    for (int i = 0; i < g_army_count; i++) {
        if (g_armies[i].id == g_cmdr_popup_army_id) {
            army_idx = i;
            break;
        }
    }
    if (army_idx < 0) {
        g_cmdr_popup_army_id = 0;
        return false;
    }

    const DbArmy *army = &g_armies[army_idx];
    Rectangle r = commander_popup_rect(hud, screen_w, screen_h, selected_province_id);
    if (r.width <= 0.0f || r.height <= 0.0f) {
        g_cmdr_popup_army_id = 0;
        return false;
    }

    Vector2 m = GetMousePosition();
    if (!g_modal_block) {
        if (IsKeyPressed(KEY_ESCAPE)) {
            g_cmdr_popup_army_id = 0;
            return false;
        }
        if (!toggled_this_frame && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
            !CheckCollisionPointRec(m, r)) {
            g_cmdr_popup_army_id = 0;
            return false;
        }
    }

    DrawRectangleRec(r, COL_BG_PANEL);
    DrawRectangleLinesEx(r, 1.5f, COL_ACCENT);

    int x = (int)r.x + ui_s(8);
    int y = (int)r.y + ui_s(6);
    int w = (int)r.width - ui_s(16);
    int max_y = (int)(r.y + r.height) - ui_s(6);

    char hdr[128];
    snprintf(hdr, sizeof(hdr), "%s — %s", army->name, i18n_t("Commander", "Генерал"));
    ui_draw_text(hdr, x, y + ui_s(2), 11, COL_ACCENT);
    if (ui_button((Rectangle){(float)(x + w - ui_s(20)), (float)y, (float)ui_s(20), (float)ui_s(18)}, "x", false)) {
        g_cmdr_popup_army_id = 0;
        return false;
    }
    y += ui_s(22);
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += ui_s(4);

    bool dirty = false;
    sqlite3 *raw = db_raw_handle(db);

    int none_h = ui_s(24);
    Rectangle none_r = {(float)x, (float)y, (float)w, (float)none_h};
    bool none_act = (army->commander_id <= 0);
    bool none_hov = !g_modal_block && CheckCollisionPointRec(m, none_r);
    DrawRectangleRec(none_r, none_act ? COL_BG_BTN_ACT : (none_hov ? COL_BG_BTN_HOV : COL_BG_CARD));
    DrawRectangleLinesEx(none_r, 1.0f, none_act ? COL_ACCENT : COL_BORDER);
    ui_draw_text(i18n_t("No Commander", "Без генерала"), x + ui_s(8), y + ui_s(6), 11,
                 none_act ? COL_ACCENT : COL_TEXT_DIM);
    if (none_hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && raw) {
        if (db_assign_army_commander(raw, world->player_nation.id, army->id, 0) == 0) {
            refresh_army_cache(db, world->player_nation.id);
            snprintf(hud->status_msg, sizeof(hud->status_msg),
                     i18n_t("Commander removed from %s", "Генерал снят с %s"), army->name);
            hud->status_timer = 2.0f;
            dirty = true;
        }
        g_cmdr_popup_army_id = 0;
        return dirty;
    }
    y += none_h + ui_s(4);

    int row_h = ui_s(36);
    int step = row_h + ui_s(2);
    int vis = (max_y - y) / (step > 1 ? step : 1);
    if (vis < 1) vis = 1;
    if (!g_modal_block && CheckCollisionPointRec(m, r)) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) g_cmdr_popup_scroll -= (int)wheel;
    }
    int max_sc = g_commander_count > vis ? g_commander_count - vis : 0;
    if (g_cmdr_popup_scroll < 0) g_cmdr_popup_scroll = 0;
    if (g_cmdr_popup_scroll > max_sc) g_cmdr_popup_scroll = max_sc;

    for (int i = g_cmdr_popup_scroll; i < g_commander_count && y + row_h <= max_y; i++) {
        const DbCommander *cmdr = &g_commanders[i];
        const char *taken_army = NULL;
        for (int aj = 0; aj < g_army_count; aj++) {
            if (g_armies[aj].id != army->id && g_armies[aj].commander_id == cmdr->id) {
                taken_army = g_armies[aj].name;
                break;
            }
        }
        Rectangle row = {(float)x, (float)y, (float)w, (float)row_h};
        bool act = (army->commander_id == cmdr->id);
        bool hov = !g_modal_block && !taken_army && CheckCollisionPointRec(m, row);
        DrawRectangleRec(row, act ? COL_BG_BTN_ACT : (taken_army ? COL_BG_DARK : (hov ? COL_BG_BTN_HOV : COL_BG_CARD)));
        DrawRectangleLinesEx(row, act ? 1.5f : 1.0f, act ? COL_ACCENT : (hov ? COL_TEXT_DIM : COL_BORDER));

        ui_draw_text(cmdr->name, x + ui_s(8), y + ui_s(4), 11,
                     act ? COL_ACCENT : (taken_army ? COL_TEXT_DIM : COL_TEXT));

        const char *trait = commander_trait_label(cmdr);
        int tw = ui_measure_text(trait, 10);
        ui_draw_text(trait, x + w - tw - ui_s(8), y + ui_s(5), 10,
                     taken_army ? COL_TEXT_DIM : COL_BLUE);

        char stats[160];
        if (taken_army) {
            snprintf(stats, sizeof(stats),
                     i18n_t("Assigned to %s", "Занят: %s"), taken_army);
            ui_draw_text(stats, x + ui_s(8), y + ui_s(20), 10, COL_ORANGE);
        } else {
            snprintf(stats, sizeof(stats), "ATK %+.0f%%  DEF %+.0f%%  SPD %+.0f%%  SUP %+.0f%%",
                     cmdr->attack_bonus * 100.0,
                     cmdr->defense_bonus * 100.0,
                     cmdr->speed_bonus * 100.0,
                     cmdr->supply_bonus * 100.0);
            ui_draw_text(stats, x + ui_s(8), y + ui_s(20), 10, COL_TEXT_DIM);
        }

        if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && raw) {
            if (db_assign_army_commander(raw, world->player_nation.id, army->id, cmdr->id) == 0) {
                refresh_army_cache(db, world->player_nation.id);
                snprintf(hud->status_msg, sizeof(hud->status_msg),
                         i18n_t("Assigned %s to %s", "Назначен %s в %s"),
                         cmdr->name, army->name);
                hud->status_timer = 2.5f;
                dirty = true;
            }
            g_cmdr_popup_army_id = 0;
            return dirty;
        }
        y += step;
    }
    return dirty;
}

static bool draw_army_strip(HudState *hud, HoIDB *db, const WorldSnapshot *world,
                            int screen_w, int screen_h, int selected_province_id) {
    if (g_army_count <= 0 && hud->selected_unit_count <= 0) {
        g_cmdr_popup_army_id = 0;
        return false;
    }

    Rectangle bar = army_strip_rect(hud, screen_w, screen_h, selected_province_id);
    if (bar.width <= 0.0f || bar.height <= 0.0f) return false;

    DrawRectangleRec(bar, (Color){20, 24, 30, 236});
    DrawRectangleLinesEx(bar, 1.0f, COL_BORDER);

    bool dirty = false;
    bool toggled_popup = false;
    sqlite3 *raw = db_raw_handle(db);

    int pad = ui_s(6);
    int gap = ui_s(6);
    int chip_h = (int)bar.height - pad * 2 + ui_s(2);
    int chip_y = (int)bar.y + ((int)bar.height - chip_h) / 2;
    int chip_x = (int)bar.x + pad;
    int plus_w = ui_s(54);
    int max_x = (int)(bar.x + bar.width) - pad - plus_w - (g_army_count > 0 ? gap : 0);
    int chip_w = ui_s(182);
    Vector2 m = GetMousePosition();

    for (int i = 0; i < g_army_count; i++) {
        if (chip_x + ui_s(100) > max_x) break;
        int w = chip_w;
        if (chip_x + w > max_x) w = max_x - chip_x;

        const DbArmy *army = &g_armies[i];
        Color acol = map_parse_hex_color(army->color_hex);
        bool all_sel = army_has_all_units_selected(hud, world, army->id);
        bool popup_open_here = (g_cmdr_popup_army_id == army->id);
        int fl_idx = find_army_frontline_idx(army->id);
        bool fl_has = (fl_idx >= 0);
        bool fl_picking = (hud->frontline_pick_army_id == army->id);
        Rectangle chip = {(float)chip_x, (float)chip_y, (float)w, (float)chip_h};
        bool chip_hov = !g_modal_block && CheckCollisionPointRec(m, chip);

        DrawRectangleRec(chip, all_sel ? (Color){38, 56, 44, 242} : (chip_hov ? COL_BG_BTN_HOV : COL_BG_CARD));
        DrawRectangleLinesEx(chip, (all_sel || popup_open_here || fl_picking) ? 1.5f : 1.0f,
                             (popup_open_here || fl_picking) ? COL_ACCENT : (all_sel ? COL_GREEN : (chip_hov ? COL_ACCENT : COL_BORDER)));
        DrawRectangle(chip_x, chip_y, ui_s(5), chip_h, acol);

        bool show_add = (hud->selected_unit_count > 0);
        int add_w = ui_s(30);
        int right_reserve = show_add ? (add_w + ui_s(6)) : ui_s(5);

        Rectangle add_r = {(float)(chip_x + w - add_w - ui_s(3)), (float)(chip_y + ui_s(3)),
                           (float)add_w, (float)(chip_h - ui_s(6))};
        bool add_hov = show_add && !g_modal_block && CheckCollisionPointRec(m, add_r);
        if (show_add) {
            DrawRectangleRec(add_r, add_hov ? (Color){54, 92, 62, 255} : (Color){34, 52, 40, 240});
            DrawRectangleLinesEx(add_r, add_hov ? 1.5f : 1.0f, add_hov ? COL_ACCENT : COL_GREEN);
            int pw = ui_measure_text("+", 18);
            ui_draw_text("+", (int)(add_r.x + (add_r.width - (float)pw) * 0.5f),
                         (int)(add_r.y + (add_r.height - (float)ui_s(18)) * 0.5f), 18,
                         add_hov ? COL_ACCENT : COL_GREEN);
        }

        char top[80];
        snprintf(top, sizeof(top), "%s", army->name);
        ui_draw_text(top, chip_x + ui_s(9), chip_y + ui_s(4), 10, all_sel ? COL_GREEN : COL_TEXT);

        char cbuf[16];
        snprintf(cbuf, sizeof(cbuf), "%d", army->unit_count);
        int cw = ui_measure_text(cbuf, 10);
        ui_draw_text(cbuf, chip_x + w - cw - right_reserve, chip_y + ui_s(4), 10, COL_ACCENT);

        int btn_y = chip_y + ui_s(20);
        int btn_h = ui_s(20);
        int fl_w = ui_s(26);
        int go_w = fl_has ? ui_s(26) : 0;
        int fl_gap = ui_s(4);
        int go_reserve = fl_has ? (go_w + fl_gap) : 0;
        int gen_w = w - ui_s(12) - right_reserve - fl_w - fl_gap - go_reserve;
        if (gen_w < ui_s(32)) gen_w = ui_s(32);

        Rectangle gen_r = {(float)(chip_x + ui_s(8)), (float)btn_y,
                           (float)gen_w, (float)btn_h};
        bool gen_hov = !g_modal_block && CheckCollisionPointRec(m, gen_r);
        DrawRectangleRec(gen_r, popup_open_here ? COL_BG_BTN_ACT : (gen_hov ? COL_BG_BTN_HOV : COL_BG_BTN));
        DrawRectangleLinesEx(gen_r, 1.0f, popup_open_here ? COL_ACCENT : (gen_hov ? COL_ACCENT : COL_BORDER));

        const char *gen_lbl = (army->commander_id > 0 && army->commander_name[0] != '\0')
                                  ? commander_short_name(army->commander_name)
                                  : "GEN";
        int gw = ui_measure_text(gen_lbl, 9);
        int gx = (int)(gen_r.x + (gen_r.width - (float)gw) * 0.5f);
        if (gx < (int)gen_r.x + ui_s(3)) gx = (int)gen_r.x + ui_s(3);
        ui_draw_text(gen_lbl, gx, (int)gen_r.y + (btn_h - ui_s(9)) / 2, 9,
                     army->commander_id > 0 ? COL_ACCENT : COL_TEXT_DIM);

        Rectangle fl_r = {gen_r.x + gen_r.width + (float)fl_gap, (float)btn_y,
                          (float)fl_w, (float)btn_h};
        bool fl_hov = !g_modal_block && CheckCollisionPointRec(m, fl_r);
        Color fl_bg = fl_picking ? COL_BG_BTN_ACT
                    : (fl_has ? (Color){(unsigned char)(acol.r / 4), (unsigned char)(acol.g / 4), (unsigned char)(acol.b / 4), 245}
                              : (fl_hov ? COL_BG_BTN_HOV : COL_BG_BTN));
        Color fl_bdr = (fl_picking || fl_hov) ? COL_ACCENT : (fl_has ? acol : COL_BORDER);
        Color fl_fg = fl_picking ? COL_ACCENT : (fl_has ? acol : COL_TEXT_DIM);
        DrawRectangleRec(fl_r, fl_bg);
        DrawRectangleLinesEx(fl_r, (fl_picking || fl_has) ? 1.5f : 1.0f, fl_bdr);
        int flw = ui_measure_text("FL", 9);
        ui_draw_text("FL", (int)(fl_r.x + (fl_r.width - (float)flw) * 0.5f),
                     (int)fl_r.y + (btn_h - ui_s(9)) / 2, 9, fl_fg);

        bool go_on = (fl_has && g_army_autoplan[fl_idx] != 0);
        Rectangle go_r = {fl_r.x + fl_r.width + (float)fl_gap, (float)btn_y,
                          (float)go_w, (float)btn_h};
        bool go_hov = fl_has && !g_modal_block && CheckCollisionPointRec(m, go_r);
        if (fl_has) {
            Color go_bg = go_on ? (Color){40, 88, 48, 250}
                                : (go_hov ? COL_BG_BTN_HOV : COL_BG_BTN);
            Color go_bdr = go_hov ? COL_ACCENT : (go_on ? COL_GREEN : COL_BORDER);
            Color go_fg = go_on ? COL_GREEN : COL_TEXT_DIM;
            DrawRectangleRec(go_r, go_bg);
            DrawRectangleLinesEx(go_r, go_on ? 1.5f : 1.0f, go_bdr);
            int gow = ui_measure_text("GO", 9);
            ui_draw_text("GO", (int)(go_r.x + (go_r.width - (float)gow) * 0.5f),
                         (int)go_r.y + (btn_h - ui_s(9)) / 2, 9, go_fg);
        }

        if (add_hov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                     i18n_t("Add %d selected division(s) to %s",
                            "Добавить %d выбр. див. в %s"),
                     hud->selected_unit_count, army->name);
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && raw) {
                if (db_assign_units_to_army(raw, world->player_nation.id,
                                            hud->selected_unit_ids, hud->selected_unit_count,
                                            army->id) == 0) {
                    refresh_army_cache(db, world->player_nation.id);
                    snprintf(hud->status_msg, sizeof(hud->status_msg),
                             i18n_t("Added %d div. to %s", "Добавлено %d див. в %s"),
                             hud->selected_unit_count, army->name);
                    sync_army_frontline_after_assign(db, world->player_nation.id, army->id, hud);
                    hud->status_timer = 2.5f;
                    dirty = true;
                }
            }
        } else if (go_hov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                     i18n_t("Auto-advance plan (on/off)",
                            "Автоплан наступления (вкл/выкл)"));
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                if (go_on) {
                    g_army_autoplan[fl_idx] = 0;
                    if (raw) {
                        db_upsert_army_frontline(raw, world->player_nation.id, army->id,
                                                 g_army_frontlines[fl_idx].target_nation_id, 0);
                    }
                    snprintf(hud->status_msg, sizeof(hud->status_msg),
                             i18n_t("Autoplan stopped for %s", "Автоплан %s выключен"),
                             army->name);
                    hud->status_timer = 2.0f;
                } else {
                    int target_id = g_army_frontlines[fl_idx].target_nation_id;
                    int res = engine_advance_army_frontline(
                        db, world->player_nation.id, army->id, target_id,
                        hud->status_msg, (int)sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    if (res >= 0) {
                        g_army_autoplan[fl_idx] = 1;
                        if (raw) {
                            db_upsert_army_frontline(raw, world->player_nation.id, army->id,
                                                     target_id, 1);
                        }
                        dirty = true;
                    } else {
                        g_army_autoplan[fl_idx] = 0;
                        if (raw) {
                            db_upsert_army_frontline(raw, world->player_nation.id, army->id,
                                                     target_id, 0);
                        }
                    }
                }
            }
        } else if (fl_hov) {
            if (fl_has) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Frontline | LMB: redraw | RMB: clear",
                                "Линия фронта | ЛКМ: перерисовать | ПКМ: снять"));
            } else {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Frontline | LMB: click enemy province",
                                "Линия фронта | ЛКМ: кликните по врагу"));
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                if (hud->frontline_pick_army_id == army->id) {
                    hud->frontline_pick_army_id = 0;
                } else {
                    hud->frontline_pick_army_id = army->id;
                    hud->active_build_type[0] = '\0';
                    snprintf(hud->status_msg, sizeof(hud->status_msg),
                             i18n_t("Click a foreign province for %s frontline",
                                    "Кликните по чужой провинции для фронта %s"),
                             army->name);
                    hud->status_timer = 3.0f;
                }
            } else if (fl_has && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
                hud_set_army_frontline(army->id, 0);
                if (hud->frontline_pick_army_id == army->id) {
                    hud->frontline_pick_army_id = 0;
                }
                snprintf(hud->status_msg, sizeof(hud->status_msg),
                         i18n_t("Cleared frontline for %s", "Линия фронта %s снята"),
                         army->name);
                hud->status_timer = 2.0f;
            }
        } else if (gen_hov) {
            if (army->commander_id > 0) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                         "%s | ATK %+.0f%% DEF %+.0f%% SPD %+.0f%% SUP %+.0f%%",
                         army->commander_name,
                         army->attack_bonus * 100.0,
                         army->defense_bonus * 100.0,
                         army->speed_bonus * 100.0,
                         army->supply_bonus * 100.0);
            } else {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                         i18n_t("Click to assign commander", "Клик — выбрать генерала"));
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                if (g_cmdr_popup_army_id == army->id) {
                    g_cmdr_popup_army_id = 0;
                } else {
                    g_cmdr_popup_army_id = army->id;
                    g_cmdr_popup_anchor_x = chip_x;
                    g_cmdr_popup_scroll = 0;
                }
                toggled_popup = true;
            }
        } else if (chip_hov) {
            if (show_add) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                         i18n_t("%s (%d) | LMB: select | RMB: add %d div.",
                                "%s (%d) | ЛКМ: выбрать | ПКМ: добавить %d див."),
                         army->name, army->unit_count, hud->selected_unit_count);
            } else if (army->commander_id > 0) {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                         "%s (%d) | %s | ATK %+.0f%% DEF %+.0f%% SPD %+.0f%%",
                         army->name, army->unit_count, army->commander_name,
                         army->attack_bonus * 100.0,
                         army->defense_bonus * 100.0,
                         army->speed_bonus * 100.0);
            } else {
                snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                         i18n_t("%s (%d) — click to select divisions",
                                "%s (%d) — клик: выбрать дивизии"),
                         army->name, army->unit_count);
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                select_army_units(hud, world, army->id);
            } else if (show_add && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && raw) {
                if (db_assign_units_to_army(raw, world->player_nation.id,
                                            hud->selected_unit_ids, hud->selected_unit_count,
                                            army->id) == 0) {
                    refresh_army_cache(db, world->player_nation.id);
                    snprintf(hud->status_msg, sizeof(hud->status_msg),
                             i18n_t("Added %d div. to %s", "Добавлено %d див. в %s"),
                             hud->selected_unit_count, army->name);
                    sync_army_frontline_after_assign(db, world->player_nation.id, army->id, hud);
                    hud->status_timer = 2.5f;
                    dirty = true;
                }
            }
        }

        chip_x += w + gap;
    }

    Rectangle plus_r = {(float)(bar.x + bar.width - (float)pad - (float)plus_w),
                        (float)chip_y, (float)plus_w, (float)chip_h};
    bool plus_hov = !g_modal_block && CheckCollisionPointRec(m, plus_r);
    DrawRectangleRec(plus_r, plus_hov ? (Color){54, 92, 62, 255} : COL_BG_BTN);
    DrawRectangleLinesEx(plus_r, plus_hov ? 1.5f : 1.0f, plus_hov ? COL_ACCENT : COL_GREEN);
    int pw = ui_measure_text("+", 24);
    ui_draw_text("+", (int)(plus_r.x + (plus_r.width - (float)pw) * 0.5f),
                 (int)(plus_r.y + (plus_r.height - (float)ui_s(24)) * 0.5f), 24,
                 plus_hov ? COL_ACCENT : COL_GREEN);
    if (plus_hov) {
        if (hud->selected_unit_count > 0) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                     i18n_t("New Army with %d selected division(s)",
                            "Новая армия с %d выбр. див."),
                     hud->selected_unit_count);
        } else {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                     i18n_t("New Army", "Новая армия"));
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (create_new_army_with_selection(hud, db, world->player_nation.id, true)) {
                dirty = true;
            }
        }
    }

    if (draw_commander_popup(hud, db, world, screen_w, screen_h, selected_province_id, toggled_popup)) {
        dirty = true;
    }
    return dirty;
}

static void draw_bottom_right_hint(const WorldSnapshot *world, MapSeaZone selected_fleet, int selected_movement,
                                   int hovered_province_id,
                                   int screen_w,
                                   int screen_h) {
    const char *hint = i18n_t(
        "LMB: Select | RMB Click: Move/Attack | RMB/WASD: Pan | Wheel: Zoom | Space/1-5: Time | M: Map Mode",
        "ЛКМ: Выбор | ПКМ клик: Приказ | ПКМ/WASD: Камера | Колесо: Зум | Space/1-5: Время | M: Режим карты");
    if (selected_movement > 0) {
        hint = i18n_t("Fleet underway | New orders after arrival | Esc: Deselect",
                      "Флот в пути | Новый приказ после прибытия | Esc: Снять выбор");
    } else if (selected_fleet != MAP_SEA_NONE) {
        hint = i18n_t("Fleet selected | RMB on sea: Transfer | Esc: Deselect | RMB drag: Pan",
                      "Флот выбран | ПКМ по морю: Переброска | Esc: Снять выбор | ПКМ с перетаскиванием: Камера");
    }
    int hw = ui_measure_text(hint, 11);
    int hx = screen_w - hw - ui_s(14);
    int hy = screen_h - ui_s(24);
    DrawRectangle(hx - ui_s(8), hy - ui_s(4), hw + ui_s(16), ui_s(22), (Color){18, 21, 26, 215});
    ui_draw_text(hint, hx, hy, 11, COL_TEXT_DIM);

    if (hovered_province_id > 0) {
        const DbProvince *hp = world_find_province(world, hovered_province_id);
        if (hp) {
            const DbNation *hn = world_find_nation(world, hp->controller_id);
            char hbuf[160];
            snprintf(hbuf, sizeof(hbuf), "%s (%s) — %s",
                     i18n_province_name(hp->name),
                     hn ? i18n_nation_short(hn->tag) : "?",
                     i18n_terrain(hp->terrain));
            int tw = ui_measure_text(hbuf, 12);
            int bx = screen_w - tw - ui_s(18);
            int by = hy - ui_s(30);
            DrawRectangle(bx - ui_s(6), by - ui_s(4), tw + ui_s(12), ui_s(24), COL_BG_PANEL);
            DrawRectangleLines(bx - ui_s(6), by - ui_s(4), tw + ui_s(12), ui_s(24), COL_BORDER);
            ui_draw_text(hbuf, bx, by, 12, COL_TEXT);
        }
    }
}

static void draw_tooltip(int screen_w) {
    if (g_tooltip_text[0] == '\0') return;
    Vector2 m = GetMousePosition();
    int fs = 11;
    int tw = ui_measure_text(g_tooltip_text, fs);
    int tx = (int)m.x + ui_s(12);
    int ty = (int)m.y + ui_s(18);
    if (tx + tw + ui_s(16) > screen_w) tx = screen_w - tw - ui_s(16);
    DrawRectangle(tx - ui_s(6), ty - ui_s(4), tw + ui_s(12), ui_s(22), (Color){18, 21, 27, 250});
    DrawRectangleLines(tx - ui_s(6), ty - ui_s(4), tw + ui_s(12), ui_s(22), COL_ACCENT);
    ui_draw_text(g_tooltip_text, tx, ty, fs, COL_TEXT);
}

static void draw_war_side_table(int x, int y, int w, int max_y,
                                const char *side_title, Color header_col,
                                const DbWarParticipant *list, int count, int scroll) {
    int hdr_h = ui_s(26);
    DrawRectangle(x, y, w, hdr_h, (Color){header_col.r / 4, header_col.g / 4, header_col.b / 4, 240});
    DrawRectangleLines(x, y, w, hdr_h, header_col);
    ui_draw_text(side_title, x + ui_s(10), y + (hdr_h - ui_s(12)) / 2, 12, header_col);
    y += hdr_h + ui_s(6);

    int col_div = x + (int)((float)w * 0.40f);
    int col_ind = x + (int)((float)w * 0.53f);
    int col_ws  = x + (int)((float)w * 0.66f);
    int col_los = x + (int)((float)w * 0.80f);

    ui_draw_text(i18n_t("Nation", "Страна"), x + ui_s(4), y, 11, COL_TEXT_DIM);
    ui_draw_text(i18n_t("Div.", "Див."), col_div, y, 11, COL_TEXT_DIM);
    ui_draw_text(i18n_t("Ind.", "Пром."), col_ind, y, 11, COL_TEXT_DIM);
    ui_draw_text(i18n_t("WS", "ОВ"), col_ws, y, 11, COL_TEXT_DIM);
    ui_draw_text(i18n_t("Losses", "Потери"), col_los, y, 11, COL_TEXT_DIM);
    y += ui_s(18);
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += ui_s(6);

    int total_div = 0;
    int total_ind = 0;
    int total_mp_loss = 0;
    int total_div_loss = 0;
    int total_inf_loss = 0;
    int total_trk_loss = 0;
    int total_tnk_loss = 0;
    for (int i = 0; i < count; i++) {
        total_div += list[i].divisions;
        total_ind += list[i].total_factories;
        total_mp_loss += list[i].manpower_lost;
        total_div_loss += list[i].divisions_lost;
        total_inf_loss += list[i].inf_kit_lost;
        total_trk_loss += list[i].trucks_lost;
        total_tnk_loss += list[i].tanks_lost;
    }

    int footer_y = max_y - ui_s(46);
    int row_h = ui_s(26);
    Vector2 mouse = GetMousePosition();

    int start = scroll;
    if (start < 0) start = 0;
    for (int i = start; i < count && y + row_h <= footer_y - ui_s(4); i++) {
        const DbWarParticipant *p = &list[i];
        Rectangle row = {(float)x, (float)y, (float)w, (float)(row_h - ui_s(2))};
        bool hov = !g_modal_block && CheckCollisionPointRec(mouse, row);
        if (hov) {
            DrawRectangleRec(row, (Color){44, 52, 64, 210});
            snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                     i18n_t("%s | %d+%d ind | Men: %d (-%d div) | Kits: %d, Trk: %d, Tnk: %d",
                            "%s | %d+%d з-д | Люди: %d (-%d див.) | П.с.: %d, Гр.: %d, Тнк.: %d"),
                     i18n_nation_name(p->tag, p->name),
                     p->factories_civ, p->factories_mil,
                     p->manpower_lost, p->divisions_lost,
                     p->inf_kit_lost, p->trucks_lost, p->tanks_lost);
        } else if ((i % 2) == 1) {
            DrawRectangleRec(row, (Color){32, 37, 45, 160});
        }

        Color sw = map_parse_hex_color(p->color_hex);
        DrawRectangle(x + ui_s(4), y + ui_s(5), ui_s(6), ui_s(14), sw);
        DrawRectangleLines(x + ui_s(4), y + ui_s(5), ui_s(6), ui_s(14), COL_BORDER);
        ui_draw_text(i18n_nation_short(p->tag), x + ui_s(15), y + ui_s(5), 11, COL_TEXT);

        char vbuf[32];
        snprintf(vbuf, sizeof(vbuf), "%d", p->divisions);
        ui_draw_text(vbuf, col_div, y + ui_s(5), 11, COL_TEXT);

        snprintf(vbuf, sizeof(vbuf), "%d", p->total_factories);
        ui_draw_text(vbuf, col_ind, y + ui_s(5), 11, COL_ACCENT);

        snprintf(vbuf, sizeof(vbuf), "%.0f", p->war_score);
        ui_draw_text(vbuf, col_ws, y + ui_s(5), 11, p->war_score > 0.0 ? COL_BLUE : COL_TEXT_DIM);

        format_losses(p->manpower_lost, vbuf, sizeof(vbuf));
        ui_draw_text(vbuf, col_los, y + ui_s(5), 11, p->manpower_lost > 0 ? COL_RED : COL_TEXT_DIM);

        y += row_h;
    }

    DrawLine(x, footer_y, x + w, footer_y, COL_BORDER);
    int fy = footer_y + ui_s(7);
    ui_draw_text(i18n_t("TOTAL", "ИТОГО"), x + ui_s(4), fy, 11, COL_ACCENT);

    char tbuf[48];
    snprintf(tbuf, sizeof(tbuf), "%d", total_div);
    ui_draw_text(tbuf, col_div, fy, 11, COL_TEXT);

    snprintf(tbuf, sizeof(tbuf), "%d", total_ind);
    ui_draw_text(tbuf, col_ind, fy, 11, COL_ACCENT);

    char lbuf[24];
    format_losses(total_mp_loss, lbuf, sizeof(lbuf));
    if (total_div_loss > 0) {
        snprintf(tbuf, sizeof(tbuf), "%s (-%d)", lbuf, total_div_loss);
    } else {
        snprintf(tbuf, sizeof(tbuf), "%s", lbuf);
    }
    ui_draw_text(tbuf, col_los, fy, 11, total_mp_loss > 0 ? COL_RED : COL_TEXT_DIM);

    char ibuf[24];
    format_losses(total_inf_loss, ibuf, sizeof(ibuf));
    char eqline[128];
    snprintf(eqline, sizeof(eqline),
             i18n_t("Gear lost: %s kits • %d trucks • %d tanks",
                    "Потери техники: %s п.с. • %d гр. • %d тнк."),
             ibuf, total_trk_loss, total_tnk_loss);
    ui_draw_text(eqline, x + ui_s(4), fy + ui_s(18), 11, COL_TEXT_DIM);
}

static void draw_alert_icon_factory(Rectangle r, Color fg) {
    float cx = r.x + r.width * 0.5f;
    float by = r.y + r.height * 0.78f;
    float s = r.width / 42.0f;
    DrawRectangle((int)(cx - 12.0f * s), (int)(by - 10.0f * s), (int)(24.0f * s), (int)(10.0f * s), fg);
    DrawTriangle(
        (Vector2){cx - 12.0f * s, by - 10.0f * s},
        (Vector2){cx - 4.0f * s, by - 10.0f * s},
        (Vector2){cx - 4.0f * s, by - 17.0f * s}, fg);
    DrawTriangle(
        (Vector2){cx - 4.0f * s, by - 10.0f * s},
        (Vector2){cx + 4.0f * s, by - 10.0f * s},
        (Vector2){cx + 4.0f * s, by - 17.0f * s}, fg);
    DrawRectangle((int)(cx + 6.0f * s), (int)(by - 23.0f * s), (int)(5.0f * s), (int)(13.0f * s), fg);
    DrawRectangle((int)(cx - 8.0f * s), (int)(by - 6.0f * s), (int)(3.0f * s), (int)(3.0f * s), (Color){32, 24, 12, 230});
    DrawRectangle((int)(cx - 2.0f * s), (int)(by - 6.0f * s), (int)(3.0f * s), (int)(3.0f * s), (Color){32, 24, 12, 230});
    DrawRectangle((int)(cx + 4.0f * s), (int)(by - 6.0f * s), (int)(3.0f * s), (int)(3.0f * s), (Color){32, 24, 12, 230});
}

static void draw_alert_icon_flask(Rectangle r, Color fg) {
    float cx = r.x + r.width * 0.5f;
    float cy = r.y + r.height * 0.5f;
    float s = r.width / 42.0f;
    Vector2 tl = {cx - 3.0f * s, cy - 11.0f * s};
    Vector2 tr = {cx + 3.0f * s, cy - 11.0f * s};
    Vector2 nl = {cx - 3.0f * s, cy - 3.0f * s};
    Vector2 nr = {cx + 3.0f * s, cy - 3.0f * s};
    Vector2 bl = {cx - 11.0f * s, cy + 11.0f * s};
    Vector2 br = {cx + 11.0f * s, cy + 11.0f * s};
    Vector2 ll = {cx - 7.0f * s, cy + 4.0f * s};
    Vector2 lr = {cx + 7.0f * s, cy + 4.0f * s};
    DrawTriangle(ll, bl, br, (Color){fg.r, fg.g, fg.b, 185});
    DrawTriangle(ll, br, lr, (Color){fg.r, fg.g, fg.b, 185});
    DrawLineEx((Vector2){cx - 5.0f * s, cy - 11.0f * s}, (Vector2){cx + 5.0f * s, cy - 11.0f * s}, 2.0f * s, fg);
    DrawLineEx(tl, nl, 1.8f * s, fg);
    DrawLineEx(tr, nr, 1.8f * s, fg);
    DrawLineEx(nl, bl, 1.8f * s, fg);
    DrawLineEx(nr, br, 1.8f * s, fg);
    DrawLineEx(bl, br, 1.8f * s, fg);
    DrawCircle((int)(cx - 2.0f * s), (int)(cy + 7.5f * s), 1.4f * s, (Color){220, 240, 255, 220});
    DrawCircle((int)(cx + 3.0f * s), (int)(cy + 6.0f * s), 1.1f * s, (Color){220, 240, 255, 220});
}

static void draw_alert_icon_deploy(Rectangle r, Color fg) {
    float cx = r.x + r.width * 0.5f;
    float cy = r.y + r.height * 0.5f;
    float s = r.width / 42.0f;
    Rectangle box = {cx - 10.0f * s, cy - 11.0f * s, 20.0f * s, 12.0f * s};
    DrawRectangleLinesEx(box, 1.6f * s, fg);
    DrawLineEx((Vector2){box.x, box.y}, (Vector2){box.x + box.width, box.y + box.height}, 1.3f * s, fg);
    DrawLineEx((Vector2){box.x + box.width, box.y}, (Vector2){box.x, box.y + box.height}, 1.3f * s, fg);
    DrawLineEx((Vector2){cx, cy + 3.0f * s}, (Vector2){cx, cy + 10.0f * s}, 2.2f * s, fg);
    DrawTriangle(
        (Vector2){cx - 6.0f * s, cy + 7.0f * s},
        (Vector2){cx, cy + 14.0f * s},
        (Vector2){cx + 6.0f * s, cy + 7.0f * s}, fg);
}

static bool has_available_research(HoIDB *db, int nation_id) {
    if (!db || nation_id <= 0) return false;
    sqlite3 *raw = db_raw_handle(db);
    if (!raw) return false;
    static double g_ar_last_t = -10.0;
    static int g_ar_last_nid = -1;
    static bool g_ar_last_val = false;
    double now = GetTime();
    if (g_ar_last_nid == nation_id && now - g_ar_last_t < 0.25) {
        return g_ar_last_val;
    }
    g_ar_last_t = now;
    g_ar_last_nid = nation_id;
    DbNationTech techs[16];
    int tech_count = 0;
    if (db_load_nation_techs(raw, nation_id, techs, 16, &tech_count) != 0) {
        g_ar_last_val = false;
        return false;
    }
    static const char *const codes[10] = {
        "MIL_INF_KIT", "MIL_TRUCK", "MIL_TANK", "INDUSTRY_SLOTS", "INDUSTRY_EFF",
        "NAV_DD", "NAV_BB", "AIR_FIGHTER", "AIR_CAS", "AIR_STRAT"
    };
    int active_cnt = 0;
    for (int t = 0; t < tech_count; t++) {
        if (techs[t].progress > 0.0) active_cnt++;
    }
    if (active_cnt >= 5) {
        g_ar_last_val = false;
        return false;
    }
    for (int c = 0; c < 10; c++) {
        int max_lvl = (c >= 5) ? 3 : 5;
        int lvl = 0;
        double prog = 0.0;
        for (int t = 0; t < tech_count; t++) {
            if (strcmp(techs[t].tech_code, codes[c]) == 0) {
                lvl = techs[t].level;
                prog = techs[t].progress;
                break;
            }
        }
        if (lvl < max_lvl && prog <= 0.0) {
            g_ar_last_val = true;
            return true;
        }
    }
    g_ar_last_val = false;
    return false;
}

static void draw_war_notification_and_popup(HudState *hud, HoIDB *db, const WorldSnapshot *world,
                                            int screen_w, int screen_h) {
    hud->at_war = world->at_war;
    if (!world->at_war) {
        hud->war_open = false;
    }

    Vector2 m = GetMousePosition();
    int slot = 0;

    if (world->at_war) {
        Rectangle badge = alert_slot_rect(slot++);
        bool hov = !g_modal_block && CheckCollisionPointRec(m, badge);

        float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 3.5f);
        Color bg = hud->war_open ? (Color){84, 30, 32, 248}
                                 : (hov ? (Color){78, 28, 30, 246} : (Color){56, 22, 24, 238});
        Color border = (hud->war_open || hov)
                           ? COL_ACCENT
                           : (Color){(unsigned char)(180 + (int)(45.0f * pulse)), 72, 68, 255};

        DrawRectangleRec(badge, bg);
        DrawRectangleLinesEx(badge, hud->war_open ? 2.0f : 1.5f, border);
        draw_hud_icon(ICON_WAR, badge.x + (float)ui_s(7), badge.y + (float)ui_s(7), (float)ui_s(28));

        if (world->war_side_b_count > 0) {
            char cbuf[16];
            snprintf(cbuf, sizeof(cbuf), "%d", world->war_side_b_count);
            int cw = ui_measure_text(cbuf, 11);
            float px = badge.x + badge.width - (float)cw - (float)ui_s(6);
            float py = badge.y + badge.height - (float)ui_s(14);
            DrawRectangle((int)px - 2, (int)py - 1, cw + 5, ui_s(13), (Color){18, 20, 24, 235});
            ui_draw_text(cbuf, (int)px, (int)py, 11, COL_ACCENT);
        }

        if (hov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                     i18n_t("Active War — click for summary (divisions, industry, losses)",
                            "Активная война — клик для сводки (дивизии, пром., потери)"));
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                hud->war_open = !hud->war_open;
                hud->war_scroll = 0;
            }
        }
    }

    if (world->player_econ.factories_civ > world->construction_count * 10) {
        Rectangle badge = alert_slot_rect(slot++);
        bool hov = !g_modal_block && CheckCollisionPointRec(m, badge);
        bool act = (hud->active_drawer == HUD_DRAWER_CONSTRUCTION);
        Color bg = act ? (Color){82, 58, 22, 248}
                       : (hov ? (Color){74, 52, 20, 246} : (Color){52, 38, 16, 238});
        Color border = (act || hov) ? COL_ACCENT : (Color){222, 164, 72, 255};
        DrawRectangleRec(badge, bg);
        DrawRectangleLinesEx(badge, act ? 2.0f : 1.5f, border);
        draw_alert_icon_factory(badge, (Color){242, 194, 96, 255});

        if (hov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                     i18n_t("Free civilian factories — click to open Construction",
                            "Свободные ГЗ — клик: открыть Стройку"));
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                hud->active_drawer = HUD_DRAWER_CONSTRUCTION;
            }
        }
    }

    int free_mil = world->player_econ.factories_mil - world->player_econ.assigned_mil_factories;
    if (free_mil > 0) {
        Rectangle badge = alert_slot_rect(slot++);
        bool hov = !g_modal_block && CheckCollisionPointRec(m, badge);
        bool act = (hud->active_drawer == HUD_DRAWER_PRODUCTION);
        Color bg = act ? (Color){78, 48, 24, 248}
                       : (hov ? (Color){70, 42, 20, 246} : (Color){48, 30, 14, 238});
        Color border = (act || hov) ? COL_ACCENT : (Color){224, 134, 62, 255};
        DrawRectangleRec(badge, bg);
        DrawRectangleLinesEx(badge, act ? 2.0f : 1.5f, border);
        draw_hud_icon(ICON_MIL_FACTORY, badge.x + (float)ui_s(7), badge.y + (float)ui_s(7), (float)ui_s(28));

        if (hov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                     i18n_t("Free military factories — click to open Production",
                            "Свободные ВЗ — клик: открыть Производство"));
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                hud->active_drawer = HUD_DRAWER_PRODUCTION;
            }
        }
    }

    if (has_available_research(db, world->player_nation.id)) {
        Rectangle badge = alert_slot_rect(slot++);
        bool hov = !g_modal_block && CheckCollisionPointRec(m, badge);
        bool act = (hud->active_drawer == HUD_DRAWER_RESEARCH);
        Color bg = act ? (Color){24, 52, 82, 248}
                       : (hov ? (Color){22, 48, 76, 246} : (Color){16, 36, 58, 238});
        Color border = (act || hov) ? COL_ACCENT : (Color){96, 168, 228, 255};
        DrawRectangleRec(badge, bg);
        DrawRectangleLinesEx(badge, act ? 2.0f : 1.5f, border);
        draw_alert_icon_flask(badge, (Color){132, 196, 245, 255});

        if (hov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                     i18n_t("Free research slot — click to open Research",
                            "Свободный слот исследования — клик: открыть Исследования"));
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                hud->active_drawer = HUD_DRAWER_RESEARCH;
            }
        }
    }

    int ready_cnt = 0;
    for (int i = 0; i < world->training_count; i++) {
        if (world->training_queue[i].training_progress >= 20.0) {
            ready_cnt++;
        }
    }
    if (ready_cnt > 0) {
        Rectangle badge = alert_slot_rect(slot++);
        bool hov = !g_modal_block && CheckCollisionPointRec(m, badge);
        bool act = (hud->active_drawer == HUD_DRAWER_ARMY && hud->army_subtab == 1);
        Color bg = act ? (Color){28, 68, 38, 248}
                       : (hov ? (Color){26, 62, 34, 246} : (Color){18, 46, 26, 238});
        Color border = (act || hov) ? COL_ACCENT : (Color){116, 194, 118, 255};
        DrawRectangleRec(badge, bg);
        DrawRectangleLinesEx(badge, act ? 2.0f : 1.5f, border);
        draw_alert_icon_deploy(badge, (Color){142, 214, 138, 255});

        char cbuf[16];
        snprintf(cbuf, sizeof(cbuf), "%d", ready_cnt);
        int cw = ui_measure_text(cbuf, 11);
        float px = badge.x + badge.width - (float)cw - (float)ui_s(6);
        float py = badge.y + badge.height - (float)ui_s(14);
        DrawRectangle((int)px - 2, (int)py - 1, cw + 5, ui_s(13), (Color){18, 20, 24, 235});
        ui_draw_text(cbuf, (int)px, (int)py, 11, COL_ACCENT);

        if (hov) {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text),
                     i18n_t("%d division(s) ready to deploy — click to open Deployment",
                            "Дивизий готово к развёртке: %d — клик: открыть Развёртывание"),
                     ready_cnt);
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                hud->active_drawer = HUD_DRAWER_ARMY;
                hud->army_subtab = 1;
            }
        }
    }

    g_active_alert_count = slot;

    if (!world->at_war || !hud->war_open) return;

    Rectangle r = war_popup_rect(screen_w, screen_h);
    DrawRectangleRec(r, COL_BG_PANEL);
    DrawRectangle((int)r.x, (int)r.y, (int)r.width, ui_s(38), (Color){88, 28, 32, 250});
    DrawRectangleLinesEx(r, 1.5f, COL_ACCENT);

    draw_hud_icon(ICON_WAR, r.x + (float)ui_s(12), r.y + (float)ui_s(9), (float)ui_s(20));
    ui_draw_text(i18n_t("WAR SUMMARY", "СВОДКА ВОЙНЫ"),
                 (int)r.x + ui_s(38), (int)r.y + ui_s(10), 15, COL_TEXT);

    if (ui_button((Rectangle){r.x + r.width - (float)ui_s(34), r.y + (float)ui_s(8),
                              (float)ui_s(24), (float)ui_s(22)}, "x", false)) {
        hud->war_open = false;
        return;
    }

    float wheel = (!g_modal_block && CheckCollisionPointRec(m, r)) ? GetMouseWheelMove() : 0.0f;
    int max_rows = world->war_side_a_count > world->war_side_b_count
                       ? world->war_side_a_count
                       : world->war_side_b_count;
    int pad = ui_s(14);
    int top_y = (int)r.y + ui_s(48);
    int bot_y = (int)(r.y + r.height) - ui_s(12);
    int usable_rows = (bot_y - top_y - ui_s(100)) / (ui_s(26) > 1 ? ui_s(26) : 1);
    if (usable_rows < 1) usable_rows = 1;
    int max_sc = max_rows > usable_rows ? max_rows - usable_rows : 0;
    if (wheel != 0.0f) hud->war_scroll -= (int)wheel;
    if (hud->war_scroll < 0) hud->war_scroll = 0;
    if (hud->war_scroll > max_sc) hud->war_scroll = max_sc;

    int mid_x = (int)(r.x + r.width * 0.5f);
    int side_w = (int)(r.width * 0.5f) - pad - ui_s(8);

    DrawLine(mid_x, top_y, mid_x, bot_y, COL_BORDER);

    draw_war_side_table((int)r.x + pad, top_y, side_w, bot_y,
                        i18n_t("OUR SIDE / ALLIES", "НАША СТОРОНА / СОЮЗНИКИ"),
                        COL_BLUE,
                        world->war_side_a, world->war_side_a_count, hud->war_scroll);

    draw_war_side_table(mid_x + ui_s(8), top_y, side_w, bot_y,
                        i18n_t("ENEMIES", "ПРОТИВНИКИ"),
                        COL_RED,
                        world->war_side_b, world->war_side_b_count, hud->war_scroll);
}

static bool draw_peace_conference_modal(HudState *hud,
                                        HoIDB *db,
                                        const WorldSnapshot *world,
                                        int sw,
                                        int sh) {
    if (!hud || !db || !world || world->player_nation.id <= 0) {
        return false;
    }
    DbPeaceConference confs[8];
    int ccnt = 0;
    if (db_load_peace_conferences(db_raw_handle(db), world->player_nation.id, confs, 8, &ccnt) != 0 || ccnt <= 0) {
        return false;
    }
    DbPeaceConference *c = &confs[0];
    const DbNation *loser = world_find_nation(world, c->loser_id);
    if (!loser) return false;

    hud->paused = true;
    hud->modal_active = true;
    bool dirty = false;
    bool prev_block = g_modal_block;
    g_modal_block = false;
    DrawRectangle(0, 0, sw, sh, (Color){4, 6, 10, 175});

    int mw = ui_s(540);
    int mh = ui_s(400);
    int mx = (sw - mw) / 2;
    int my = (sh - mh) / 2;
    Rectangle panel = {(float)mx, (float)my, (float)mw, (float)mh};
    DrawRectangleRec(panel, COL_BG_DARK);
    DrawRectangleLinesEx(panel, 2.0f, COL_ACCENT);

    ui_draw_text(i18n_t("PEACE CONFERENCE", "МИРНАЯ КОНФЕРЕНЦИЯ"), mx + ui_s(18), my + ui_s(14), 16, COL_ACCENT);
    char hdr[180];
    if (c->round <= 5) {
        snprintf(hdr, sizeof(hdr),
                 i18n_t("Victor: %s | Defeated: %s | WS: %.0f | R %d/5",
                        "Победитель: %s | Проигр.: %s | ОВ: %.0f | Р %d/5"),
                 i18n_nation_short(world->player_nation.tag),
                 i18n_nation_short(loser->tag), c->war_score_left, c->round);
    } else {
        snprintf(hdr, sizeof(hdr),
                 i18n_t("Victor: %s | Defeated: %s | WS: %.0f | AI yielded",
                        "Победитель: %s | Проигр.: %s | ОВ: %.0f | ИИ уступил"),
                 i18n_nation_short(world->player_nation.tag),
                 i18n_nation_short(loser->tag), c->war_score_left);
    }
    ui_draw_text(hdr, mx + ui_s(18), my + ui_s(38), 12, COL_TEXT);

    int py = my + ui_s(66);
    int max_rows = 7;
    int shown = 0;
    for (int i = 0; i < world->province_count && shown < max_rows; i++) {
        const DbProvince *p = &world->provinces[i];
        if (p->owner_id != c->loser_id) continue;
        ui_draw_text(i18n_province_name(p->name), mx + ui_s(20), py + ui_s(3), 11, COL_TEXT);
        if (ui_button((Rectangle){(float)(mx + mw - ui_s(155)), (float)py, (float)ui_s(135), (float)ui_s(20)},
                      i18n_t("Annex (15)", "Аннекс (15)"), false)) {
            engine_peace_annex_province(db, c->id, p->id, hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
        py += ui_s(24);
        shown++;
    }

    int by = my + mh - ui_s(94);
    float bw = (float)ui_s(160);
    float bh = (float)ui_s(28);
    if (ui_button((Rectangle){(float)(mx + ui_s(18)), (float)by, bw, bh},
                  i18n_t("Puppet (35)", "Марионетка (35)"), false)) {
        engine_peace_puppet(db, c->id, hud->status_msg, sizeof(hud->status_msg));
        hud->status_timer = 3.5f;
        dirty = true;
    }
    if (ui_button((Rectangle){(float)(mx + ui_s(190)), (float)by, bw, bh},
                  i18n_t("Change Gov (20)", "Смена прав. (20)"), false)) {
        engine_peace_change_gov(db, c->id, hud->status_msg, sizeof(hud->status_msg));
        hud->status_timer = 3.5f;
        dirty = true;
    }
    if (ui_button((Rectangle){(float)(mx + ui_s(362)), (float)by, bw, bh},
                  i18n_t("Reparations (20)", "Репарации (20)"), false)) {
        engine_peace_reparations(db, c->id, hud->status_msg, sizeof(hud->status_msg));
        hud->status_timer = 3.5f;
        dirty = true;
    }

    if (c->round <= 5) {
        if (ui_button((Rectangle){(float)(mx + ui_s(18)), (float)(my + mh - ui_s(48)), (float)((mw - ui_s(44)) / 2), (float)ui_s(30)},
                      i18n_t("Next Round (AI)", "След. раунд (ИИ)"), false)) {
            engine_peace_next_round(db, c->id, hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.5f;
            dirty = true;
        }
        if (ui_button((Rectangle){(float)(mx + ui_s(26) + (mw - ui_s(44)) / 2), (float)(my + mh - ui_s(48)), (float)((mw - ui_s(44)) / 2), (float)ui_s(30)},
                      i18n_t("Finish (Annex Rest)", "Завершить (аннекс)"), true)) {
            engine_peace_finish(db, c->id, hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.5f;
            dirty = true;
        }
    } else {
        if (ui_button((Rectangle){(float)(mx + ui_s(18)), (float)(my + mh - ui_s(48)), (float)(mw - ui_s(36)), (float)ui_s(30)},
                      i18n_t("Finish Conference (Annex Remaining)", "Завершить конференцию (аннексировать остаток)"), true)) {
            engine_peace_finish(db, c->id, hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.5f;
            dirty = true;
        }
    }

    g_modal_block = prev_block;
    return dirty;
}

static bool draw_hist_event_modal(HudState *hud,
                                  HoIDB *db,
                                  const WorldSnapshot *world,
                                  int sw,
                                  int sh) {
    if (!hud || !db || !world || world->player_nation.id <= 0) {
        return false;
    }
    EnginePendingEvent ev;
    if (engine_load_pending_event(db, world->player_nation.id, &ev) != 1) {
        return false;
    }
    bool dirty = false;
    bool prev_block = g_modal_block;
    g_modal_block = false;

    int mw = (int)((float)sw * 0.46f);
    int mh = (int)((float)sh * 0.40f);
    if (mw < ui_s(460)) mw = ui_s(460);
    if (mh < ui_s(280)) mh = ui_s(280);
    if (mw > sw - ui_s(40)) mw = sw - ui_s(40);
    if (mh > sh - ui_s(120)) mh = sh - ui_s(120);
    int mx = (sw - mw) / 2;
    int my = (sh - mh) / 2 + ui_s(16);

    Rectangle panel = {(float)mx, (float)my, (float)mw, (float)mh};
    DrawRectangleRec(panel, (Color){16, 20, 27, 248});
    DrawRectangle(mx, my, mw, ui_s(48), (Color){44, 52, 68, 252});
    DrawRectangleLinesEx(panel, 2.5f, COL_ACCENT);

    ui_draw_text(ev.title, mx + ui_s(24), my + ui_s(14), 20, COL_ACCENT);

    char timer_buf[128];
    snprintf(timer_buf, sizeof(timer_buf),
             i18n_t("Auto-choice in %d day(s)", "Автовыбор через %d дн."),
             ev.days_left);
    int tw = ui_measure_text(timer_buf, 12);
    ui_draw_text(timer_buf, mx + mw - tw - ui_s(24), my + ui_s(18), 12, COL_TEXT_DIM);

    ui_draw_text(ev.body, mx + ui_s(24), my + ui_s(82), 14, COL_TEXT);

    Vector2 mouse = GetMousePosition();
    int btn_h = ui_s(42);
    int btn_w = mw - ui_s(48);
    int btn_y = my + mh - (ev.has_opt_b ? ui_s(122) : ui_s(68));

    Rectangle r_a = {(float)(mx + ui_s(24)), (float)btn_y, (float)btn_w, (float)btn_h};
    if (CheckCollisionPointRec(mouse, r_a) && ev.tip_a[0] != '\0') {
        snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s", ev.tip_a);
    }
    if (ui_button(r_a, ev.opt_a, true)) {
        engine_resolve_event(db, world->player_nation.id, ev.code, 0,
                             hud->status_msg, sizeof(hud->status_msg));
        hud->status_timer = 3.5f;
        dirty = true;
    }

    if (ev.has_opt_b) {
        Rectangle r_b = {(float)(mx + ui_s(24)), (float)(btn_y + btn_h + ui_s(14)), (float)btn_w, (float)btn_h};
        if (CheckCollisionPointRec(mouse, r_b) && ev.tip_b[0] != '\0') {
            snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s", ev.tip_b);
        }
        if (ui_button(r_b, ev.opt_b, false)) {
            engine_resolve_event(db, world->player_nation.id, ev.code, 1,
                                 hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.5f;
            dirty = true;
        }
    }

    g_modal_block = prev_block;
    return dirty;
}

bool hud_update_and_draw(HudState *hud,
                         HoIDB *db,
                         const WorldSnapshot *world,
                         int hovered_province_id,
                         int *selected_province_id,
                         Camera2D *camera) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    bool dirty = false;
    g_last_db = db;
    snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s", hud->map_tooltip);

    float dt = GetFrameTime();
    if (hud->status_timer > 0.0f) {
        hud->status_timer -= dt;
        if (hud->status_timer < 0.0f) hud->status_timer = 0.0f;
    }
    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        if (hud->toasts[i].timer > 0.0f) {
            hud->toasts[i].timer -= dt;
            if (hud->toasts[i].timer < 0.0f) hud->toasts[i].timer = 0.0f;
        }
    }

    bool player_cap_modal = false;
    if (world && world->province_count > 0 && world->player_nation.id > 0 &&
        count_controlled_provinces(world, world->player_nation.id) == 0 &&
        !hud->observer_mode) {
        if (!hud->capitulation_prompted) {
            hud->paused = true;
            hud->capitulation_prompted = true;
        }
        hud->modal_active = true;
        player_cap_modal = true;
    }

    bool has_peace_conf = false;
    static int g_pc_day = -1;
    static int g_pc_nid = -1;
    static bool g_pc_cached = false;
    if (db && world && world->player_nation.id > 0) {
        if (g_pc_day != world->game_day || g_pc_nid != world->player_nation.id || dirty) {
            DbPeaceConference pchk[1];
            int pchk_cnt = 0;
            g_pc_cached = (db_load_peace_conferences(db_raw_handle(db), world->player_nation.id, pchk, 1, &pchk_cnt) == 0 && pchk_cnt > 0);
            g_pc_day = world->game_day;
            g_pc_nid = world->player_nation.id;
        }
        if (g_pc_cached) {
            has_peace_conf = true;
            hud->paused = true;
            hud->modal_active = true;
        }
    }
    if (!player_cap_modal && !has_peace_conf && hud->modal_active) {
        hud->modal_active = false;
    }

    g_modal_block = hud->modal_active;
    if (world && world->player_nation.id > 0 &&
        (g_army_nation_id != world->player_nation.id || dirty)) {
        refresh_army_cache(db, world->player_nation.id);
    }
    static int g_slot_day = -1;
    static int g_slot_nid = -1;
    static int g_slot_lvl = 0;
    if (db && world && world->player_nation.id > 0 &&
        (g_slot_day != world->game_day || g_slot_nid != world->player_nation.id || dirty)) {
        g_slot_lvl = db_get_nation_tech_level(db_raw_handle(db), world->player_nation.id, "INDUSTRY_SLOTS");
        g_slot_day = world->game_day;
        g_slot_nid = world->player_nation.id;
    }
    map_render_set_build_mode(hud->active_build_type);
    map_render_set_slot_tech_level(g_slot_lvl);
    static int g_airm_day = -1;
    static int g_airm_nid = -1;
    static double g_airm_sup[4] = {0.5, 0.5, 0.5, 0.5};
    if (db && world && world->player_nation.id > 0 &&
        (g_airm_day != world->game_day || g_airm_nid != world->player_nation.id || dirty)) {
        for (int r = 1; r <= 4; r++) {
            g_airm_sup[r - 1] = engine_air_superiority(db, world->player_nation.id, r);
        }
        g_airm_day = world->game_day;
        g_airm_nid = world->player_nation.id;
    }
    map_render_set_air_superiority(g_airm_sup);
    map_render_set_army_frontlines(g_army_frontlines, g_army_frontline_count);
    draw_top_bars(hud, world, sw);
    draw_status_banner(hud, sw);
    draw_event_toasts(hud, sw);
    draw_escalation_dropdown(hud, world, sw, sh, selected_province_id, camera);
    if (draw_side_drawer(hud, db, world, sh, selected_province_id, camera)) {
        dirty = true;
    }
    if (navy_view_active(hud) && navy_panel_visible(hud)) *selected_province_id=0;
    if (*selected_province_id > 0) {
        if (draw_province_inspector(hud, db, world, *selected_province_id, sh)) {
            dirty = true;
        }
    }
    draw_war_notification_and_popup(hud, db, world, sw, sh);
    draw_map_mode_rail(hud, sw, sh);
    if (navy_view_active(hud)) {
        if (navy_panel_draw(hud,db,world,sw,sh)) dirty=true;
    } else if (draw_army_strip(hud, db, world, sw, sh, *selected_province_id)) {
        dirty = true;
    }
    draw_bottom_right_hint(world, hud->selected_fleet_zone, hud->selected_fleet_movement_id, hovered_province_id, sw, sh);
    if (!player_cap_modal && !has_peace_conf) {
        if (draw_hist_event_modal(hud, db, world, sw, sh)) {
            dirty = true;
        }
    }
    draw_tooltip(sw);
    g_modal_block = false;
    if (player_cap_modal) {
        draw_player_capitulation_modal(hud, world, sw, sh);
    } else if (has_peace_conf) {
        hud->modal_active = false;
        if (draw_peace_conference_modal(hud, db, world, sw, sh)) {
            g_pc_day = -1;
            g_pc_cached = false;
            dirty = true;
        } else if (!hud->modal_active) {
            g_pc_day = -1;
            g_pc_cached = false;
        }
    } else {
        draw_capitulation_modal(hud, sw, sh);
    }
    return dirty;
}
