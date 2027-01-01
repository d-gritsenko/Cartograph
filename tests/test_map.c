#include "db/db.h"
#include "ui/map_render.h"
#include "ui/i18n.h"
#include "engine/naval_routes.h"
#include "ui/navy_panel.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_unit_counters(void) {
    static WorldSnapshot world;
    world.player_nation.id = 1;
    world.province_count = 3;
    world.provinces[0] = (DbProvince){.id = 1, .controller_id = 1, .center_x = 100, .center_y = 100};
    world.provinces[1] = (DbProvince){.id = 2, .controller_id = 2, .center_x = 500, .center_y = 100};
    world.provinces[2] = (DbProvince){.id = 3, .controller_id = 2, .center_x = 900, .center_y = 100};
    world.neighbor_count = 1;
    world.neighbors[0] = (DbNeighbor){.province_a_id = 1, .province_b_id = 2};
    world.enemy_count = 1;
    world.enemy_ids[0] = 2;
    world.ally_count = 1;
    world.ally_ids[0] = 3;
    world.unit_count = 10;
    world.units[0] = (DbUnit){.id = 11, .nation_id = 1, .province_id = 1};
    world.units[1] = (DbUnit){.id = 12, .nation_id = 1, .province_id = 1, .is_encircled = 1};
    world.units[2] = (DbUnit){.id = 13, .nation_id = 1, .province_id = 1, .req_tank = 60,
                            .target_province_id = 2, .army_id = 1};
    world.units[3] = (DbUnit){.id = 14, .nation_id = 1, .province_id = 1, .req_truck = 60};
    world.units[4] = (DbUnit){.id = 15, .nation_id = 1, .province_id = 1,
                            .template_name = "Mountain Infantry"};
    world.units[5] = (DbUnit){.id = 16, .nation_id = 1, .province_id = 1,
                            .template_name = "Garrison Brigade"};
    world.units[6] = (DbUnit){.id = 17, .nation_id = 3, .province_id = 1};
    world.units[7] = (DbUnit){.id = 21, .nation_id = 2, .province_id = 2};
    world.units[8] = (DbUnit){.id = 22, .nation_id = 2, .province_id = 2, .req_tank = 60};
    world.units[9] = (DbUnit){.id = 23, .nation_id = 2, .province_id = 3};
    // Different maxima: average the percentages, rather than raw stat totals.
    world.units[0].org = 30; world.units[0].max_org = 60;
    world.units[0].hp = 100; world.units[0].max_hp = 100;
    world.units[1].org = 20; world.units[1].max_org = 20;
    world.units[1].hp = 50; world.units[1].max_hp = 200;
    world.units[2].org = -10; world.units[2].max_org = 100;
    world.units[2].hp = 200; world.units[2].max_hp = 100;
    world.units[7].org = 60; world.units[7].max_org = 60;
    world.units[7].hp = 100; world.units[7].max_hp = 100;

    const float zooms[] = {0.6f, 1.4f, 3.0f};
    const float scales[] = {0.85f, 1.0f, 1.75f};
    for (int z = 0; z < 3; z++) {
        Camera2D camera = {.zoom = zooms[z], .offset = {200, 300}};
        i18n_set_ui_scale(scales[z]);
        MapUnitCounter counters[MAP_MAX_UNITS];
        int count = map_collect_unit_counters(&world, &camera, counters, MAP_MAX_UNITS);
        assert(count == 7); // Five own types, allied infantry, one masked enemy group.
        for (int c = 0; c < count; c++) {
            const MapUnitCounter *counter = &counters[c];
            assert(counter->province_id != 3); // No intel: no counter, even for picking.
            Vector2 point = {counter->bounds.x + counter->bounds.width * 0.5f,
                             counter->bounds.y + counter->bounds.height * 0.5f};
            MapUnitCounter picked;
            assert(map_pick_unit_counter(&world, &camera, point, &picked));
            assert(picked.province_id == counter->province_id);
            assert(picked.nation_id == counter->nation_id && picked.type == counter->type);
            int ids[64];
            int selected = map_select_counter_units(&world, counter, ids, 64);
            if (counter->nation_id != 1) {
                assert(selected == 0); // Cannot command allied or enemy troops.
            } else if (counter->type == MAP_UNIT_INFANTRY) {
                assert(counter->count == 2 && counter->encircled_count == 1);
                assert(fabs(counter->org_fraction - 0.75) < 0.000001);
                assert(fabs(counter->hp_fraction - 0.625) < 0.000001);
                assert(selected == 2 && ids[0] == 11 && ids[1] == 12);
                assert(map_select_counter_units(&world, counter, ids, 1) == 1);
            } else {
                assert(selected == 1 && map_unit_type(&world.units[ids[0] - 11]) == counter->type);
            }
            if (counter->type == MAP_UNIT_ARMOR) {
                assert(counter->moving_count == 1 && counter->has_army);
                assert(counter->org_fraction == 0.0 && counter->hp_fraction == 1.0);
            }
            if (counter->nation_id == 1 && counter->type == MAP_UNIT_MOTORIZED) {
                assert(counter->org_fraction == 0.0 && counter->hp_fraction == 0.0);
            }
            if (counter->province_id == 2) {
                assert(counter->masked && counter->type == MAP_UNIT_UNKNOWN && counter->count == 2);
                assert(counter->org_fraction == 0.0 && counter->hp_fraction == 0.0);
            }
        }
        MapUnitCounter miss;
        assert(!map_pick_unit_counter(&world, &camera, (Vector2){-10000, -10000}, &miss));
    }
    // Ordering and bounds must not depend on database row order.
    Camera2D camera = {.zoom = 1};
    MapUnitCounter before[MAP_MAX_UNITS], after[MAP_MAX_UNITS];
    int count = map_collect_unit_counters(&world, &camera, before, MAP_MAX_UNITS);
    DbUnit temp = world.units[0]; world.units[0] = world.units[5]; world.units[5] = temp;
    assert(map_collect_unit_counters(&world, &camera, after, MAP_MAX_UNITS) == count);
    for (int c = 0; c < count; c++) {
        assert(before[c].type == after[c].type && before[c].count == after[c].count);
        assert(before[c].bounds.x == after[c].bounds.x && before[c].bounds.y == after[c].bounds.y);
    }
    assert(map_collect_unit_counters(&world, &camera, after, 1) == 1);
    i18n_set_ui_scale(1.0f);
    puts("Unit counters passed: type grouping, picking, selection, zoom/scale and fog of war.");
}

