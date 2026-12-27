#include "ui/app.h"

#include "db/db.h"
#include "engine/engine.h"
#include "ui/hud.h"
#include "ui/i18n.h"
#include "ui/map_render.h"
#include "ui/menu.h"
#include "ui/saves.h"
#include "raylib.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define WINDOW_INIT_W 1440
#define WINDOW_INIT_H 900
#define HUD_CLEARANCE 82.0f

static float speed_interval_seconds(int speed) {
    switch (speed) {
        case 1:  return 1.50f;
        case 2:  return 0.75f;
        case 3:  return 0.38f;
        case 4:  return 0.18f;
        case 5:  return 0.07f;
        default: return 0.75f;
    }
}

static void reset_camera_to_world(Camera2D *cam, Rectangle world_bounds) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    float hud_clear = (float)ui_s(82);
    float avail_w = (float)sw - 40.0f;
    float avail_h = (float)sh - hud_clear - 40.0f;
    if (avail_w < 200.0f) avail_w = 200.0f;
    if (avail_h < 200.0f) avail_h = 200.0f;

    float zx = avail_w / (world_bounds.width > 1.0f ? world_bounds.width : 1000.0f);
    float zy = avail_h / (world_bounds.height > 1.0f ? world_bounds.height : 900.0f);
    float zoom = zx < zy ? zx : zy;
    if (zoom < 0.45f) zoom = 0.45f;
    if (zoom > 2.5f) zoom = 2.5f;

    cam->zoom = zoom;
    cam->rotation = 0.0f;
    cam->target = (Vector2){
        world_bounds.x + world_bounds.width * 0.5f,
        world_bounds.y + world_bounds.height * 0.5f
    };
    cam->offset = (Vector2){
        (float)sw * 0.5f,
        hud_clear + ((float)sh - hud_clear) * 0.5f
    };
}

static int load_world_snapshot(HoIDB *db, WorldSnapshot *world, HudState *hud) {
    memset(world, 0, sizeof(*world));
    if (db_get_game_date(db, &world->game_day, world->game_date, sizeof(world->game_date)) != 0 ||
        db_load_nations(db, world->nations, MAP_MAX_NATIONS, &world->nation_count) != 0 ||
        db_load_provinces(db, world->provinces, MAP_MAX_PROVINCES, &world->province_count) != 0 ||
        db_load_neighbors(db, world->neighbors, MAP_MAX_NEIGHBORS, &world->neighbor_count) != 0 ||
        db_load_units(db, world->units, MAP_MAX_UNITS, &world->unit_count) != 0 ||
        db_load_events(db, world->events, MAP_MAX_EVENTS, &world->event_count) != 0 ||
        db_load_unit_templates(db, world->templates, 16, &world->template_count) != 0 ||
        db_load_escalation_regions(db, world->escalation_regions, 8, &world->escalation_region_count) != 0 ||
        db_load_nation_threats(db, world->nation_threats, MAP_MAX_NATIONS, &world->nation_threat_count) != 0 ||
        db_get_global_escalation(db, &world->global_escalation) != 0 ||
        db_get_player_nation(db, &world->player_nation) != 0 ||
        db_get_nation_economy(db, world->player_nation.id, &world->player_econ) != 0 ||
        db_get_equipment_stock(db, world->player_nation.id, &world->player_equip) != 0 ||
        db_load_equip_production(db, world->player_nation.id,
                                 world->equip_prod, 8, &world->equip_prod_count) != 0 ||
        db_load_training_queue(db, world->player_nation.id,
                               world->training_queue, 64, &world->training_count) != 0 ||
        db_load_construction_queue(db, world->player_nation.id,
                                   world->construction_queue, 64, &world->construction_count) != 0 ||
        db_get_supplied_provinces(db, world->player_nation.id,
                                  world->supplied_ids, MAP_MAX_PROVINCES,
                                  &world->supplied_count) != 0 ||
        db_compute_nation_supply(db, world->player_nation.id,
                                 world->supply, MAP_MAX_PROVINCES,
                                 &world->supply_count) != 0) {
        return -1;
    }

    if (db_load_diplomacy(db, world->player_nation.id, hud->diplomacy, 32, &hud->diplomacy_count) != 0 ||
        db_load_production_lines(db, world->player_nation.id, hud->production, 32, &hud->production_count) != 0 ||
        db_load_war_summary(db, world->player_nation.id,
                            world->war_side_a, 16, &world->war_side_a_count,
                            world->war_side_b, 16, &world->war_side_b_count,
                            &world->at_war) != 0) {
        return -1;
    }

    world->ally_count = 0;
    world->enemy_count = 0;
    for (int i = 0; i < hud->diplomacy_count; i++) {
        const DbDiplomacy *d = &hud->diplomacy[i];
        int other = (d->nation_a_id == world->player_nation.id) ? d->nation_b_id : d->nation_a_id;
        if (strcmp(d->relation_type, "ALLIANCE") == 0 && world->ally_count < MAP_MAX_NATIONS) {
            world->ally_ids[world->ally_count++] = other;
        } else if (strcmp(d->relation_type, "WAR") == 0 && world->enemy_count < MAP_MAX_NATIONS) {
            world->enemy_ids[world->enemy_count++] = other;
        }
    }

    /* Prune any deleted/destroyed unit IDs from player selection */
    int kept = 0;
    for (int i = 0; i < hud->selected_unit_count; i++) {
        int uid = hud->selected_unit_ids[i];
        bool alive = false;
        for (int u = 0; u < world->unit_count; u++) {
            if (world->units[u].id == uid &&
                world->units[u].nation_id == world->player_nation.id) {
                alive = true;
                break;
            }
        }
        if (alive) {
            hud->selected_unit_ids[kept++] = uid;
        }
    }
    hud->selected_unit_count = kept;
    return 0;
}

