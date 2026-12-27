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

    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);

    int day = 0;
    char date_str[32] = {0};
    assert(db_get_game_date(db, &day, date_str, sizeof(date_str)) == 0);
    assert(day == 1 && strcmp(date_str, "01.09.39") == 0);

    DbNation nations[32];
    int nation_count = 0;
    assert(db_load_nations(db, nations, 32, &nation_count) == 0);
    assert(nation_count == 23);

    DbProvince provinces[128];
    int prov_count = 0;
    assert(db_load_provinces(db, provinces, 128, &prov_count) == 0);
    assert(prov_count == 65);

    DbNation ger = {0}, pol = {0}, sov = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger) == 0);
    assert(db_get_nation_by_tag(db, "POL", &pol) == 0);
    assert(db_get_nation_by_tag(db, "SOV", &sov) == 0);
    assert(ger.stability > 70.0 && ger.morale > 70.0 && ger.initial_manpower >= ger.manpower);
    assert(pol.morale > 50.0);

    DbNationEconomy ger_econ = {0};
    assert(db_get_nation_economy(db, ger.id, &ger_econ) == 0);
    assert(ger_econ.provinces_controlled == 8);
    assert(ger_econ.factories_mil == 26);
    assert(ger_econ.steel == 50);
    assert(ger_econ.raw_materials == 53); /* steel 50 + rubber 3 */
    assert(ger_econ.fuel == 2);
    assert(ger_econ.food > 0);
    assert(ger_econ.budget_income > 0);

    DbEscalationRegion regs[8];
    int reg_count = 0;
    assert(db_load_escalation_regions(db, regs, 8, &reg_count) == 0);
    assert(reg_count == 4);
    DbNationThreat threats[32];
    int threat_count = 0;
    assert(db_load_nation_threats(db, threats, 32, &threat_count) == 0);
    assert(threat_count == 23);
    double global_esc = 0.0;
    assert(db_get_global_escalation(db, &global_esc) == 0);
    assert(global_esc >= 70.0);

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

    /* Supply hubs & railroad capacity solver check */
    DbProvinceSupply ger_sup[128];
    int ger_sup_cnt = 0;
    assert(db_compute_nation_supply(db, ger.id, ger_sup, 128, &ger_sup_cnt) == 0);
    assert(ger_sup_cnt == 8);
    double cap_cap = 0.0, cap_far = 0.0;
    for (int i = 0; i < ger_sup_cnt; i++) {
        if (ger_sup[i].province_id == 17) { /* Brandenburg (capital) */
            assert(ger_sup[i].hops == 0);
            assert(ger_sup[i].ratio == 1.0);
            cap_cap = ger_sup[i].capacity;
        } else if (ger_sup[i].province_id == 14) { /* Rhineland (further from capital) */
            assert(ger_sup[i].hops > 0);
            cap_far = ger_sup[i].capacity;
        }
    }
    assert(cap_cap > cap_far);

    /* Stacking many divisions on a low-rail province drops ratio below 1.0 */
    assert(db_begin(db) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, is_encircled) VALUES "
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0),"
        "(1, 3, 14, NULL, 0.0, 45.0, 100.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_compute_nation_supply(db, ger.id, ger_sup, 128, &ger_sup_cnt) == 0);
    double r_overload = 1.0;
    for (int i = 0; i < ger_sup_cnt; i++) {
        if (ger_sup[i].province_id == 14) r_overload = ger_sup[i].ratio;
    }
    assert(r_overload < 1.0);
    assert(db_rollback(db) == 0);

    /* Test 1: Cut-off exclave (East Prussia = 21) becomes encircled until Danzig Corridor (30) opens */
    assert(db_begin(db) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, is_encircled) "
        "VALUES (1, 1, 21, NULL, 0.0, 60.0, 100.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 1);

    DbUnit units[128];
    int unit_count = 0;
    assert(db_load_units(db, units, 128, &unit_count) == 0);
    int ep_idx = find_unit_in_province(units, unit_count, ger.id, 21);
    assert(ep_idx >= 0 && units[ep_idx].is_encircled == 1);

    /* Capture Danzig Corridor (30) -> connects Brandenburg (17) to East Prussia (21) */
    assert(db_begin(db) == 0);
    assert(db_set_game_day(db, 3) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "UPDATE units SET province_id = 31 WHERE province_id = 30 AND nation_id = 6;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_set_province_controller(db, 30, ger.id) == 0);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 0);

    assert(db_load_units(db, units, 128, &unit_count) == 0);
    ep_idx = find_unit_in_province(units, unit_count, ger.id, 21);
    assert(ep_idx >= 0 && units[ep_idx].is_encircled == 0);
    assert(count_events_of_type(db, "CAPTURE") == 1);

    /* Test 2: Crimea pocket (Donbass = 57 falls -> Crimea-Don = 47 encircled) */
    assert(db_begin(db) == 0);
    assert(db_set_game_day(db, 10) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "UPDATE units SET province_id = 44 WHERE province_id = 57 AND nation_id = 2;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_set_province_controller(db, 57, ger.id) == 0);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 1);

    assert(db_load_units(db, units, 128, &unit_count) == 0);
    int crimea_idx = find_unit_in_province(units, unit_count, sov.id, 47);
    int moscow_idx = find_unit_in_province(units, unit_count, sov.id, 44);
    assert(crimea_idx >= 0 && units[crimea_idx].is_encircled == 1);
    assert(moscow_idx >= 0 && units[moscow_idx].is_encircled == 0);

    int supplied[128];
    int supplied_count = 0;
    assert(db_get_supplied_provinces(db, sov.id, supplied, 128, &supplied_count) == 0);
    assert(supplied_count == 9);

    /* Test 3: Rollback preserves ACID consistency */
    assert(db_begin(db) == 0);
    assert(db_set_province_controller(db, 31, ger.id) == 0);
    assert(db_rollback(db) == 0);
    assert(count_events_of_type(db, "CAPTURE") == 2);

    /* Test 4: Capitulation trigger fires when POL loses capital and >= 2/3 of core provinces,
     * even if POL temporarily occupies foreign territory (East Prussia = 21). */
    assert(db_begin(db) == 0);
    assert(db_set_game_day(db, 18) == 0);
    assert(db_set_province_controller(db, 21, pol.id) == 0); /* POL occupies East Prussia */
    assert(db_set_province_controller(db, 31, ger.id) == 0); /* GER captures Warsaw -> POL capitulates! */
    assert(db_commit(db) == 0);

    assert(count_events_of_type(db, "CAPITULATION") == 1);

    /* All POL units disbanded, production cleared, war ended, East Prussia liberated back to GER,
     * and remaining core province Krakow (32) annexed by GER. */
    assert(db_load_units(db, units, 128, &unit_count) == 0);
    for (int i = 0; i < unit_count; i++) {
        assert(units[i].nation_id != pol.id);
    }
    DbProductionLine pol_prod[16];
    int pol_prod_cnt = 0;
    assert(db_load_production_lines(db, pol.id, pol_prod, 16, &pol_prod_cnt) == 0);
    assert(pol_prod_cnt == 0);
    char pol_rel[16] = {0};
    assert(db_get_diplomacy_relation(db, ger.id, pol.id, pol_rel, sizeof(pol_rel)) == 0);
    assert(strcmp(pol_rel, "NEUTRAL") == 0);
    assert(db_load_provinces(db, provinces, 128, &prov_count) == 0);
    for (int i = 0; i < prov_count; i++) {
        assert(provinces[i].owner_id != pol.id);
        assert(provinces[i].controller_id != pol.id);
        if (provinces[i].id == 21 || provinces[i].id == 30 || provinces[i].id == 31 || provinces[i].id == 32) {
            assert(provinces[i].owner_id == ger.id);
            assert(provinces[i].controller_id == ger.id);
        }
    }

    /* Test 5: Switching player nation and peeking save metadata */
    assert(db_set_player_nation(db, sov.id) == 0);
    DbNation cur_player = {0};
    assert(db_get_player_nation(db, &cur_player) == 0);
    assert(cur_player.id == sov.id);
    assert(db_checkpoint(db) == 0);

    DbSaveInfo info = {0};
    assert(db_peek_save_info(db_path, &info) == 0);
    assert(strcmp(info.nation_tag, "SOV") == 0);
    assert(info.game_day == 18);
    assert(strcmp(info.game_date, "18.09.39") == 0);
    assert(info.provinces_controlled == 10); /* 11 SOV minus Donbass (57) captured in Test 2 */

    /* Test 6: In-memory manual save/load roundtrip does not overwrite disk until saved */
    const char *snap_path = "build/test_snapshot.db";
    remove(snap_path);
    remove("build/test_snapshot.db-wal");
    remove("build/test_snapshot.db-shm");

    HoIDB *mem = NULL;
    assert(db_open(&mem, ":memory:") == 0);
    assert(db_init_world(mem, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(db_save_to_file(mem, snap_path) == 0);
    assert(db_set_game_day(mem, 15) == 0); /* unsaved change in memory */
    db_close(mem);

    HoIDB *reloaded = NULL;
    assert(db_open(&reloaded, ":memory:") == 0);
    assert(db_load_from_file(reloaded, snap_path) == 0);
    assert(db_init_world(reloaded, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    int rday = 0;
    assert(db_get_game_day(reloaded, &rday) == 0);
    assert(rday == 1); /* unsaved day 15 did NOT overwrite disk save */
    assert(db_set_game_day(reloaded, 31) == 0);
    assert(db_save_to_file(reloaded, snap_path) == 0);
    db_close(reloaded);

    assert(db_peek_save_info(snap_path, &info) == 0);
    assert(info.game_day == 31);

    db_close(db);
    printf("DB tests passed: 65 provinces, 23 nations, WAL+FK, ACID, CTE encirclement, save/load roundtrip OK.\n");
    return 0;
}