static void test_naval_markers(void) {
    static WorldSnapshot world;
    world.player_nation.id = 1;
    world.game_day = 8;
    world.fleet_count = 4;
    world.fleets[0] = (DbFleet){.nation_id = 1, .sea_zone = "NORTH_SEA", .destroyers = 20, .battleships = 2};
    world.fleets[1] = (DbFleet){.nation_id = 4, .sea_zone = "NORTH_SEA", .destroyers = 10};
    world.fleets[2] = (DbFleet){.nation_id = 1, .sea_zone = "BALTIC", .destroyers = 3};
    world.fleets[3] = (DbFleet){.nation_id = 1, .sea_zone = "MED"};
    assert(map_player_fleet(&world, MAP_SEA_NORTH) == &world.fleets[0]);
    assert(map_player_fleet(&world, MAP_SEA_BALTIC) == &world.fleets[2]);
    assert(map_player_fleet(&world, MAP_SEA_MED) == NULL);
    assert(map_player_fleet(&world, MAP_SEA_CHANNEL) == NULL);
    assert(map_player_fleet(&world, MAP_SEA_NONE) == NULL);
    assert(map_player_fleet(NULL, MAP_SEA_NORTH) == NULL);
    world.naval_battle_count = 6;
    world.naval_battles[0] = (DbNavalBattle){.id = 9, .game_day = 3, .sea_zone = "NORTH_SEA", .nation_a = 1, .nation_b = 4};
    world.naval_battles[1] = (DbNavalBattle){.id = 2, .game_day = 6, .sea_zone = "NORTH_SEA", .nation_a = 4, .nation_b = 1};
    world.naval_battles[2] = (DbNavalBattle){.id = 99, .game_day = 8, .sea_zone = "MED", .nation_a = 3, .nation_b = 5};
    world.naval_battles[3] = (DbNavalBattle){.id = 3, .game_day = 1, .sea_zone = "BALTIC", .nation_a = 1, .nation_b = 2};
    world.naval_battles[4] = (DbNavalBattle){.id = 4, .game_day = 9, .sea_zone = "CHANNEL", .nation_a = 1, .nation_b = 4};
    world.naval_battles[5] = (DbNavalBattle){.id = 5, .game_day = 8, .sea_zone = "CHANNEL", .nation_a = 1, .nation_b = 4};
    const float scales[] = {0.85f, 1.0f, 1.75f};
    for (int i = 0; i < 3; i++) {
        Camera2D camera = {.zoom = 0.6f + i, .offset = {100, 100}};
        i18n_set_ui_scale(scales[i]);
        MapNavalMarker markers[MAP_SEA_COUNT * 2];
        int count = map_collect_naval_markers(&world, &camera, markers, MAP_SEA_COUNT * 2);
        assert(count == 4);
        int fleets = 0, battles = 0;
        for (int m = 0; m < count; m++) {
            assert(markers[m].zone != MAP_SEA_MED);
            if (markers[m].battle_id > 0) {
                battles++;
                assert(markers[m].battle_id == (markers[m].zone == MAP_SEA_NORTH ? 2 : 5));
            } else fleets++;
            Rectangle r = markers[m].bounds;
            MapNavalMarker picked;
            assert(map_pick_naval_marker(&world, &camera, (Vector2){r.x + r.width / 2, r.y + r.height / 2}, &picked));
            assert(picked.zone == markers[m].zone && picked.battle_id == markers[m].battle_id);
        }
        assert(fleets == 2 && battles == 2);
        assert(map_collect_naval_markers(&world, &camera, markers, 1) == 1);
        MapNavalMarker miss;
        assert(!map_pick_naval_marker(&world, &camera, (Vector2){-10000, -10000}, &miss));
    }
    world.fleet_movement_count = 2;
    world.fleet_movements[0] = (DbFleetMovement){.id=21,.nation_id=1,.from_zone="BALTIC",.to_zone="MED",
        .destroyers=5,.battleships=1,.elapsed_days=4,.travel_days=8};
    world.fleet_movements[1] = (DbFleetMovement){.id=22,.nation_id=4,.from_zone="NORTH_SEA",.to_zone="CHANNEL",
        .destroyers=9,.elapsed_days=1,.travel_days=2};
    assert(map_player_fleet_movement(&world,21) == &world.fleet_movements[0]);
    assert(map_player_fleet_movement(&world,22) == NULL);
    Camera2D camera = {.zoom = 1};
    MapNavalMarker markers[8];
    int total = map_collect_naval_markers(&world,&camera,markers,8);
    assert(total == 5);
    bool found_movement = false;
    for (int i=0;i<total;i++) if (markers[i].movement_id > 0) {
        assert(markers[i].movement_id == 21);
        Rectangle r=markers[i].bounds; MapNavalMarker picked;
        assert(map_pick_naval_marker(&world,&camera,(Vector2){r.x+r.width/2,r.y+r.height/2},&picked));
        assert(picked.movement_id == 21); found_movement=true;
    }
    assert(found_movement);
    world.game_day = 30;
    assert(map_collect_naval_markers(&world, &camera, markers, 8) == 3);
    world.player_nation.id = 0;
    assert(map_collect_naval_markers(&world, &camera, markers, 8) == 0);
    i18n_set_ui_scale(1);
    puts("Naval markers passed: own fleets, recent reports, visibility, expiry and picking.");
}