typedef struct {
    bool rmb_down;
    bool rmb_dragging;
    Vector2 rmb_start;
} MousePanState;

static bool update_camera_controls(Camera2D *cam, Rectangle world_bounds,
                                   bool ui_blocking_mouse, MousePanState *pan) {
    float dt = GetFrameTime();
    bool rmb_short_click = false;

    Vector2 kb_dir = {0.0f, 0.0f};
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT))  kb_dir.x -= 1.0f;
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) kb_dir.x += 1.0f;
    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP))    kb_dir.y -= 1.0f;
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN))  kb_dir.y += 1.0f;
    if (kb_dir.x != 0.0f || kb_dir.y != 0.0f) {
        float pan_speed = 520.0f / (cam->zoom > 0.1f ? cam->zoom : 0.1f);
        cam->target.x += kb_dir.x * pan_speed * dt;
        cam->target.y += kb_dir.y * pan_speed * dt;
    }

    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        pan->rmb_down = true;
        pan->rmb_dragging = false;
        pan->rmb_start = GetMousePosition();
    }
    if (pan->rmb_down && IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        Vector2 cur = GetMousePosition();
        float dist = hypotf(cur.x - pan->rmb_start.x, cur.y - pan->rmb_start.y);
        if (dist > 5.0f) {
            pan->rmb_dragging = true;
        }
        if (pan->rmb_dragging) {
            Vector2 delta = GetMouseDelta();
            cam->target.x -= delta.x / cam->zoom;
            cam->target.y -= delta.y / cam->zoom;
        }
    }
    if (pan->rmb_down && IsMouseButtonReleased(MOUSE_BUTTON_RIGHT)) {
        if (!pan->rmb_dragging && !ui_blocking_mouse) {
            rmb_short_click = true;
        }
        pan->rmb_down = false;
        pan->rmb_dragging = false;
    }

    if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
        Vector2 delta = GetMouseDelta();
        cam->target.x -= delta.x / cam->zoom;
        cam->target.y -= delta.y / cam->zoom;
    }

    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f && !ui_blocking_mouse) {
        Vector2 mouse = GetMousePosition();
        Vector2 world_before = GetScreenToWorld2D(mouse, *cam);

        float scale = 1.0f + wheel * 0.12f;
        if (scale < 0.5f) scale = 0.5f;
        cam->zoom *= scale;
        if (cam->zoom < 0.40f) cam->zoom = 0.40f;
        if (cam->zoom > 4.50f) cam->zoom = 4.50f;

        cam->offset = mouse;
        cam->target = world_before;
    }

    float pad = 260.0f;
    if (cam->target.x < world_bounds.x - pad) cam->target.x = world_bounds.x - pad;
    if (cam->target.x > world_bounds.x + world_bounds.width + pad) {
        cam->target.x = world_bounds.x + world_bounds.width + pad;
    }
    if (cam->target.y < world_bounds.y - pad) cam->target.y = world_bounds.y - pad;
    if (cam->target.y > world_bounds.y + world_bounds.height + pad) {
        cam->target.y = world_bounds.y + world_bounds.height + pad;
    }
    return rmb_short_click;
}

