#include "ui/menu.h"

#include "ui/i18n.h"
#include "ui/icons.h"
#include <stdio.h>
#include <string.h>

static const Color M_BG_PANEL   = {20, 23, 29, 240};
static const Color M_BG_CARD    = {28, 33, 41, 245};
static const Color M_BG_BTN     = {38, 44, 54, 255};
static const Color M_BG_BTN_HOV = {52, 61, 74, 255};
static const Color M_BG_BTN_ACT = {66, 80, 99, 255};
static const Color M_BORDER     = {58, 67, 80, 255};
static const Color M_ACCENT     = {229, 192, 123, 255};
static const Color M_TEXT       = {220, 226, 236, 255};
static const Color M_TEXT_DIM   = {142, 152, 168, 255};
static const Color M_GREEN      = {132, 178, 124, 255};

static bool menu_button(Rectangle r, const char *label, int font_sz, bool active) {
    Vector2 m = GetMousePosition();
    bool hov = CheckCollisionPointRec(m, r);
    Color bg = hov ? M_BG_BTN_HOV : (active ? M_BG_BTN_ACT : M_BG_BTN);
    Color br = (hov || active) ? M_ACCENT : M_BORDER;

    DrawRectangleRec(r, bg);
    DrawRectangleLinesEx(r, active ? 1.5f : 1.0f, br);

    int tw = ui_measure_text(label, font_sz);
    int tx = (int)(r.x + (r.width - (float)tw) * 0.5f);
    int ty = (int)(r.y + (r.height - (float)ui_s(font_sz < 11 ? 11 : font_sz)) * 0.5f);
    ui_draw_text(label, tx, ty, font_sz, (hov || active) ? M_ACCENT : M_TEXT);

    return hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static void format_fitted_text(const char *src, char *dst, size_t dst_sz, int max_w, int font_sz) {
    if (!src || !dst || dst_sz == 0) {
        return;
    }
    if (ui_measure_text(src, font_sz) <= max_w) {
        snprintf(dst, dst_sz, "%s", src);
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_sz) len = dst_sz - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
    while (len > 0) {
        len--;
        while (len > 0 && ((unsigned char)dst[len] & 0xC0) == 0x80) {
            len--;
        }
        if (len + 4 <= dst_sz) {
            memcpy(dst + len, "...", 4);
            if (ui_measure_text(dst, font_sz) <= max_w) {
                return;
            }
        }
        dst[len] = '\0';
    }
    dst[0] = '\0';
}

static void format_mp(int mp, char *buf, size_t sz) {
    if (mp >= 1000000) snprintf(buf, sz, "%.2fM", (double)mp / 1000000.0);
    else if (mp >= 1000) snprintf(buf, sz, "%dK", mp / 1000);
    else snprintf(buf, sz, "%d", mp);
}

void menu_refresh_saves(MenuState *menu) {
    menu->save_count = 0;
    menu->save_scroll = 0;
    if (saves_list(menu->saves, SAVES_MAX_COUNT, &menu->save_count) != 0) {
        snprintf(menu->err_msg, sizeof(menu->err_msg), "%s",
                 i18n_t("Failed to read saves directory", "Не удалось прочитать каталог saves"));
    } else {
        menu->err_msg[0] = '\0';
    }
}

int menu_init(MenuState *menu) {
    memset(menu, 0, sizeof(*menu));
    menu->screen = MENU_TITLE;
    menu->selected_nation_id = 1;

    HoIDB *tmp = NULL;
    if (db_open(&tmp, ":memory:") == 0 &&
        db_init_world(tmp, "sql/schema.sql", "sql/seed_europe.sql") == 0) {
        db_load_nations(tmp, menu->preview_nations, MAP_MAX_NATIONS, &menu->preview_nation_count);
        for (int i = 0; i < menu->preview_nation_count; i++) {
            db_get_nation_economy(tmp, menu->preview_nations[i].id, &menu->preview_econs[i]);
        }

        if (db_load_nations(tmp, menu->bg_world.nations, MAP_MAX_NATIONS, &menu->bg_world.nation_count) == 0 &&
            db_load_provinces(tmp, menu->bg_world.provinces, MAP_MAX_PROVINCES, &menu->bg_world.province_count) == 0 &&
            map_geometry_build(&menu->bg_geo, menu->bg_world.provinces, menu->bg_world.province_count) == 0) {
            menu->bg_loaded = true;
        }
        if (menu->preview_nation_count > 0) {
            menu->selected_nation_id = menu->preview_nations[0].id;
        }
    }
    if (tmp) {
        db_close(tmp);
    }

    menu_refresh_saves(menu);
    return 0;
}

static void draw_backdrop_map(const MenuState *menu, int sw, int sh) {
    ClearBackground((Color){12, 16, 21, 255});
    if (!menu->bg_loaded) {
        return;
    }
    Rectangle wb = menu->bg_geo.world_bounds;
    float zx = ((float)sw - 40.0f) / (wb.width > 1.0f ? wb.width : 1000.0f);
    float zy = ((float)sh - 40.0f) / (wb.height > 1.0f ? wb.height : 900.0f);
    Camera2D cam = {0};
    cam.zoom = zx < zy ? zx : zy;
    cam.target = (Vector2){wb.x + wb.width * 0.5f, wb.y + wb.height * 0.5f};
    cam.offset = (Vector2){(float)sw * 0.5f, (float)sh * 0.5f};

    BeginMode2D(cam);
    map_render_world(&menu->bg_geo, &menu->bg_world, &cam, MAP_MODE_POLITICAL, 0, 0, false,
                      MAP_SEA_NONE, MAP_SEA_NONE, NULL, 0);
    EndMode2D();

    DrawRectangle(0, 0, sw, sh, (Color){10, 13, 18, 188});
}

static MenuAction draw_title(MenuState *menu, int sw, int sh) {
    float cx = (float)sw * 0.5f;
    float cy = (float)sh * 0.5f;

    float cw = (float)ui_s(420);
    float ch = (float)ui_s(380);
    Rectangle card = {cx - cw * 0.5f, cy - ch * 0.5f, cw, ch};
    DrawRectangleRec(card, M_BG_PANEL);
    DrawRectangleLinesEx(card, 1.5f, M_BORDER);

    const char *title = "CARTOGRAPH";
    int tw = ui_measure_text(title, 38);
    ui_draw_text(title, (int)(cx - (float)tw * 0.5f), (int)(card.y + (float)ui_s(38)), 38, M_ACCENT);

    const char *sub = i18n_t("EUROPE 1939",
                             "ЕВРОПА 1939");
    int sw2 = ui_measure_text(sub, 12);
    ui_draw_text(sub, (int)(cx - (float)sw2 * 0.5f), (int)(card.y + (float)ui_s(84)), 12, M_TEXT_DIM);

    DrawLine((int)card.x + ui_s(40), (int)card.y + ui_s(114), (int)(card.x + card.width) - ui_s(40), (int)card.y + ui_s(114), M_BORDER);

    float game_bw = (float)ui_s(280);
    if (menu_button((Rectangle){cx - game_bw * 0.5f, card.y + (float)ui_s(138), game_bw, (float)ui_s(54)},
                    i18n_t("Game", "Игра"), 22, true)) {
        menu_refresh_saves(menu);
        menu->screen = MENU_GAME_HUB;
    }

    char info_buf[96];
    snprintf(info_buf, sizeof(info_buf), "%s: %d",
             i18n_t("Saved campaigns", "Сохранённых кампаний"), menu->save_count);
    int iw = ui_measure_text(info_buf, 12);
    ui_draw_text(info_buf, (int)(cx - (float)iw * 0.5f), (int)(card.y + (float)ui_s(206)), 12, M_TEXT_DIM);

    ui_draw_text(i18n_t("Language:", "Язык:"), (int)(cx - (float)ui_s(95)), (int)(card.y + (float)ui_s(246)), 13, M_TEXT_DIM);
    if (menu_button((Rectangle){cx - (float)ui_s(16), card.y + (float)ui_s(240), (float)ui_s(56), (float)ui_s(28)}, "RU", 13, i18n_get_lang() == LANG_RU)) {
        i18n_set_lang(LANG_RU);
    }
    if (menu_button((Rectangle){cx + (float)ui_s(46), card.y + (float)ui_s(240), (float)ui_s(56), (float)ui_s(28)}, "EN", 13, i18n_get_lang() == LANG_EN)) {
        i18n_set_lang(LANG_EN);
    }

    float quit_bw = (float)ui_s(180);
    if (menu_button((Rectangle){cx - quit_bw * 0.5f, card.y + (float)ui_s(298), quit_bw, (float)ui_s(38)},
                    i18n_t("Quit", "Выход"), 15, false)) {
        return MENU_ACTION_QUIT;
    }

    return MENU_ACTION_NONE;
}

static MenuAction draw_game_hub(MenuState *menu, int sw, int sh,
                                char *out_save_path, size_t path_sz) {
    float pw = (float)ui_s(780);
    float ph = (float)ui_s(560);
    if (pw > (float)sw - 40.0f) pw = (float)sw - 40.0f;
    if (ph > (float)sh - 40.0f) ph = (float)sh - 40.0f;
    Rectangle panel = {((float)sw - pw) * 0.5f, ((float)sh - ph) * 0.5f, pw, ph};

    DrawRectangleRec(panel, M_BG_PANEL);
    DrawRectangleLinesEx(panel, 1.5f, M_BORDER);

    int x = (int)panel.x + ui_s(24);
    int y = (int)panel.y + ui_s(20);
    int w = (int)pw - ui_s(48);

    ui_draw_text(i18n_t("GAME  —  CAMPAIGNS", "ИГРА  —  КАМПАНИИ"), x, y, 22, M_ACCENT);
    if (menu_button((Rectangle){(float)(x + w - ui_s(96)), (float)y, (float)ui_s(96), (float)ui_s(28)},
                    i18n_t("Back", "Назад"), 13, false)) {
        menu->screen = MENU_TITLE;
        return MENU_ACTION_NONE;
    }
    y += ui_s(40);
    DrawLine(x, y, x + w, y, M_BORDER);
    y += ui_s(14);

    if (menu_button((Rectangle){(float)x, (float)y, (float)w, (float)ui_s(44)},
                    i18n_t("New Game  (Choose Nation)", "Новая игра  (Выбор страны)"), 16, true)) {
        menu->screen = MENU_NATION_SELECT;
        return MENU_ACTION_NONE;
    }
    y += ui_s(60);

    ui_draw_text(i18n_t("Saved Campaigns:", "Сохранённые кампании:"), x, y, 13, M_TEXT_DIM);
    y += ui_s(22);

    Rectangle list_rect = {(float)x, (float)y, (float)w, panel.y + ph - (float)y - (float)ui_s(24)};
    DrawRectangleRec(list_rect, (Color){16, 19, 24, 220});
    DrawRectangleLinesEx(list_rect, 1.0f, M_BORDER);

    if (menu->save_count == 0) {
        const char *empty = i18n_t("No saved campaigns yet. Click 'New Game' to start.",
                                   "Сохранённых кампаний пока нет. Нажмите «Новая игра».");
        int ew = ui_measure_text(empty, 13);
        ui_draw_text(empty, (int)(list_rect.x + (list_rect.width - (float)ew) * 0.5f),
                     (int)(list_rect.y + list_rect.height * 0.5f - (float)ui_s(8)), 13, M_TEXT_DIM);
        return MENU_ACTION_NONE;
    }

    int row_h = ui_s(56);
    int vis = (int)(list_rect.height - (float)ui_s(12)) / (row_h > 1 ? row_h : 1);
    if (vis < 1) vis = 1;
    Vector2 mouse = GetMousePosition();
    if (CheckCollisionPointRec(mouse, list_rect)) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) menu->save_scroll -= (int)wheel;
    }
    int max_sc = menu->save_count > vis ? menu->save_count - vis : 0;
    if (menu->save_scroll < 0) menu->save_scroll = 0;
    if (menu->save_scroll > max_sc) menu->save_scroll = max_sc;

    int ry = (int)list_rect.y + ui_s(8);
    for (int i = menu->save_scroll; i < menu->save_count && ry + row_h <= (int)(list_rect.y + list_rect.height - (float)ui_s(4)); i++) {
        const SaveEntry *s = &menu->saves[i];
        Rectangle row = {list_rect.x + (float)ui_s(8), (float)ry, list_rect.width - (float)ui_s(16), (float)(row_h - ui_s(6))};
        DrawRectangleRec(row, M_BG_CARD);
        DrawRectangleLinesEx(row, 1.0f, M_BORDER);

        Color sw_col = map_parse_hex_color(s->info.color_hex);
        DrawRectangle((int)row.x + ui_s(10), (int)row.y + ui_s(10), ui_s(10), ui_s(30), sw_col);
        DrawRectangleLines((int)row.x + ui_s(10), (int)row.y + ui_s(10), ui_s(10), ui_s(30), M_BORDER);

        char top_line[160];
        snprintf(top_line, sizeof(top_line), "[%s] %s",
                 s->info.nation_tag, i18n_nation_name(s->info.nation_tag, s->info.nation_name));
        ui_draw_text(top_line, (int)row.x + ui_s(28), (int)row.y + ui_s(8), 14, M_TEXT);

        char sub_line[240];
        snprintf(sub_line, sizeof(sub_line), "%s   •   %s (%s %d)   •   %s: %d",
                 s->filename, s->info.game_date, i18n_t("Day", "День"), s->info.game_day,
                 i18n_t("Provinces", "Провинции"), s->info.provinces_controlled);
        ui_draw_text(sub_line, (int)row.x + ui_s(28), (int)row.y + ui_s(28), 11, M_TEXT_DIM);

        Rectangle del_btn = {row.x + row.width - (float)ui_s(80), row.y + (float)ui_s(11), (float)ui_s(70), (float)ui_s(28)};
        Rectangle load_btn = {del_btn.x - (float)ui_s(108), row.y + (float)ui_s(11), (float)ui_s(98), (float)ui_s(28)};
        if (menu_button(load_btn, i18n_t("Load", "Загрузить"), 12, true)) {
            snprintf(out_save_path, path_sz, "%s", s->path);
            return MENU_ACTION_LOAD_SAVE;
        }
        if (menu_button(del_btn, i18n_t("Del", "Удалить"), 11, false)) {
            saves_delete(s->path);
            menu_refresh_saves(menu);
            return MENU_ACTION_NONE;
        }

        ry += row_h;
    }

    return MENU_ACTION_NONE;
}