static void test_naval_selection(void) {
    static WorldSnapshot world;
    HudState hud={0};
    world.player_nation.id=1;
    world.naval_ship_count=5;
    world.naval_ships[0]=(DbNavalShip){.id=1,.nation_id=1,.ship_type="BATTLESHIP",.sea_zone="NORTH_SEA",.task_force_id=7};
    world.naval_ships[1]=(DbNavalShip){.id=2,.nation_id=1,.ship_type="DESTROYER",.sea_zone="NORTH_SEA",.task_force_id=7};
    world.naval_ships[2]=(DbNavalShip){.id=3,.nation_id=1,.ship_type="DESTROYER",.sea_zone="NORTH_SEA"};
    world.naval_ships[3]=(DbNavalShip){.id=4,.nation_id=4,.ship_type="DESTROYER",.sea_zone="NORTH_SEA",.task_force_id=7};
    world.naval_ships[4]=(DbNavalShip){.id=5,.nation_id=1,.ship_type="DESTROYER",.sea_zone="BALTIC"};
    world.task_force_count=1;
    world.task_forces[0]=(DbNavalTaskForce){.id=7,.nation_id=1,.ship_count=2};
    hud.selected_unit_count=2;
    navy_select_fleet(&hud,&world,MAP_SEA_NORTH,0,0,0);
    assert(hud.selected_ship_count==3 && hud.selected_unit_count==0 && hud.selected_task_force_id==0);
    assert(hud.selected_ship_ids[0]==1 && hud.selected_ship_ids[1]==2 && hud.selected_ship_ids[2]==3);
    navy_select_fleet(&hud,&world,MAP_SEA_NONE,0,7,0);
    assert(hud.selected_ship_count==2 && hud.selected_task_force_id==7 && hud.selected_fleet_zone==MAP_SEA_NORTH);
    assert(navy_panel_visible(&hud));
    hud.selected_ship_count=1;
    world.naval_ships[0].nation_id=4; // A lost/changed ship must leave the player's selection.
    navy_reconcile_selection(&hud,&world);
    assert(hud.selected_ship_count==0);
    world.fleet_movement_count=1;
    world.fleet_movements[0]=(DbFleetMovement){.id=10,.nation_id=1,.from_zone="NORTH_SEA",.to_zone="BALTIC",.travel_days=2};
    world.naval_ships[1].sea_zone[0]='\0';
    world.naval_ships[1].movement_id=10;
    navy_select_fleet(&hud,&world,MAP_SEA_NONE,0,7,0);
    assert(hud.selected_ship_count==1 && hud.selected_ship_ids[0]==2);
    assert(hud.selected_fleet_movement_id==10 && hud.selected_fleet_zone==MAP_SEA_BALTIC);
    // On arrival the IDs are retained and selection follows the same ships, not every ship in the destination.
    world.naval_ships[1].movement_id=0;
    snprintf(world.naval_ships[1].sea_zone,sizeof(world.naval_ships[1].sea_zone),"BALTIC");
    hud.selected_fleet_movement_id=0;
    navy_reconcile_selection(&hud,&world);
    assert(hud.selected_ship_count==1 && hud.selected_ship_ids[0]==2 && hud.selected_task_force_id==7);
    hud.admiral_popup=true;
    navy_clear_selection(&hud);
    assert(!navy_panel_visible(&hud) && hud.selected_ship_count==0 && !hud.admiral_popup);
    assert(!navy_view_active(&hud));
    hud.active_drawer=HUD_DRAWER_NAVY;
    assert(navy_view_active(&hud));
    hud.active_drawer=HUD_DRAWER_NONE;
    world.naval_ships[2].port_id=15;
    navy_select_fleet(&hud,&world,MAP_SEA_NORTH,0,0,15);
    assert(hud.selected_ship_count==1 && hud.selected_ship_ids[0]==3 && navy_view_active(&hud));
    hud.active_drawer=HUD_DRAWER_ARMY;
    assert(!navy_view_active(&hud));
    navy_clear_selection(&hud);
    puts("Navy selection passed: owned ships, formation selection, casualty filtering and arrival tracking.");
}

