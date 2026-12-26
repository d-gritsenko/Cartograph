#include "db/db.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static int count_events_of_type(HoIDB *db, const char *event_type) {
    DbEvent events[128];
    int count = 0;
    assert(db_load_events(db, events, 128, &count) == 0);
    int matches = 0;
    for (int i = 0; i < count; i++) {
        if (strcmp(events[i].event_type, event_type) == 0) {
            matches++;
        }
    }
    return matches;
}

static int find_unit_in_province(const DbUnit *units, int n, int nation_id, int province_id) {
    for (int i = 0; i < n; i++) {
        if (units[i].nation_id == nation_id && units[i].province_id == province_id) {
            return i;
        }
    }
    return -1;
}

int main(void) {
    const char *db_path = "build/test_world.db";
    remove(db_path);
    remove("build/test_world.db-wal");
    remove("build/test_world.db-shm");

    HoIDB *db = NULL;
    assert(db_open(&db, db_path) == 0);

    /* Verify PRAGMA foreign_keys = ON and journal_mode = WAL */
    sqlite3_stmt *stmt = NULL;
    assert(sqlite3_prepare_v2(db_raw_handle(db), "PRAGMA foreign_keys;", -1, &stmt, NULL) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(sqlite3_column_int(stmt, 0) == 1);
    sqlite3_finalize(stmt);

    assert(sqlite3_prepare_v2(db_raw_handle(db), "PRAGMA journal_mode;", -1, &stmt, NULL) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    const unsigned char *jm = sqlite3_column_text(stmt, 0);
    assert(jm != NULL && strcmp((const char *)jm, "wal") == 0);
    sqlite3_finalize(stmt);

    /* Initialize schema & seed Europe 1939 */
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);

    DbNation nations[32];
    int nation_count = 0;
    assert(db_load_nations(db, nations, 32, &nation_count) == 0);
    assert(nation_count == 23);

    DbProvince provinces[64];
    int prov_count = 0;
    assert(db_load_provinces(db, provinces, 64, &prov_count) == 0);
    assert(prov_count == 56);

    DbNation ger = {0}, pol = {0}, sov = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger) == 0);
    assert(db_get_nation_by_tag(db, "POL", &pol) == 0);
    assert(db_get_nation_by_tag(db, "SOV", &sov) == 0);

    /* Verify v_nation_economy & v_frontline_status */
    DbNationEconomy ger_econ = {0};
    assert(db_get_nation_economy(db, ger.id, &ger_econ) == 0);
    assert(ger_econ.provinces_controlled == 8);
    assert(ger_econ.factories_mil == 26);
    assert(ger_econ.steel == 50);

    DbFrontlineEdge front[64];
    int front_count = 0;
    assert(db_load_frontline(db, ger.id, front, 64, &front_count) == 0);
    assert(front_count > 0);

    /* Day 1: all initial units have a land supply path to their capital */
    int encircled = -1;
    assert(db_begin(db) == 0);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 0);

    /* Test 1: Cut-off exclave (East Prussia = 23) becomes encircled until corridor opens */
    assert(db_begin(db) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, is_encircled) "
        "VALUES (1, 1, 23, NULL, 0.0, 60.0, 100.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 1);

    DbUnit units[128];
    int unit_count = 0;
    assert(db_load_units(db, units, 128, &unit_count) == 0);
    int ep_idx = find_unit_in_province(units, unit_count, ger.id, 23);
    assert(ep_idx >= 0 && units[ep_idx].is_encircled == 1);

    /* Capture Danzig Corridor (37) -> retreats POL garrison to Warsaw (38) and connects Berlin (21) to East Prussia (23) */
    assert(db_begin(db) == 0);
    assert(db_set_game_day(db, 3) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "UPDATE units SET province_id = 38 WHERE province_id = 37 AND nation_id = 6;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_set_province_controller(db, 37, ger.id) == 0);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 0);

    assert(db_load_units(db, units, 128, &unit_count) == 0);
    ep_idx = find_unit_in_province(units, unit_count, ger.id, 23);
    assert(ep_idx >= 0 && units[ep_idx].is_encircled == 0);
    assert(count_events_of_type(db, "CAPTURE") == 1);

    /* Test 2: Crimea pocket (Eastern Ukraine = 55 falls -> Crimea-Don = 56 encircled) */
    assert(db_begin(db) == 0);
    assert(db_set_game_day(db, 10) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "UPDATE units SET province_id = 53 WHERE province_id = 55 AND nation_id = 2;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_set_province_controller(db, 55, ger.id) == 0);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 1);

    assert(db_load_units(db, units, 128, &unit_count) == 0);
    int crimea_idx = find_unit_in_province(units, unit_count, sov.id, 56);
    int moscow_idx = find_unit_in_province(units, unit_count, sov.id, 53);
    assert(crimea_idx >= 0 && units[crimea_idx].is_encircled == 1);
    assert(moscow_idx >= 0 && units[moscow_idx].is_encircled == 0);

    int supplied[64];
    int supplied_count = 0;
    assert(db_get_supplied_provinces(db, sov.id, supplied, 64, &supplied_count) == 0);
    assert(supplied_count == 4); /* Leningrad, Belarus, Moscow, Western Ukraine */

    /* Test 3: Rollback preserves ACID consistency */
    assert(db_begin(db) == 0);
    assert(db_set_province_controller(db, 38, ger.id) == 0);
    assert(db_rollback(db) == 0);
    assert(count_events_of_type(db, "CAPTURE") == 2); /* only Danzig + E.Ukraine */

    /* Test 4: Capitulation trigger fires when POL loses capital and all provinces */
    assert(db_begin(db) == 0);
    assert(db_set_game_day(db, 18) == 0);
    assert(db_set_province_controller(db, 38, ger.id) == 0); /* Warsaw */
    assert(db_set_province_controller(db, 39, ger.id) == 0); /* Krakow */
    assert(db_set_province_controller(db, 40, ger.id) == 0); /* Eastern Poland */
    assert(db_commit(db) == 0);

    assert(count_events_of_type(db, "CAPITULATION") == 1);

    db_close(db);
    printf("Stage 1 DB tests passed: 56 provinces, 23 nations, WAL+FK, ACID, CTE encirclement, views & triggers OK.\n");
    return 0;
}
