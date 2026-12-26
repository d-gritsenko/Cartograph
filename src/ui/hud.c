#include "ui/hud.h"

#include "engine/engine.h"
#include "ui/i18n.h"
#include "ui/icons.h"
#include <stdio.h>
#include <string.h>

#define HUD_TOP_H      52
#define HUD_SUB_H      30
#define HUD_BAR_TOTAL  (HUD_TOP_H + HUD_SUB_H)
#define INSP_W         378
#define INSP_H         290
#define DRAWER_W       430
#define ESC_W          410
#define ESC_H          390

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
static char g_tooltip_text[192] = {0};

static bool ui_button(Rectangle r, const char *label, bool active) {
    Vector2 m = GetMousePosition();
    bool hovered = !g_modal_block && CheckCollisionPointRec(m, r);
    Color bg = active ? COL_BG_BTN_ACT : (hovered ? COL_BG_BTN_HOV : COL_BG_BTN);
    Color border = active ? COL_ACCENT : COL_BORDER;

    DrawRectangleRec(r, bg);
    DrawRectangleLinesEx(r, 1.0f, border);

    int fs = r.height <= 18.0f ? 10 : 12;
    int tw = ui_measure_text(label, fs);
    int tx = (int)(r.x + (r.width - (float)tw) * 0.5f);
    int ty = (int)(r.y + (r.height - (float)fs) * 0.5f);
    ui_draw_text(label, tx, ty, fs, active ? COL_ACCENT : COL_TEXT);

    return hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static void draw_stat_pill(int *px, int y, HudIconType icon, const char *value,
                           const char *tooltip, int min_w) {
    int fs = 12;
    int vw = ui_measure_text(value, fs);
    int w = 25 + vw + 8;
    if (w < min_w) w = min_w;
    int h = 28;

    Rectangle r = {(float)(*px), (float)y, (float)w, (float)h};
    Vector2 m = GetMousePosition();
    bool hov = !g_modal_block && CheckCollisionPointRec(m, r);

    DrawRectangleRec(r, hov ? COL_BG_BTN_HOV : COL_BG_PILL);
    DrawRectangleLinesEx(r, 1.0f, hov ? COL_ACCENT : COL_BORDER);
    draw_hud_icon(icon, r.x + 5.0f, r.y + 6.0f, 16.0f);
    ui_draw_text(value, (int)r.x + 25, (int)r.y + 8, fs, COL_TEXT);

    if (hov && tooltip) {
        snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s", tooltip);
    }
    *px += w + 5;
}

static Rectangle inspector_rect(int screen_h) {
    return (Rectangle){12.0f, (float)(screen_h - INSP_H - 12), (float)INSP_W, (float)INSP_H};
}

static Rectangle drawer_rect(int screen_h) {
    float max_h = (float)(screen_h - HUD_BAR_TOTAL - 24);
    float h = max_h < 460.0f ? max_h : 460.0f;
    return (Rectangle){12.0f, (float)(HUD_BAR_TOTAL + 10), (float)DRAWER_W, h};
}

static Rectangle escalation_rect(int screen_w, int screen_h) {
    float max_h = (float)(screen_h - HUD_BAR_TOTAL - 30);
    float h = max_h < (float)ESC_H ? max_h : (float)ESC_H;
    return (Rectangle){(float)(screen_w - ESC_W - 12), (float)(HUD_BAR_TOTAL + 8), (float)ESC_W, h};
}

void hud_init(HudState *hud) {
    memset(hud, 0, sizeof(*hud));
    hud->paused = false;
    hud->speed = 2;
    hud->map_mode = MAP_MODE_POLITICAL;
    hud->active_drawer = HUD_DRAWER_NONE;
    hud->escalation_open = false;
    hud->escalation_tab = ESC_TAB_REGIONS;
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
    if (hud->modal_active) return true;
    if (CheckCollisionPointRec(mouse_pos, (Rectangle){0.0f, 0.0f, (float)screen_w, (float)HUD_BAR_TOTAL})) {
        return true;
    }
    if (hud->escalation_open &&
        CheckCollisionPointRec(mouse_pos, escalation_rect(screen_w, screen_h))) {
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
    if (mp >= 1000000) snprintf(buf, sz, "%.2fM", (double)mp / 1000000.0);
    else if (mp >= 1000) snprintf(buf, sz, "%dK", mp / 1000);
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
    DrawRectangle(10, 10, 8, 32, nation_col);
    DrawRectangleLines(10, 10, 8, 32, COL_BORDER);

    char title_buf[128];
    snprintf(title_buf, sizeof(title_buf), "[%s] %s",
             world->player_nation.tag,
             i18n_nation_name(world->player_nation.tag, world->player_nation.name));
    ui_draw_text(title_buf, 26, 9, 14, COL_TEXT);
    ui_draw_text(i18n_ideology(world->player_nation.ideology), 26, 28, 10, COL_TEXT_DIM);

    /* Top bar: PP, Manpower, CIV, MIL (4 resources live inside the dedicated Resources tab) */
    int px = 264;
    char buf[32];

    snprintf(buf, sizeof(buf), "%.0f", world->player_nation.political_power);
    draw_stat_pill(&px, 12, ICON_PP, buf,
                   i18n_t("Political Power (+1/day): Diplomacy, Factories, Recruitment",
                          "Полит. власть (+1/день): дипломатия, заводы, наём"), 64);

    format_manpower(world->player_nation.manpower, buf, sizeof(buf));
    draw_stat_pill(&px, 12, ICON_MANPOWER, buf,
                   i18n_t("Manpower (+250/day): Reserve for divisions",
                          "Людские резервы (+250/день): нужны для дивизий"), 76);

    snprintf(buf, sizeof(buf), "%d", world->player_econ.factories_civ);
    draw_stat_pill(&px, 12, ICON_CIV_FACTORY, buf,
                   i18n_t("Civilian Factories: Budget & industry",
                          "Гражданские заводы: бюджет и экономика"), 54);

    snprintf(buf, sizeof(buf), "%d/%d", world->player_econ.assigned_mil_factories,
             world->player_econ.factories_mil);
    draw_stat_pill(&px, 12, ICON_MIL_FACTORY, buf,
                   i18n_t("Military Factories (Assigned / Total)",
                          "Военные заводы (занято / всего)"), 72);

    /* Right side: Date + Speed */
    int right_x = screen_w - 292;
    if (right_x < px + 6) right_x = px + 6;
    if (right_x + 284 <= screen_w) {
        ui_draw_text(world->game_date, right_x, 9, 15, hud->paused ? COL_ACCENT : COL_GREEN);
        ui_draw_text(hud->paused ? i18n_t("PAUSED", "ПАУЗА") : i18n_t("RUNNING", "ИДЁТ"),
                     right_x, 29, 10, hud->paused ? COL_ACCENT : COL_GREEN);

        float bx = (float)(right_x + 112);
        if (ui_button((Rectangle){bx, 13.0f, 26.0f, 26.0f}, "||", hud->paused)) {
            hud->paused = !hud->paused;
        }
        bx += 30.0f;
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

    /* Secondary bar: Diplomacy | Production | Army | Resources   ...   Save | Menu | Map Modes | Escalation */
    DrawRectangle(0, HUD_TOP_H, screen_w, HUD_SUB_H, COL_BG_PANEL);
    DrawLine(0, HUD_BAR_TOTAL - 1, screen_w, HUD_BAR_TOTAL - 1, COL_BORDER);

    struct {
        HudDrawerTab tab;
        const char *en;
        const char *ru;
        float w;
    } tabs[] = {
        {HUD_DRAWER_DIPLOMACY,  "Diplomacy",  "Дипломатия",  102.0f},
        {HUD_DRAWER_PRODUCTION, "Production", "Производство",116.0f},
        {HUD_DRAWER_ARMY,       "Army",       "Армия",        86.0f},
        {HUD_DRAWER_RESOURCES,  "Resources",  "Ресурсы",      96.0f}
    };
    float tx = 10.0f;
    for (int i = 0; i < 4; i++) {
        if (ui_button((Rectangle){tx, (float)(HUD_TOP_H + 4), tabs[i].w, 22.0f},
                      i18n_t(tabs[i].en, tabs[i].ru), hud->active_drawer == tabs[i].tab)) {
            hud->active_drawer = (hud->active_drawer == tabs[i].tab) ? HUD_DRAWER_NONE : tabs[i].tab;
        }
        tx += tabs[i].w + 6.0f;
    }

    /* Top-right Escalation counter button (dropdown trigger) */
    Rectangle esc_btn = {(float)(screen_w - 118), (float)(HUD_TOP_H + 3), 108.0f, 24.0f};
    Vector2 m = GetMousePosition();
    bool esc_hov = !g_modal_block && CheckCollisionPointRec(m, esc_btn);
    Color esc_col = escalation_color(world->global_escalation);
    DrawRectangleRec(esc_btn, hud->escalation_open ? (Color){70, 36, 36, 255} : (esc_hov ? COL_BG_BTN_HOV : COL_BG_PILL));
    DrawRectangleLinesEx(esc_btn, hud->escalation_open ? 1.5f : 1.0f, hud->escalation_open ? COL_ACCENT : esc_col);
    draw_hud_icon(ICON_ESCALATION, esc_btn.x + 6.0f, esc_btn.y + 4.0f, 16.0f);
    char ebuf[24];
    snprintf(ebuf, sizeof(ebuf), "%s %.0f%%", i18n_t("ESC", "ЭСК"), world->global_escalation);
    ui_draw_text(ebuf, (int)esc_btn.x + 26, (int)esc_btn.y + 6, 12, esc_col);
    if (esc_hov) {
        snprintf(g_tooltip_text, sizeof(g_tooltip_text), "%s",
                 i18n_t("Escalation / Threats & Event Log",
                        "Эскалация / угрозы и журнал событий"));
    }
    if (esc_hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        hud->escalation_open = !hud->escalation_open;
    }

    /* Map mode switchers */
    float mx = esc_btn.x - 216.0f;
    if (ui_button((Rectangle){mx, (float)(HUD_TOP_H + 4), 100.0f, 22.0f},
                  i18n_t("Political", "Политич."), hud->map_mode == MAP_MODE_POLITICAL)) {
        hud->map_mode = MAP_MODE_POLITICAL;
    }
    if (ui_button((Rectangle){mx + 106.0f, (float)(HUD_TOP_H + 4), 100.0f, 22.0f},
                  i18n_t("Supply", "Снабжение"), hud->map_mode == MAP_MODE_SUPPLY)) {
        hud->map_mode = MAP_MODE_SUPPLY;
    }

    float sx_btn = mx - 166.0f;
    if (sx_btn > tx + 8.0f) {
        if (ui_button((Rectangle){sx_btn, (float)(HUD_TOP_H + 4), 86.0f, 22.0f},
                      i18n_t("Save", "Сохранить"), false)) {
            hud->save_requested = true;
        }
        if (ui_button((Rectangle){sx_btn + 92.0f, (float)(HUD_TOP_H + 4), 66.0f, 22.0f},
                      i18n_t("Menu", "Меню"), false)) {
            hud->return_to_menu = true;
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
            y += font_sz + 3;
            break;
        }
        int cut = (last_space > 0) ? last_space : (len > 0 ? len : 1);
        memcpy(line, p, (size_t)cut);
        line[cut] = '\0';
        ui_draw_text(line, x, y, font_sz, col);
        y += font_sz + 3;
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

    int x = (int)r.x + 12;
    int y = (int)r.y + 10;
    int w = (int)r.width - 24;

    ui_draw_text(i18n_t("ESCALATION / THREATS", "ЭСКАЛАЦИЯ / УГРОЗЫ"), x, y + 2, 13, COL_ACCENT);
    if (ui_button((Rectangle){(float)(x + w - 24), (float)y, 24.0f, 20.0f}, "x", false)) {
        hud->escalation_open = false;
        return;
    }
    y += 28;
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 8;

    float tw = ((float)w - 12.0f) / 3.0f;
    if (ui_button((Rectangle){(float)x, (float)y, tw, 22.0f},
                  i18n_t("Regions", "Регионы"), hud->escalation_tab == ESC_TAB_REGIONS)) {
        hud->escalation_tab = ESC_TAB_REGIONS;
        hud->escalation_scroll = 0;
    }
    if (ui_button((Rectangle){(float)x + tw + 6.0f, (float)y, tw, 22.0f},
                  i18n_t("Powers", "Державы"), hud->escalation_tab == ESC_TAB_POWERS)) {
        hud->escalation_tab = ESC_TAB_POWERS;
        hud->escalation_scroll = 0;
    }
    if (ui_button((Rectangle){(float)x + (tw + 6.0f) * 2.0f, (float)y, tw, 22.0f},
                  i18n_t("Events", "События"), hud->escalation_tab == ESC_TAB_EVENTS)) {
        hud->escalation_tab = ESC_TAB_EVENTS;
        hud->escalation_scroll = 0;
    }
    y += 30;
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 10;

    int max_y = (int)(r.y + r.height - 42);
    Vector2 mouse = GetMousePosition();
    float wheel = (!g_modal_block && CheckCollisionPointRec(mouse, r)) ? GetMouseWheelMove() : 0.0f;

    if (hud->escalation_tab == ESC_TAB_REGIONS) {
        for (int i = 0; i < world->escalation_region_count && y + 32 <= max_y; i++) {
            const DbEscalationRegion *reg = &world->escalation_regions[i];
            const char *rname = i18n_region_name(reg->code);
            ui_draw_text(rname, x, y + 2, 12, COL_TEXT);

            Rectangle bar = {(float)(x + 150), (float)(y + 3), (float)(w - 190), 12.0f};
            draw_progress_bar(bar, reg->level, 100.0, escalation_color(reg->level));

            char vbuf[16];
            snprintf(vbuf, sizeof(vbuf), "%.0f", reg->level);
            ui_draw_text(vbuf, x + w - 32, y + 2, 12, escalation_color(reg->level));
            y += 34;
        }

        DrawLine(x, max_y + 4, x + w, max_y + 4, COL_BORDER);
        bool is_esc_map = (hud->map_mode == MAP_MODE_ESCALATION);
        if (ui_button((Rectangle){(float)x, (float)(max_y + 10), (float)w, 24.0f},
                      is_esc_map ? i18n_t("• Escalation Map: ON", "• Карта эскалации: ВКЛ")
                                 : i18n_t("• Escalation Map: OFF", "• Карта эскалации: ВЫКЛ"),
                      is_esc_map)) {
            hud->map_mode = is_esc_map ? MAP_MODE_POLITICAL : MAP_MODE_ESCALATION;
        }
    } else if (hud->escalation_tab == ESC_TAB_POWERS) {
        if (wheel != 0.0f) hud->escalation_scroll -= (int)wheel * 2;
        int vis = (max_y - y) / 26;
        if (vis < 1) vis = 1;
        int max_sc = world->nation_threat_count > vis ? world->nation_threat_count - vis : 0;
        if (hud->escalation_scroll < 0) hud->escalation_scroll = 0;
        if (hud->escalation_scroll > max_sc) hud->escalation_scroll = max_sc;

        for (int i = hud->escalation_scroll; i < world->nation_threat_count && y + 24 <= max_y; i++) {
            const DbNationThreat *nt = &world->nation_threats[i];
            Rectangle row = {(float)(x - 3), (float)(y - 1), (float)(w + 6), 22.0f};
            bool hov = !g_modal_block && CheckCollisionPointRec(mouse, row);
            if (hov) DrawRectangleRec(row, (Color){44, 52, 62, 185});

            Color sw = map_parse_hex_color(nt->color_hex);
            DrawRectangle(x, y + 4, 6, 12, sw);
            ui_draw_text(i18n_nation_short(nt->tag), x + 12, y + 4, 11, COL_TEXT);

            Rectangle bar = {(float)(x + 104), (float)(y + 4), (float)(w - 196), 12.0f};
            draw_progress_bar(bar, nt->threat_level, 100.0, escalation_color(nt->threat_level));

            char vbuf[32];
            snprintf(vbuf, sizeof(vbuf), "%3.0f (%+.0f)", nt->threat_level, nt->threat_delta);
            ui_draw_text(vbuf, x + w - 90, y + 4, 11, escalation_color(nt->threat_level));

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
            y += 26;
        }
        DrawLine(x, max_y + 4, x + w, max_y + 4, COL_BORDER);
        ui_draw_text(i18n_t("• Click nation to focus camera", "• Клик — фокус на страну"),
                     x, max_y + 14, 11, COL_TEXT_DIM);
    } else if (hud->escalation_tab == ESC_TAB_EVENTS) {
        if (wheel != 0.0f) hud->escalation_scroll -= (int)wheel * 2;
        int vis = 8;
        int max_sc = world->event_count > vis ? world->event_count - vis : 0;
        if (hud->escalation_scroll < 0) hud->escalation_scroll = 0;
        if (hud->escalation_scroll > max_sc) hud->escalation_scroll = max_sc;

        for (int i = hud->escalation_scroll; i < world->event_count && y + 32 <= max_y; i++) {
            const DbEvent *e = &world->events[i];
            char hdr[64];
            snprintf(hdr, sizeof(hdr), "%s %d [%s]",
                     i18n_t("Day", "День"), e->game_day, i18n_event_type(e->event_type));
            Color ec = COL_ACCENT;
            if (strcmp(e->event_type, "CAPITULATION") == 0 || strcmp(e->event_type, "WAR") == 0) ec = COL_RED;
            else if (strcmp(e->event_type, "ALLIANCE") == 0) ec = COL_BLUE;
            else if (strcmp(e->event_type, "CAPTURE") == 0) ec = COL_GREEN;

            ui_draw_text(hdr, x, y, 10, ec);
            y += 13;
            y = draw_wrapped_text(e->description, x, y, w, 10, COL_TEXT);
            y += 6;
        }
        DrawLine(x, max_y + 4, x + w, max_y + 4, COL_BORDER);
        ui_draw_text(i18n_t("• Scroll for full chronicle", "• Колесо мыши — прокрутка журнала"),
                     x, max_y + 14, 11, COL_TEXT_DIM);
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

    int x = (int)r.x + 12;
    int y = (int)r.y + 10;
    int w = (int)r.width - 24;

    ui_draw_text(i18n_province_name(prov->name), x, y, 16, COL_ACCENT);
    const char *ter = i18n_terrain(prov->terrain);
    int tw = ui_measure_text(ter, 11);
    ui_draw_text(ter, x + w - tw, y + 3, 11, COL_TEXT_DIM);
    y += 23;

    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 7;

    Color ctrl_col = ctrl ? map_parse_hex_color(ctrl->color_hex) : COL_TEXT_DIM;
    DrawRectangle(x, y + 2, 10, 10, ctrl_col);
    DrawRectangleLines(x, y + 2, 10, 10, COL_BORDER);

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
    ui_draw_text(ctrl_line, x + 16, y, 12, COL_TEXT);
    y += 18;

    if (prov->controller_id == world->player_nation.id) {
        bool sup = world_is_province_supplied(world, prov->id);
        ui_draw_text(sup ? i18n_t("Supply: Connected to Capital", "Снабжение: связь со столицей")
                         : i18n_t("Supply: CUT OFF (Encircled)", "Снабжение: ОТРЕЗАНО (КОТЁЛ)"),
                     x, y, 11, sup ? COL_GREEN : COL_RED);
        y += 16;
    }

    /* Compact icon row for province's 4 resources + factories */
    char vbuf[16];
    int ix = x;
    draw_hud_icon(ICON_CIV_FACTORY, (float)ix, (float)y, 13.0f);
    snprintf(vbuf, sizeof(vbuf), "%d", prov->factories_civ);
    ui_draw_text(vbuf, ix + 15, y, 11, COL_TEXT); ix += 32;

    draw_hud_icon(ICON_MIL_FACTORY, (float)ix, (float)y, 13.0f);
    snprintf(vbuf, sizeof(vbuf), "%d", prov->factories_mil);
    ui_draw_text(vbuf, ix + 15, y, 11, COL_TEXT); ix += 32;

    draw_hud_icon(ICON_RAW_MATERIALS, (float)ix, (float)y, 13.0f);
    snprintf(vbuf, sizeof(vbuf), "%d", prov->steel + prov->rubber);
    ui_draw_text(vbuf, ix + 15, y, 11, COL_TEXT_DIM); ix += 36;

    draw_hud_icon(ICON_FUEL, (float)ix, (float)y, 13.0f);
    snprintf(vbuf, sizeof(vbuf), "%d", prov->oil);
    ui_draw_text(vbuf, ix + 15, y, 11, COL_TEXT_DIM); ix += 32;

    draw_hud_icon(ICON_FOOD, (float)ix, (float)y, 13.0f);
    snprintf(vbuf, sizeof(vbuf), "%d", db_province_food_yield(prov->terrain));
    ui_draw_text(vbuf, ix + 15, y, 11, COL_TEXT_DIM); ix += 30;

    draw_hud_icon(ICON_BUDGET, (float)ix, (float)y, 13.0f);
    snprintf(vbuf, sizeof(vbuf), "+%d", db_province_budget_yield(prov->factories_civ, prov->terrain));
    ui_draw_text(vbuf, ix + 15, y, 11, COL_TEXT_DIM);

    if (prov->controller_id == world->player_nation.id) {
        if (ui_button((Rectangle){(float)(x + w - 102), (float)(y - 2), 48.0f, 17.0f}, "+CIV", false)) {
            engine_build_factory(db, world->player_nation.id, prov->id, false,
                                 hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
        if (ui_button((Rectangle){(float)(x + w - 50), (float)(y - 2), 50.0f, 17.0f}, "+MIL", false)) {
            engine_build_factory(db, world->player_nation.id, prov->id, true,
                                 hud->status_msg, sizeof(hud->status_msg));
            hud->status_timer = 3.0f;
            dirty = true;
        }
    }
    y += 20;

    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 7;
    ui_draw_text(i18n_t("Divisions (click to select):", "Дивизии (клик для выбора):"),
                 x, y, 11, COL_TEXT_DIM);
    if (ui_button((Rectangle){(float)(x + w - 82), (float)(y - 2), 82.0f, 16.0f},
                  i18n_t("Select All", "Выбрать все"), false)) {
        hud_select_province_units(hud, world, prov->id);
    }
    y += 20;

    int shown = 0;
    Vector2 mouse = GetMousePosition();
    for (int i = 0; i < world->unit_count; i++) {
        const DbUnit *u = &world->units[i];
        if (u->province_id != prov->id) continue;
        if (y + 18 > (int)(r.y + r.height - 8)) {
            ui_draw_text("...", x, y, 11, COL_TEXT_DIM);
            break;
        }

        const DbNation *un = world_find_nation(world, u->nation_id);
        bool mine = (u->nation_id == world->player_nation.id);
        bool sel = is_unit_selected(hud, u->id);
        Rectangle row = {(float)(x - 4), (float)(y - 1), (float)(w + 8), 16.0f};
        bool row_hov = !g_modal_block && mine && CheckCollisionPointRec(mouse, row);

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
        char uline[192];
        if (tgt) {
            snprintf(uline, sizeof(uline), "[%s] %s  %.0f/%.0f → %s",
                     un ? un->tag : "?", i18n_template_name(u->template_name),
                     u->hp, u->org, i18n_province_name(tgt->name));
        } else {
            snprintf(uline, sizeof(uline), "[%s] %s  HP:%.0f ORG:%.0f%s",
                     un ? un->tag : "?", i18n_template_name(u->template_name),
                     u->hp, u->org,
                     u->is_encircled ? i18n_t(" [ENC]", " [КОТЁЛ]") : "");
        }
        ui_draw_text(uline, x, y + 1, 10, u->is_encircled ? COL_RED : (sel ? COL_GREEN : COL_TEXT));
        y += 18;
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
    DrawRectangle(x, y, 4, h, status_col);

    draw_hud_icon(icon, (float)(x + 14), (float)(y + 14), 22.0f);
    ui_draw_text(title, x + 44, y + 11, 14, COL_TEXT);

    int sw = ui_measure_text(status_text, 10);
    ui_draw_text(status_text, x + w - sw - 12, y + 14, 10, status_col);

    ui_draw_text(main_val, x + 44, y + 32, 18, COL_ACCENT);
    ui_draw_text(detail_line, x + 14, y + 60, 11, COL_TEXT_DIM);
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

    int x = (int)r.x + 12;
    int y = (int)r.y + 10;
    int w = (int)r.width - 24;
    int max_y = (int)(r.y + r.height - 14);

    const char *title = "";
    switch (hud->active_drawer) {
        case HUD_DRAWER_DIPLOMACY:
            title = i18n_t("Diplomacy (PP: War 20 | Ally 30 | Peace 40 | +Op 15)",
                           "Дипломатия (ПВ: Война 20 | Союз 30 | Мир 40 | +Отн 15)");
            break;
        case HUD_DRAWER_PRODUCTION:
            title = i18n_t("Military Production", "Военное производство");
            break;
        case HUD_DRAWER_ARMY:
            title = i18n_t("Army & Division Templates", "Армия и шаблоны дивизий");
            break;
        case HUD_DRAWER_RESOURCES:
            title = i18n_t("National Resources", "Ресурсы державы");
            break;
        default: break;
    }
    ui_draw_text(title, x, y, 12, COL_ACCENT);
    y += 22;
    DrawLine(x, y, x + w, y, COL_BORDER);
    y += 10;

    if (hud->active_drawer == HUD_DRAWER_DIPLOMACY) {
        int other_ids[32];
        int other_count = 0;
        for (int i = 0; i < world->nation_count; i++) {
            if (world->nations[i].id != world->player_nation.id) other_ids[other_count++] = i;
        }
        if (wheel != 0.0f) hud->diplo_scroll -= (int)wheel * 2;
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
                char info[128];
                snprintf(info, sizeof(info), "%s — %s",
                         i18n_nation_short(n->tag), i18n_t("DEFEATED", "КАПИТУЛИРОВАЛА"));
                ui_draw_text(info, x + 13, y + 4, 11, COL_TEXT_DIM);
                y += 24;
                continue;
            }

            Color rel_col = COL_TEXT_DIM;
            if (strcmp(rel, "WAR") == 0) rel_col = COL_RED;
            else if (strcmp(rel, "ALLIANCE") == 0) rel_col = COL_BLUE;

            char info[128];
            snprintf(info, sizeof(info), "%s  %s (%+d)",
                     i18n_nation_short(n->tag), i18n_relation(rel), op);
            ui_draw_text(info, x + 13, y + 4, 11, rel_col);

            float bx = (float)(x + w - 196);
            if (strcmp(rel, "WAR") == 0) {
                if (ui_button((Rectangle){bx, (float)y, 60.0f, 18.0f}, i18n_t("Peace", "Мир"), false)) {
                    engine_set_diplomacy(db, world->player_nation.id, n->id, "PEACE",
                                         hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
            } else {
                if (ui_button((Rectangle){bx, (float)y, 52.0f, 18.0f}, i18n_t("War", "Война"), false)) {
                    engine_set_diplomacy(db, world->player_nation.id, n->id, "WAR",
                                         hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
                if (strcmp(rel, "ALLIANCE") != 0) {
                    if (ui_button((Rectangle){bx + 56.0f, (float)y, 52.0f, 18.0f}, i18n_t("Ally", "Союз"), false)) {
                        engine_set_diplomacy(db, world->player_nation.id, n->id, "ALLIANCE",
                                             hud->status_msg, sizeof(hud->status_msg));
                        hud->status_timer = 3.0f;
                        dirty = true;
                    }
                }
                if (ui_button((Rectangle){bx + 112.0f, (float)y, 48.0f, 18.0f}, i18n_t("+Op", "+Отн"), false)) {
                    engine_set_diplomacy(db, world->player_nation.id, n->id, "IMPROVE",
                                         hud->status_msg, sizeof(hud->status_msg));
                    hud->status_timer = 3.0f;
                    dirty = true;
                }
            }
            if (ui_button((Rectangle){(float)(x + w - 30), (float)y, 30.0f, 18.0f}, i18n_t("Go", "→"), false)) {
                const DbProvince *cap = world_find_province(world, n->capital_province_id);
                if (cap && camera) {
                    camera->target = (Vector2){(float)cap->center_x, (float)cap->center_y};
                    *selected_province_id = cap->id;
                }
            }
            y += 24;
        }
    } else if (hud->active_drawer == HUD_DRAWER_PRODUCTION) {
        char fac_hdr[96];
        snprintf(fac_hdr, sizeof(fac_hdr), "%s: %d / %d",
                 i18n_t("MIL Factories Assigned", "Военных заводов занято"),
                 world->player_econ.assigned_mil_factories, world->player_econ.factories_mil);
        ui_draw_text(fac_hdr, x, y, 12, COL_TEXT);
        y += 22;

        for (int i = 0; i < hud->production_count && y + 40 <= max_y - 54; i++) {
            const DbProductionLine *pl = &hud->production[i];
            char line[128];
            snprintf(line, sizeof(line), "%s  %d %s  (%.0f/%.0f)",
                     i18n_template_name(pl->template_name),
                     pl->factories_assigned,
                     i18n_t("MIL", "ВЗ"),
                     pl->progress, pl->prod_cost);
            ui_draw_text(line, x, y, 11, COL_TEXT);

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
            draw_progress_bar((Rectangle){(float)x, (float)y, (float)w, 8.0f},
                              pl->progress, pl->prod_cost, COL_GREEN);
            y += 18;
        }

        DrawLine(x, max_y - 46, x + w, max_y - 46, COL_BORDER);
        ui_draw_text(i18n_t("Add Production Line:", "Добавить линию:"), x, max_y - 40, 11, COL_TEXT_DIM);
        float px = (float)x;
        for (int t = 0; t < world->template_count && t < 5; t++) {
            char lbl[24];
            snprintf(lbl, sizeof(lbl), "+%s", short_tpl_tag(world->templates[t].name));
            if (ui_button((Rectangle){px, (float)(max_y - 22), 72.0f, 20.0f}, lbl, false)) {
                engine_add_production_line(db, world->player_nation.id, world->templates[t].id,
                                           hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 2.5f;
                dirty = true;
            }
            px += 78.0f;
        }
    } else if (hud->active_drawer == HUD_DRAWER_ARMY) {
        ui_draw_text(i18n_t("Templates (Deploy: 10K MP + 25 PP):",
                            "Шаблоны (10K резерва + 25 ПВ):"), x, y, 11, COL_TEXT_DIM);
        y += 17;
        for (int t = 0; t < world->template_count; t++) {
            const DbUnitTemplate *ut = &world->templates[t];
            char tline[128];
            snprintf(tline, sizeof(tline), "%s  A:%.0f D:%.0f O:%.0f",
                     i18n_template_name(ut->name), ut->attack, ut->defense, ut->max_org);
            ui_draw_text(tline, x, y + 2, 11, COL_TEXT);
            if (ui_button((Rectangle){(float)(x + w - 82), (float)y, 82.0f, 17.0f},
                          i18n_t("Deploy", "Развернуть"), false)) {
                engine_recruit_division(db, world->player_nation.id, ut->id, *selected_province_id,
                                        hud->status_msg, sizeof(hud->status_msg));
                hud->status_timer = 3.0f;
                dirty = true;
            }
            y += 20;
        }

        DrawLine(x, y + 2, x + w, y + 2, COL_BORDER);
        y += 8;
        ui_draw_text(i18n_t("Player Divisions (click to focus):",
                            "Дивизии игрока (клик — переход):"), x, y, 11, COL_TEXT_DIM);
        y += 16;

        int my_indices[256];
        int my_count = 0;
        for (int i = 0; i < world->unit_count; i++) {
            if (world->units[i].nation_id == world->player_nation.id) my_indices[my_count++] = i;
        }
        if (wheel != 0.0f) hud->army_scroll -= (int)wheel * 2;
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
            bool hov = !g_modal_block && CheckCollisionPointRec(mouse, row);
            if (hov) DrawRectangleRec(row, (Color){44, 52, 62, 180});
            if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && p) {
                *selected_province_id = p->id;
                hud->selected_unit_ids[0] = u->id;
                hud->selected_unit_count = 1;
                if (camera) camera->target = (Vector2){(float)p->center_x, (float)p->center_y};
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
            ui_draw_text(line, x, y + 1, 10, u->is_encircled ? COL_RED : COL_TEXT);
            y += 18;
        }
    } else if (hud->active_drawer == HUD_DRAWER_RESOURCES) {
        const DbNationEconomy *e = &world->player_econ;
        char main_v[48], detail[128];

        /* 1. Raw Materials */
        int raw_need = e->assigned_mil_factories;
        int raw_net = e->raw_materials - raw_need;
        snprintf(main_v, sizeof(main_v), "%d  (%+d)", e->raw_materials, raw_net);
        snprintf(detail, sizeof(detail), i18n_t(
            "Output: %d   |   Factories demand: %d   (Industry & gear)",
            "Добыча: %d   |   Расход заводов: %d   (Производство и стройка)"),
                 e->raw_materials, raw_need);
        draw_resource_card(x, y, w, 84, ICON_RAW_MATERIALS,
                           i18n_t("Raw Materials", "Сырьё"),
                           main_v, detail,
                           raw_net >= 0 ? i18n_t("SURPLUS", "ПРОФИЦИТ") : i18n_t("DEFICIT", "ДЕФИЦИТ"),
                           raw_net >= 0 ? COL_GREEN : COL_RED);
        y += 94;

        /* 2. Fuel / Oil */
        snprintf(main_v, sizeof(main_v), "%d", e->fuel);
        snprintf(detail, sizeof(detail), i18n_t(
            "Controlled oil fields output: %d   (Armor & motorized)",
            "Добыча нефти: %d   (Снабжение танков и моторизации)"),
                 e->fuel);
        draw_resource_card(x, y, w, 84, ICON_FUEL,
                           i18n_t("Fuel / Oil", "Топливо / Нефть"),
                           main_v, detail,
                           e->fuel >= 4 ? i18n_t("STABLE", "НОРМА") : i18n_t("LOW", "МАЛО"),
                           e->fuel >= 4 ? COL_GREEN : COL_ORANGE);
        y += 94;

        /* 3. Food */
        int food_net = e->food - e->food_demand;
        snprintf(main_v, sizeof(main_v), "%+d  (%d / %d)", food_net, e->food, e->food_demand);
        snprintf(detail, sizeof(detail), i18n_t(
            "Farms: %d   |   Army demand: %d   (Plains produce the most)",
            "Урожай: %d   |   Армия: %d   (Максимум дают равнины)"),
                 e->food, e->food_demand);
        draw_resource_card(x, y, w, 84, ICON_FOOD,
                           i18n_t("Food", "Продовольствие"),
                           main_v, detail,
                           food_net >= 0 ? i18n_t("SURPLUS", "ПРОФИЦИТ") : i18n_t("SHORTAGE", "НЕХВАТКА"),
                           food_net >= 0 ? COL_GREEN : COL_RED);
        y += 94;

        /* 4. Budget */
        int bud_net = e->budget_income - e->army_upkeep;
        snprintf(main_v, sizeof(main_v), "%.0f  (%+d)", e->budget_treasury, bud_net);
        snprintf(detail, sizeof(detail), i18n_t(
            "Income: +%d   |   Army upkeep: -%d   (Saved to treasury daily)",
            "Доход: +%d   |   Армия: -%d   (Копится в казне каждый день)"),
                 e->budget_income, e->army_upkeep);
        draw_resource_card(x, y, w, 84, ICON_BUDGET,
                           i18n_t("Budget", "Бюджет"),
                           main_v, detail,
                           bud_net >= 0 ? i18n_t("PROFIT", "ПРОФИЦИТ") : i18n_t("DEFICIT", "ДЕФИЦИТ"),
                           bud_net >= 0 ? COL_ACCENT : COL_RED);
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
    if (!hud || !world || world->event_count <= 0) return;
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
        push_toast(hud, e->event_type, e->description);
        if (strcmp(e->event_type, "CAPITULATION") == 0) {
            hud->modal_active = true;
            hud->paused = true;
            snprintf(hud->modal_title, sizeof(hud->modal_title), "%s",
                     i18n_t("CAPITULATION", "КАПИТУЛЯЦИЯ"));
            snprintf(hud->modal_body, sizeof(hud->modal_body), "%s", e->description);
            snprintf(hud->modal_date, sizeof(hud->modal_date), "%s", world->game_date);
        }
    }
    hud->last_seen_event_id = max_id;
}

static void draw_event_toasts(const HudState *hud, int screen_w) {
    if (hud->escalation_open) return; /* Avoid overlapping the dropdown */
    int y = HUD_BAR_TOTAL + 12;
    int tw_box = 340;
    int x = screen_w - tw_box - 12;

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
        Rectangle r = {(float)x, (float)y, (float)tw_box, 42.0f};
        DrawRectangleRec(r, (Color){24, 28, 35, a});
        DrawRectangle(x, y, 4, 42, (Color){accent.r, accent.g, accent.b, a});
        DrawRectangleLinesEx(r, 1.0f, (Color){COL_BORDER.r, COL_BORDER.g, COL_BORDER.b, a});

        ui_draw_text(i18n_event_type(t->event_type), x + 12, y + 6, 10, (Color){accent.r, accent.g, accent.b, a});
        draw_wrapped_text(t->text, x + 12, y + 19, tw_box - 20, 10, (Color){COL_TEXT.r, COL_TEXT.g, COL_TEXT.b, a});
        y += 48;
    }
}

static void draw_capitulation_modal(HudState *hud, int screen_w, int screen_h) {
    if (!hud->modal_active) return;
    DrawRectangle(0, 0, screen_w, screen_h, (Color){0, 0, 0, 150});

    float mw = 460.0f;
    float mh = 180.0f;
    Rectangle box = {((float)screen_w - mw) * 0.5f, ((float)screen_h - mh) * 0.5f, mw, mh};
    DrawRectangleRec(box, (Color){24, 27, 34, 252});
    DrawRectangle((int)box.x, (int)box.y, (int)mw, 34, (Color){128, 42, 46, 255});
    DrawRectangleLinesEx(box, 2.0f, COL_ACCENT);

    int tw = ui_measure_text(hud->modal_title, 16);
    ui_draw_text(hud->modal_title, (int)(box.x + (mw - (float)tw) * 0.5f), (int)(box.y + 9.0f), 16, COL_TEXT);

    if (hud->modal_date[0] != '\0') {
        int dw = ui_measure_text(hud->modal_date, 11);
        ui_draw_text(hud->modal_date, (int)(box.x + (mw - (float)dw) * 0.5f), (int)(box.y + 46.0f), 11, COL_ACCENT);
    }

    int bw = ui_measure_text(hud->modal_body, 14);
    if (bw <= (int)mw - 32) {
        ui_draw_text(hud->modal_body, (int)(box.x + (mw - (float)bw) * 0.5f), (int)(box.y + 76.0f), 14, COL_TEXT);
    } else {
        draw_wrapped_text(hud->modal_body, (int)box.x + 20, (int)box.y + 68, (int)mw - 40, 13, COL_TEXT);
    }

    Rectangle ok_btn = {box.x + (mw - 120.0f) * 0.5f, box.y + mh - 46.0f, 120.0f, 30.0f};
    if (ui_button(ok_btn, i18n_t("OK", "Понятно"), true) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_ESCAPE)) {
        hud->modal_active = false;
    }
}

static void draw_status_banner(const HudState *hud, int screen_w) {
    char banner[160] = {0};
    Color col = COL_TEXT;

    if (hud->status_timer > 0.0f && hud->status_msg[0] != '\0') {
        snprintf(banner, sizeof(banner), "%s", hud->status_msg);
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
    int by = HUD_BAR_TOTAL + 10;
    DrawRectangle(bx - 12, by - 4, tw + 24, 22, COL_BG_PANEL);
    DrawRectangleLines(bx - 12, by - 4, tw + 24, 22, COL_BORDER);
    ui_draw_text(banner, bx, by, 12, col);
}

static void draw_bottom_right_hint(const WorldSnapshot *world,
                                   int hovered_province_id,
                                   int screen_w,
                                   int screen_h) {
    const char *hint = i18n_t(
        "LMB: Select | RMB Click: Move/Attack | RMB/WASD: Pan | Wheel: Zoom | Space/1-5: Time | M: Map Mode",
        "ЛКМ: Выбор | ПКМ клик: Приказ | ПКМ/WASD: Камера | Колесо: Зум | Space/1-5: Время | M: Режим карты");
    int hw = ui_measure_text(hint, 11);
    int hx = screen_w - hw - 14;
    int hy = screen_h - 22;
    DrawRectangle(hx - 8, hy - 4, hw + 16, 20, (Color){18, 21, 26, 215});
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
            int bx = screen_w - tw - 18;
            int by = hy - 28;
            DrawRectangle(bx - 6, by - 4, tw + 12, 22, COL_BG_PANEL);
            DrawRectangleLines(bx - 6, by - 4, tw + 12, 22, COL_BORDER);
            ui_draw_text(hbuf, bx, by, 12, COL_TEXT);
        }
    }
}

static void draw_tooltip(int screen_w) {
    if (g_tooltip_text[0] == '\0') return;
    Vector2 m = GetMousePosition();
    int fs = 11;
    int tw = ui_measure_text(g_tooltip_text, fs);
    int tx = (int)m.x + 12;
    int ty = (int)m.y + 18;
    if (tx + tw + 16 > screen_w) tx = screen_w - tw - 16;
    DrawRectangle(tx - 6, ty - 4, tw + 12, 22, (Color){18, 21, 27, 250});
    DrawRectangleLines(tx - 6, ty - 4, tw + 12, 22, COL_ACCENT);
    ui_draw_text(g_tooltip_text, tx, ty, fs, COL_TEXT);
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
    g_tooltip_text[0] = '\0';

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
    draw_escalation_dropdown(hud, world, sw, sh, selected_province_id, camera);
    if (draw_side_drawer(hud, db, world, sh, selected_province_id, camera)) {
        dirty = true;
    }
    if (*selected_province_id > 0) {
        if (draw_province_inspector(hud, db, world, *selected_province_id, sh)) {
            dirty = true;
        }
    }
    draw_bottom_right_hint(world, hovered_province_id, sw, sh);
    draw_tooltip(sw);
    g_modal_block = false;
    draw_capitulation_modal(hud, sw, sh);
    return dirty;
}