static void test_port_markers(void) {
    static WorldSnapshot world;
    world.player_nation.id=1;
    world.naval_port_count=2;
    world.naval_ports[0]=(DbNavalPort){.province_id=15,.nation_id=1,.sea_zone="NORTH_SEA",.x=488,.y=624};
    world.naval_ports[1]=(DbNavalPort){.province_id=2,.nation_id=4,.sea_zone="CHANNEL",.x=259,.y=680};
    world.naval_ship_count=2;
    world.naval_ships[0]=(DbNavalShip){.id=1,.nation_id=1,.ship_type="DESTROYER",.sea_zone="NORTH_SEA",.port_id=15,.hp=60};
    world.naval_ships[1]=(DbNavalShip){.id=2,.nation_id=4,.ship_type="DESTROYER",.sea_zone="CHANNEL",.port_id=2,.hp=100};
    Camera2D camera={.zoom=1}; MapNavalMarker markers[8],picked;
    assert(map_collect_naval_markers(&world,&camera,markers,8)==1 && markers[0].port_id==15);
    Rectangle r=markers[0].bounds;
    assert(map_pick_naval_marker(&world,&camera,(Vector2){r.x+r.width/2,r.y+r.height/2},&picked) && picked.port_id==15);
    DbFleetMovement m={.from_zone="NORTH_SEA",.to_zone="NORTH_SEA",.destination_port_id=15,
        .destination_port_x=488,.destination_port_y=624,.travel_days=1,.elapsed_days=1};
    Vector2 pos=map_fleet_movement_position(&m);
    assert(fabsf(pos.x-488)<0.001f && fabsf(pos.y-624)<0.001f);
    m.from_port_id=15; m.destination_port_id=0; m.from_port_x=488; m.from_port_y=624; m.elapsed_days=0;
    pos=map_fleet_movement_position(&m);
    assert(fabsf(pos.x-488)<0.001f && fabsf(pos.y-624)<0.001f);
    m.elapsed_days=1;
    pos=map_fleet_movement_position(&m);
    Vector2 sea=map_sea_region(MAP_SEA_NORTH)->label_position;
    assert(fabsf(pos.x-sea.x)<0.001f && fabsf(pos.y-sea.y)<0.001f);
    puts("Port markers passed: owned bases, picking, docking and departure positions.");
}

