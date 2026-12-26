#include "ui/menu.h"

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

static bool menu_button(Rectangle r, const char *label, int font_sz, bool accent_border) {
    Vector2 m = GetMousePosition();
    bool hov = CheckCollisionPointRec(m, r);
    Color bg = hov ? M_BG_BTN_HOV : (accent_border ? M_BG_BTN_ACT : M_BG_BTN);
    Color br = (hov || accent_border) ? M_ACCENT : M_BORDER;

    DrawRectangleRec(r, bg);
    DrawRectangleLinesEx(r, accent_border ? 1.5f : 1.0f, br);

    int tw = MeasureText(label, font_sz);
    int tx = (int)(r.x + (r.width - (float)tw) * 0.5f);
    int ty = (int)(r.y + (r.height - (float)font_sz) * 0.5f);
    DrawText(label, tx, ty, font_sz, (hov || accent_border) ? M_ACCENT : M_TEXT);

    return hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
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
        snprintf(menu->err_msg, sizeof(menu->err_msg), "Failed to read saves directory");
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
    map_render_world(&menu->bg_geo, &menu->bg_world, &cam, MAP_MODE_POLITICAL, 0, 0, NULL, 0);
    EndMode2D();

    DrawRectangle(0, 0, sw, sh, (Color){10, 13, 18, 188});
}

static MenuAction draw_title(MenuState *menu, int sw, int sh) {
    float cx = (float)sw * 0.5f;
    float cy = (float)sh * 0.5f;

    Rectangle card = {cx - 210.0f, cy - 175.0f, 420.0f, 340.0f};
    DrawRectangleRec(card, M_BG_PANEL);
    DrawRectangleLinesEx(card, 1.5f, M_BORDER);

    const char *title = "CARTOGRAPH";
    int tw = MeasureText(title, 36);
    DrawText(title, (int)(cx - (float)tw * 0.5f), (int)(card.y + 42.0f), 36, M_ACCENT);

    const char *sub = "EUROPE 1939  |  C11 + SQLITE3 + RAYLIB";
    int sw2 = MeasureText(sub, 12);
    DrawText(sub, (int)(cx - (float)sw2 * 0.5f), (int)(card.y + 88.0f), 12, M_TEXT_DIM);

    DrawLine((int)card.x + 40, (int)card.y + 120, (int)(card.x + card.width) - 40, (int)card.y + 120, M_BORDER);

    if (menu_button((Rectangle){cx - 140.0f, card.y + 148.0f, 280.0f, 54.0f}, "Game", 20, true)) {
        menu_refresh_saves(menu);
        menu->screen = MENU_GAME_HUB;
    }

    char info_buf[64];
    snprintf(info_buf, sizeof(info_buf), "Saved campaigns: %d", menu->save_count);
    int iw = MeasureText(info_buf, 11);
    DrawText(info_buf, (int)(cx - (float)iw * 0.5f), (int)(card.y + 214.0f), 11, M_TEXT_DIM);

    if (menu_button((Rectangle){cx - 90.0f, card.y + 258.0f, 180.0f, 36.0f}, "Quit", 14, false)) {
        return MENU_ACTION_QUIT;
    }

    return MENU_ACTION_NONE;
}

