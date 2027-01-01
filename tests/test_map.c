#include "db/db.h"
#include "ui/map_render.h"
#include "ui/i18n.h"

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

int main(void) {
    test_unit_counters();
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