static void test_naval_routes(const MapGeometry *geo) {
    assert(naval_route_days("BALTIC","MED") == 8);
    assert(naval_route_days("MED","CHANNEL") == 4);
    assert(naval_route_days("NORTH_SEA","BALTIC") == 2);
    for (int from=0;from<4;from++) for (int to=0;to<4;to++) {
        if (from==to) continue;
        DbFleetMovement m={0};
        snprintf(m.from_zone,sizeof(m.from_zone),"%s",naval_route_zone(from));
        snprintf(m.to_zone,sizeof(m.to_zone),"%s",naval_route_zone(to));
        m.travel_days=naval_route_days(m.from_zone,m.to_zone)*50;
        for (int step=0;step<=m.travel_days;step++) {
            m.elapsed_days=step;
            Vector2 position=map_fleet_movement_position(&m);
            int land=map_pick_province(geo,position);
            if (land) fprintf(stderr,"Sea route %s -> %s crosses province %d at %.2f %.2f\n",m.from_zone,m.to_zone,land,position.x,position.y);
            assert(land==0);
        }
        for (int z=0;z<MAP_SEA_COUNT;z++) {
            const MapSeaRegion *region=map_sea_region((MapSeaZone)z);
            if (strcmp(region->code,m.to_zone)==0) {
                Vector2 end=map_fleet_movement_position(&m);
                assert(fabsf(end.x-region->label_position.x)<0.001f && fabsf(end.y-region->label_position.y)<0.001f);
            }
        }
    }
    puts("Naval routes passed: all region pairs, coastal paths, reverse routes and arrival positions.");
}