static MenuAction draw_game_hub(MenuState *menu, int sw, int sh,
                                char *out_save_path, size_t path_sz) {
    float pw = 760.0f;
    float ph = 560.0f;
    if (pw > (float)sw - 40.0f) pw = (float)sw - 40.0f;
    if (ph > (float)sh - 40.0f) ph = (float)sh - 40.0f;
    Rectangle panel = {((float)sw - pw) * 0.5f, ((float)sh - ph) * 0.5f, pw, ph};

    DrawRectangleRec(panel, M_BG_PANEL);
    DrawRectangleLinesEx(panel, 1.5f, M_BORDER);

    int x = (int)panel.x + 24;
    int y = (int)panel.y + 20;
    int w = (int)pw - 48;

    DrawText("GAME  -  CAMPAIGNS", x, y, 22, M_ACCENT);
    if (menu_button((Rectangle){(float)(x + w - 90), (float)y, 90.0f, 28.0f}, "Back", 13, false)) {
        menu->screen = MENU_TITLE;
        return MENU_ACTION_NONE;
    }
    y += 40;
    DrawLine(x, y, x + w, y, M_BORDER);
    y += 14;

    if (menu_button((Rectangle){(float)x, (float)y, (float)w, 44.0f},
                    "New Game  (Choose Nation)", 16, true)) {
        menu->screen = MENU_NATION_SELECT;
        return MENU_ACTION_NONE;
    }
    y += 60;

    DrawText("Saved Campaigns:", x, y, 13, M_TEXT_DIM);
    y += 22;

    Rectangle list_rect = {(float)x, (float)y, (float)w, panel.y + ph - (float)y - 24.0f};
    DrawRectangleRec(list_rect, (Color){16, 19, 24, 220});
    DrawRectangleLinesEx(list_rect, 1.0f, M_BORDER);

    if (menu->save_count == 0) {
        const char *empty = "No saved campaigns yet. Click 'New Game' to start.";
        int ew = MeasureText(empty, 13);
        DrawText(empty, (int)(list_rect.x + (list_rect.width - (float)ew) * 0.5f),
                 (int)(list_rect.y + list_rect.height * 0.5f - 8.0f), 13, M_TEXT_DIM);
        return MENU_ACTION_NONE;
    }

    int row_h = 56;
    int vis = (int)(list_rect.height - 12.0f) / row_h;
    if (vis < 1) vis = 1;
    Vector2 mouse = GetMousePosition();
    if (CheckCollisionPointRec(mouse, list_rect)) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) menu->save_scroll -= (int)wheel;
    }
    int max_sc = menu->save_count > vis ? menu->save_count - vis : 0;
    if (menu->save_scroll < 0) menu->save_scroll = 0;
    if (menu->save_scroll > max_sc) menu->save_scroll = max_sc;

    int ry = (int)list_rect.y + 8;
    for (int i = menu->save_scroll; i < menu->save_count && ry + row_h <= (int)(list_rect.y + list_rect.height - 4); i++) {
        const SaveEntry *s = &menu->saves[i];
        Rectangle row = {list_rect.x + 8.0f, (float)ry, list_rect.width - 16.0f, (float)(row_h - 6)};
        DrawRectangleRec(row, M_BG_CARD);
        DrawRectangleLinesEx(row, 1.0f, M_BORDER);

        Color sw_col = map_parse_hex_color(s->info.color_hex);
        DrawRectangle((int)row.x + 10, (int)row.y + 10, 10, 30, sw_col);
        DrawRectangleLines((int)row.x + 10, (int)row.y + 10, 10, 30, M_BORDER);

        char top_line[128];
        snprintf(top_line, sizeof(top_line), "[%s] %s", s->info.nation_tag, s->info.nation_name);
        DrawText(top_line, (int)row.x + 28, (int)row.y + 8, 14, M_TEXT);

        char sub_line[220];
        snprintf(sub_line, sizeof(sub_line), "%s   |   %s (Day %d)   |   Provinces: %d",
                 s->filename, s->info.game_date, s->info.game_day, s->info.provinces_controlled);
        DrawText(sub_line, (int)row.x + 28, (int)row.y + 28, 11, M_TEXT_DIM);

        Rectangle del_btn = {row.x + row.width - 68.0f, row.y + 11.0f, 58.0f, 28.0f};
        Rectangle load_btn = {del_btn.x - 94.0f, row.y + 11.0f, 84.0f, 28.0f};
        if (menu_button(load_btn, "Load", 12, true)) {
            snprintf(out_save_path, path_sz, "%s", s->path);
            return MENU_ACTION_LOAD_SAVE;
        }
        if (menu_button(del_btn, "Del", 11, false)) {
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
    float pw = 920.0f;
    float ph = 600.0f;
    if (pw > (float)sw - 40.0f) pw = (float)sw - 40.0f;
    if (ph > (float)sh - 40.0f) ph = (float)sh - 40.0f;
    Rectangle panel = {((float)sw - pw) * 0.5f, ((float)sh - ph) * 0.5f, pw, ph};

    DrawRectangleRec(panel, M_BG_PANEL);
    DrawRectangleLinesEx(panel, 1.5f, M_BORDER);

    int x = (int)panel.x + 24;
    int y = (int)panel.y + 20;
    int w = (int)pw - 48;

    DrawText("NEW CAMPAIGN  -  SELECT NATION", x, y, 22, M_ACCENT);
    if (menu_button((Rectangle){(float)(x + w - 90), (float)y, 90.0f, 28.0f}, "Back", 13, false)) {
        menu->screen = MENU_GAME_HUB;
        return MENU_ACTION_NONE;
    }
    y += 40;
    DrawLine(x, y, x + w, y, M_BORDER);
    y += 14;

    float grid_w = (float)w * 0.62f;
    float detail_x = (float)x + grid_w + 18.0f;
    float detail_w = (float)w - grid_w - 18.0f;
    float body_h = panel.y + ph - (float)y - 24.0f;

    /* Left: 2-column grid of all nations */
    int cols = 2;
    float gap = 8.0f;
    float cell_w = (grid_w - gap * (float)(cols - 1)) / (float)cols;
    float cell_h = 34.0f;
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
            (float)y + (float)row * (cell_h + 6.0f),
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
        DrawRectangle((int)cell.x + 6, (int)cell.y + 6, 8, (int)cell.height - 12, sw_col);

        char label[96];
        snprintf(label, sizeof(label), "[%s] %s", n->tag, n->name);
        DrawText(label, (int)cell.x + 20, (int)cell.y + 10, 12, is_sel ? M_ACCENT : M_TEXT);

        if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            menu->selected_nation_id = n->id;
        }
    }

    /* Right: selected nation summary card */
    Rectangle detail = {detail_x, (float)y, detail_w, body_h};
    DrawRectangleRec(detail, M_BG_CARD);
    DrawRectangleLinesEx(detail, 1.0f, M_BORDER);

    if (menu->preview_nation_count > 0) {
        const DbNation *sn = &menu->preview_nations[sel_idx];
        const DbNationEconomy *se = &menu->preview_econs[sel_idx];
        int dx = (int)detail.x + 18;
        int dy = (int)detail.y + 18;
        int dw = (int)detail.width - 36;

        Color sw_col = map_parse_hex_color(sn->color_hex);
        DrawRectangle(dx, dy, dw, 10, sw_col);
        dy += 20;

        char hdr[96];
        snprintf(hdr, sizeof(hdr), "[%s] %s", sn->tag, sn->name);
        DrawText(hdr, dx, dy, 18, M_ACCENT);
        dy += 26;
        DrawText(sn->ideology, dx, dy, 12, M_TEXT_DIM);
        dy += 24;
        DrawLine(dx, dy, dx + dw, dy, M_BORDER);
        dy += 16;

        char mp_buf[24];
        format_mp(sn->manpower, mp_buf, sizeof(mp_buf));

        char lines[7][64];
        snprintf(lines[0], sizeof(lines[0]), "Provinces:      %d", se->provinces_controlled);
        snprintf(lines[1], sizeof(lines[1]), "Civilian Fac.:  %d", se->factories_civ);
        snprintf(lines[2], sizeof(lines[2]), "Military Fac.:  %d", se->factories_mil);
        snprintf(lines[3], sizeof(lines[3]), "Manpower:       %s", mp_buf);
        snprintf(lines[4], sizeof(lines[4]), "Political Pwr:  %.0f", sn->political_power);
        snprintf(lines[5], sizeof(lines[5]), "Resources:      STL %d | OIL %d | RUB %d",
                 se->steel, se->oil, se->rubber);
        snprintf(lines[6], sizeof(lines[6]), "Start Date:     01.09.39");

        for (int i = 0; i < 7; i++) {
            DrawText(lines[i], dx, dy, 13, i == 6 ? M_GREEN : M_TEXT);
            dy += 26;
        }

        if (menu_button((Rectangle){(float)dx, detail.y + detail.height - 62.0f, (float)dw, 44.0f},
                        "Start Campaign", 16, true)) {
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