static int open_campaign(HoIDB **out_db,
                         const char *save_path,
                         bool is_new_game,
                         int new_player_nation_id,
                         WorldSnapshot *world,
                         MapGeometry *geo,
                         HudState *hud,
                         Camera2D *camera,
                         int *selected_province_id) {
    /* Run active campaign in :memory: so disk save only updates on manual Save or monthly autosave */
    HoIDB *db = NULL;
    if (db_open(&db, ":memory:") != 0) {
        fprintf(stderr, "DB open error: %s\n", db_last_error(db));
        return -1;
    }
    if (!is_new_game && save_path && save_path[0] != '\0') {
        if (db_load_from_file(db, save_path) != 0) {
            fprintf(stderr, "Save load error: %s\n", db_last_error(db));
            db_close(db);
            return -1;
        }
    }
    if (db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") != 0) {
        fprintf(stderr, "DB init error: %s\n", db_last_error(db));
        db_close(db);
        return -1;
    }
    if (db_begin(db) != 0) {
        db_close(db);
        return -1;
    }
    if (new_player_nation_id > 0 && db_set_player_nation(db, new_player_nation_id) != 0) {
        fprintf(stderr, "Set player nation error: %s\n", db_last_error(db));
        db_rollback(db);
        db_close(db);
        return -1;
    }
    if (db_update_supply(db, NULL) != 0 || db_commit(db) != 0) {
        fprintf(stderr, "Supply init error: %s\n", db_last_error(db));
        db_rollback(db);
        db_close(db);
        return -1;
    }

    if (is_new_game && save_path && save_path[0] != '\0') {
        if (db_save_to_file(db, save_path) != 0) {
            fprintf(stderr, "Initial save error: %s\n", db_last_error(db));
        }
    }

    hud_init(hud);
    if (load_world_snapshot(db, world, hud) != 0) {
        fprintf(stderr, "Snapshot load error: %s\n", db_last_error(db));
        db_close(db);
        return -1;
    }
    hud_sync_events(hud, world, true);

    if (map_geometry_build(geo, world->provinces, world->province_count) != 0) {
        fprintf(stderr, "Failed to build map polygon geometry\n");
        db_close(db);
        return -1;
    }

    reset_camera_to_world(camera, geo->world_bounds);
    *selected_province_id = world->player_nation.capital_province_id;
    hud_select_province_units(hud, world, *selected_province_id);
    *out_db = db;
    return 0;
}