static MenuAction draw_nation_select(MenuState *menu, int sw, int sh,
                                     int *out_nation_id,
                                     char *out_nation_tag,
                                     size_t tag_sz) {
    float pw = (float)ui_s(980);
    float ph = (float)ui_s(620);
    if (pw > (float)sw - 40.0f) pw = (float)sw - 40.0f;
    if (ph > (float)sh - 40.0f) ph = (float)sh - 40.0f;
    Rectangle panel = {((float)sw - pw) * 0.5f, ((float)sh - ph) * 0.5f, pw, ph};

    DrawRectangleRec(panel, M_BG_PANEL);
    DrawRectangleLinesEx(panel, 1.5f, M_BORDER);

    int x = (int)panel.x + ui_s(24);
    int y = (int)panel.y + ui_s(20);
    int w = (int)pw - ui_s(48);

    ui_draw_text(i18n_t("NEW CAMPAIGN  —  SELECT NATION", "НОВАЯ КАМПАНИЯ  —  ВЫБОР СТРАНЫ"), x, y, 22, M_ACCENT);
    if (menu_button((Rectangle){(float)(x + w - ui_s(96)), (float)y, (float)ui_s(96), (float)ui_s(28)},
                    i18n_t("Back", "Назад"), 13, false)) {
        menu->screen = MENU_GAME_HUB;
        return MENU_ACTION_NONE;
    }
    y += ui_s(40);
    DrawLine(x, y, x + w, y, M_BORDER);
    y += ui_s(14);

    float grid_w = (float)w * 0.62f;
    float detail_x = (float)x + grid_w + (float)ui_s(18);
    float detail_w = (float)w - grid_w - (float)ui_s(18);
    float body_h = panel.y + ph - (float)y - (float)ui_s(24);

    int cols = 3;
    float gap = (float)ui_s(8);
    float cell_w = (grid_w - gap * (float)(cols - 1)) / (float)cols;
    float cell_h = (float)ui_s(32);
    Vector2 mouse = GetMousePosition();

    int sel_idx = 0;
    for (int i = 0; i < menu->preview_nation_count; i++) {
        const DbNation *n = &menu->preview_nations[i];
        if (n->id == menu->selected_nation_id) {
            sel_idx = i;
        }
        int row = i / cols;
        int col = i % cols;
        Rectangle cell = {
            (float)x + (float)col * (cell_w + gap),
            (float)y + (float)row * (cell_h + (float)ui_s(6)),
            cell_w,
            cell_h
        };
        if (cell.y + cell.height > (float)y + body_h) {
            continue;
        }

        bool is_sel = (n->id == menu->selected_nation_id);
        bool hov = CheckCollisionPointRec(mouse, cell);
        DrawRectangleRec(cell, is_sel ? M_BG_BTN_ACT : (hov ? M_BG_BTN_HOV : M_BG_CARD));
        DrawRectangleLinesEx(cell, is_sel ? 1.5f : 1.0f, is_sel ? M_ACCENT : M_BORDER);

        Color sw_col = map_parse_hex_color(n->color_hex);
        DrawRectangle((int)cell.x + ui_s(6), (int)cell.y + ui_s(6), ui_s(8), (int)cell.height - ui_s(12), sw_col);

        char label[128];
        snprintf(label, sizeof(label), "[%s] %s", n->tag, i18n_nation_name(n->tag, n->name));
        ui_draw_text(label, (int)cell.x + ui_s(20), (int)cell.y + ((int)cell.height - ui_s(12)) / 2, 12, is_sel ? M_ACCENT : M_TEXT);

        if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            menu->selected_nation_id = n->id;
        }
    }

    Rectangle detail = {detail_x, (float)y, detail_w, body_h};
    DrawRectangleRec(detail, M_BG_CARD);
    DrawRectangleLinesEx(detail, 1.0f, M_BORDER);

    if (menu->preview_nation_count > 0) {
        const DbNation *sn = &menu->preview_nations[sel_idx];
        const DbNationEconomy *se = &menu->preview_econs[sel_idx];
        int dx = (int)detail.x + ui_s(18);
        int dy = (int)detail.y + ui_s(18);
        int dw = (int)detail.width - ui_s(36);

        Color sw_col = map_parse_hex_color(sn->color_hex);
        DrawRectangle(dx, dy, dw, ui_s(10), sw_col);
        dy += ui_s(20);

        char hdr[128];
        snprintf(hdr, sizeof(hdr), "[%s] %s", sn->tag, i18n_nation_name(sn->tag, sn->name));
        ui_draw_text(hdr, dx, dy, 18, M_ACCENT);
        dy += ui_s(26);
        ui_draw_text(i18n_ideology(sn->ideology), dx, dy, 12, M_TEXT_DIM);
        dy += ui_s(20);
        if (sn->leader_name[0] != '\0') {
            char lbuf[140];
            char lfit[140];
            if (sn->leader_title[0] != '\0') {
                snprintf(lbuf, sizeof(lbuf), "%s • %s", sn->leader_name, sn->leader_title);
            } else {
                snprintf(lbuf, sizeof(lbuf), "%s", sn->leader_name);
            }
            if (ui_measure_text(lbuf, 12) <= dw) {
                ui_draw_text(lbuf, dx, dy, 12, M_TEXT);
                dy += ui_s(18);
            } else {
                format_fitted_text(sn->leader_name, lfit, sizeof(lfit), dw, 12);
                ui_draw_text(lfit, dx, dy, 12, M_TEXT);
                dy += ui_s(16);
                if (sn->leader_title[0] != '\0') {
                    format_fitted_text(sn->leader_title, lfit, sizeof(lfit), dw, 11);
                    ui_draw_text(lfit, dx, dy, 11, M_TEXT_DIM);
                    dy += ui_s(16);
                }
            }
        }
        DrawLine(dx, dy, dx + dw, dy, M_BORDER);
        dy += ui_s(14);

        char mp_buf[24];
        format_mp(sn->manpower, mp_buf, sizeof(mp_buf));

        char buf[96];
        snprintf(buf, sizeof(buf), "%s: %d", i18n_t("Provinces", "Провинций"), se->provinces_controlled);
        ui_draw_text(buf, dx, dy, 13, M_TEXT);
        dy += ui_s(28);

        float isz = (float)ui_s(16);
        draw_hud_icon(ICON_CIV_FACTORY, (float)dx, (float)dy, isz);
        snprintf(buf, sizeof(buf), "%s: %d", i18n_t("Civilian Factories", "Гражд. заводы"), se->factories_civ);
        ui_draw_text(buf, dx + ui_s(22), dy + ui_s(1), 13, M_TEXT);
        dy += ui_s(26);

        draw_hud_icon(ICON_MIL_FACTORY, (float)dx, (float)dy, isz);
        snprintf(buf, sizeof(buf), "%s: %d", i18n_t("Military Factories", "Воен. заводы"), se->factories_mil);
        ui_draw_text(buf, dx + ui_s(22), dy + ui_s(1), 13, M_TEXT);
        dy += ui_s(26);

        draw_hud_icon(ICON_MANPOWER, (float)dx, (float)dy, isz);
        snprintf(buf, sizeof(buf), "%s: %s", i18n_t("Manpower", "Людские резервы"), mp_buf);
        ui_draw_text(buf, dx + ui_s(22), dy + ui_s(1), 13, M_TEXT);
        dy += ui_s(26);

        draw_hud_icon(ICON_PP, (float)dx, (float)dy, isz);
        snprintf(buf, sizeof(buf), "%s: %.0f", i18n_t("Political Power", "Полит. власть"), sn->political_power);
        ui_draw_text(buf, dx + ui_s(22), dy + ui_s(1), 13, M_TEXT);
        dy += ui_s(28);

        float risz = (float)ui_s(14);
        draw_hud_icon(ICON_RAW_MATERIALS, (float)dx, (float)dy, risz);
        snprintf(buf, sizeof(buf), "%d", se->raw_materials);
        ui_draw_text(buf, dx + ui_s(18), dy, 12, M_TEXT);
        draw_hud_icon(ICON_FUEL, (float)(dx + ui_s(64)), (float)dy, risz);
        snprintf(buf, sizeof(buf), "%d", se->fuel);
        ui_draw_text(buf, dx + ui_s(82), dy, 12, M_TEXT);
        draw_hud_icon(ICON_FOOD, (float)(dx + ui_s(124)), (float)dy, risz);
        snprintf(buf, sizeof(buf), "%d", se->food);
        ui_draw_text(buf, dx + ui_s(142), dy, 12, M_TEXT);
        draw_hud_icon(ICON_BUDGET, (float)(dx + ui_s(188)), (float)dy, risz);
        snprintf(buf, sizeof(buf), "%+d", se->budget_income - se->army_upkeep);
        ui_draw_text(buf, dx + ui_s(206), dy, 12, M_TEXT);
        dy += ui_s(30);

        snprintf(buf, sizeof(buf), "%s: 01.01.39", i18n_t("Start Date", "Дата старта"));
        ui_draw_text(buf, dx, dy, 13, M_GREEN);

        if (menu_button((Rectangle){(float)dx, detail.y + detail.height - (float)ui_s(62), (float)dw, (float)ui_s(44)},
                        i18n_t("Start Campaign", "Начать кампанию"), 16, true)) {
            *out_nation_id = sn->id;
            snprintf(out_nation_tag, tag_sz, "%s", sn->tag);
            return MENU_ACTION_NEW_GAME;
        }
    }

    return MENU_ACTION_NONE;
}

MenuAction menu_update_and_draw(MenuState *menu,
                                char *out_save_path,
                                size_t path_sz,
                                int *out_nation_id,
                                char *out_nation_tag,
                                size_t tag_sz) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();

    draw_backdrop_map(menu, sw, sh);

    if (IsKeyPressed(KEY_ESCAPE)) {
        if (menu->screen == MENU_NATION_SELECT) menu->screen = MENU_GAME_HUB;
        else if (menu->screen == MENU_GAME_HUB) menu->screen = MENU_TITLE;
    }

    MenuAction act = MENU_ACTION_NONE;
    switch (menu->screen) {
        case MENU_TITLE:
            act = draw_title(menu, sw, sh);
            break;
        case MENU_GAME_HUB:
            act = draw_game_hub(menu, sw, sh, out_save_path, path_sz);
            break;
        case MENU_NATION_SELECT:
            act = draw_nation_select(menu, sw, sh, out_nation_id, out_nation_tag, tag_sz);
            break;
    }
    return act;
}
