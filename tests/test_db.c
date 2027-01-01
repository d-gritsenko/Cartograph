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

static void test_naval_battle_storage(void) {
    HoIDB *db = NULL;
    assert(db_open(&db, ":memory:") == 0);
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    sqlite3 *raw = db_raw_handle(db);
    // Existing campaigns gain the new table through the normal schema update.
    assert(sqlite3_exec(raw, "DROP TABLE naval_battles; DROP TABLE fleet_movements;", NULL, NULL, NULL) == SQLITE_OK);
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNavalBattle battle = {.game_day = 3, .sea_zone = "NORTH_SEA", .nation_a = 1, .nation_b = 4,
        .a_dd = 20, .a_bb = 2, .b_dd = 10, .b_bb = 1, .a_dd_lost = 1, .b_dd_lost = 2};
    assert(db_record_naval_battle(raw, &battle) == 0);
    assert(db_record_naval_battle(raw, &battle) != 0); // Same engagement cannot be recorded twice.
    DbNavalBattle out[8]; int count = 0;
    assert(db_load_naval_battles(raw, 1, 0, out, 8, &count) == 0 && count == 1);
    assert(out[0].a_dd_lost == 1 && out[0].b_dd_lost == 2);
    assert(db_load_naval_battles(raw, 4, 0, out, 8, &count) == 0 && count == 1);
    assert(db_load_naval_battles(raw, 3, 0, out, 8, &count) == 0 && count == 0);
    assert(db_load_naval_battles(raw, 1, 4, out, 8, &count) == 0 && count == 0);
    battle.game_day = 6; battle.a_dd_lost = 21;
    assert(db_record_naval_battle(raw, &battle) != 0);
    battle.a_dd_lost = 0;
    assert(db_begin(db) == 0);
    assert(db_record_naval_battle(raw, &battle) == 0);
    assert(db_rollback(db) == 0);
    assert(db_load_naval_battles(raw, 0, 0, out, 8, &count) == 0 && count == 1);
    DbFleetMovement movement = {.nation_id=1,.from_zone="BALTIC",.to_zone="MED",
        .destroyers=4,.battleships=1,.elapsed_days=3,.travel_days=8};
    int movement_id = 0;
    assert(db_add_fleet_movement(raw,&movement,&movement_id) == 0 && movement_id > 0);
    DbFleetMovement movements[8];
    assert(db_load_fleet_movements(raw,4,movements,8,&count) == 0 && count == 0);
    assert(db_save_to_file(db, "build/test_naval_save.db") == 0);
    db_close(db);
    assert(db_open(&db, "build/test_naval_save.db") == 0);
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(db_load_naval_battles(db_raw_handle(db), 1, 0, out, 8, &count) == 0 && count == 1);
    assert(out[0].game_day == 3 && out[0].a_dd == 20 && out[0].b_dd_lost == 2);
    assert(db_load_fleet_movements(db_raw_handle(db),1,movements,8,&count) == 0 && count == 1);
    assert(movements[0].id == movement_id && movements[0].elapsed_days == 3 && movements[0].travel_days == 8);
    db_close(db);
    puts("Naval reports passed: existing saves, visibility filters, rollback and save/load.");
}

