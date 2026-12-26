#include "db/db.h"
#include "ui/map_render.h"

#include <assert.h>
#include <stdio.h>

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

    db_close(db);
    printf("Stage 2 map geometry & hit-test passed: %d/47 polygons triangulated and picked cleanly.\n",
           center_hits);
    return 0;
}
