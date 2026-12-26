#include "ui/hud.h"

#include <stdio.h>
#include <string.h>

#define HUD_TOP_H      52
#define HUD_SUB_H      30
#define HUD_BAR_TOTAL  (HUD_TOP_H + HUD_SUB_H)
#define INSP_W         350
#define INSP_H         270
#define DRAWER_W       370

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

static bool ui_button(Rectangle r, const char *label, bool active) {
    Vector2 m = GetMousePosition();
    bool hovered = CheckCollisionPointRec(m, r);
    Color bg = active ? COL_BG_BTN_ACT : (hovered ? COL_BG_BTN_HOV : COL_BG_BTN);
    Color border = active ? COL_ACCENT : COL_BORDER;

    DrawRectangleRec(r, bg);
    DrawRectangleLinesEx(r, 1.0f, border);

    int fs = 12;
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
    float h = max_h < 420.0f ? max_h : 420.0f;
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
}

static void draw_province_inspector(HudState *hud, const WorldSnapshot *world,
                                    int province_id, int screen_h) {
    const DbProvince *prov = world_find_province(world, province_id);
    if (!prov) {
        return;
    }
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
    y += 24;

    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 8;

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
    y += 18;

    if (prov->controller_id == world->player_nation.id) {
        bool sup = world_is_province_supplied(world, prov->id);
        DrawText(sup ? "Supply: Connected to Capital" : "Supply: CUT OFF (Encircled)",
                 x, y, 11, sup ? COL_GREEN : COL_RED);
        y += 16;
    }

    char econ_line[96];
    snprintf(econ_line, sizeof(econ_line),
             "CIV: %d   MIL: %d   |   STL: %d  OIL: %d  RUB: %d",
             prov->factories_civ, prov->factories_mil,
             prov->steel, prov->oil, prov->rubber);
    DrawText(econ_line, x, y, 11, COL_TEXT_DIM);
    y += 18;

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

static void draw_side_drawer(const HudState *hud, const WorldSnapshot *world, int screen_h) {
    if (hud->active_drawer == HUD_DRAWER_NONE) {
        return;
    }
    Rectangle r = drawer_rect(screen_h);
    DrawRectangleRec(r, COL_BG_PANEL);
    DrawRectangleLinesEx(r, 1.0f, COL_BORDER);

    int x = (int)r.x + 12;
    int y = (int)r.y + 10;
    int w = (int)r.width - 24;
    int max_y = (int)(r.y + r.height - 16);

    const char *title = "";
    switch (hud->active_drawer) {
        case HUD_DRAWER_DIPLOMACY:  title = "Diplomacy"; break;
        case HUD_DRAWER_PRODUCTION: title = "Military Production"; break;
        case HUD_DRAWER_ARMY:       title = "Armed Forces"; break;
        case HUD_DRAWER_EVENTS:     title = "Event Log"; break;
        default: break;
    }
    DrawText(title, x, y, 15, COL_ACCENT);
    y += 24;
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 10;

    if (hud->active_drawer == HUD_DRAWER_DIPLOMACY) {
        for (int i = 0; i < hud->diplomacy_count && y + 18 <= max_y; i++) {
            const DbDiplomacy *d = &hud->diplomacy[i];
            const char *other_tag = (d->nation_a_id == world->player_nation.id) ? d->tag_b : d->tag_a;
            Color rel_col = COL_TEXT_DIM;
            if (strcmp(d->relation_type, "WAR") == 0) rel_col = COL_RED;
            else if (strcmp(d->relation_type, "ALLIANCE") == 0) rel_col = COL_BLUE;

            char line[96];
            snprintf(line, sizeof(line), "%-4s  |  %-9s  (Opinion: %+d)",
                     other_tag, d->relation_type, d->opinion);
            DrawText(line, x, y, 12, rel_col);
            y += 20;
        }
        if (hud->diplomacy_count == 0) {
            DrawText("No active treaties or wars.", x, y, 12, COL_TEXT_DIM);
        }
    } else if (hud->active_drawer == HUD_DRAWER_PRODUCTION) {
        for (int i = 0; i < hud->production_count && y + 38 <= max_y; i++) {
            const DbProductionLine *pl = &hud->production[i];
            char line[96];
            snprintf(line, sizeof(line), "%s  [%d MIL]  (%.0f/%.0f)",
                     pl->template_name, pl->factories_assigned, pl->progress, pl->prod_cost);
            DrawText(line, x, y, 12, COL_TEXT);
            y += 16;

            float pct = pl->prod_cost > 0.0 ? (float)(pl->progress / pl->prod_cost) : 0.0f;
            if (pct > 1.0f) pct = 1.0f;
            Rectangle bar = {(float)x, (float)y, (float)w, 8.0f};
            DrawRectangleRec(bar, (Color){18, 21, 26, 255});
            DrawRectangle((int)bar.x, (int)bar.y, (int)(bar.width * pct), (int)bar.height, COL_GREEN);
            DrawRectangleLinesEx(bar, 1.0f, COL_BORDER);
            y += 18;
        }
        if (hud->production_count == 0) {
            DrawText("No active production lines.", x, y, 12, COL_TEXT_DIM);
        }
    } else if (hud->active_drawer == HUD_DRAWER_ARMY) {
        for (int i = 0; i < world->unit_count && y + 18 <= max_y; i++) {
            const DbUnit *u = &world->units[i];
            if (u->nation_id != world->player_nation.id) {
                continue;
            }
            const DbProvince *p = world_find_province(world, u->province_id);
            const DbProvince *t = u->target_province_id > 0
                                    ? world_find_province(world, u->target_province_id)
                                    : NULL;
            char line[192];
            if (t) {
                snprintf(line, sizeof(line), "#%d %-15.15s %s -> %s",
                         u->id, u->template_name, p ? p->name : "?", t->name);
            } else {
                snprintf(line, sizeof(line), "#%d %-16.16s @ %-15s%s",
                         u->id, u->template_name, p ? p->name : "?",
                         u->is_encircled ? " [ENC]" : "");
            }
            DrawText(line, x, y, 11, u->is_encircled ? COL_RED : COL_TEXT);
            y += 17;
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

void hud_update_and_draw(HudState *hud,
                         const WorldSnapshot *world,
                         int hovered_province_id,
                         int selected_province_id) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();

    if (hud->status_timer > 0.0f) {
        hud->status_timer -= GetFrameTime();
        if (hud->status_timer < 0.0f) hud->status_timer = 0.0f;
    }

    draw_top_bars(hud, world, sw);
    draw_status_banner(hud, sw);
    draw_side_drawer(hud, world, sh);
    if (selected_province_id > 0) {
        draw_province_inspector(hud, world, selected_province_id, sh);
    }
    draw_bottom_right_hint(world, hovered_province_id, sw, sh);
}
