#include "db/db.h"
#include "ui/map_render.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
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
    assert(prov_count == 47);

    MapGeometry geo;
    assert(map_geometry_build(&geo, provinces, prov_count) == 0);
    assert(geo.geo_count == 47);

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
    assert(center_hits == 47);
    assert(map_pick_province(&geo, (Vector2){10.0f, 10.0f}) == 0);

    /* Fog of War visibility check for GER (id=1) */
    WorldSnapshot snap;
    memset(&snap, 0, sizeof(snap));
    assert(db_get_player_nation(db, &snap.player_nation) == 0);
    assert(db_load_provinces(db, snap.provinces, MAP_MAX_PROVINCES, &snap.province_count) == 0);
    assert(db_load_neighbors(db, snap.neighbors, MAP_MAX_NEIGHBORS, &snap.neighbor_count) == 0);
    assert(world_province_intel(&snap, 17) == 2); /* Brandenburg (own) -> full */
    assert(world_province_intel(&snap, 30) == 1); /* Danzig Corridor (border) -> count intel */
    assert(world_province_intel(&snap, 44) == 0); /* Moscow (deep interior) -> fogged */
    assert(world_province_intel(&snap, 4)  == 0); /* Portugal (distant) -> fogged */

    db_close(db);
    printf("Stage 2 map geometry, hit-test & fog-of-war passed: %d/47 polygons OK.\n",
           center_hits);
    return 0;
}
