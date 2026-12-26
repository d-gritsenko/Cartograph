#include "ui/hud.h"

#include "engine/engine.h"
#include <stdio.h>
#include <string.h>

#define HUD_TOP_H      52
#define HUD_SUB_H      30
#define HUD_BAR_TOTAL  (HUD_TOP_H + HUD_SUB_H)
#define INSP_W         360
#define INSP_H         285
#define DRAWER_W       410

static const Color COL_BG_DARK    = {20, 23, 28, 242};
static const Color COL_BG_PANEL   = {26, 30, 37, 244};
static const Color COL_BG_BTN     = {36, 42, 51, 255};
static const Color COL_BG_BTN_HOV = {48, 56, 68, 255};
static const Color COL_BG_BTN_ACT = {64, 78, 98, 255};
static const Color COL_BORDER     = {52, 60, 72, 255};
static const Color COL_TEXT       = {216, 222, 233, 255};
static const Color COL_TEXT_DIM   = {140, 150, 165, 255};
static const Color COL_ACCENT     = {229, 192, 123, 255};
static const Color COL_GREEN      = {132, 178, 124, 255};
static const Color COL_RED        = {198, 92, 92, 255};
static const Color COL_BLUE       = {110, 164, 212, 255};

static bool g_modal_block = false;

static bool ui_button(Rectangle r, const char *label, bool active) {
    Vector2 m = GetMousePosition();
    bool hovered = !g_modal_block && CheckCollisionPointRec(m, r);
    Color bg = active ? COL_BG_BTN_ACT : (hovered ? COL_BG_BTN_HOV : COL_BG_BTN);
    Color border = active ? COL_ACCENT : COL_BORDER;

    DrawRectangleRec(r, bg);
    DrawRectangleLinesEx(r, 1.0f, border);

    int fs = r.height <= 18.0f ? 10 : 12;
    int tw = MeasureText(label, fs);
    int tx = (int)(r.x + (r.width - (float)tw) * 0.5f);
    int ty = (int)(r.y + (r.height - (float)fs) * 0.5f);
    DrawText(label, tx, ty, fs, active ? COL_ACCENT : COL_TEXT);

    return hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static Rectangle inspector_rect(int screen_h) {
    return (Rectangle){12.0f, (float)(screen_h - INSP_H - 12), (float)INSP_W, (float)INSP_H};
}

static Rectangle drawer_rect(int screen_h) {
    float max_h = (float)(screen_h - HUD_BAR_TOTAL - 24);
    float h = max_h < 460.0f ? max_h : 460.0f;
    return (Rectangle){12.0f, (float)(HUD_BAR_TOTAL + 10), (float)DRAWER_W, h};
}

void hud_init(HudState *hud) {
    memset(hud, 0, sizeof(*hud));
    hud->paused = false;
    hud->speed = 2;
    hud->map_mode = MAP_MODE_POLITICAL;
    hud->active_drawer = HUD_DRAWER_NONE;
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

bool hud_wants_mouse(const HudState *hud, Vector2 mouse_pos, int screen_w, int screen_h,
                     int selected_province_id) {
    if (hud->modal_active) {
        return true;
    }
    Rectangle top = {0.0f, 0.0f, (float)screen_w, (float)HUD_BAR_TOTAL};
    if (CheckCollisionPointRec(mouse_pos, top)) {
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
    return false;
}

static void format_manpower(int mp, char *buf, size_t sz) {
    if (mp >= 1000000) {
        snprintf(buf, sz, "%.2fM", (double)mp / 1000000.0);
    } else if (mp >= 1000) {
        snprintf(buf, sz, "%dK", mp / 1000);
    } else {
        snprintf(buf, sz, "%d", mp);
    }
}

static const char *short_tpl_tag(const char *name) {
    if (strstr(name, "Panzer"))    return "ARM";
    if (strstr(name, "Motorized")) return "MOT";
    if (strstr(name, "Mountain"))  return "MTN";
    if (strstr(name, "Garrison"))  return "GAR";
    return "INF";
}

static void draw_top_bars(HudState *hud, const WorldSnapshot *world, int screen_w) {
    DrawRectangle(0, 0, screen_w, HUD_TOP_H, COL_BG_DARK);
    DrawLine(0, HUD_TOP_H - 1, screen_w, HUD_TOP_H - 1, COL_BORDER);

    Color nation_col = map_parse_hex_color(world->player_nation.color_hex);
    DrawRectangle(10, 10, 8, 32, nation_col);
    DrawRectangleLines(10, 10, 8, 32, COL_BORDER);

    char title_buf[80];
    snprintf(title_buf, sizeof(title_buf), "[%s] %s",
             world->player_nation.tag, world->player_nation.name);
    DrawText(title_buf, 26, 10, 15, COL_TEXT);
    DrawText(world->player_nation.ideology, 26, 29, 11, COL_TEXT_DIM);

    int sx = 260;
    char mp_buf[24];
    format_manpower(world->player_nation.manpower, mp_buf, sizeof(mp_buf));

    char stat_line[192];
    snprintf(stat_line, sizeof(stat_line),
             "PP: %.0f   MP: %s   CIV: %d   MIL: %d/%d   STL: %d   OIL: %d   RUB: %d",
             world->player_nation.political_power,
             mp_buf,
             world->player_econ.factories_civ,
             world->player_econ.assigned_mil_factories,
             world->player_econ.factories_mil,
             world->player_econ.steel,
             world->player_econ.oil,
             world->player_econ.rubber);
    DrawText(stat_line, sx, 19, 13, COL_TEXT);

    int right_x = screen_w - 305;
    if (right_x < sx + 510) {
        right_x = sx + 510;
    }
    if (right_x + 295 <= screen_w) {
        DrawText(world->game_date, right_x, 9, 16, hud->paused ? COL_ACCENT : COL_GREEN);
        DrawText(hud->paused ? "PAUSED" : "RUNNING", right_x, 29, 10,
                 hud->paused ? COL_ACCENT : COL_GREEN);

        float bx = (float)(right_x + 120);
        if (ui_button((Rectangle){bx, 13.0f, 28.0f, 26.0f}, "||", hud->paused)) {
            hud->paused = !hud->paused;
        }
        bx += 32.0f;
        for (int s = 1; s <= 5; s++) {
            char sl[4];
            snprintf(sl, sizeof(sl), "%d", s);
            if (ui_button((Rectangle){bx, 13.0f, 24.0f, 26.0f}, sl, !hud->paused && hud->speed == s)) {
                hud->speed = s;
                hud->paused = false;
            }
            bx += 27.0f;
        }
    }

    DrawRectangle(0, HUD_TOP_H, screen_w, HUD_SUB_H, COL_BG_PANEL);
    DrawLine(0, HUD_BAR_TOTAL - 1, screen_w, HUD_BAR_TOTAL - 1, COL_BORDER);

    struct {
        HudDrawerTab tab;
        const char *label;
    } tabs[] = {
        {HUD_DRAWER_DIPLOMACY, "Diplomacy"},
        {HUD_DRAWER_PRODUCTION, "Production"},
        {HUD_DRAWER_ARMY, "Army"},
        {HUD_DRAWER_EVENTS, "Event Log"}
    };
    float tx = 10.0f;
    for (int i = 0; i < 4; i++) {
        if (ui_button((Rectangle){tx, (float)(HUD_TOP_H + 4), 96.0f, 22.0f},
                      tabs[i].label, hud->active_drawer == tabs[i].tab)) {
            hud->active_drawer = (hud->active_drawer == tabs[i].tab) ? HUD_DRAWER_NONE : tabs[i].tab;
        }
        tx += 102.0f;
    }

    float mx = (float)(screen_w - 208);
    if (ui_button((Rectangle){mx, (float)(HUD_TOP_H + 4), 96.0f, 22.0f},
                  "Political", hud->map_mode == MAP_MODE_POLITICAL)) {
        hud->map_mode = MAP_MODE_POLITICAL;
    }
    if (ui_button((Rectangle){mx + 102.0f, (float)(HUD_TOP_H + 4), 96.0f, 22.0f},
                  "Supply", hud->map_mode == MAP_MODE_SUPPLY)) {
        hud->map_mode = MAP_MODE_SUPPLY;
    }

    float sx_btn = mx - 138.0f;
    if (sx_btn > tx + 10.0f) {
        if (ui_button((Rectangle){sx_btn, (float)(HUD_TOP_H + 4), 64.0f, 22.0f}, "Save", false)) {
            hud->save_requested = true;
        }
        if (ui_button((Rectangle){sx_btn + 68.0f, (float)(HUD_TOP_H + 4), 64.0f, 22.0f}, "Menu", false)) {
            hud->return_to_menu = true;
        }
    }
}

static bool draw_province_inspector(HudState *hud, HoIDB *db, const WorldSnapshot *world,
                                    int province_id, int screen_h) {
    const DbProvince *prov = world_find_province(world, province_id);
    if (!prov) {
        return false;
    }
    bool dirty = false;
    const DbNation *owner = world_find_nation(world, prov->owner_id);
    const DbNation *ctrl = world_find_nation(world, prov->controller_id);

    Rectangle r = inspector_rect(screen_h);
    DrawRectangleRec(r, COL_BG_PANEL);
    DrawRectangleLinesEx(r, 1.0f, COL_BORDER);

    int x = (int)r.x + 12;
    int y = (int)r.y + 10;
    int w = (int)r.width - 24;

    DrawText(prov->name, x, y, 16, COL_ACCENT);
    int tw = MeasureText(prov->terrain, 11);
    DrawText(prov->terrain, x + w - tw, y + 3, 11, COL_TEXT_DIM);
    y += 23;

    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 7;

    Color ctrl_col = ctrl ? map_parse_hex_color(ctrl->color_hex) : COL_TEXT_DIM;
    DrawRectangle(x, y + 1, 10, 10, ctrl_col);
    DrawRectangleLines(x, y + 1, 10, 10, COL_BORDER);

    char ctrl_line[96];
    if (prov->owner_id == prov->controller_id) {
        snprintf(ctrl_line, sizeof(ctrl_line), "Controller: [%s] %s",
                 ctrl ? ctrl->tag : "?", ctrl ? ctrl->name : "Unknown");
    } else {
        snprintf(ctrl_line, sizeof(ctrl_line), "Occupied: [%s] (Owner: %s)",
                 ctrl ? ctrl->tag : "?", owner ? owner->tag : "?");
    }
    DrawText(ctrl_line, x + 16, y, 12, COL_TEXT);
    y += 17;

    if (prov->controller_id == world->player_nation.id) {
        bool sup = world_is_province_supplied(world, prov->id);
        DrawText(sup ? "Supply: Connected to Capital" : "Supply: CUT OFF (Encircled)",
                 x, y, 11, sup ? COL_GREEN : COL_RED);
        y += 15;
    }

    char econ_line[96];
    snprintf(econ_line, sizeof(econ_line),
             "CIV:%d MIL:%d | STL:%d OIL:%d RUB:%d",
             prov->factories_civ, prov->factories_mil,
             prov->steel, prov->oil, prov->rubber);
    DrawText(econ_line, x, y, 11, COL_TEXT_DIM);

    if (prov->controller_id == world->player_nation.id) {
        if (ui_button((Rectangle){(float)(x + w - 104), (float)(y - 2), 50.0f, 16.0f}, "+CIV", false)) {
            engine_build_factory(db, world->player_nation.id, prov->id, false,
                                 hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
        if (ui_button((Rectangle){(float)(x + w - 50), (float)(y - 2), 50.0f, 16.0f}, "+MIL", false)) {
            engine_build_factory(db, world->player_nation.id, prov->id, true,
                                 hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
    }
    y += 19;

    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 7;
    DrawText("Divisions (click to select):", x, y, 11, COL_TEXT_DIM);
    if (ui_button((Rectangle){(float)(x + w - 74), (float)(y - 2), 74.0f, 16.0f}, "Select All", false)) {
        hud_select_province_units(hud, world, prov->id);
    }
    y += 20;

    int shown = 0;
    Vector2 mouse = GetMousePosition();
    for (int i = 0; i < world->unit_count; i++) {
        const DbUnit *u = &world->units[i];
        if (u->province_id != prov->id) {
            continue;
        }
        if (y + 18 > (int)(r.y + r.height - 8)) {
            DrawText("...", x, y, 11, COL_TEXT_DIM);
            break;
        }

        const DbNation *un = world_find_nation(world, u->nation_id);
        bool mine = (u->nation_id == world->player_nation.id);
        bool sel = is_unit_selected(hud, u->id);
        Rectangle row = {(float)(x - 4), (float)(y - 1), (float)(w + 8), 16.0f};
        bool row_hov = mine && CheckCollisionPointRec(mouse, row);

        if (sel) {
            DrawRectangleRec(row, (Color){44, 68, 52, 200});
            DrawRectangleLinesEx(row, 1.0f, COL_GREEN);
        } else if (row_hov) {
            DrawRectangleRec(row, (Color){44, 52, 62, 180});
        }
        if (row_hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            hud->selected_unit_ids[0] = u->id;
            hud->selected_unit_count = 1;
        }

        const DbProvince *tgt = u->target_province_id > 0
                                    ? world_find_province(world, u->target_province_id)
                                    : NULL;
        char uline[144];
        if (tgt) {
            snprintf(uline, sizeof(uline), "[%s] %-14.14s HP:%.0f ORG:%.0f -> %s",
                     un ? un->tag : "?", u->template_name, u->hp, u->org, tgt->name);
        } else {
            snprintf(uline, sizeof(uline), "[%s] %-16.16s HP:%.0f ORG:%.0f%s",
                     un ? un->tag : "?", u->template_name, u->hp, u->org,
                     u->is_encircled ? " [ENC]" : "");
        }
        DrawText(uline, x, y + 1, 10, u->is_encircled ? COL_RED : (sel ? COL_GREEN : COL_TEXT));
        y += 18;
        shown++;
    }
    if (shown == 0) {
        DrawText("None", x, y, 11, COL_TEXT_DIM);
    }
    return dirty;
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
            if (p[len] == ' ') {
                last_space = len;
            }
            if (MeasureText(line, font_sz) > max_w) {
                break;
            }
            len++;
        }
        if (p[len] == '\0') {
            DrawText(p, x, y, font_sz, col);
            y += font_sz + 3;
            break;
        }
        int cut = (last_space > 0) ? last_space : (len > 0 ? len : 1);
        memcpy(line, p, (size_t)cut);
        line[cut] = '\0';
        DrawText(line, x, y, font_sz, col);
        y += font_sz + 3;
        p += cut;
        while (*p == ' ') {
            p++;
        }
    }
    return y;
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

static int count_controlled_provinces(const WorldSnapshot *world, int nation_id) {
    int count = 0;
    for (int i = 0; i < world->province_count; i++) {
        if (world->provinces[i].controller_id == nation_id) {
            count++;
        }
    }
    return count;
}

static bool draw_side_drawer(HudState *hud,
                             HoIDB *db,
                             const WorldSnapshot *world,
                             int screen_h,
                             int *selected_province_id,
                             Camera2D *camera) {
    if (hud->active_drawer == HUD_DRAWER_NONE) {
        return false;
    }
    bool dirty = false;
    Rectangle r = drawer_rect(screen_h);
    DrawRectangleRec(r, COL_BG_PANEL);
    DrawRectangleLinesEx(r, 1.0f, COL_BORDER);

    Vector2 mouse = GetMousePosition();
    float wheel = CheckCollisionPointRec(mouse, r) ? GetMouseWheelMove() : 0.0f;

    int x = (int)r.x + 12;
    int y = (int)r.y + 10;
    int w = (int)r.width - 24;
    int max_y = (int)(r.y + r.height - 14);

    const char *title = "";
    switch (hud->active_drawer) {
        case HUD_DRAWER_DIPLOMACY:  title = "Diplomacy (PP: War 20 | Ally 30 | Peace 40 | +Op 15)"; break;
        case HUD_DRAWER_PRODUCTION: title = "Military Production"; break;
        case HUD_DRAWER_ARMY:       title = "Army & Division Templates"; break;
        case HUD_DRAWER_EVENTS:     title = "Event Log"; break;
        default: break;
    }
    DrawText(title, x, y, 12, COL_ACCENT);
    y += 22;
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 8;

    if (hud->active_drawer == HUD_DRAWER_DIPLOMACY) {
        int other_ids[32];
        int other_count = 0;
        for (int i = 0; i < world->nation_count; i++) {
            if (world->nations[i].id != world->player_nation.id) {
                other_ids[other_count++] = i;
            }
        }

        if (wheel != 0.0f) {
            hud->diplo_scroll -= (int)wheel * 2;
        }
        int visible_rows = (max_y - y) / 24;
        if (visible_rows < 1) visible_rows = 1;
        int max_scroll = other_count > visible_rows ? other_count - visible_rows : 0;
        if (hud->diplo_scroll < 0) hud->diplo_scroll = 0;
        if (hud->diplo_scroll > max_scroll) hud->diplo_scroll = max_scroll;

        for (int idx = hud->diplo_scroll; idx < other_count && y + 22 <= max_y; idx++) {
            const DbNation *n = &world->nations[other_ids[idx]];
            int ctrl_cnt = count_controlled_provinces(world, n->id);
            const char *rel = "NEUTRAL";
            int op = 0;
            lookup_diplomacy_for(hud, world, n->id, &rel, &op);

            Color swatch = map_parse_hex_color(n->color_hex);
            DrawRectangle(x, y + 4, 8, 12, ctrl_cnt > 0 ? swatch : (Color){52, 56, 62, 255});

            if (ctrl_cnt == 0) {
                char info[64];
                snprintf(info, sizeof(info), "[%s] DEFEATED (Capitulated)", n->tag);
                DrawText(info, x + 13, y + 4, 11, COL_TEXT_DIM);
                y += 24;
                continue;
            }

            Color rel_col = COL_TEXT_DIM;
            if (strcmp(rel, "WAR") == 0) rel_col = COL_RED;
            else if (strcmp(rel, "ALLIANCE") == 0) rel_col = COL_BLUE;

            char info[64];
            snprintf(info, sizeof(info), "[%s] %-7.7s (%+d)", n->tag, rel, op);
            DrawText(info, x + 13, y + 4, 11, rel_col);

            float bx = (float)(x + w - 166);
            if (strcmp(rel, "WAR") == 0) {
                if (ui_button((Rectangle){bx, (float)y, 52.0f, 18.0f}, "Peace", false)) {
                    engine_set_diplomacy(db, world->player_nation.id, n->id, "PEACE",
                                         hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
            } else {
                if (ui_button((Rectangle){bx, (float)y, 44.0f, 18.0f}, "War", false)) {
                    engine_set_diplomacy(db, world->player_nation.id, n->id, "WAR",
                                         hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
                if (strcmp(rel, "ALLIANCE") != 0) {
                    if (ui_button((Rectangle){bx + 48.0f, (float)y, 44.0f, 18.0f}, "Ally", false)) {
                        engine_set_diplomacy(db, world->player_nation.id, n->id, "ALLIANCE",
                                             hud->status_msg, sizeof(hud->status_msg));
                        hud->status_timer = 3.0f;
                        dirty = true;
                    }
                }
                if (ui_button((Rectangle){bx + 96.0f, (float)y, 42.0f, 18.0f}, "+Op", false)) {
                    engine_set_diplomacy(db, world->player_nation.id, n->id, "IMPROVE",
                                         hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
            }
            if (ui_button((Rectangle){(float)(x + w - 24), (float)y, 24.0f, 18.0f}, "Go", false)) {
                const DbProvince *cap = world_find_province(world, n->capital_province_id);
                if (cap && camera) {
                    camera->target = (Vector2){(float)cap->center_x, (float)cap->center_y};
                    *selected_province_id = cap->id;
                }
            }
            y += 24;
        }
    } else if (hud->active_drawer == HUD_DRAWER_PRODUCTION) {
        char fac_hdr[80];
        snprintf(fac_hdr, sizeof(fac_hdr), "MIL Factories Assigned: %d / %d",
                 world->player_econ.assigned_mil_factories, world->player_econ.factories_mil);
        DrawText(fac_hdr, x, y, 12, COL_TEXT);
        y += 22;

        for (int i = 0; i < hud->production_count && y + 40 <= max_y - 54; i++) {
            const DbProductionLine *pl = &hud->production[i];
            char line[96];
            snprintf(line, sizeof(line), "%-18.18s  %d MIL (%.0f/%.0f)",
                     pl->template_name, pl->factories_assigned, pl->progress, pl->prod_cost);
            DrawText(line, x, y, 11, COL_TEXT);

            float bx = (float)(x + w - 74);
            if (ui_button((Rectangle){bx, (float)(y - 2), 20.0f, 17.0f}, "-", false)) {
                engine_adjust_production(db, world->player_nation.id, pl->id, -1,
                                         hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            if (ui_button((Rectangle){bx + 24.0f, (float)(y - 2), 20.0f, 17.0f}, "+", false)) {
                engine_adjust_production(db, world->player_nation.id, pl->id, 1,
                                         hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            if (ui_button((Rectangle){bx + 48.0f, (float)(y - 2), 24.0f, 17.0f}, "X", false)) {
                engine_remove_production_line(db, world->player_nation.id, pl->id,
                                              hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            y += 17;

            float pct = pl->prod_cost > 0.0 ? (float)(pl->progress / pl->prod_cost) : 0.0f;
            if (pct > 1.0f) pct = 1.0f;
            Rectangle bar = {(float)x, (float)y, (float)w, 8.0f};
            DrawRectangleRec(bar, (Color){18, 21, 26, 255});
            DrawRectangle((int)bar.x, (int)bar.y, (int)(bar.width * pct), (int)bar.height, COL_GREEN);
            DrawRectangleLinesEx(bar, 1.0f, COL_BORDER);
            y += 18;
        }

        DrawLine(x, max_y - 46, x + w, max_y - 46, COL_BORDER);
        DrawText("Add Production Line:", x, max_y - 40, 11, COL_TEXT_DIM);
        float px = (float)x;
        for (int t = 0; t < world->template_count && t < 5; t++) {
            char lbl[12];
            snprintf(lbl, sizeof(lbl), "+%s", short_tpl_tag(world->templates[t].name));
            if (ui_button((Rectangle){px, (float)(max_y - 22), 68.0f, 20.0f}, lbl, false)) {
                engine_add_production_line(db, world->player_nation.id, world->templates[t].id,
                                           hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            px += 74.0f;
        }
    } else if (hud->active_drawer == HUD_DRAWER_ARMY) {
        DrawText("Templates (Deploy: 10K MP + 25 PP):", x, y, 11, COL_TEXT_DIM);
        y += 17;
        for (int t = 0; t < world->template_count; t++) {
            const DbUnitTemplate *ut = &world->templates[t];
            char tline[96];
            snprintf(tline, sizeof(tline), "%-18.18s A:%.0f D:%.0f O:%.0f",
                     ut->name, ut->attack, ut->defense, ut->max_org);
            DrawText(tline, x, y + 2, 11, COL_TEXT);
            if (ui_button((Rectangle){(float)(x + w - 58), (float)y, 58.0f, 17.0f}, "Deploy", false)) {
                engine_recruit_division(db, world->player_nation.id, ut->id, *selected_province_id,
                                        hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 3.0f;
                dirty = true;
            }
            y += 20;
        }

        DrawLine(x, y + 2, x + w, y + 2, COL_BORDER);
        y += 8;
        DrawText("Player Divisions (click to focus):", x, y, 11, COL_TEXT_DIM);
        y += 16;

        int my_indices[256];
        int my_count = 0;
        for (int i = 0; i < world->unit_count; i++) {
            if (world->units[i].nation_id == world->player_nation.id) {
                my_indices[my_count++] = i;
            }
        }
        if (wheel != 0.0f) {
            hud->army_scroll -= (int)wheel * 2;
        }
        int vis = (max_y - y) / 18;
        if (vis < 1) vis = 1;
        int max_sc = my_count > vis ? my_count - vis : 0;
        if (hud->army_scroll < 0) hud->army_scroll = 0;
        if (hud->army_scroll > max_sc) hud->army_scroll = max_sc;

        for (int k = hud->army_scroll; k < my_count && y + 17 <= max_y; k++) {
            const DbUnit *u = &world->units[my_indices[k]];
            const DbProvince *p = world_find_province(world, u->province_id);
            const DbProvince *t = u->target_province_id > 0
                                    ? world_find_province(world, u->target_province_id)
                                    : NULL;

            Rectangle row = {(float)(x - 3), (float)(y - 1), (float)(w + 6), 16.0f};
            bool hov = CheckCollisionPointRec(mouse, row);
            if (hov) {
                DrawRectangleRec(row, (Color){44, 52, 62, 180});
            }
            if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && p) {
                *selected_province_id = p->id;
                hud->selected_unit_ids[0] = u->id;
                hud->selected_unit_count = 1;
                if (camera) {
                    camera->target = (Vector2){(float)p->center_x, (float)p->center_y};
                }
            }

            char line[192];
            if (t) {
                snprintf(line, sizeof(line), "#%d %-14.14s %s -> %s",
                         u->id, u->template_name, p ? p->name : "?", t->name);
            } else {
                snprintf(line, sizeof(line), "#%d %-15.15s @ %-15s%s",
                         u->id, u->template_name, p ? p->name : "?",
                         u->is_encircled ? " [ENC]" : "");
            }
            DrawText(line, x, y + 1, 10, u->is_encircled ? COL_RED : COL_TEXT);
            y += 18;
        }
    } else if (hud->active_drawer == HUD_DRAWER_EVENTS) {
        for (int i = 0; i < world->event_count && y + 32 <= max_y; i++) {
            const DbEvent *e = &world->events[i];
            char hdr[48];
            snprintf(hdr, sizeof(hdr), "Day %d [%s]", e->game_day, e->event_type);
            DrawText(hdr, x, y, 11, COL_ACCENT);
            y += 14;
            y = draw_wrapped_text(e->description, x, y, w, 11, COL_TEXT);
            y += 6;
        }
    }
    return dirty;
}

static void push_toast(HudState *hud, const char *event_type, const char *text) {
    for (int i = HUD_MAX_TOASTS - 1; i > 0; i--) {
        hud->toasts[i] = hud->toasts[i - 1];
    }
    snprintf(hud->toasts[0].event_type, sizeof(hud->toasts[0].event_type), "%s", event_type);
    snprintf(hud->toasts[0].text, sizeof(hud->toasts[0].text), "%s", text);
    hud->toasts[0].timer = strcmp(event_type, "CAPITULATION") == 0 ? 8.0f : 5.0f;
}

void hud_sync_events(HudState *hud, const WorldSnapshot *world, bool initial_load) {
    if (!hud || !world || world->event_count <= 0) {
        return;
    }
    int max_id = hud->last_seen_event_id;
    for (int i = 0; i < world->event_count; i++) {
        if (world->events[i].id > max_id) {
            max_id = world->events[i].id;
        }
    }
    if (initial_load) {
        hud->last_seen_event_id = max_id;
        return;
    }
    /* world->events is ordered newest-first; scan backwards for chronological order */
    for (int i = world->event_count - 1; i >= 0; i--) {
        const DbEvent *e = &world->events[i];
        if (e->id <= hud->last_seen_event_id) {
            continue;
        }
        push_toast(hud, e->event_type, e->description);
        if (strcmp(e->event_type, "CAPITULATION") == 0) {
            hud->modal_active = true;
            hud->paused = true;
            snprintf(hud->modal_title, sizeof(hud->modal_title), "CAPITULATION");
            snprintf(hud->modal_body, sizeof(hud->modal_body), "%s", e->description);
            snprintf(hud->modal_date, sizeof(hud->modal_date), "%s", world->game_date);
        }
    }
    hud->last_seen_event_id = max_id;
}

static void draw_event_toasts(const HudState *hud, int screen_w) {
    int y = HUD_BAR_TOTAL + 12;
    int tw_box = 330;
    int x = screen_w - tw_box - 12;

    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        const HudToast *t = &hud->toasts[i];
        if (t->timer <= 0.0f) {
            continue;
        }
        Color accent = COL_ACCENT;
        if (strcmp(t->event_type, "CAPITULATION") == 0) accent = COL_RED;
        else if (strcmp(t->event_type, "WAR") == 0)     accent = COL_RED;
        else if (strcmp(t->event_type, "ALLIANCE") == 0) accent = COL_BLUE;
        else if (strcmp(t->event_type, "CAPTURE") == 0) accent = COL_GREEN;

        float alpha_f = t->timer < 1.0f ? t->timer : 1.0f;
        unsigned char a = (unsigned char)(238.0f * alpha_f);
        Rectangle r = {(float)x, (float)y, (float)tw_box, 42.0f};
        DrawRectangleRec(r, (Color){24, 28, 35, a});
        DrawRectangle(x, y, 4, 42, (Color){accent.r, accent.g, accent.b, a});
        DrawRectangleLinesEx(r, 1.0f, (Color){COL_BORDER.r, COL_BORDER.g, COL_BORDER.b, a});

        DrawText(t->event_type, x + 12, y + 6, 10, (Color){accent.r, accent.g, accent.b, a});
        draw_wrapped_text(t->text, x + 12, y + 19, tw_box - 20, 10, (Color){COL_TEXT.r, COL_TEXT.g, COL_TEXT.b, a});
        y += 48;
    }
}

static void draw_capitulation_modal(HudState *hud, int screen_w, int screen_h) {
    if (!hud->modal_active) {
        return;
    }
    DrawRectangle(0, 0, screen_w, screen_h, (Color){0, 0, 0, 150});

    float mw = 460.0f;
    float mh = 180.0f;
    Rectangle box = {((float)screen_w - mw) * 0.5f, ((float)screen_h - mh) * 0.5f, mw, mh};
    DrawRectangleRec(box, (Color){24, 27, 34, 252});
    DrawRectangle((int)box.x, (int)box.y, (int)mw, 34, (Color){128, 42, 46, 255});
    DrawRectangleLinesEx(box, 2.0f, COL_ACCENT);

    int tw = MeasureText(hud->modal_title, 16);
    DrawText(hud->modal_title, (int)(box.x + (mw - (float)tw) * 0.5f), (int)(box.y + 9.0f), 16, COL_TEXT);

    if (hud->modal_date[0] != '\0') {
        int dw = MeasureText(hud->modal_date, 11);
        DrawText(hud->modal_date, (int)(box.x + (mw - (float)dw) * 0.5f), (int)(box.y + 46.0f), 11, COL_ACCENT);
    }

    int bw = MeasureText(hud->modal_body, 14);
    if (bw <= (int)mw - 32) {
        DrawText(hud->modal_body, (int)(box.x + (mw - (float)bw) * 0.5f), (int)(box.y + 76.0f), 14, COL_TEXT);
    } else {
        draw_wrapped_text(hud->modal_body, (int)box.x + 20, (int)box.y + 68, (int)mw - 40, 13, COL_TEXT);
    }

    Rectangle ok_btn = {box.x + (mw - 120.0f) * 0.5f, box.y + mh - 46.0f, 120.0f, 30.0f};
    if (ui_button(ok_btn, "OK", true) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_ESCAPE)) {
        hud->modal_active = false;
    }
}

static void draw_status_banner(const HudState *hud, int screen_w) {
    char banner[128] = {0};
    Color col = COL_TEXT;

    if (hud->status_timer > 0.0f && hud->status_msg[0] != '\0') {
        snprintf(banner, sizeof(banner), "%s", hud->status_msg);
        col = COL_ACCENT;
    } else if (hud->selected_unit_count > 0) {
        snprintf(banner, sizeof(banner),
                 "Selected %d division(s) - Right-click adjacent province to move/attack",
                 hud->selected_unit_count);
        col = COL_GREEN;
    } else {
        return;
    }

    int tw = MeasureText(banner, 12);
    int bx = (screen_w - tw) / 2;
    int by = HUD_BAR_TOTAL + 10;
    DrawRectangle(bx - 12, by - 4, tw + 24, 22, COL_BG_PANEL);
    DrawRectangleLines(bx - 12, by - 4, tw + 24, 22, COL_BORDER);
    DrawText(banner, bx, by, 12, col);
}

static void draw_bottom_right_hint(const WorldSnapshot *world,
                                   int hovered_province_id,
                                   int screen_w,
                                   int screen_h) {
    const char *hint = "LMB: Select | RMB Click: Move/Attack | RMB Drag/WASD: Pan | Wheel: Zoom | Space/1-5: Time | M: Supply";
    int hw = MeasureText(hint, 11);
    int hx = screen_w - hw - 14;
    int hy = screen_h - 22;
    DrawRectangle(hx - 8, hy - 4, hw + 16, 20, (Color){18, 21, 26, 215});
    DrawText(hint, hx, hy, 11, COL_TEXT_DIM);

    if (hovered_province_id > 0) {
        const DbProvince *hp = world_find_province(world, hovered_province_id);
        if (hp) {
            const DbNation *hn = world_find_nation(world, hp->controller_id);
            char hbuf[96];
            snprintf(hbuf, sizeof(hbuf), "%s (%s) - %s",
                     hp->name, hn ? hn->tag : "?", hp->terrain);
            int tw = MeasureText(hbuf, 12);
            int bx = screen_w - tw - 18;
            int by = hy - 28;
            DrawRectangle(bx - 6, by - 4, tw + 12, 22, COL_BG_PANEL);
            DrawRectangleLines(bx - 6, by - 4, tw + 12, 22, COL_BORDER);
            DrawText(hbuf, bx, by, 12, COL_TEXT);
        }
    }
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

    g_modal_block = hud->modal_active;
    draw_top_bars(hud, world, sw);
    draw_status_banner(hud, sw);
    draw_event_toasts(hud, sw);
    if (draw_side_drawer(hud, db, world, sh, selected_province_id, camera)) {
        dirty = true;
    }
    if (*selected_province_id > 0) {
        if (draw_province_inspector(hud, db, world, *selected_province_id, sh)) {
            dirty = true;
        }
    }
    draw_bottom_right_hint(world, hovered_province_id, sw, sh);
    g_modal_block = false;
    draw_capitulation_modal(hud, sw, sh);
    return dirty;
}