int main(void) {
    test_naval_battle_storage();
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
    assert(day == 1 && strcmp(date_str, "01.01.39") == 0);

    DbNation nations[64];
    int nation_count = 0;
    assert(db_load_nations(db, nations, 64, &nation_count) == 0);
    assert(nation_count == 28);

    DbProvince provinces[256];
    int prov_count = 0;
    assert(db_load_provinces(db, provinces, 256, &prov_count) == 0);
    assert(prov_count == 147);

    DbNation ger = {0}, pol = {0}, sov = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger) == 0);
    assert(db_get_nation_by_tag(db, "POL", &pol) == 0);
    assert(db_get_nation_by_tag(db, "SOV", &sov) == 0);
    assert(ger.stability > 70.0 && ger.morale > 70.0 && ger.initial_manpower >= ger.manpower);
    assert(pol.morale > 50.0);

    DbNationEconomy ger_econ = {0};
    assert(db_get_nation_economy(db, ger.id, &ger_econ) == 0);
    assert(ger_econ.provinces_controlled == 16);
    assert(ger_econ.factories_mil == 26);
    assert(ger_econ.steel == 50);
    assert(ger_econ.raw_materials == 53);
    assert(ger_econ.fuel == 6);
    assert(ger_econ.food > 0);
    assert(ger_econ.budget_income > 0);

    DbEscalationRegion regs[8];
    int reg_count = 0;
    assert(db_load_escalation_regions(db, regs, 8, &reg_count) == 0);
    assert(reg_count == 4);
    DbNationThreat threats[64];
    int threat_count = 0;
    assert(db_load_nation_threats(db, threats, 64, &threat_count) == 0);
    assert(threat_count == 28);
    double global_esc = 0.0;
    assert(db_get_global_escalation(db, &global_esc) == 0);
    assert(global_esc >= 70.0);

    DbFrontlineEdge front[64];
    int front_count = 0;
    assert(db_load_frontline(db, ger.id, front, 64, &front_count) == 0);
    assert(front_count == 0);

    assert(sqlite3_exec(db_raw_handle(db),
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 3, 'WAR', -100), (1, 4, 'WAR', -100), (1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;",
        NULL, NULL, NULL) == SQLITE_OK);

    assert(db_load_frontline(db, ger.id, front, 64, &front_count) == 0);
    assert(front_count > 0);
    for (int i = 0; i < front_count; i++) {
        char rel[16] = {0};
        assert(db_get_diplomacy_relation(db, ger.id, front[i].enemy_nation_id, rel, sizeof(rel)) == 0);
        assert(strcmp(rel, "WAR") == 0);
    }

    assert(sqlite3_prepare_v2(db_raw_handle(db),
        "SELECT COUNT(*) FROM v_frontline_status v "
        "LEFT JOIN diplomacy d ON d.nation_a_id = MIN(v.nation_id, v.enemy_nation_id) "
        "AND d.nation_b_id = MAX(v.nation_id, v.enemy_nation_id) "
        "WHERE COALESCE(d.relation_type, 'NEUTRAL') <> 'WAR';",
        -1, &stmt, NULL) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(sqlite3_column_int(stmt, 0) == 0);
    sqlite3_finalize(stmt);

    int sov_front_count = 0;
    assert(db_load_frontline(db, sov.id, front, 64, &sov_front_count) == 0);
    assert(sov_front_count == 0);

    int encircled = -1;
    assert(db_begin(db) == 0);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 0);

    DbProvinceSupply ger_sup[256];
    int ger_sup_cnt = 0;
    assert(db_compute_nation_supply(db, ger.id, ger_sup, 256, &ger_sup_cnt) == 0);
    assert(ger_sup_cnt == 16);
    double cap_cap = 0.0, cap_far = 0.0;
    for (int i = 0; i < ger_sup_cnt; i++) {
        if (ger_sup[i].province_id == 17) {
            assert(ger_sup[i].hops == 0);
            assert(ger_sup[i].ratio == 1.0);
            cap_cap = ger_sup[i].capacity;
        } else if (ger_sup[i].province_id == 14) {
            assert(ger_sup[i].hops > 0);
            cap_far = ger_sup[i].capacity;
        }
    }
    assert(cap_cap > cap_far);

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
    assert(db_compute_nation_supply(db, ger.id, ger_sup, 256, &ger_sup_cnt) == 0);
    double r_overload = 1.0;
    for (int i = 0; i < ger_sup_cnt; i++) {
        if (ger_sup[i].province_id == 14) r_overload = ger_sup[i].ratio;
    }
    assert(r_overload < 1.0);
    assert(db_rollback(db) == 0);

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

    assert(db_begin(db) == 0);
    assert(db_set_game_day(db, 10) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "UPDATE units SET province_id = 44 WHERE province_id = 57 AND nation_id = 2;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_set_province_controller(db, 57, ger.id) == 0);
    assert(db_set_province_controller(db, 119, ger.id) == 0);
    assert(db_update_supply(db, &encircled) == 0);
    assert(db_commit(db) == 0);
    assert(encircled == 1);

    assert(db_load_units(db, units, 128, &unit_count) == 0);
    int crimea_idx = find_unit_in_province(units, unit_count, sov.id, 47);
    int moscow_idx = find_unit_in_province(units, unit_count, sov.id, 44);
    assert(crimea_idx >= 0 && units[crimea_idx].is_encircled == 1);
    assert(moscow_idx >= 0 && units[moscow_idx].is_encircled == 0);

    int supplied[256];
    int supplied_count = 0;
    assert(db_get_supplied_provinces(db, sov.id, supplied, 256, &supplied_count) == 0);
    assert(supplied_count == 34);

    assert(db_begin(db) == 0);
    assert(db_set_province_controller(db, 31, ger.id) == 0);
    assert(db_rollback(db) == 0);
    assert(count_events_of_type(db, "CAPTURE") == 3);

    assert(db_begin(db) == 0);
    assert(db_set_game_day(db, 18) == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "INSERT INTO training_queue (nation_id, template_id, deploy_province_id, alloc_inf_kit, alloc_truck, alloc_tank, req_inf_kit, req_truck, req_tank, training_progress, created_day) "
        "VALUES (6, 1, 31, 800, 0, 0, 800, 0, 0, 25.0, 10);"
        "INSERT INTO construction_queue (nation_id, province_id, target_province_id, building_type, progress, cost) "
        "VALUES (6, 31, NULL, 'MIL', 50.0, 600.0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_set_province_controller(db, 21, pol.id) == 0);
    assert(db_set_province_controller(db, 79, ger.id) == 0);
    assert(db_set_province_controller(db, 80, ger.id) == 0);
    assert(db_set_province_controller(db, 31, ger.id) == 0);
    assert(db_commit(db) == 0);

    assert(count_events_of_type(db, "CAPITULATION") == 1);

    assert(db_load_units(db, units, 128, &unit_count) == 0);
    for (int i = 0; i < unit_count; i++) {
        assert(units[i].nation_id != pol.id);
    }
    DbProductionLine pol_prod[16];
    int pol_prod_cnt = 0;
    assert(db_load_production_lines(db, pol.id, pol_prod, 16, &pol_prod_cnt) == 0);
    assert(pol_prod_cnt == 0);
    assert(sqlite3_prepare_v2(db_raw_handle(db),
        "SELECT COUNT(*) FROM training_queue WHERE nation_id = ?;", -1, &stmt, NULL) == SQLITE_OK);
    sqlite3_bind_int(stmt, 1, pol.id);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(sqlite3_column_int(stmt, 0) == 0);
    sqlite3_finalize(stmt);
    assert(sqlite3_prepare_v2(db_raw_handle(db),
        "SELECT COUNT(*) FROM construction_queue WHERE nation_id = ?;", -1, &stmt, NULL) == SQLITE_OK);
    sqlite3_bind_int(stmt, 1, pol.id);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(sqlite3_column_int(stmt, 0) == 0);
    sqlite3_finalize(stmt);
    char pol_rel[16] = {0};
    assert(db_get_diplomacy_relation(db, ger.id, pol.id, pol_rel, sizeof(pol_rel)) == 0);
    assert(strcmp(pol_rel, "WAR") == 0);
    assert(db_load_frontline(db, ger.id, front, 64, &front_count) == 0);
    for (int i = 0; i < front_count; i++) {
        assert(front[i].enemy_nation_id != pol.id);
    }
    assert(db_load_provinces(db, provinces, 256, &prov_count) == 0);
    for (int i = 0; i < prov_count; i++) {
        assert(provinces[i].controller_id != pol.id);
        if (provinces[i].id == 21 || provinces[i].id == 30 || provinces[i].id == 31 || provinces[i].id == 32) {
            assert(provinces[i].controller_id == ger.id);
        }
    }

    assert(db_set_player_nation(db, sov.id) == 0);
    DbNation cur_player = {0};
    assert(db_get_player_nation(db, &cur_player) == 0);
    assert(cur_player.id == sov.id);
    assert(db_checkpoint(db) == 0);

    DbSaveInfo info = {0};
    assert(db_peek_save_info(db_path, &info) == 0);
    assert(strcmp(info.nation_tag, "SOV") == 0);
    assert(info.game_day == 18);
    assert(strcmp(info.game_date, "18.01.39") == 0);
    assert(info.provinces_controlled == 35);

    const char *snap_path = "build/test_snapshot.db";
    remove(snap_path);
    remove("build/test_snapshot.db-wal");
    remove("build/test_snapshot.db-shm");

    HoIDB *mem = NULL;
    assert(db_open(&mem, ":memory:") == 0);
    assert(db_init_world(mem, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(db_save_to_file(mem, snap_path) == 0);
    assert(db_set_game_day(mem, 15) == 0);
    db_close(mem);

    HoIDB *reloaded = NULL;
    assert(db_open(&reloaded, ":memory:") == 0);
    assert(db_load_from_file(reloaded, snap_path) == 0);
    assert(db_init_world(reloaded, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    int rday = 0;
    assert(db_get_game_day(reloaded, &rday) == 0);
    assert(rday == 1);
    assert(db_set_game_day(reloaded, 31) == 0);
    assert(db_save_to_file(reloaded, snap_path) == 0);
    db_close(reloaded);

    assert(db_peek_save_info(snap_path, &info) == 0);
    assert(info.game_day == 31);

    sqlite3 *conn = db_raw_handle(db);
    DbCommander cmds[16];
    int cmd_count = 0;
    assert(db_load_commanders(conn, ger.id, cmds, 16, &cmd_count) == 0);
    assert(cmd_count >= 2);

    int army_id = 0;
    assert(db_create_army(conn, ger.id, "Army North", "#3B82F6", &army_id) == 0);
    assert(army_id > 0);

    DbArmy armies[16];
    int army_count = 0;
    assert(db_load_armies(conn, ger.id, armies, 16, &army_count) == 0);
    assert(army_count == 1);
    assert(strcmp(armies[0].name, "Army North") == 0);
    assert(strcmp(armies[0].color_hex, "#3B82F6") == 0);
    assert(armies[0].commander_id == 0);
    assert(armies[0].unit_count == 0);

    assert(db_assign_army_commander(conn, ger.id, army_id, cmds[0].id) == 0);
    assert(db_load_armies(conn, ger.id, armies, 16, &army_count) == 0);
    assert(armies[0].commander_id == cmds[0].id);
    assert(strcmp(armies[0].commander_name, cmds[0].name) == 0);
    assert(armies[0].attack_bonus == cmds[0].attack_bonus);
    assert(armies[0].defense_bonus == cmds[0].defense_bonus);
    assert(armies[0].speed_bonus == cmds[0].speed_bonus);

    assert(db_load_units(db, units, 128, &unit_count) == 0);
    int ger_uids[2] = {0, 0};
    int found_ger = 0;
    for (int i = 0; i < unit_count && found_ger < 2; i++) {
        if (units[i].nation_id == ger.id) {
            ger_uids[found_ger++] = units[i].id;
        }
    }
    assert(found_ger == 2);

    assert(db_assign_units_to_army(conn, ger.id, ger_uids, 2, army_id) == 0);
    assert(db_load_armies(conn, ger.id, armies, 16, &army_count) == 0);
    assert(armies[0].unit_count == 2);

    assert(db_load_units(db, units, 128, &unit_count) == 0);
    for (int i = 0; i < unit_count; i++) {
        if (units[i].id == ger_uids[0] || units[i].id == ger_uids[1]) {
            assert(units[i].army_id == army_id);
        }
    }

    assert(db_assign_units_to_army(conn, ger.id, &ger_uids[0], 1, 0) == 0);
    assert(db_load_armies(conn, ger.id, armies, 16, &army_count) == 0);
    assert(armies[0].unit_count == 1);
    assert(db_load_units(db, units, 128, &unit_count) == 0);
    for (int i = 0; i < unit_count; i++) {
        if (units[i].id == ger_uids[0]) assert(units[i].army_id == 0);
        if (units[i].id == ger_uids[1]) assert(units[i].army_id == army_id);
    }

    assert(db_assign_army_commander(conn, ger.id, army_id, 0) == 0);
    assert(db_load_armies(conn, ger.id, armies, 16, &army_count) == 0);
    assert(armies[0].commander_id == 0);
    assert(armies[0].attack_bonus == 0.0);

    assert(db_delete_army(conn, ger.id, army_id) == 0);
    assert(db_load_armies(conn, ger.id, armies, 16, &army_count) == 0);
    assert(army_count == 0);
    assert(db_load_units(db, units, 128, &unit_count) == 0);
    for (int i = 0; i < unit_count; i++) {
        if (units[i].id == ger_uids[1]) assert(units[i].army_id == 0);
    }

    DbNation swe = {0}, den = {0};
    assert(db_get_nation_by_tag(db, "SWE", &swe) == 0);
    assert(db_get_nation_by_tag(db, "DEN", &den) == 0);

    DbTradeContract tc[16];
    int tc_cnt = 0;
    assert(db_load_trade_contracts(conn, tc, 16, &tc_cnt) == 0);
    assert(tc_cnt == 0);

    assert(db_upsert_trade_contract(conn, swe.id, den.id, "RAW", 5, 1.0) == 0);
    assert(db_upsert_trade_contract(conn, swe.id, den.id, "FUEL", 3, 1.5) == 0);
    assert(db_load_trade_contracts(conn, tc, 16, &tc_cnt) == 0);
    assert(tc_cnt == 2);

    assert(db_upsert_trade_contract(conn, swe.id, den.id, "RAW", 12, 1.0) == 0);
    assert(db_load_trade_contracts(conn, tc, 16, &tc_cnt) == 0);
    assert(tc_cnt == 2);
    int found_raw = 0;
    for (int i = 0; i < tc_cnt; i++) {
        if (strcmp(tc[i].resource_type, "RAW") == 0) {
            assert(tc[i].buyer_id == swe.id && tc[i].seller_id == den.id);
            assert(tc[i].amount == 12);
            found_raw = 1;
        }
    }
    assert(found_raw == 1);

    assert(db_delete_trade_contract(conn, swe.id, den.id, "RAW") == 0);
    assert(db_load_trade_contracts(conn, tc, 16, &tc_cnt) == 0);
    assert(tc_cnt == 1);
    assert(strcmp(tc[0].resource_type, "FUEL") == 0);

    assert(db_upsert_trade_contract(conn, den.id, swe.id, "FOOD", 4, 0.8) == 0);
    assert(db_load_trade_contracts(conn, tc, 16, &tc_cnt) == 0);
    assert(tc_cnt == 2);
    assert(db_delete_trade_between(conn, swe.id, den.id) == 0);
    assert(db_load_trade_contracts(conn, tc, 16, &tc_cnt) == 0);
    assert(tc_cnt == 0);

    assert(db_get_nation_decision_active(conn, swe.id, "CIVILIAN_RATION") == 0);
    assert(db_get_nation_decision_days_left(conn, swe.id, "CIVILIAN_RATION") == 0);
    assert(db_set_nation_decision(conn, swe.id, "CIVILIAN_RATION", 1) == 0);
    assert(db_get_nation_decision_active(conn, swe.id, "CIVILIAN_RATION") == 1);
    assert(db_get_nation_decision_days_left(conn, swe.id, "CIVILIAN_RATION") == 0);
    assert(db_set_nation_decision_days(conn, swe.id, "CIVILIAN_RATION", 1, 120) == 0);
    assert(db_get_nation_decision_active(conn, swe.id, "CIVILIAN_RATION") == 1);
    assert(db_get_nation_decision_days_left(conn, swe.id, "CIVILIAN_RATION") == 120);
    assert(db_set_nation_decision_days(conn, swe.id, "CIVILIAN_RATION", 0, 0) == 0);
    assert(db_get_nation_decision_active(conn, swe.id, "CIVILIAN_RATION") == 0);
    assert(db_get_nation_decision_days_left(conn, swe.id, "CIVILIAN_RATION") == 0);

    int raw_s = -1, fuel_s = -1, food_s = -1;
    assert(db_get_nation_trade_surplus(conn, swe.id, "RAW", &raw_s) == 0);
    assert(db_get_nation_trade_surplus(conn, swe.id, "FUEL", &fuel_s) == 0);
    assert(db_get_nation_trade_surplus(conn, swe.id, "FOOD", &food_s) == 0);
    assert(raw_s > 0 && fuel_s >= 0 && food_s >= 0);
    assert(db_get_nation_trade_surplus(conn, swe.id, "STEEL", &raw_s) == -1);

    DbTradeEmbargo emb[16];
    int emb_cnt = 0;
    assert(db_load_embargoes(conn, emb, 16, &emb_cnt) == 0);
    assert(emb_cnt == 0);
    assert(db_is_embargoed(conn, swe.id, den.id) == 0);
    assert(db_is_embargoed(conn, den.id, swe.id) == 0);

    assert(db_set_embargo(conn, swe.id, den.id, 1) == 0);
    assert(db_is_embargoed(conn, swe.id, den.id) == 1);
    assert(db_is_embargoed(conn, den.id, swe.id) == 1);
    assert(db_load_embargoes(conn, emb, 16, &emb_cnt) == 0);
    assert(emb_cnt == 1);
    assert(emb[0].issuer_id == swe.id && emb[0].target_id == den.id);

    assert(db_set_embargo(conn, swe.id, den.id, 0) == 0);
    assert(db_is_embargoed(conn, swe.id, den.id) == 0);
    assert(db_load_embargoes(conn, emb, 16, &emb_cnt) == 0);
    assert(emb_cnt == 0);

    db_close(db);
    printf("DB tests passed: 147 provinces, 28 nations, WAL+FK, ACID, CTE encirclement, save/load roundtrip OK.\n");
    return 0;
}
