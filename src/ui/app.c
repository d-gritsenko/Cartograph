#include "ui/navy_panel.h"
#include "ui/app.h"

#include <string.h>

#if defined(__linux__) && !defined(CARTOGRAPH_ARCH)
#define Font X11Font
#include <X11/Xlib.h>
#undef Font
extern Display *glfwGetX11Display(void);
static void x11_toggle_fullscreen(void *win_ptr) {
    if (!win_ptr) return;
    Display *dpy = glfwGetX11Display();
    Window win = *(Window *)win_ptr;
    if (!dpy || !win) return;
    Atom wm_state = XInternAtom(dpy, "_NET_WM_STATE", False);
    Atom fs_atom = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
    XEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = ClientMessage;
    ev.xclient.window = win;
    ev.xclient.message_type = wm_state;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 2;
    ev.xclient.data.l[1] = (long)fs_atom;
    ev.xclient.data.l[2] = 0;
    ev.xclient.data.l[3] = 1;
    XSendEvent(dpy, DefaultRootWindow(dpy), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(dpy);
}
#endif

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
    if (db_sync_naval_ships(db_raw_handle(db))!=0) return -1;
    if (db_get_game_date(db, &world->game_day, world->game_date, sizeof(world->game_date)) != 0 ||
        db_load_nations(db, world->nations, MAP_MAX_NATIONS, &world->nation_count) != 0 ||
        db_load_provinces(db, world->provinces, MAP_MAX_PROVINCES, &world->province_count) != 0 ||
        db_load_neighbors(db, world->neighbors, MAP_MAX_NEIGHBORS, &world->neighbor_count) != 0 ||
        db_load_units(db, world->units, MAP_MAX_UNITS, &world->unit_count) != 0 ||
        db_load_events(db, world->events, MAP_MAX_EVENTS, &world->event_count) != 0 ||
        db_load_escalation_regions(db, world->escalation_regions, 8, &world->escalation_region_count) != 0 ||
        db_load_nation_threats(db, world->nation_threats, MAP_MAX_NATIONS, &world->nation_threat_count) != 0 ||
        db_get_global_escalation(db, &world->global_escalation) != 0 ||
        db_get_player_nation(db, &world->player_nation) != 0 ||
        db_load_unit_templates_for_nation(db, world->player_nation.id, world->templates, 16, &world->template_count) != 0 ||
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

    if (!world->at_war ||
        db_load_frontline(db, world->player_nation.id,
                          world->frontline, MAP_MAX_NEIGHBORS,
                          &world->frontline_count) != 0) {
        world->frontline_count = 0;
    }

    if (db_load_all_waypoints(db_raw_handle(db), world->waypoints, 512,
                              &world->waypoint_count) != 0) {
        world->waypoint_count = 0;
    }

    if (db_load_active_fleets(db_raw_handle(db), world->player_nation.id,
                       world->fleets, 16, &world->fleet_count) != 0 ||
        db_load_naval_battles(db_raw_handle(db), world->player_nation.id,
                              world->game_day - MAP_NAVAL_REPORT_DAYS + 1,
                              world->naval_battles, MAP_MAX_NAVAL_BATTLES,
                              &world->naval_battle_count) != 0) return -1;

    if (db_load_fleet_movements(db_raw_handle(db), world->player_nation.id,
        world->fleet_movements, MAP_MAX_FLEET_MOVEMENTS, &world->fleet_movement_count) != 0) return -1;
    for (int z = 0; z < MAP_SEA_COUNT; z++) {
        world->naval_superiority[z] = engine_naval_superiority(db, world->player_nation.id,
                                                             map_sea_region((MapSeaZone)z)->code);
    }

    if (db_sync_naval_ships(db_raw_handle(db)) != 0 ||
        db_load_naval_ships(db_raw_handle(db),world->player_nation.id,world->naval_ships,
                           MAP_MAX_NAVAL_SHIPS,&world->naval_ship_count) != 0 ||
        db_load_naval_task_forces(db_raw_handle(db),world->player_nation.id,world->task_forces,
                                MAP_MAX_TASK_FORCES,&world->task_force_count) != 0 ||
        db_load_naval_admirals(db_raw_handle(db),world->player_nation.id,world->admirals,8,&world->admiral_count) != 0 ||
        db_load_naval_ports(db_raw_handle(db),world->player_nation.id,world->naval_ports,MAP_MAX_PROVINCES,&world->naval_port_count)!=0) return -1;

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
    const DbFleetMovement *selected_move=map_player_fleet_movement(world,hud->selected_fleet_movement_id);
    if (selected_move) {
        hud->selected_fleet_port_id=selected_move->destination_port_id;
        for (int z=0;z<MAP_SEA_COUNT;z++) if (strcmp(map_sea_region((MapSeaZone)z)->code,selected_move->to_zone)==0)
            hud->selected_fleet_zone=(MapSeaZone)z;
    } else if (hud->selected_fleet_movement_id>0) {
        hud->selected_fleet_movement_id=0;
        for (int i=0;i<world->naval_ship_count;i++) if (hud->selected_ship_count>0 && world->naval_ships[i].id==hud->selected_ship_ids[0]) {
            hud->selected_fleet_port_id=world->naval_ships[i].port_id; break;
        }
    }
    if (hud->selected_fleet_port_id>0 && !map_player_port(world,hud->selected_fleet_port_id) && !selected_move)
        hud->selected_fleet_port_id=0;
    if (kept>0 || (!selected_move && !map_player_fleet(world,hud->selected_fleet_zone) &&
                   hud->selected_fleet_port_id==0 && hud->selected_task_force_id==0)) navy_clear_selection(hud);
    hud->naval_force_count=world->task_force_count;
    navy_reconcile_selection(hud,world);
    return 0;
}

static void move_selected_fleet(HoIDB *db,WorldSnapshot *world,HudState *hud,MapSeaZone target,int target_port) {
    const DbFleetMovement *moving=map_player_fleet_movement(world,hud->selected_fleet_movement_id);
    if (moving) {
        snprintf(hud->status_msg,sizeof(hud->status_msg),i18n_t("Fleet underway: %d day(s) remaining", "Флот в пути: осталось %d дн."),moving->travel_days-moving->elapsed_days);
    } else if (hud->selected_ship_count==0) {
        snprintf(hud->status_msg,sizeof(hud->status_msg),"%s",i18n_t("Select ships first", "Сначала выберите корабли"));
    } else if (target==MAP_SEA_NONE) {
        snprintf(hud->status_msg,sizeof(hud->status_msg),"%s",i18n_t("Choose a sea region or an owned port", "Выберите морскую область или свой порт"));
    } else if (target==hud->selected_fleet_zone && target_port==hud->selected_fleet_port_id) {
        snprintf(hud->status_msg,sizeof(hud->status_msg),"%s",i18n_t("The fleet is already here", "Флот уже находится здесь"));
    } else {
        int rc=target_port>0 ? engine_order_ships_to_port(db,world->player_nation.id,hud->selected_ship_ids,
            hud->selected_ship_count,target_port,&hud->selected_fleet_movement_id,hud->status_msg,sizeof(hud->status_msg)) :
            engine_order_ships_move(db,world->player_nation.id,hud->selected_ship_ids,hud->selected_ship_count,
            map_sea_region(target)->code,&hud->selected_fleet_movement_id,hud->status_msg,sizeof(hud->status_msg));
        if (rc==0) {
            hud->selected_fleet_zone=target; hud->selected_sea_zone=target;
            hud->selected_fleet_port_id=target_port; hud->selected_naval_battle_id=0;
            hud->sea_selection_changed=true; load_world_snapshot(db,world,hud);
        }
    }
    hud->status_timer=3;
}

static void toggle_province_units(HudState *hud, const WorldSnapshot *world, int province_id,
                                   MapUnitType type) {
    int cap = (int)(sizeof(hud->selected_unit_ids) / sizeof(hud->selected_unit_ids[0]));
    int prov_units = 0;
    int already_selected = 0;

    for (int i = 0; i < world->unit_count; i++) {
        const DbUnit *u = &world->units[i];
        if (u->province_id != province_id || u->nation_id != world->player_nation.id ||
            (type != MAP_UNIT_UNKNOWN && map_unit_type(u) != type)) {
            continue;
        }
        prov_units++;
        for (int s = 0; s < hud->selected_unit_count; s++) {
            if (hud->selected_unit_ids[s] == u->id) {
                already_selected++;
                break;
            }
        }
    }

    if (prov_units == 0) {
        return;
    }

    if (already_selected == prov_units) {
        int kept = 0;
        for (int s = 0; s < hud->selected_unit_count; s++) {
            int uid = hud->selected_unit_ids[s];
            bool in_prov = false;
            for (int i = 0; i < world->unit_count; i++) {
                if (world->units[i].id == uid &&
                    world->units[i].province_id == province_id &&
                    world->units[i].nation_id == world->player_nation.id &&
                    (type == MAP_UNIT_UNKNOWN || map_unit_type(&world->units[i]) == type)) {
                    in_prov = true;
                    break;
                }
            }
            if (!in_prov) {
                hud->selected_unit_ids[kept++] = uid;
            }
        }
        hud->selected_unit_count = kept;
        return;
    }

    for (int i = 0; i < world->unit_count && hud->selected_unit_count < cap; i++) {
        const DbUnit *u = &world->units[i];
        if (u->province_id != province_id || u->nation_id != world->player_nation.id ||
            (type != MAP_UNIT_UNKNOWN && map_unit_type(u) != type)) {
            continue;
        }
        bool exists = false;
        for (int s = 0; s < hud->selected_unit_count; s++) {
            if (hud->selected_unit_ids[s] == u->id) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            hud->selected_unit_ids[hud->selected_unit_count++] = u->id;
        }
    }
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
    InitWindow(WINDOW_INIT_W, WINDOW_INIT_H, "Cartograph - Europe 1939");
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

    float f11_cooldown = 0.0f;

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
        int cur_w = GetScreenWidth();
        int cur_h = GetScreenHeight();
        float sx = (float)cur_w / 1440.0f;
        float sy = (float)cur_h / 900.0f;
        i18n_set_ui_scale(sx < sy ? sx : sy);

        if (IsKeyPressed(KEY_F11) && f11_cooldown <= 0.0f) {
            f11_cooldown = 0.25f;
#if defined(__linux__) && !defined(CARTOGRAPH_ARCH)
            x11_toggle_fullscreen(GetWindowHandle());
#else
            ToggleBorderlessWindowed();
#endif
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
        if (hud.selected_unit_count > 0) {
            navy_clear_selection(&hud);
        }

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
                hud.map_mode = (hud.map_mode == MAP_MODE_SUPPLY)
                    ? MAP_MODE_POLITICAL
                    : MAP_MODE_SUPPLY;
            }
            if (IsKeyPressed(KEY_R)) {
                reset_camera_to_world(&camera, geo.world_bounds);
            }
            if (IsKeyPressed(KEY_ESCAPE)) {
                if (hud.admiral_popup) {
                    hud.admiral_popup = false;
                } else if (hud.frontline_pick_army_id > 0) {
                    hud.frontline_pick_army_id = 0;
                } else if (hud.active_build_type[0] != '\0') {
                    hud.active_build_type[0] = '\0';
                } else if (hud.selected_fleet_zone != MAP_SEA_NONE || hud.selected_fleet_movement_id > 0) {
                    navy_clear_selection(&hud);
                } else if (hud.war_open) {
                    hud.war_open = false;
                } else if (hud.escalation_open) {
                    hud.escalation_open = false;
                } else if (hud.active_drawer != HUD_DRAWER_NONE) {
                    hud.active_drawer = HUD_DRAWER_NONE;
                } else {
                    selected_province_id = 0;
                    hud.selected_unit_count = 0;
                    hud.selected_sea_zone = MAP_SEA_NONE;
                    hud.selected_naval_battle_id = 0;
                }
            }
        }

        bool rmb_order_click = update_camera_controls(&camera, geo.world_bounds, ui_mouse, &pan);
        MapSeaZone hovered_sea = MAP_SEA_NONE;
        int hovered_port=0;
        hud.map_tooltip[0] = '\0';

        if (!ui_mouse) {
            Vector2 world_mouse = GetScreenToWorld2D(mouse, camera);
            hovered_province_id = map_pick_province(&geo, world_mouse);
            MapUnitCounter clicked_counter;
            bool counter_hit = map_pick_unit_counter(&world, &camera, mouse, &clicked_counter);
            MapNavalMarker naval_marker;
            bool naval_hit = navy_view_active(&hud) && hud.frontline_pick_army_id <= 0 &&
                hud.active_build_type[0] == '\0' &&
                map_pick_naval_marker(&world, &camera, mouse, &naval_marker);
            if (naval_hit) counter_hit=false;
            if (counter_hit && hud.frontline_pick_army_id <= 0 && hud.active_build_type[0] == '\0') {
                hovered_province_id = clicked_counter.province_id;
            }
            if (navy_view_active(&hud) && hovered_province_id <= 0 && !counter_hit &&
                hud.frontline_pick_army_id <= 0 && hud.active_build_type[0] == '\0') {
                hovered_sea = map_pick_sea_region(&geo, world_mouse);
            }
            if (naval_hit) {
                hovered_sea = naval_marker.zone;
                hovered_province_id = 0;
                hovered_port=naval_marker.port_id;
                if (naval_marker.movement_id > 0) {
                    const DbFleetMovement *m = map_player_fleet_movement(&world,naval_marker.movement_id);
                    if (m) snprintf(hud.map_tooltip,sizeof(hud.map_tooltip),
                        i18n_t("Underway: BB %d, DD %d | %s | %d day(s) left",
                               "В пути: линк. %d, эсм. %d | %s | осталось %d дн."),
                        m->battleships,m->destroyers,
                        i18n_t(map_sea_region(naval_marker.zone)->name_en,map_sea_region(naval_marker.zone)->name_ru),
                        m->travel_days-m->elapsed_days);
                } else if (naval_marker.battle_id > 0) {
                    snprintf(hud.map_tooltip, sizeof(hud.map_tooltip), "%s",
                        i18n_t("Recent naval battle — click for the report", "Недавний морской бой — нажмите для просмотра отчёта"));
                } else if (naval_marker.port_id>0) {
                    const DbProvince *port=world_find_province(&world,naval_marker.port_id);
                    snprintf(hud.map_tooltip,sizeof(hud.map_tooltip),i18n_t("Port: %s — repairs +10 HP/day", "Порт: %s — ремонт +10 HP/день"),
                        port ? i18n_province_name(port->name) : "?");
                } else {
                    const char *code = map_sea_region(naval_marker.zone)->code;
                    for (int f = 0; f < world.fleet_count; f++) {
                        if (strcmp(world.fleets[f].sea_zone, code) == 0) {
                            snprintf(hud.map_tooltip, sizeof(hud.map_tooltip),
                                i18n_t("Your fleet: %d destroyers, %d battleships", "Ваш флот: эсминцы — %d, линкоры — %d"),
                                world.fleets[f].destroyers, world.fleets[f].battleships);
                            break;
                        }
                    }
                }
            }
            if (navy_view_active(&hud) && !naval_hit && !counter_hit && hovered_province_id>0 &&
                hud.frontline_pick_army_id<=0 && hud.active_build_type[0]=='\0') {
                const DbNavalPort *port=map_player_port(&world,hovered_province_id);
                if (port) {
                    hovered_port=port->province_id;
                    for (int z=0;z<MAP_SEA_COUNT;z++) if (strcmp(map_sea_region((MapSeaZone)z)->code,port->sea_zone)==0) hovered_sea=(MapSeaZone)z;
                    hovered_province_id=0;
                }
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                if (naval_hit && naval_marker.battle_id == 0)
                    navy_select_fleet(&hud,&world,naval_marker.zone,naval_marker.movement_id,0,naval_marker.port_id);
                else if (hovered_port>0) navy_select_fleet(&hud,&world,hovered_sea,0,0,hovered_port);
                else navy_clear_selection(&hud);
                hud.selected_naval_battle_id = naval_hit ? naval_marker.battle_id : 0;
                if (hovered_sea == MAP_SEA_NONE) hud.selected_sea_zone = MAP_SEA_NONE;
                if (hovered_sea != MAP_SEA_NONE) {
                    hud.selected_sea_zone = hovered_sea;
                    hud.sea_selection_changed = true;
                    hud.active_drawer = ((naval_hit && naval_marker.battle_id==0) || hovered_port>0) ? HUD_DRAWER_NONE : HUD_DRAWER_NAVY;
                    selected_province_id = 0;
                    hud.selected_unit_count = 0;
                    if (hud.selected_fleet_zone != MAP_SEA_NONE) {
                        snprintf(hud.status_msg, sizeof(hud.status_msg), "%s",
                            hud.selected_fleet_movement_id > 0
                                ? i18n_t("Fleet underway — follow the route and progress bar", "Флот в пути — маршрут и прогресс показаны на карте")
                                : i18n_t("Fleet selected — right-click another sea region to transfer",
                                         "Флот выбран — ПКМ по другой морской области для переброски"));
                        hud.status_timer = 3.0f;
                    }
                } else if (hud.frontline_pick_army_id > 0 && hovered_province_id > 0) {
                    const DbProvince *hp = world_find_province(&world, hovered_province_id);
                    if (hp && hp->controller_id > 0 && hp->controller_id != world.player_nation.id) {
                        int army_id = hud.frontline_pick_army_id;
                        hud.frontline_pick_army_id = 0;
                        hud.active_build_type[0] = '\0';
                        if (engine_distribute_army_to_frontline(db, world.player_nation.id,
                                                                army_id, hp->controller_id,
                                                                hud.status_msg, (int)sizeof(hud.status_msg)) == 0) {
                            hud_set_army_frontline(army_id, hp->controller_id);
                        }
                        hud.status_timer = 3.0f;
                        load_world_snapshot(db, &world, &hud);
                        hud_sync_events(&hud, &world, false);
                    }
                } else if (hud.active_build_type[0] != '\0' && hovered_province_id > 0) {
                    engine_queue_construction(db, world.player_nation.id,
                                              hovered_province_id,
                                              hud.active_build_type,
                                              hud.status_msg, sizeof(hud.status_msg));
                    hud.status_timer = 3.0f;
                    load_world_snapshot(db, &world, &hud);
                    hud_sync_events(&hud, &world, false);
                } else if (counter_hit) {
                    selected_province_id = clicked_counter.province_id;
                    if (clicked_counter.nation_id == world.player_nation.id &&
                        !clicked_counter.masked &&
                        (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT))) {
                        toggle_province_units(&hud, &world, selected_province_id, clicked_counter.type);
                    } else {
                        hud.selected_unit_count = map_select_counter_units(&world, &clicked_counter,
                            hud.selected_unit_ids,
                            (int)(sizeof(hud.selected_unit_ids) / sizeof(hud.selected_unit_ids[0])));
                    }
                } else if ((IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) &&
                           hovered_province_id > 0) {
                    selected_province_id = hovered_province_id;
                    toggle_province_units(&hud, &world, hovered_province_id, MAP_UNIT_UNKNOWN);
                } else {
                    selected_province_id = hovered_province_id;
                    hud_select_province_units(&hud, &world, selected_province_id);
                }
            } else if (navy_view_active(&hud) && rmb_order_click && (hud.selected_fleet_zone != MAP_SEA_NONE || hud.selected_fleet_movement_id > 0)) {
                move_selected_fleet(db, &world, &hud, hovered_sea,hovered_port);
            } else if (rmb_order_click && hovered_province_id > 0 && hud.selected_unit_count > 0) {
                if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) {
                    engine_append_move_waypoint(db, world.player_nation.id,
                                                hud.selected_unit_ids, hud.selected_unit_count,
                                                hovered_province_id,
                                                hud.status_msg, (int)sizeof(hud.status_msg));
                } else {
                    engine_issue_move_order(db, world.player_nation.id,
                                            hud.selected_unit_ids, hud.selected_unit_count,
                                            hovered_province_id,
                                            hud.status_msg, sizeof(hud.status_msg));
                }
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
                    hud_step_army_autoplans(db, world.player_nation.id, &hud);
                    load_world_snapshot(db, &world, &hud);
                    hud_sync_events(&hud, &world, false);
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
                         hovered_province_id, selected_province_id, navy_view_active(&hud),
                         hovered_sea, hud.selected_sea_zone,
                         hud.selected_unit_ids, hud.selected_unit_count);
        EndMode2D();

        if (navy_view_active(&hud)) {
            map_render_sea_labels(&geo,&camera,hovered_sea,hud.selected_sea_zone,true,world.naval_superiority);
        }
        map_render_labels(&world, &camera, hud.selected_unit_ids, hud.selected_unit_count);
        if (navy_view_active(&hud)) {
            map_render_naval_markers(&world,&camera,hud.selected_fleet_zone,hud.selected_fleet_port_id,
                                     hud.selected_fleet_movement_id,hud.selected_naval_battle_id);
        }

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