static void test_sea_regions(const MapGeometry *geo, const DbProvince *provinces, int province_count) {
    const char *codes[] = {"CHANNEL", "NORTH_SEA", "BALTIC", "MED"};
    const float zooms[] = {0.5f, 1.3f, 3.0f};
    assert(map_sea_region(MAP_SEA_NONE) == NULL);
    assert(map_sea_region(MAP_SEA_COUNT) == NULL);
    assert(map_pick_sea_region(NULL, (Vector2){225, 750}) == MAP_SEA_NONE);
    assert(map_pick_sea_region(geo, (Vector2){-500, -500}) == MAP_SEA_NONE);
    // The Black Sea has no fleet zone yet; it must not become Mediterranean.
    assert(map_pick_province(geo, (Vector2){1000, 990}) == 0);
    assert(map_pick_sea_region(geo, (Vector2){1000, 990}) == MAP_SEA_NONE);
    for (int z = 0; z < MAP_SEA_COUNT; z++) {
        const MapSeaRegion *region = map_sea_region((MapSeaZone)z);
        const MapProvinceGeo *pg = &region->geometry;
        assert(strcmp(region->code, codes[z]) == 0);
        assert(pg->tri_count == pg->vert_count - 2);
        assert(map_pick_sea_region(geo, region->label_position) == (MapSeaZone)z);
        double polygon_area = 0, triangle_area = 0;
        for (int v = 0; v < pg->vert_count; v++) {
            Vector2 a = pg->verts[v], b = pg->verts[(v + 1) % pg->vert_count];
            polygon_area += (double)a.x * b.y - (double)b.x * a.y;
        }
        for (int t = 0; t < pg->tri_count; t++) {
            Vector2 a = pg->tris[t * 3], b = pg->tris[t * 3 + 1], c = pg->tris[t * 3 + 2];
            triangle_area += fabs((double)(b.x - a.x) * (c.y - a.y) -
                                  (double)(b.y - a.y) * (c.x - a.x));
            Vector2 sample = {(a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3};
            if (map_pick_province(geo, sample) == 0) {
                assert(map_pick_sea_region(geo, sample) == (MapSeaZone)z);
            }
        }
        assert(fabs(fabs(polygon_area) - triangle_area) < 0.1);
        for (int i = 0; i < 3; i++) {
            Camera2D camera = {.zoom = zooms[i], .offset = {400, 250}, .target = {300, 500}};
            Vector2 screen = GetWorldToScreen2D(region->label_position, camera);
            Vector2 world = GetScreenToWorld2D(screen, camera);
            assert(map_pick_sea_region(geo, world) == (MapSeaZone)z);
        }
    }
    for (int i = 0; i < province_count; i++) {
        Vector2 center = {(float)provinces[i].center_x, (float)provinces[i].center_y};
        assert(map_pick_sea_region(geo, center) == MAP_SEA_NONE);
    }
    puts("Sea regions passed: four zones, triangulation, land priority and picking at different zooms.");
}

int main(void) {
    test_unit_counters();
    test_naval_markers();
    test_naval_selection();
    test_port_markers();
    const char *db_path = "build/test_map.db";
    remove(db_path);
    remove("build/test_map.db-wal");
    remove("build/test_map.db-shm");

    HoIDB *db = NULL;
    assert(db_open(&db, db_path) == 0);
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);

    DbProvince provinces[MAP_MAX_PROVINCES];
    int prov_count = 0;
    assert(db_load_provinces(db, provinces, MAP_MAX_PROVINCES, &prov_count) == 0);
    assert(prov_count == 147);

    MapGeometry geo;
    assert(map_geometry_build(&geo, provinces, prov_count) == 0);
    assert(geo.geo_count == 147);
    test_sea_regions(&geo, provinces, prov_count);
    test_naval_routes(&geo);

    int center_hits = 0;
    for (int i = 0; i < geo.geo_count; i++) {
        const MapProvinceGeo *pg = &geo.geos[i];
        assert(pg->vert_count >= 3);
        assert(pg->tri_count == pg->vert_count - 2);

        int picked = map_pick_province(&geo, (Vector2){
            (float)provinces[i].center_x,
            (float)provinces[i].center_y
        });
        if (picked == provinces[i].id) {
            center_hits++;
        }
    }
    assert(center_hits == 147);
    assert(map_pick_province(&geo, (Vector2){10.0f, 10.0f}) == 0);

    WorldSnapshot snap;
    memset(&snap, 0, sizeof(snap));
    assert(db_get_player_nation(db, &snap.player_nation) == 0);
    assert(db_load_provinces(db, snap.provinces, MAP_MAX_PROVINCES, &snap.province_count) == 0);
    assert(db_load_neighbors(db, snap.neighbors, MAP_MAX_NEIGHBORS, &snap.neighbor_count) == 0);
    assert(world_province_intel(&snap, 17) == 2);
    assert(world_province_intel(&snap, 30) == 1);
    assert(world_province_intel(&snap, 44) == 0);
    assert(world_province_intel(&snap, 4)  == 0);

    db_close(db);
    printf("Map geometry, hit-test & fog-of-war passed: %d/147 polygons OK.\n",
           center_hits);
    return 0;
}