int app_run(const char *db_path) {
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_MAXIMIZED | FLAG_MSAA_4X_HINT);
    InitWindow(WINDOW_INIT_W, WINDOW_INIT_H, "Cartograph - Europe 1939 (SQLite3 + Raylib)");
    SetWindowMinSize(1024, 640);
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    i18n_init();
    engine_set_lang(i18n_get_lang() == LANG_RU);
    {
        float init_sx = (float)GetScreenWidth() / 1440.0f;
        float init_sy = (float)GetScreenHeight() / 900.0f;
        i18n_set_ui_scale(init_sx < init_sy ? init_sx : init_sy);
    }

    MenuState menu;
    menu_init(&menu);

    HoIDB *db = NULL;
    WorldSnapshot world;
    MapGeometry geo;
    HudState hud;
    hud_init(&hud);
    Camera2D camera = {0};
    MousePanState pan = {0};

    int selected_province_id = 0;
    int hovered_province_id = 0;
    float tick_accum = 0.0f;
    float enter_cooldown = 0.0f;
    bool playing = false;
    bool should_quit = false;
    char active_save_path[256] = {0};
    int last_autosave_day = 0;

    int mon = GetCurrentMonitor();
    int mon_w = GetMonitorWidth(mon);
    int mon_h = GetMonitorHeight(mon);
    int restore_w = WINDOW_INIT_W;
    int restore_h = WINDOW_INIT_H;
    if (mon_w > 0 && restore_w > mon_w - 80) restore_w = mon_w - 80;
    if (mon_h > 0 && restore_h > mon_h - 80) restore_h = mon_h - 80;
    if (restore_w < 1024) restore_w = 1024;
    if (restore_h < 640) restore_h = 640;
    bool restore_maximized = false;
    float f11_cooldown = 0.0f;

    /* If an explicit DB path was passed on CLI, open that campaign directly */
    if (db_path && db_path[0] != '\0') {
        snprintf(active_save_path, sizeof(active_save_path), "%s", db_path);
        if (open_campaign(&db, active_save_path, false, 0, &world, &geo, &hud, &camera, &selected_province_id) != 0) {
            CloseWindow();
            return 1;
        }
        last_autosave_day = world.game_day;
        playing = true;
    }

    while (!WindowShouldClose() && !should_quit) {
        if (f11_cooldown > 0.0f) {
            f11_cooldown -= GetFrameTime();
        }
        /* Recompute adaptive UI scale cleanly on window resize / fullscreen toggle */
        int cur_w = GetScreenWidth();
        int cur_h = GetScreenHeight();
        float sx = (float)cur_w / 1440.0f;
        float sy = (float)cur_h / 900.0f;
        i18n_set_ui_scale(sx < sy ? sx : sy);

        if (IsKeyPressed(KEY_F11) && f11_cooldown <= 0.0f) {
            f11_cooldown = 0.25f;
            if (!IsWindowFullscreen()) {
                restore_maximized = IsWindowState(FLAG_WINDOW_MAXIMIZED);
                if (!restore_maximized && cur_w >= 1024 && cur_h >= 640) {
                    restore_w = cur_w;
                    restore_h = cur_h;
                }
                int cm = GetCurrentMonitor();
                int cw = GetMonitorWidth(cm);
                int ch = GetMonitorHeight(cm);
                if (restore_maximized) {
                    RestoreWindow();
                }
                if (cw > 0 && ch > 0) {
                    SetWindowSize(cw, ch);
                }
                ToggleFullscreen();
            } else {
                ToggleFullscreen();
                SetWindowSize(restore_w, restore_h);
                if (restore_maximized) {
                    MaximizeWindow();
                } else {
                    int cm = GetCurrentMonitor();
                    int cw = GetMonitorWidth(cm);
                    int ch = GetMonitorHeight(cm);
                    if (cw > restore_w && ch > restore_h) {
                        SetWindowPosition((cw - restore_w) / 2, (ch - restore_h) / 2);
                    }
                }
            }
        }

        if (!playing) {
            char save_path[256] = {0};
            int new_nation_id = 0;
            char new_nation_tag[16] = {0};

            BeginDrawing();
            MenuAction act = menu_update_and_draw(&menu, save_path, sizeof(save_path),
                                                  &new_nation_id, new_nation_tag, sizeof(new_nation_tag));
            EndDrawing();
            engine_set_lang(i18n_get_lang() == LANG_RU);

            if (act == MENU_ACTION_QUIT) {
                should_quit = true;
            } else if (act == MENU_ACTION_LOAD_SAVE) {
                if (open_campaign(&db, save_path, false, 0, &world, &geo, &hud, &camera, &selected_province_id) == 0) {
                    snprintf(active_save_path, sizeof(active_save_path), "%s", save_path);
                    last_autosave_day = world.game_day;
                    playing = true;
                    tick_accum = 0.0f;
                    enter_cooldown = 0.25f;
                    memset(&pan, 0, sizeof(pan));
                }
            } else if (act == MENU_ACTION_NEW_GAME) {
                char new_path[256] = {0};
                if (saves_make_new_path(new_nation_tag, new_path, sizeof(new_path)) == 0 &&
                    open_campaign(&db, new_path, true, new_nation_id, &world, &geo, &hud, &camera, &selected_province_id) == 0) {
                    snprintf(active_save_path, sizeof(active_save_path), "%s", new_path);
                    last_autosave_day = world.game_day;
                    playing = true;
                    tick_accum = 0.0f;
                    enter_cooldown = 0.25f;
                    memset(&pan, 0, sizeof(pan));
                }
            }
            continue;
        }

        float dt = GetFrameTime();
        if (enter_cooldown > 0.0f) {
            enter_cooldown -= dt;
        }
        Vector2 mouse = GetMousePosition();
        bool ui_mouse = hud_wants_mouse(&hud, mouse, GetScreenWidth(), GetScreenHeight(),
                                        selected_province_id);

        if (!hud.modal_active && enter_cooldown <= 0.0f) {
            if (IsKeyPressed(KEY_SPACE)) {
                hud.paused = !hud.paused;
            }
            if (IsKeyPressed(KEY_ONE))   { hud.speed = 1; hud.paused = false; }
            if (IsKeyPressed(KEY_TWO))   { hud.speed = 2; hud.paused = false; }
            if (IsKeyPressed(KEY_THREE)) { hud.speed = 3; hud.paused = false; }
            if (IsKeyPressed(KEY_FOUR))  { hud.speed = 4; hud.paused = false; }
            if (IsKeyPressed(KEY_FIVE))  { hud.speed = 5; hud.paused = false; }
            if (IsKeyPressed(KEY_M)) {
                hud.map_mode = (MapMode)(((int)hud.map_mode + 1) % 3);
            }
            if (IsKeyPressed(KEY_R)) {
                reset_camera_to_world(&camera, geo.world_bounds);
            }
            if (IsKeyPressed(KEY_ESCAPE)) {
                if (hud.war_open) {
                    hud.war_open = false;
                } else if (hud.escalation_open) {
                    hud.escalation_open = false;
                } else if (hud.active_drawer != HUD_DRAWER_NONE) {
                    hud.active_drawer = HUD_DRAWER_NONE;
                } else {
                    selected_province_id = 0;
                    hud.selected_unit_count = 0;
                }
            }
        }

        bool rmb_order_click = update_camera_controls(&camera, geo.world_bounds, ui_mouse, &pan);

        if (!ui_mouse) {
            Vector2 world_mouse = GetScreenToWorld2D(mouse, camera);
            hovered_province_id = map_pick_province(&geo, world_mouse);
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                selected_province_id = hovered_province_id;
                hud_select_province_units(&hud, &world, selected_province_id);
            } else if (rmb_order_click && hovered_province_id > 0 && hud.selected_unit_count > 0) {
                engine_issue_move_order(db, world.player_nation.id,
                                        hud.selected_unit_ids, hud.selected_unit_count,
                                        hovered_province_id,
                                        hud.status_msg, sizeof(hud.status_msg));
                hud.status_timer = 3.0f;
                load_world_snapshot(db, &world, &hud);
                hud_sync_events(&hud, &world, false);
            }
        } else {
            hovered_province_id = 0;
        }

        if (!hud.paused && !hud.modal_active) {
            tick_accum += dt;
            float interval = speed_interval_seconds(hud.speed);
            if (tick_accum >= interval) {
                tick_accum -= interval;
                if (tick_accum > interval) tick_accum = 0.0f;
                if (engine_step_day(db) == 0) {
                    load_world_snapshot(db, &world, &hud);
                    hud_sync_events(&hud, &world, false);
                    /* Monthly autosave on the 1st of each new month */
                    if (active_save_path[0] != '\0' &&
                        world.game_day > last_autosave_day &&
                        strncmp(world.game_date, "01.", 3) == 0) {
                        if (db_save_to_file(db, active_save_path) == 0) {
                            last_autosave_day = world.game_day;
                            snprintf(hud.status_msg, sizeof(hud.status_msg),
                                     i18n_t("Autosaved (%s)", "Автосохранение (%s)"),
                                     world.game_date);
                            hud.status_timer = 2.5f;
                        }
                    }
                }
            }
        } else {
            tick_accum = 0.0f;
        }

        BeginDrawing();
        ClearBackground((Color){12, 16, 21, 255});

        BeginMode2D(camera);
        map_render_world(&geo, &world, &camera, hud.map_mode,
                         hovered_province_id, selected_province_id,
                         hud.selected_unit_ids, hud.selected_unit_count);
        EndMode2D();

        map_render_labels(&world, &camera, hud.selected_unit_ids, hud.selected_unit_count);

        if (hud_update_and_draw(&hud, db, &world, hovered_province_id,
                                &selected_province_id, &camera)) {
            load_world_snapshot(db, &world, &hud);
            hud_sync_events(&hud, &world, false);
        }
        EndDrawing();

        if (hud.save_requested) {
            hud.save_requested = false;
            if (active_save_path[0] != '\0' && db_save_to_file(db, active_save_path) == 0) {
                last_autosave_day = world.game_day;
                snprintf(hud.status_msg, sizeof(hud.status_msg),
                         i18n_t("Campaign saved (%s)", "Кампания сохранена (%s)"),
                         world.game_date);
            } else {
                snprintf(hud.status_msg, sizeof(hud.status_msg), "%s",
                         i18n_t("Save failed", "Ошибка сохранения"));
            }
            hud.status_timer = 2.5f;
        }

        if (hud.quit_requested) {
            hud.quit_requested = false;
            should_quit = true;
        }

        if (hud.return_to_menu) {
            hud.return_to_menu = false;
            db_close(db);
            db = NULL;
            active_save_path[0] = '\0';
            playing = false;
            menu_refresh_saves(&menu);
            menu.screen = MENU_GAME_HUB;
        }
    }

    if (db) {
        db_close(db);
    }
    i18n_shutdown();
    CloseWindow();
    return 0;
}
