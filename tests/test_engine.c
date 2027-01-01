#include "db/db.h"
#include "engine/engine.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_naval_battle_reporting(void) {
    HoIDB *db = NULL;
    assert(db_open(&db, ":memory:") == 0);
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    sqlite3 *raw = db_raw_handle(db);
    assert(sqlite3_exec(raw,
        "DELETE FROM nation_fleets; DELETE FROM ship_production; DELETE FROM diplomacy;"
        "INSERT INTO diplomacy(nation_a_id,nation_b_id,relation_type,opinion) VALUES(1,4,'WAR',-100);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(db_set_fleet_counts(raw, 1, "NORTH_SEA", 20, 2) == 0);
    assert(db_set_fleet_counts(raw, 4, "NORTH_SEA", 20, 2) == 0);
    assert(db_set_game_day(db, 1) == 0);
    assert(engine_step_day(db) == 0); // Day 2: no naval combat tick.
    DbNavalBattle battles[8]; int count = 0;
    assert(db_load_naval_battles(raw, 1, 0, battles, 8, &count) == 0 && count == 0);
    assert(sqlite3_exec(raw, "CREATE TRIGGER reject_naval_report BEFORE INSERT ON naval_battles "
        "BEGIN SELECT RAISE(ABORT,'test report failure'); END;", NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(db) != 0);
    int day = 0; assert(db_get_game_day(db, &day) == 0 && day == 2);
    assert(sqlite3_exec(raw, "DROP TRIGGER reject_naval_report;", NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(db) == 0);
    assert(db_load_naval_battles(raw, 1, 0, battles, 8, &count) == 0 && count == 1);
    const DbNavalBattle *battle = &battles[0];
    assert(battle->game_day == 3 && strcmp(battle->sea_zone, "NORTH_SEA") == 0);
    assert(battle->nation_a == 1 && battle->nation_b == 4);
    assert(battle->a_dd == 20 && battle->a_bb == 2 && battle->b_dd == 20 && battle->b_bb == 2);
    assert(battle->a_dd_lost + battle->b_dd_lost > 0);
    DbFleet fleets[4]; int fleet_count = 0;
    assert(db_load_fleets(raw, 0, fleets, 4, &fleet_count) == 0 && fleet_count == 2);
    assert(fleets[0].destroyers == battle->a_dd - battle->a_dd_lost);
    assert(fleets[0].battleships == battle->a_bb - battle->a_bb_lost);
    assert(fleets[1].destroyers == battle->b_dd - battle->b_dd_lost);
    assert(fleets[1].battleships == battle->b_bb - battle->b_bb_lost);
    db_close(db);
    puts("Naval combat reports passed: actual losses, three-day ticks and atomic rollback.");
}

static void assert_fleet_counts(sqlite3 *raw, int nation, const char *zone, int dd, int bb) {
    DbFleet fleets[16]; int count = 0;
    assert(db_load_fleets(raw, nation, fleets, 16, &count) == 0);
    for (int i = 0; i < count; i++) {
        if (strcmp(fleets[i].sea_zone, zone) == 0) {
            assert(fleets[i].destroyers == dd && fleets[i].battleships == bb);
            return;
        }
    }
    assert(0 && "Expected fleet entry missing");
}

static void step_fleet_orders(HoIDB *db) {
    assert(db_begin(db) == 0);
    assert(db_step_fleet_movements(db_raw_handle(db)) == 0);
    assert(db_commit(db) == 0);
}

static void test_fleet_transfers(void) {
    HoIDB *db = NULL;
    assert(db_open(&db, ":memory:") == 0);
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    sqlite3 *raw = db_raw_handle(db);
    assert(sqlite3_exec(raw, "DELETE FROM nation_fleets; DELETE FROM ship_production; DELETE FROM diplomacy;", NULL, NULL, NULL) == SQLITE_OK);
    assert(db_set_fleet_counts(raw, 1, "NORTH_SEA", 8, 2) == 0);
    assert(db_set_fleet_counts(raw, 1, "BALTIC", 3, 1) == 0);
    assert(db_set_fleet_counts(raw, 4, "NORTH_SEA", 9, 4) == 0);
    char msg[256]; int movement_id = 0;
    assert(engine_order_fleet_move(db,1,"NORTH_SEA","BALTIC",3,1,&movement_id,msg,sizeof(msg)) == 0 && movement_id > 0);
    assert_fleet_counts(raw,1,"NORTH_SEA",5,1);
    assert_fleet_counts(raw,1,"BALTIC",3,1); // Not teleported to the destination.
    DbFleetMovement moves[16]; int count = 0;
    assert(db_load_fleet_movements(raw,1,moves,16,&count) == 0 && count == 1);
    assert(moves[0].elapsed_days == 0 && moves[0].travel_days == 2);
    assert(engine_step_day(db) == 0);
    assert(db_load_fleet_movements(raw,1,moves,16,&count) == 0 && count == 1 && moves[0].elapsed_days == 1);
    assert_fleet_counts(raw,1,"BALTIC",3,1);
    assert(engine_step_day(db) == 0);
    assert_fleet_counts(raw,1,"BALTIC",6,2);
    assert(db_load_fleet_movements(raw,1,moves,16,&count) == 0 && count == 0);
    assert_fleet_counts(raw,4,"NORTH_SEA",9,4);
    assert(engine_transfer_fleet(db,1,"NORTH_SEA","NORTH_SEA",1,0,msg,sizeof(msg)) != 0);
    assert(engine_transfer_fleet(db,1,"NORTH_SEA","BALTIC",-1,1,msg,sizeof(msg)) != 0);
    assert(engine_transfer_fleet(db,1,"NORTH_SEA","INVALID",1,0,msg,sizeof(msg)) != 0);
    assert(sqlite3_exec(raw,"CREATE TRIGGER reject_fleet_order BEFORE INSERT ON fleet_movements "
        "BEGIN SELECT RAISE(ABORT,'test order failure'); END;",NULL,NULL,NULL) == SQLITE_OK);
    assert(engine_transfer_fleet(db,1,"NORTH_SEA","BALTIC",5,1,msg,sizeof(msg)) != 0);
    assert_fleet_counts(raw,1,"NORTH_SEA",5,1);
    assert(sqlite3_exec(raw,"DROP TRIGGER reject_fleet_order;",NULL,NULL,NULL) == SQLITE_OK);
    assert(engine_transfer_fleet(db,1,"NORTH_SEA","BALTIC",999,999,msg,sizeof(msg)) == 0);
    assert_fleet_counts(raw,1,"NORTH_SEA",0,0);
    assert_fleet_counts(raw,1,"BALTIC",6,2);
    assert(engine_transfer_fleet(db,1,"NORTH_SEA","BALTIC",1,0,msg,sizeof(msg)) != 0);
    step_fleet_orders(db);
    assert(sqlite3_exec(raw,"CREATE TRIGGER reject_fleet_arrival BEFORE UPDATE ON nation_fleets "
        "WHEN NEW.nation_id=1 AND NEW.sea_zone='BALTIC' "
        "BEGIN SELECT RAISE(ABORT,'test arrival failure'); END;",NULL,NULL,NULL) == SQLITE_OK);
    assert(db_begin(db) == 0);
    assert(db_step_fleet_movements(raw) != 0);
    assert(db_rollback(db) == 0);
    assert_fleet_counts(raw,1,"BALTIC",6,2);
    assert(db_load_fleet_movements(raw,1,moves,16,&count) == 0 && count == 1 && moves[0].elapsed_days == 1);
    assert(sqlite3_exec(raw,"DROP TRIGGER reject_fleet_arrival;",NULL,NULL,NULL) == SQLITE_OK);
    step_fleet_orders(db);
    assert_fleet_counts(raw,1,"BALTIC",11,3);
    assert(engine_transfer_fleet(db,1,"BALTIC","MED",11,3,msg,sizeof(msg)) == 0);
    assert(db_load_fleet_movements(raw,1,moves,16,&count) == 0 && count == 1 && moves[0].travel_days == 8);
    for (int day = 0; day < 3; day++) step_fleet_orders(db);
    assert(db_save_to_file(db,"build/test_fleet_travel_save.db") == 0);
    db_close(db);
    assert(db_open(&db,"build/test_fleet_travel_save.db") == 0);
    assert(db_init_world(db,"sql/schema.sql","sql/seed_europe.sql") == 0);
    raw = db_raw_handle(db);
    assert(db_load_fleet_movements(raw,1,moves,16,&count) == 0 && count == 1 && moves[0].elapsed_days == 3);
    for (int day = 0; day < 4; day++) step_fleet_orders(db);
    assert(db_load_fleet_movements(raw,1,moves,16,&count) == 0 && count == 1);
    step_fleet_orders(db);
    assert_fleet_counts(raw,1,"MED",11,3);
    assert_fleet_counts(raw,4,"NORTH_SEA",9,4);
    assert(db_load_fleet_movements(raw,1,moves,16,&count) == 0 && count == 0);
    db_close(db);
    puts("Fleet movement passed: daily progress, multi-region routes, arrival merging, save/load and atomic rollback.");
}

int main(void) {
    test_naval_battle_reporting();
    test_fleet_transfers();
    const char *db_path = "build/test_engine.db";
    remove(db_path);
    remove("build/test_engine.db-wal");
    remove("build/test_engine.db-shm");

    HoIDB *db = NULL;
    assert(db_open(&db, db_path) == 0);
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(sqlite3_exec(db_raw_handle(db),
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 3, 'WAR', -100), (1, 4, 'WAR', -100), (1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;",
        NULL, NULL, NULL) == SQLITE_OK);

    DbNation ger = {0}, ita = {0}, swe = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger) == 0);
    assert(db_get_nation_by_tag(db, "ITA", &ita) == 0);
    assert(db_get_nation_by_tag(db, "SWE", &swe) == 0);

    
    char msg[96] = {0};
    assert(engine_set_diplomacy(db, ger.id, ita.id, "ALLIANCE", msg, sizeof(msg)) == 0);
    char rel[16] = {0};
    assert(db_get_diplomacy_relation(db, ger.id, ita.id, rel, sizeof(rel)) == 0);
    assert(strcmp(rel, "ALLIANCE") == 0);

    
    DbUnit units[256];
    int unit_count = 0;
    assert(db_load_units(db, units, 256, &unit_count) == 0);
    int silesia_ids[16];
    int silesia_cnt = 0;
    for (int i = 0; i < unit_count; i++) {
        if (units[i].nation_id == ger.id && units[i].province_id == 18) {
            silesia_ids[silesia_cnt++] = units[i].id;
        }
    }
    assert(silesia_cnt == 5);
    assert(engine_issue_move_order(db, ger.id, silesia_ids, silesia_cnt, 27, msg, sizeof(msg)) != 0);

    
    DbProductionLine lines[16];
    int lcount = 0;
    assert(db_load_production_lines(db, ger.id, lines, 16, &lcount) == 0);
    assert(lcount == 2);
    assert(engine_adjust_production(db, ger.id, lines[0].id, 1, msg, sizeof(msg)) == 0);
    assert(engine_add_production_line(db, ger.id, 4, msg, sizeof(msg)) == 0);
    assert(db_load_production_lines(db, ger.id, lines, 16, &lcount) == 0);
    assert(lcount == 3);
    assert(engine_remove_production_line(db, ger.id, lines[2].id, msg, sizeof(msg)) == 0);

    
    DbEquipmentStock eq_before = {0}, eq_after = {0};
    assert(db_get_equipment_stock(db, ger.id, &eq_before) == 0);
    DbEquipProduction ep[8];
    int ep_cnt = 0;
    assert(db_load_equip_production(db, ger.id, ep, 8, &ep_cnt) == 0);
    assert(ep_cnt == 3);
    assert(engine_adjust_equip_production(db, ger.id, "INF_KIT", 1, msg, sizeof(msg)) == 0);

    DbUnitTemplate tpls[16];
    int tcount = 0;
    assert(db_load_unit_templates(db, tpls, 16, &tcount) == 0);
    assert(tcount == 5);
    
    assert(tpls[0].hard_attack < tpls[2].hard_attack * 0.3);
    assert(tpls[0].hard_defense < tpls[2].hard_defense * 0.4);
    double old_hard = tpls[0].hard_attack;
    double old_speed = tpls[0].speed;
    assert(engine_adjust_template_equip(db, tpls[0].id, "TANK", 1, msg, sizeof(msg)) == 0);
    assert(db_load_unit_templates(db, tpls, 16, &tcount) == 0);
    assert(tpls[0].hard_attack > old_hard);
    assert(tpls[0].speed > old_speed);
    double tank_speed = tpls[0].speed;
    assert(engine_adjust_template_equip(db, tpls[0].id, "TRUCK", 1, msg, sizeof(msg)) == 0);
    assert(db_load_unit_templates(db, tpls, 16, &tcount) == 0);
    assert(tpls[0].speed > tank_speed);
    assert(engine_adjust_template_equip(db, tpls[0].id, "TRUCK", -1, msg, sizeof(msg)) == 0);
    
    assert(engine_adjust_template_equip(db, tpls[0].id, "TANK", -1, msg, sizeof(msg)) == 0);

    assert(engine_adjust_template_equip(db, tpls[0].id, "TANK", -100, msg, sizeof(msg)) == 0);
    assert(engine_adjust_template_equip(db, tpls[0].id, "TRUCK", -100, msg, sizeof(msg)) == 0);
    assert(engine_adjust_template_equip(db, tpls[0].id, "INF_KIT", -100, msg, sizeof(msg)) == 0);
    assert(db_load_unit_templates(db, tpls, 16, &tcount) == 0);
    assert(tpls[0].req_tank == 0);
    assert(tpls[0].req_truck == 0);
    assert(tpls[0].req_inf_kit == 200);
    assert(tpls[0].prod_cost > 0.0);
    assert(engine_adjust_template_equip(db, tpls[0].id, "INF_KIT", 4, msg, sizeof(msg)) == 0);

    
    DbNation ger_before = {0}, ger_after = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger_before) == 0);
    assert(engine_queue_training(db, ger.id, 1, 17, msg, sizeof(msg)) == 0);
    assert(db_get_nation_by_tag(db, "GER", &ger_after) == 0);
    
    assert(ger_after.political_power == ger_before.political_power);
    assert(ger_after.manpower == ger_before.manpower - 10000);

    DbTrainingItem tq[64];
    int tq_cnt = 0;
    assert(db_load_training_queue(db, ger.id, tq, 64, &tq_cnt) == 0);
    assert(tq_cnt == 1);
    assert(tq[0].alloc_inf_kit == tq[0].req_inf_kit);

    
    int dep_pid = 0, dep_uid = 0;
    assert(engine_deploy_training(db, ger.id, tq[0].id, 17, &dep_pid, &dep_uid, msg, sizeof(msg)) != 0);

    
    for (int k = 0; k < 6; k++) {
        assert(engine_queue_training(db, ger.id, 3, 17, msg, sizeof(msg)) == 0);
    }
    assert(db_load_training_queue(db, ger.id, tq, 64, &tq_cnt) == 0);
    assert(tq_cnt == 7);
    assert(tq[6].alloc_tank < tq[6].req_tank); 

    
    int mp_before_cancel = 0;
    assert(db_get_nation_by_tag(db, "GER", &ger_after) == 0);
    mp_before_cancel = ger_after.manpower;
    assert(engine_cancel_training(db, ger.id, tq[6].id, msg, sizeof(msg)) == 0);
    assert(db_get_nation_by_tag(db, "GER", &ger_after) == 0);
    assert(ger_after.manpower == mp_before_cancel + 10000);
    assert(db_load_training_queue(db, ger.id, tq, 64, &tq_cnt) == 0);
    assert(tq_cnt == 6);

    
    int prev_units = unit_count;

    
    assert(engine_issue_move_order(db, ger.id, silesia_ids, silesia_cnt, 32, msg, sizeof(msg)) == 0);
    for (int d = 0; d < 10; d++) {
        assert(engine_step_day(db) == 0);
    }
    
    assert(db_load_training_queue(db, ger.id, tq, 64, &tq_cnt) == 0);
    assert(tq[0].training_progress > 4.99 && tq[0].training_progress < 5.01);
    assert(engine_deploy_training(db, ger.id, tq[0].id, 17, &dep_pid, &dep_uid, msg, sizeof(msg)) != 0);

    
    assert(db_get_equipment_stock(db, ger.id, &eq_after) == 0);
    assert(eq_after.inf_kit >= 0.0 && eq_after.trucks >= 0.0 && eq_after.tanks >= 0.0);
    (void)eq_before;

    int day = 0;
    char date_str[32] = {0};
    assert(db_get_game_date(db, &day, date_str, sizeof(date_str)) == 0);
    assert(day == 11);
    assert(strcmp(date_str, "11.01.39") == 0);

    DbProvince provs[256];
    int pcount = 0;
    assert(db_load_provinces(db, provs, 256, &pcount) == 0);
    int krakow_ctrl = 0;
    for (int i = 0; i < pcount; i++) {
        if (provs[i].id == 32) {
            krakow_ctrl = provs[i].controller_id;
            break;
        }
    }
    assert(krakow_ctrl == ger.id);

    assert(sqlite3_exec(db_raw_handle(db),
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 14, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 14, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 14, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);

    for (int d = 0; d < 10; d++) {
        assert(engine_step_day(db) == 0);
    }
    assert(db_load_training_queue(db, ger.id, tq, 64, &tq_cnt) == 0);
    assert(tq[0].training_progress > 9.99 && tq[0].training_progress < 10.01);
    assert(sqlite3_exec(db_raw_handle(db),
        "UPDATE training_queue SET training_progress = 20.0;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_deploy_training(db, ger.id, tq[0].id, 17, &dep_pid, &dep_uid, msg, sizeof(msg)) == 0);
    assert(dep_pid == 17);
    assert(dep_uid > 0);

    assert(db_load_units(db, units, 256, &unit_count) == 0);
    bool found_new_unit = false;
    for (int i = 0; i < unit_count; i++) {
        if (units[i].id == dep_uid && units[i].province_id == 17) {
            found_new_unit = true;
            break;
        }
    }
    assert(found_new_unit);
    assert(unit_count >= prev_units);

    assert(db_get_game_date(db, &day, date_str, sizeof(date_str)) == 0);
    assert(day == 21);
    assert(strcmp(date_str, "21.01.39") == 0);

    DbNation ger_c0 = {0}, ger_c1 = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger_c0) == 0);
    int mil_before = 0;
    assert(db_load_provinces(db, provs, 256, &pcount) == 0);
    for (int i = 0; i < pcount; i++) if (provs[i].id == 17) mil_before = provs[i].factories_mil;

    assert(db_set_nation_tech(db_raw_handle(db), ger.id, "INDUSTRY_SLOTS", 3, 0.0) == 0);
    assert(engine_build_factory(db, ger.id, 17, true, msg, sizeof(msg)) == 0);
    assert(db_get_nation_by_tag(db, "GER", &ger_c1) == 0);
    assert(ger_c1.political_power == ger_c0.political_power); 

    DbConstructionItem cq[16];
    int cq_cnt = 0;
    assert(db_load_construction_queue(db, ger.id, cq, 16, &cq_cnt) == 0);
    assert(cq_cnt == 1);
    assert(cq[0].assigned_civ == 10); 

    
    assert(engine_queue_construction(db, ger.id, 17, "CIV", msg, sizeof(msg)) == 0);
    assert(db_load_construction_queue(db, ger.id, cq, 16, &cq_cnt) == 0);
    assert(cq_cnt == 2);
    assert(engine_cancel_construction(db, ger.id, cq[1].id, msg, sizeof(msg)) == 0);

    
    assert(engine_queue_construction(db, ger.id, 17, "INFRA", msg, sizeof(msg)) != 0);

    
    int bav_infra_before = 0;
    for (int i = 0; i < pcount; i++) if (provs[i].id == 16) bav_infra_before = provs[i].infrastructure;
    assert(bav_infra_before == 4);
    assert(engine_queue_construction(db, ger.id, 16, "INFRA", msg, sizeof(msg)) == 0);

    
    for (int d = 0; d < 100; d++) {
        assert(engine_step_day(db) == 0);
    }
    assert(db_load_construction_queue(db, ger.id, cq, 16, &cq_cnt) == 0);
    assert(cq_cnt == 0);
    assert(db_load_provinces(db, provs, 256, &pcount) == 0);
    int mil_after = 0, bav_infra_after = 0;
    for (int i = 0; i < pcount; i++) {
        if (provs[i].id == 17) mil_after = provs[i].factories_mil;
        if (provs[i].id == 16) bav_infra_after = provs[i].infrastructure;
    }
    assert(mil_after == mil_before + 1);
    assert(bav_infra_after == 5);

    
    DbNeighbor nbrs_b[1024];
    int nb_cnt = 0;
    assert(db_load_neighbors(db, nbrs_b, 1024, &nb_cnt) == 0);
    int rail_before = -1;
    for (int i = 0; i < nb_cnt; i++) {
        if ((nbrs_b[i].province_a_id == 16 && nbrs_b[i].province_b_id == 20) ||
            (nbrs_b[i].province_a_id == 20 && nbrs_b[i].province_b_id == 16)) {
            rail_before = nbrs_b[i].rail_level;
            break;
        }
    }
    assert(rail_before >= 1 && rail_before < 5);

    DbNation ger_r0 = {0}, ger_r1 = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger_r0) == 0);
    assert(engine_queue_rail_construction(db, ger.id, 16, 20, msg, sizeof(msg)) == 0);
    assert(engine_queue_construction(db, ger.id, 20, "HUB", msg, sizeof(msg)) == 0);
    assert(db_get_nation_by_tag(db, "GER", &ger_r1) == 0);
    assert(ger_r1.political_power == ger_r0.political_power);

    
    assert(engine_queue_construction(db, ger.id, 20, "HUB", msg, sizeof(msg)) != 0);

    for (int d = 0; d < 190; d++) {
        assert(engine_step_day(db) == 0);
    }
    assert(db_load_construction_queue(db, ger.id, cq, 16, &cq_cnt) == 0);
    assert(cq_cnt == 0);

    assert(db_load_neighbors(db, nbrs_b, 1024, &nb_cnt) == 0);
    int rail_after = -1;
    for (int i = 0; i < nb_cnt; i++) {
        if ((nbrs_b[i].province_a_id == 16 && nbrs_b[i].province_b_id == 20) ||
            (nbrs_b[i].province_a_id == 20 && nbrs_b[i].province_b_id == 16)) {
            rail_after = nbrs_b[i].rail_level;
            break;
        }
    }
    assert(rail_after == rail_before + 1);

    assert(db_load_provinces(db, provs, 256, &pcount) == 0);
    int aus_hub = 0;
    for (int i = 0; i < pcount; i++) if (provs[i].id == 20) aus_hub = provs[i].has_supply_hub;
    assert(aus_hub == 1);

    
    DbWarParticipant side_a[16], side_b[16];
    int ca = 0, cb = 0;
    bool at_war = false;
    assert(db_load_war_summary(db, ger.id, side_a, 16, &ca, side_b, 16, &cb, &at_war) == 0);
    assert(at_war == true);
    assert(ca >= 1); 
    assert(cb >= 2);
    assert(side_a[0].nation_id == ger.id);
    assert(side_a[0].divisions > 0);
    assert(side_a[0].total_factories > 0);
    assert(side_a[0].manpower_lost > 0);
    assert(side_a[0].inf_kit_lost == side_a[0].manpower_lost);

    int swe_ca = 0, swe_cb = 0;
    bool swe_war = true;
    assert(db_load_war_summary(db, swe.id, side_a, 16, &swe_ca, side_b, 16, &swe_cb, &swe_war) == 0);
    assert(swe_war == false);
    assert(swe_ca == 0 && swe_cb == 0);

    
    HoIDB *enc_db = NULL;
    assert(db_open(&enc_db, ":memory:") == 0);
    assert(db_init_world(enc_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(sqlite3_exec(db_raw_handle(enc_db),
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) "
        "VALUES (1, 1, 21, NULL, 0.0, 40.0, 10.0, 0.8, 1);",
        NULL, NULL, NULL) == SQLITE_OK);
    int enc_uid = (int)sqlite3_last_insert_rowid(db_raw_handle(enc_db));
    for (int d = 0; d < 8; d++) {
        assert(engine_step_day(enc_db) == 0);
    }
    DbUnit eunits[512];
    int ecnt = 0;
    assert(db_load_units(enc_db, eunits, 512, &ecnt) == 0);
    bool enc_alive = false;
    for (int i = 0; i < ecnt; i++) {
        if (eunits[i].id == enc_uid) enc_alive = true;
    }
    assert(!enc_alive); 
    DbNation enc_ger = {0};
    assert(db_get_nation_by_tag(enc_db, "GER", &enc_ger) == 0);
    assert(enc_ger.morale < 77.0); 
    db_close(enc_db);

    
    HoIDB *mor_db = NULL;
    assert(db_open(&mor_db, ":memory:") == 0);
    assert(db_init_world(mor_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation swe0 = {0}, swe1 = {0}, den0 = {0}, den1 = {0};
    assert(db_get_nation_by_tag(mor_db, "SWE", &swe0) == 0);
    assert(db_get_nation_by_tag(mor_db, "DEN", &den0) == 0);
    
    assert(sqlite3_exec(db_raw_handle(mor_db),
        "UPDATE nations SET rally_bonus_applied = 0 WHERE tag = 'DEN';"
        "UPDATE nations SET political_power = 100.0 WHERE tag = 'SWE';",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_set_diplomacy(mor_db, swe0.id, den0.id, "WAR", msg, sizeof(msg)) == 0);
    assert(db_get_nation_by_tag(mor_db, "DEN", &den1) == 0);
    assert(den1.resolve_base == den0.resolve_base + 5.0);
    assert(engine_request_white_peace(mor_db, swe0.id, den0.id, msg, sizeof(msg)) != 0);
    assert(db_set_game_day(mor_db, 400) == 0);
    assert(sqlite3_exec(db_raw_handle(mor_db),
        "UPDATE nations SET morale = 35.0, stability = 35.0 WHERE tag = 'DEN';",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_request_white_peace(mor_db, swe0.id, den0.id, msg, sizeof(msg)) == 0);

    assert(engine_is_major_nation(mor_db, ger.id) == true);
    DbNation hol_t = {0};
    assert(db_get_nation_by_tag(mor_db, "HOL", &hol_t) == 0);
    assert(engine_is_major_nation(mor_db, hol_t.id) == false);

    assert(db_upsert_peace_conference(db_raw_handle(mor_db), swe0.id, den0.id, 100.0) == 0);
    DbPeaceConference pcs[4];
    int pc_cnt = 0;
    assert(db_load_peace_conferences(db_raw_handle(mor_db), swe0.id, pcs, 4, &pc_cnt) == 0);
    assert(pc_cnt == 1);
    assert(pcs[0].round == 1);
    assert(engine_peace_next_round(mor_db, pcs[0].id, msg, sizeof(msg)) == 0);
    assert(db_load_peace_conferences(db_raw_handle(mor_db), swe0.id, pcs, 4, &pc_cnt) == 0);
    assert(pcs[0].round == 2);
    assert(engine_peace_reparations(mor_db, pcs[0].id, msg, sizeof(msg)) == 0);
    assert(engine_peace_puppet(mor_db, pcs[0].id, msg, sizeof(msg)) == 0);
    DbNation den_p = {0};
    assert(db_get_nation_by_tag(mor_db, "DEN", &den_p) == 0);
    assert(den_p.puppet_master_id == swe0.id);

    assert(sqlite3_exec(db_raw_handle(mor_db),
        "UPDATE nation_resources SET food_stock = 0.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
        "UPDATE nations SET food_deficit_days = 0 WHERE tag = 'SWE';"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, is_encircled) VALUES "
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0),"
        "((SELECT id FROM nations WHERE tag='SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);

    for (int d = 0; d < 5; d++) {
        assert(engine_step_day(mor_db) == 0);
    }
    assert(db_get_nation_by_tag(mor_db, "SWE", &swe1) == 0);
    assert(swe1.food_deficit_days == 5);
    assert(swe1.morale < swe0.morale - 1.5); 
    assert(swe1.stability < swe0.stability);
    assert(sqlite3_exec(db_raw_handle(mor_db),
        "DELETE FROM units WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
        "UPDATE nation_resources SET food_stock = 100.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');",
        NULL, NULL, NULL) == SQLITE_OK);
    DbNation swe2 = {0};
    for (int d = 0; d < 3; d++) {
        assert(engine_step_day(mor_db) == 0);
    }
    assert(db_get_nation_by_tag(mor_db, "SWE", &swe2) == 0);
    assert(swe2.food_deficit_days == 2);
    assert(swe2.morale > swe1.morale);
    assert(swe2.stability > swe1.stability);
    db_close(mor_db);

    HoIDB *ai_db = NULL;
    assert(db_open(&ai_db, ":memory:") == 0);
    assert(db_init_world(ai_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation pol_ai = {0};
    assert(db_get_nation_by_tag(ai_db, "POL", &pol_ai) == 0);
    assert(sqlite3_exec(db_raw_handle(ai_db),
        "UPDATE equipment_production SET factories_assigned = 0 "
        "WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');"
        "UPDATE provinces SET factories_mil = 0 "
        "WHERE controller_id = (SELECT id FROM nations WHERE tag = 'POL');"
        "UPDATE provinces SET factories_mil = 6 WHERE id = 30;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(ai_db) == 0);
    DbEquipProduction pol_ep[8];
    int pol_ep_cnt = 0;
    assert(db_load_equip_production(ai_db, pol_ai.id, pol_ep, 8, &pol_ep_cnt) == 0);
    int pol_inf = 0, pol_trk = 0, pol_tnk = 0;
    for (int i = 0; i < pol_ep_cnt; i++) {
        if (strcmp(pol_ep[i].equip_type, "INF_KIT") == 0) pol_inf = pol_ep[i].factories_assigned;
        if (strcmp(pol_ep[i].equip_type, "TRUCK") == 0)   pol_trk = pol_ep[i].factories_assigned;
        if (strcmp(pol_ep[i].equip_type, "TANK") == 0)    pol_tnk = pol_ep[i].factories_assigned;
    }
    assert(pol_inf + pol_trk + pol_tnk == 6);
    assert(pol_inf > 0 && pol_trk > 0 && pol_tnk > 0);
    db_close(ai_db);

    HoIDB *spd_db = NULL;
    assert(db_open(&spd_db, ":memory:") == 0);
    assert(db_init_world(spd_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation spd_ger = {0};
    assert(db_get_nation_by_tag(spd_db, "GER", &spd_ger) == 0);
    assert(sqlite3_exec(db_raw_handle(spd_db),
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 16, 20, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 3, 16, 20, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_adjust_template_equip(spd_db, 3, "TANK", 1, msg, sizeof(msg)) == 0);
    assert(engine_step_day(spd_db) == 0);
    DbUnit spd_units[16];
    int spd_cnt = 0;
    assert(db_load_units(spd_db, spd_units, 16, &spd_cnt) == 0);
    assert(spd_cnt == 2);
    double inf_prog = -1.0, tank_prog = -1.0;
    for (int i = 0; i < spd_cnt; i++) {
        if (spd_units[i].template_id == 1) inf_prog = spd_units[i].move_progress;
        if (spd_units[i].template_id == 3) tank_prog = spd_units[i].move_progress;
    }
    assert(inf_prog > 0.0 && tank_prog > inf_prog);
    db_close(spd_db);

    HoIDB *slot_db = NULL;
    assert(db_open(&slot_db, ":memory:") == 0);
    assert(db_init_world(slot_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation slot_ger = {0};
    assert(db_get_nation_by_tag(slot_db, "GER", &slot_ger) == 0);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "URBAN") == 12);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "PLAINS") == 10);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "FOREST") == 9);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "MARSH") == 7);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "MOUNTAIN") == 7);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "OTHER") == 9);
    assert(sqlite3_exec(db_raw_handle(slot_db),
        "UPDATE provinces SET terrain = 'MOUNTAIN', factories_civ = 4, factories_mil = 3 WHERE id = 16;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_queue_construction(slot_db, slot_ger.id, 16, "CIV", msg, sizeof(msg)) < 0);
    assert(engine_queue_construction(slot_db, slot_ger.id, 16, "MIL", msg, sizeof(msg)) < 0);
    assert(db_set_nation_tech(db_raw_handle(slot_db), slot_ger.id, "INDUSTRY_SLOTS", 1, 0.0) == 0);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "URBAN") == 14);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "PLAINS") == 12);
    assert(engine_province_slot_limit(db_raw_handle(slot_db), slot_ger.id, "MOUNTAIN") == 9);
    assert(engine_queue_construction(slot_db, slot_ger.id, 16, "CIV", msg, sizeof(msg)) == 0);
    assert(engine_queue_construction(slot_db, slot_ger.id, 16, "MIL", msg, sizeof(msg)) == 0);
    db_close(slot_db);

    HoIDB *res_db = NULL;
    assert(db_open(&res_db, ":memory:") == 0);
    assert(db_init_world(res_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation res_ger = {0};
    assert(db_get_nation_by_tag(res_db, "GER", &res_ger) == 0);
    assert(engine_start_research(db_raw_handle(res_db), res_ger.id, "BAD_TECH", msg, sizeof(msg)) < 0);
    assert(engine_start_research(db_raw_handle(res_db), res_ger.id, "INDUSTRY_EFF", msg, sizeof(msg)) == 0);
    assert(engine_start_research(db_raw_handle(res_db), res_ger.id, "INDUSTRY_EFF", msg, sizeof(msg)) < 0);
    int t_lvl = -1;
    double t_prog = -1.0;
    assert(db_get_nation_tech_entry(db_raw_handle(res_db), res_ger.id, "INDUSTRY_EFF", &t_lvl, &t_prog) == 0);
    assert(t_lvl == 0 && t_prog == 0.5);
    assert(engine_step_day(res_db) == 0);
    assert(db_get_nation_tech_entry(db_raw_handle(res_db), res_ger.id, "INDUSTRY_EFF", &t_lvl, &t_prog) == 0);
    assert(t_lvl == 0 && t_prog > 0.90 && t_prog < 0.97);
    for (int d = 0; d < 229; d++) {
        assert(engine_step_day(res_db) == 0);
    }
    assert(db_get_nation_tech_entry(db_raw_handle(res_db), res_ger.id, "INDUSTRY_EFF", &t_lvl, &t_prog) == 0);
    assert(t_lvl == 1 && t_prog == 0.0);
    assert(db_set_nation_tech(db_raw_handle(res_db), res_ger.id, "MIL_TANK", 5, 0.0) == 0);
    assert(engine_start_research(db_raw_handle(res_db), res_ger.id, "MIL_TANK", msg, sizeof(msg)) < 0);
    assert(engine_start_research(db_raw_handle(res_db), res_ger.id, "MIL_TRUCK", msg, sizeof(msg)) == 0);
    assert(db_set_nation_tech(db_raw_handle(res_db), res_ger.id, "MIL_TRUCK", 2, 0.0) == 0);
    assert(db_set_province_controller(res_db, 16, res_ger.id) == 0);
    assert(db_set_province_controller(res_db, 20, res_ger.id) == 0);
    assert(sqlite3_exec(db_raw_handle(res_db),
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 16, 20, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(res_db) == 0);
    DbUnit r_units[8];
    int r_cnt = 0;
    assert(db_load_units(res_db, r_units, 8, &r_cnt) == 0);
    assert(r_cnt == 1);
    double trk_prog = r_units[0].move_progress;
    assert(db_set_nation_tech(db_raw_handle(res_db), res_ger.id, "MIL_TRUCK", 0, 0.0) == 0);
    assert(sqlite3_exec(db_raw_handle(res_db),
        "UPDATE units SET province_id = 16, target_province_id = 20, move_progress = 0.0;",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(res_db) == 0);
    assert(db_load_units(res_db, r_units, 8, &r_cnt) == 0);
    assert(trk_prog > r_units[0].move_progress);
    db_close(res_db);

    HoIDB *cmd_db = NULL;
    assert(db_open(&cmd_db, ":memory:") == 0);
    assert(db_init_world(cmd_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation cmd_ger = {0};
    assert(db_get_nation_by_tag(cmd_db, "GER", &cmd_ger) == 0);
    sqlite3 *cmd_conn = db_raw_handle(cmd_db);
    assert(sqlite3_exec(cmd_conn,
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 16, 20, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 16, 20, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    DbUnit cmd_units[8];
    int cmd_ucnt = 0;
    assert(db_load_units(cmd_db, cmd_units, 8, &cmd_ucnt) == 0);
    assert(cmd_ucnt == 2);
    int boosted_uid = cmd_units[0].id;
    int plain_uid = cmd_units[1].id;
    DbCommander ger_cmds[16];
    int ger_cmd_cnt = 0;
    assert(db_load_commanders(cmd_conn, cmd_ger.id, ger_cmds, 16, &ger_cmd_cnt) == 0);
    assert(ger_cmd_cnt > 0);
    int fast_cmd_id = 0;
    for (int i = 0; i < ger_cmd_cnt; i++) {
        if (ger_cmds[i].speed_bonus > 0.0) {
            fast_cmd_id = ger_cmds[i].id;
            break;
        }
    }
    assert(fast_cmd_id > 0);
    int fast_army_id = 0;
    assert(db_create_army(cmd_conn, cmd_ger.id, "Fast Corps", "#D4A843", &fast_army_id) == 0);
    assert(db_assign_army_commander(cmd_conn, cmd_ger.id, fast_army_id, fast_cmd_id) == 0);
    assert(db_assign_units_to_army(cmd_conn, cmd_ger.id, &boosted_uid, 1, fast_army_id) == 0);
    assert(engine_step_day(cmd_db) == 0);
    assert(db_load_units(cmd_db, cmd_units, 8, &cmd_ucnt) == 0);
    double boosted_prog = -1.0, plain_prog = -1.0;
    for (int i = 0; i < cmd_ucnt; i++) {
        if (cmd_units[i].id == boosted_uid) boosted_prog = cmd_units[i].move_progress;
        if (cmd_units[i].id == plain_uid) plain_prog = cmd_units[i].move_progress;
    }
    assert(plain_prog > 0.0 && boosted_prog > plain_prog);
    db_close(cmd_db);

    HoIDB *fl_db = NULL;
    assert(db_open(&fl_db, ":memory:") == 0);
    assert(db_init_world(fl_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation fl_ger = {0}, fl_pol = {0}, fl_swe = {0};
    assert(db_get_nation_by_tag(fl_db, "GER", &fl_ger) == 0);
    assert(db_get_nation_by_tag(fl_db, "POL", &fl_pol) == 0);
    assert(db_get_nation_by_tag(fl_db, "SWE", &fl_swe) == 0);
    sqlite3 *fl_conn = db_raw_handle(fl_db);
    assert(sqlite3_exec(fl_conn,
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    DbUnit fl_units[16];
    int fl_ucnt = 0;
    assert(db_load_units(fl_db, fl_units, 16, &fl_ucnt) == 0);
    assert(fl_ucnt == 4);
    int fl_uids[4];
    for (int i = 0; i < 4; i++) fl_uids[i] = fl_units[i].id;
    int fl_army_id = 0;
    int empty_army_id = 0;
    assert(db_create_army(fl_conn, fl_ger.id, "East Front", "#C94A38", &fl_army_id) == 0);
    assert(db_create_army(fl_conn, fl_ger.id, "Empty Army", "#888888", &empty_army_id) == 0);
    assert(db_assign_units_to_army(fl_conn, fl_ger.id, fl_uids, 4, fl_army_id) == 0);
    assert(engine_distribute_army_to_frontline(fl_db, fl_ger.id, fl_army_id, fl_swe.id, msg, (int)sizeof(msg)) == -1);
    assert(engine_distribute_army_to_frontline(fl_db, fl_ger.id, empty_army_id, fl_pol.id, msg, (int)sizeof(msg)) == 0);
    assert(engine_distribute_army_to_frontline(fl_db, fl_ger.id, fl_army_id, fl_pol.id, msg, (int)sizeof(msg)) == 0);
    assert(db_load_units(fl_db, fl_units, 16, &fl_ucnt) == 0);
    int fl_moving = 0;
    for (int i = 0; i < fl_ucnt; i++) {
        if (fl_units[i].army_id == fl_army_id && fl_units[i].target_province_id > 0) {
            fl_moving++;
        }
    }
    assert(fl_moving == 4);
    db_close(fl_db);

    HoIDB *adv_db = NULL;
    assert(db_open(&adv_db, ":memory:") == 0);
    assert(db_init_world(adv_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation adv_ger = {0}, adv_pol = {0}, adv_swe = {0};
    assert(db_get_nation_by_tag(adv_db, "GER", &adv_ger) == 0);
    assert(db_get_nation_by_tag(adv_db, "POL", &adv_pol) == 0);
    assert(db_get_nation_by_tag(adv_db, "SWE", &adv_swe) == 0);
    sqlite3 *adv_conn = db_raw_handle(adv_db);
    assert(sqlite3_exec(adv_conn,
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 18, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 18, NULL, 0.0, 60.0, 100.0, 1.0, 1),"
        "(1, 1, 18, NULL, 0.0, 5.0, 100.0, 1.0, 0),"
        "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    DbUnit adv_units[16];
    int adv_ucnt = 0;
    assert(db_load_units(adv_db, adv_units, 16, &adv_ucnt) == 0);
    assert(adv_ucnt == 4);
    int adv_uids[4];
    int uid_ready = 0, uid_enc = 0, uid_low_org = 0, uid_rear = 0;
    for (int i = 0; i < 4; i++) {
        adv_uids[i] = adv_units[i].id;
        if (adv_units[i].province_id == 16) uid_rear = adv_units[i].id;
        else if (adv_units[i].is_encircled) uid_enc = adv_units[i].id;
        else if (adv_units[i].org < 10.0) uid_low_org = adv_units[i].id;
        else uid_ready = adv_units[i].id;
    }
    assert(uid_ready > 0 && uid_enc > 0 && uid_low_org > 0 && uid_rear > 0);
    int adv_army_id = 0;
    assert(db_create_army(adv_conn, adv_ger.id, "Assault Army", "#C94A38", &adv_army_id) == 0);
    assert(db_assign_units_to_army(adv_conn, adv_ger.id, adv_uids, 4, adv_army_id) == 0);
    assert(engine_advance_army_frontline(adv_db, adv_ger.id, adv_army_id, adv_swe.id, msg, (int)sizeof(msg)) == -1);
    int adv_orders = engine_advance_army_frontline(adv_db, adv_ger.id, adv_army_id, adv_pol.id, msg, (int)sizeof(msg));
    assert(adv_orders == 2);
    assert(db_load_units(adv_db, adv_units, 16, &adv_ucnt) == 0);
    DbProvince adv_provs[256];
    int adv_pcnt = 0;
    assert(db_load_provinces(adv_db, adv_provs, 256, &adv_pcnt) == 0);
    for (int i = 0; i < adv_ucnt; i++) {
        if (adv_units[i].id == uid_ready) {
            assert(adv_units[i].target_province_id > 0);
            int target_ctrl = 0;
            for (int p = 0; p < adv_pcnt; p++) {
                if (adv_provs[p].id == adv_units[i].target_province_id) {
                    target_ctrl = adv_provs[p].controller_id;
                    break;
                }
            }
            assert(target_ctrl == adv_pol.id);
        } else if (adv_units[i].id == uid_enc) {
            assert(adv_units[i].target_province_id == 0);
        } else if (adv_units[i].id == uid_low_org) {
            assert(adv_units[i].target_province_id == 0);
        } else if (adv_units[i].id == uid_rear) {
            assert(adv_units[i].target_province_id > 0);
        }
    }
    db_close(adv_db);

    {
        HoIDB *t1_db = NULL;
        assert(db_open(&t1_db, ":memory:") == 0);
        assert(db_init_world(t1_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation t1_ger = {0}, t1_pol = {0};
        assert(db_get_nation_by_tag(t1_db, "GER", &t1_ger) == 0);
        assert(db_get_nation_by_tag(t1_db, "POL", &t1_pol) == 0);
        sqlite3 *t1_conn = db_raw_handle(t1_db);
        assert(sqlite3_exec(t1_conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
            "(1, 6, 'WAR', -100) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
            "DELETE FROM province_neighbors;"
            "INSERT INTO province_neighbors (province_a_id, province_b_id, has_river) VALUES "
            "(16, 17, 0),(17, 16, 0),(17, 18, 0),(18, 17, 0),(18, 30, 0),(30, 18, 0);"
            "DELETE FROM units;"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
            NULL, NULL, NULL) == SQLITE_OK);
        DbUnit t1_u[4];
        int t1_ucnt = 0;
        assert(db_load_units(t1_db, t1_u, 4, &t1_ucnt) == 0);
        assert(t1_ucnt == 1);
        int t1_uid = t1_u[0].id;
        int t1_army = 0;
        assert(db_create_army(t1_conn, t1_ger.id, "Chain Army", "#C94A38", &t1_army) == 0);
        assert(db_assign_units_to_army(t1_conn, t1_ger.id, &t1_uid, 1, t1_army) == 0);
        assert(engine_distribute_army_to_frontline(t1_db, t1_ger.id, t1_army, t1_pol.id, msg, (int)sizeof(msg)) == 0);
        assert(db_load_units(t1_db, t1_u, 4, &t1_ucnt) == 0);
        assert(t1_u[0].target_province_id == 17);
        int t1_wps[8];
        int t1_wp_cnt = 0;
        assert(db_load_unit_waypoints(t1_conn, t1_uid, t1_wps, 8, &t1_wp_cnt) == 0);
        assert(t1_wp_cnt == 1);
        assert(t1_wps[0] == 18);

        assert(sqlite3_exec(t1_conn,
            "DELETE FROM unit_waypoints;"
            "UPDATE units SET province_id = 16, target_province_id = NULL, move_progress = 0.0 WHERE id = (SELECT id FROM units LIMIT 1);",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(engine_advance_army_frontline(t1_db, t1_ger.id, t1_army, t1_pol.id, msg, (int)sizeof(msg)) == 1);
        assert(db_load_units(t1_db, t1_u, 4, &t1_ucnt) == 0);
        assert(t1_u[0].target_province_id == 17);
        assert(db_load_unit_waypoints(t1_conn, t1_uid, t1_wps, 8, &t1_wp_cnt) == 0);
        assert(t1_wp_cnt == 1);
        assert(t1_wps[0] == 18);
        db_close(t1_db);

        HoIDB *t2_db = NULL;
        assert(db_open(&t2_db, ":memory:") == 0);
        assert(db_init_world(t2_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation t2_ger = {0}, t2_pol = {0};
        assert(db_get_nation_by_tag(t2_db, "GER", &t2_ger) == 0);
        assert(db_get_nation_by_tag(t2_db, "POL", &t2_pol) == 0);
        sqlite3 *t2_conn = db_raw_handle(t2_db);
        assert(sqlite3_exec(t2_conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
            "(1, 6, 'WAR', -100) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
            "DELETE FROM province_neighbors;"
            "INSERT INTO province_neighbors (province_a_id, province_b_id, has_river) VALUES "
            "(16, 17, 0),(17, 16, 0),(17, 18, 0),(18, 17, 0),(18, 30, 0),(30, 18, 0);"
            "DELETE FROM units;"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "(1, 1, 18, 30, 0.5, 60.0, 100.0, 1.0, 0);",
            NULL, NULL, NULL) == SQLITE_OK);
        DbUnit t2_u[4];
        int t2_ucnt = 0;
        assert(db_load_units(t2_db, t2_u, 4, &t2_ucnt) == 0);
        assert(t2_ucnt == 1);
        int t2_uid = t2_u[0].id;
        assert(db_push_unit_waypoint(t2_conn, t2_uid, 31) == 0);
        int t2_army = 0;
        assert(db_create_army(t2_conn, t2_ger.id, "Hold Army", "#C94A38", &t2_army) == 0);
        assert(db_assign_units_to_army(t2_conn, t2_ger.id, &t2_uid, 1, t2_army) == 0);
        assert(engine_distribute_army_to_frontline(t2_db, t2_ger.id, t2_army, t2_pol.id, msg, (int)sizeof(msg)) == 0);
        assert(db_load_units(t2_db, t2_u, 4, &t2_ucnt) == 0);
        assert(t2_u[0].target_province_id == 0);
        assert(t2_u[0].move_progress == 0.0);
        int t2_wps[8];
        int t2_wp_cnt = 0;
        assert(db_load_unit_waypoints(t2_conn, t2_uid, t2_wps, 8, &t2_wp_cnt) == 0);
        assert(t2_wp_cnt == 0);
        db_close(t2_db);

        HoIDB *t3_db = NULL;
        assert(db_open(&t3_db, ":memory:") == 0);
        assert(db_init_world(t3_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation t3_ger = {0}, t3_pol = {0}, t3_ita = {0}, t3_swi = {0};
        assert(db_get_nation_by_tag(t3_db, "GER", &t3_ger) == 0);
        assert(db_get_nation_by_tag(t3_db, "POL", &t3_pol) == 0);
        assert(db_get_nation_by_tag(t3_db, "ITA", &t3_ita) == 0);
        assert(db_get_nation_by_tag(t3_db, "SWI", &t3_swi) == 0);
        sqlite3 *t3_conn = db_raw_handle(t3_db);
        assert(sqlite3_exec(t3_conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
            "(1, 6, 'WAR', -100) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
            "DELETE FROM province_neighbors;"
            "INSERT INTO province_neighbors (province_a_id, province_b_id, has_river) VALUES "
            "(16, 15, 0),(15, 16, 0),(15, 18, 0),(18, 15, 0),"
            "(16, 19, 0),(19, 16, 0),(19, 20, 0),(20, 19, 0),(20, 18, 0),(18, 20, 0),"
            "(18, 30, 0),(30, 18, 0);"
            "DELETE FROM units;"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
            NULL, NULL, NULL) == SQLITE_OK);
        sqlite3_stmt *t3_st = NULL;
        assert(sqlite3_prepare_v2(t3_conn, "UPDATE provinces SET controller_id = ?1 WHERE id = ?2;", -1, &t3_st, NULL) == SQLITE_OK);
        sqlite3_bind_int(t3_st, 1, t3_swi.id);
        sqlite3_bind_int(t3_st, 2, 15);
        assert(sqlite3_step(t3_st) == SQLITE_DONE);
        sqlite3_reset(t3_st);
        sqlite3_bind_int(t3_st, 1, t3_ita.id);
        sqlite3_bind_int(t3_st, 2, 19);
        assert(sqlite3_step(t3_st) == SQLITE_DONE);
        sqlite3_reset(t3_st);
        sqlite3_bind_int(t3_st, 1, t3_ita.id);
        sqlite3_bind_int(t3_st, 2, 20);
        assert(sqlite3_step(t3_st) == SQLITE_DONE);
        sqlite3_finalize(t3_st);
        assert(sqlite3_exec(t3_conn, "UPDATE nations SET political_power = 200.0 WHERE id = 1;", NULL, NULL, NULL) == SQLITE_OK);
        assert(engine_set_diplomacy(t3_db, t3_ger.id, t3_ita.id, "ALLIANCE", msg, sizeof(msg)) == 0);
        char t3_swi_rel[16] = {0};
        assert(db_get_diplomacy_relation(t3_db, t3_ger.id, t3_swi.id, t3_swi_rel, sizeof(t3_swi_rel)) == 0);
        assert(strcmp(t3_swi_rel, "NEUTRAL") == 0);
        DbUnit t3_u[4];
        int t3_ucnt = 0;
        assert(db_load_units(t3_db, t3_u, 4, &t3_ucnt) == 0);
        assert(t3_ucnt == 1);
        int t3_uid = t3_u[0].id;
        int t3_army = 0;
        assert(db_create_army(t3_conn, t3_ger.id, "Detour Army", "#C94A38", &t3_army) == 0);
        assert(db_assign_units_to_army(t3_conn, t3_ger.id, &t3_uid, 1, t3_army) == 0);
        assert(engine_distribute_army_to_frontline(t3_db, t3_ger.id, t3_army, t3_pol.id, msg, (int)sizeof(msg)) == 0);
        assert(db_load_units(t3_db, t3_u, 4, &t3_ucnt) == 0);
        assert(t3_u[0].target_province_id == 19);
        int t3_wps[8];
        int t3_wp_cnt = 0;
        assert(db_load_unit_waypoints(t3_conn, t3_uid, t3_wps, 8, &t3_wp_cnt) == 0);
        assert(t3_wp_cnt == 2);
        assert(t3_wps[0] == 20);
        assert(t3_wps[1] == 18);
        db_close(t3_db);

        HoIDB *t4_db = NULL;
        assert(db_open(&t4_db, ":memory:") == 0);
        assert(db_init_world(t4_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation t4_ger = {0}, t4_pol = {0}, t4_fra = {0};
        assert(db_get_nation_by_tag(t4_db, "GER", &t4_ger) == 0);
        assert(db_get_nation_by_tag(t4_db, "POL", &t4_pol) == 0);
        assert(db_get_nation_by_tag(t4_db, "FRA", &t4_fra) == 0);
        sqlite3 *t4_conn = db_raw_handle(t4_db);
        char t4_pol_rel[16] = {0}, t4_fra_rel[16] = {0};
        assert(sqlite3_exec(t4_conn, "UPDATE nations SET political_power = 200.0 WHERE id = 1;", NULL, NULL, NULL) == SQLITE_OK);
        if (db_get_diplomacy_relation(t4_db, t4_ger.id, t4_pol.id, t4_pol_rel, sizeof(t4_pol_rel)) != 0 ||
            strcmp(t4_pol_rel, "WAR") != 0) {
            assert(engine_set_diplomacy(t4_db, t4_ger.id, t4_pol.id, "WAR", msg, sizeof(msg)) == 0);
        }
        if (db_get_diplomacy_relation(t4_db, t4_ger.id, t4_fra.id, t4_fra_rel, sizeof(t4_fra_rel)) != 0 ||
            strcmp(t4_fra_rel, "WAR") != 0) {
            assert(engine_set_diplomacy(t4_db, t4_ger.id, t4_fra.id, "WAR", msg, sizeof(msg)) == 0);
        }
        assert(sqlite3_exec(t4_conn,
            "DELETE FROM province_neighbors;"
            "INSERT INTO province_neighbors (province_a_id, province_b_id, has_river) VALUES "
            "(18, 30, 0),(30, 18, 0),(18, 31, 0),(31, 18, 0);"
            "DELETE FROM units;"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "(1, 1, 18, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(6, 1, 31, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
            NULL, NULL, NULL) == SQLITE_OK);
        DbUnit t4_u[16];
        int t4_ucnt = 0;
        assert(db_load_units(t4_db, t4_u, 16, &t4_ucnt) == 0);
        int t4_uid = 0;
        for (int i = 0; i < t4_ucnt; i++) {
            if (t4_u[i].nation_id == t4_ger.id) {
                t4_uid = t4_u[i].id;
                break;
            }
        }
        assert(t4_uid > 0);
        int t4_army = 0;
        assert(db_create_army(t4_conn, t4_ger.id, "Coalition Test", "#C94A38", &t4_army) == 0);
        assert(db_assign_units_to_army(t4_conn, t4_ger.id, &t4_uid, 1, t4_army) == 0);
        assert(engine_advance_army_frontline(t4_db, t4_ger.id, t4_army, t4_pol.id, msg, (int)sizeof(msg)) == 1);
        assert(db_load_units(t4_db, t4_u, 16, &t4_ucnt) == 0);
        int t4_target = 0;
        for (int i = 0; i < t4_ucnt; i++) {
            if (t4_u[i].id == t4_uid) {
                t4_target = t4_u[i].target_province_id;
                break;
            }
        }
        assert(t4_target == 31);
        db_close(t4_db);
    }

    HoIDB *ad_db = NULL;
    assert(db_open(&ad_db, ":memory:") == 0);
    assert(db_init_world(ad_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation ad_ger = {0}, ad_swe = {0}, ad_den = {0};
    assert(db_get_nation_by_tag(ad_db, "GER", &ad_ger) == 0);
    assert(db_get_nation_by_tag(ad_db, "SWE", &ad_swe) == 0);
    assert(db_get_nation_by_tag(ad_db, "DEN", &ad_den) == 0);
    assert(!ad_swe.is_player && !ad_den.is_player);
    sqlite3 *ad_conn = db_raw_handle(ad_db);
    assert(sqlite3_exec(ad_conn,
        "UPDATE nation_threat SET threat_level = 0.0;"
        "UPDATE diplomacy SET opinion = 0 WHERE relation_type = 'NEUTRAL';",
        NULL, NULL, NULL) == SQLITE_OK);
    sqlite3_stmt *ad_st = NULL;
    assert(sqlite3_prepare_v2(ad_conn,
        "INSERT INTO nation_threat (nation_id, threat_level, threat_delta) VALUES (?1, 55.0, 0.0) "
        "ON CONFLICT(nation_id) DO UPDATE SET threat_level = 55.0;",
        -1, &ad_st, NULL) == SQLITE_OK);
    sqlite3_bind_int(ad_st, 1, ad_ger.id);
    assert(sqlite3_step(ad_st) == SQLITE_DONE);
    sqlite3_finalize(ad_st);
    int ad_a = ad_swe.id < ad_den.id ? ad_swe.id : ad_den.id;
    int ad_b = ad_swe.id < ad_den.id ? ad_den.id : ad_swe.id;
    assert(sqlite3_prepare_v2(ad_conn,
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES (?1, ?2, 'NEUTRAL', 30) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'NEUTRAL', opinion = 30;",
        -1, &ad_st, NULL) == SQLITE_OK);
    sqlite3_bind_int(ad_st, 1, ad_a);
    sqlite3_bind_int(ad_st, 2, ad_b);
    assert(sqlite3_step(ad_st) == SQLITE_DONE);
    sqlite3_finalize(ad_st);
    assert(db_set_game_day(ad_db, 14) == 0);
    assert(engine_step_day(ad_db) == 0);
    char ad_rel[16] = {0};
    assert(db_get_diplomacy_relation(ad_db, ad_swe.id, ad_den.id, ad_rel, sizeof(ad_rel)) == 0);
    assert(strcmp(ad_rel, "ALLIANCE") == 0);
    db_close(ad_db);

    HoIDB *wp_db = NULL;
    assert(db_open(&wp_db, ":memory:") == 0);
    assert(db_init_world(wp_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation wp_swe = {0}, wp_den = {0};
    assert(db_get_nation_by_tag(wp_db, "SWE", &wp_swe) == 0);
    assert(db_get_nation_by_tag(wp_db, "DEN", &wp_den) == 0);
    assert(!wp_swe.is_player && !wp_den.is_player);
    sqlite3 *wp_conn = db_raw_handle(wp_db);
    int wp_a = wp_swe.id < wp_den.id ? wp_swe.id : wp_den.id;
    int wp_b = wp_swe.id < wp_den.id ? wp_den.id : wp_swe.id;
    sqlite3_stmt *wp_st = NULL;
    assert(sqlite3_prepare_v2(wp_conn,
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion, war_start_day) VALUES (?1, ?2, 'WAR', -100, 1) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100, war_start_day = 1;",
        -1, &wp_st, NULL) == SQLITE_OK);
    sqlite3_bind_int(wp_st, 1, wp_a);
    sqlite3_bind_int(wp_st, 2, wp_b);
    assert(sqlite3_step(wp_st) == SQLITE_DONE);
    sqlite3_finalize(wp_st);
    assert(sqlite3_prepare_v2(wp_conn,
        "UPDATE nations SET morale = 15.0 WHERE id = ?1;",
        -1, &wp_st, NULL) == SQLITE_OK);
    sqlite3_bind_int(wp_st, 1, wp_swe.id);
    assert(sqlite3_step(wp_st) == SQLITE_DONE);
    sqlite3_finalize(wp_st);
    assert(db_set_game_day(wp_db, 14) == 0);
    assert(engine_step_day(wp_db) == 0);
    char wp_rel[16] = {0};
    assert(db_get_diplomacy_relation(wp_db, wp_swe.id, wp_den.id, wp_rel, sizeof(wp_rel)) == 0);
    assert(strcmp(wp_rel, "WAR") == 0);
    assert(db_set_game_day(wp_db, 389) == 0);
    assert(engine_step_day(wp_db) == 0);
    assert(db_get_diplomacy_relation(wp_db, wp_swe.id, wp_den.id, wp_rel, sizeof(wp_rel)) == 0);
    assert(strcmp(wp_rel, "NEUTRAL") == 0);
    db_close(wp_db);

    HoIDB *route_db = NULL;
    assert(db_open(&route_db, ":memory:") == 0);
    assert(db_init_world(route_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation rt_ger = {0};
    assert(db_get_nation_by_tag(route_db, "GER", &rt_ger) == 0);
    sqlite3 *rt_conn = db_raw_handle(route_db);
    assert(sqlite3_exec(rt_conn,
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 15, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    DbUnit rt_units[8];
    int rt_ucnt = 0;
    assert(db_load_units(route_db, rt_units, 8, &rt_ucnt) == 0);
    assert(rt_ucnt == 1);
    int rt_uid = rt_units[0].id;

    assert(engine_issue_move_order(route_db, rt_ger.id, &rt_uid, 1, 18, msg, sizeof(msg)) == 0);
    assert(db_load_units(route_db, rt_units, 8, &rt_ucnt) == 0);
    assert(rt_units[0].province_id == 15);
    assert(rt_units[0].target_province_id == 17);
    int rt_wps[16];
    int rt_wp_cnt = 0;
    assert(db_load_unit_waypoints(rt_conn, rt_uid, rt_wps, 16, &rt_wp_cnt) == 0);
    assert(rt_wp_cnt == 3);
    assert(rt_wps[0] == 19 && rt_wps[1] == 70 && rt_wps[2] == 18);

    assert(engine_append_move_waypoint(route_db, rt_ger.id, &rt_uid, 1, 20, msg, (int)sizeof(msg)) == 0);
    assert(db_load_unit_waypoints(rt_conn, rt_uid, rt_wps, 16, &rt_wp_cnt) == 0);
    assert(rt_wp_cnt == 6);
    assert(rt_wps[3] == 71 && rt_wps[4] == 72 && rt_wps[5] == 20);

    bool stepped_to_next = false;
    for (int d = 0; d < 10; d++) {
        assert(engine_step_day(route_db) == 0);
        assert(db_load_units(route_db, rt_units, 8, &rt_ucnt) == 0);
        if (rt_units[0].province_id == 17) {
            assert(rt_units[0].target_province_id == 19);
            assert(db_load_unit_waypoints(rt_conn, rt_uid, rt_wps, 16, &rt_wp_cnt) == 0);
            assert(rt_wp_cnt == 5);
            assert(rt_wps[0] == 70 && rt_wps[1] == 18 && rt_wps[2] == 71 && rt_wps[3] == 72 && rt_wps[4] == 20);
            stepped_to_next = true;
            break;
        }
    }
    assert(stepped_to_next);

    assert(engine_issue_move_order(route_db, rt_ger.id, &rt_uid, 1, 14, msg, sizeof(msg)) == 0);
    assert(db_load_unit_waypoints(rt_conn, rt_uid, rt_wps, 16, &rt_wp_cnt) == 0);
    assert(rt_wp_cnt == 0);
    db_close(route_db);

    HoIDB *cmb1_db = NULL;
    HoIDB *cmb2_db = NULL;
    assert(db_open(&cmb1_db, ":memory:") == 0);
    assert(db_init_world(cmb1_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(db_open(&cmb2_db, ":memory:") == 0);
    assert(db_init_world(cmb2_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(sqlite3_exec(db_raw_handle(cmb1_db),
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 21, 30, 0.0, 60.0, 108.0, 1.0, 0),"
        "(6, 1, 30, NULL, 0.0, 60.0, 108.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(sqlite3_exec(db_raw_handle(cmb2_db),
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 21, 30, 0.0, 60.0, 108.0, 1.0, 0),"
        "(1, 1, 69, 30, 0.0, 60.0, 108.0, 1.0, 0),"
        "(6, 1, 30, NULL, 0.0, 60.0, 108.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(cmb1_db) == 0);
    assert(engine_step_day(cmb2_db) == 0);
    DbUnit c1_units[8], c2_units[8];
    int c1_cnt = 0, c2_cnt = 0;
    assert(db_load_units(cmb1_db, c1_units, 8, &c1_cnt) == 0);
    assert(db_load_units(cmb2_db, c2_units, 8, &c2_cnt) == 0);
    assert(c1_cnt == 2 && c2_cnt == 3);
    double c1_def_org = 0.0, c1_def_hp = 0.0, c1_atk_org = 0.0, c1_atk_hp = 0.0;
    for (int i = 0; i < c1_cnt; i++) {
        if (c1_units[i].nation_id == 6) {
            c1_def_org = c1_units[i].org;
            c1_def_hp = c1_units[i].hp;
        } else {
            c1_atk_org = c1_units[i].org;
            c1_atk_hp = c1_units[i].hp;
        }
    }
    double c2_def_org = 0.0, c2_def_hp = 0.0;
    int c2_atk_checked = 0;
    for (int i = 0; i < c2_cnt; i++) {
        if (c2_units[i].nation_id == 6) {
            c2_def_org = c2_units[i].org;
            c2_def_hp = c2_units[i].hp;
        } else {
            assert(c2_units[i].org > c1_atk_org);
            assert(c2_units[i].hp > c1_atk_hp);
            c2_atk_checked++;
        }
    }
    assert(c2_atk_checked == 2);
    assert(c2_def_org < c1_def_org);
    assert(c2_def_hp < c1_def_hp);
    db_close(cmb1_db);
    db_close(cmb2_db);

    HoIDB *tr_db = NULL;
    HoIDB *tr_base = NULL;
    assert(db_open(&tr_db, ":memory:") == 0);
    assert(db_init_world(tr_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(db_open(&tr_base, ":memory:") == 0);
    assert(db_init_world(tr_base, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation tr_swe = {0}, tr_den = {0}, tr_rom = {0};
    assert(db_get_nation_by_tag(tr_db, "SWE", &tr_swe) == 0);
    assert(db_get_nation_by_tag(tr_db, "DEN", &tr_den) == 0);
    assert(db_get_nation_by_tag(tr_db, "ROM", &tr_rom) == 0);
    sqlite3 *tr_conn = db_raw_handle(tr_db);

    assert(engine_set_trade_contract(tr_db, tr_swe.id, tr_swe.id, "RAW", 5, msg, (int)sizeof(msg)) == -1);
    assert(engine_set_trade_contract(tr_db, tr_swe.id, tr_den.id, "STEEL", 5, msg, (int)sizeof(msg)) == -1);
    assert(engine_set_trade_contract(tr_db, tr_swe.id, tr_den.id, "RAW", 5, msg, (int)sizeof(msg)) == -1);
    int swe_raw_surp = 0;
    assert(db_get_nation_trade_surplus(tr_conn, tr_swe.id, "RAW", &swe_raw_surp) == 0);
    assert(swe_raw_surp >= 10);
    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_swe.id, "RAW", swe_raw_surp + 1, msg, (int)sizeof(msg)) == -1);
    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_swe.id, "RAW", 10, msg, (int)sizeof(msg)) == 0);
    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_swe.id, "RAW", 10, msg, (int)sizeof(msg)) == 0);
    int swe_food_surp = 0;
    assert(db_get_nation_trade_surplus(tr_conn, tr_swe.id, "FOOD", &swe_food_surp) == 0);
    assert(swe_food_surp >= 2);
    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_swe.id, "FOOD", 2, msg, (int)sizeof(msg)) == 0);

    assert(engine_step_day(tr_db) == 0);
    assert(engine_step_day(tr_base) == 0);
    DbNationEconomy tr_swe_e = {0}, tr_den_e = {0}, tb_swe_e = {0}, tb_den_e = {0};
    assert(db_get_nation_economy(tr_db, tr_swe.id, &tr_swe_e) == 0);
    assert(db_get_nation_economy(tr_db, tr_den.id, &tr_den_e) == 0);
    assert(db_get_nation_economy(tr_base, tr_swe.id, &tb_swe_e) == 0);
    assert(db_get_nation_economy(tr_base, tr_den.id, &tb_den_e) == 0);
    assert(tb_den_e.budget_treasury - tr_den_e.budget_treasury > 11.59);
    assert(tb_den_e.budget_treasury - tr_den_e.budget_treasury < 11.61);
    assert(tr_swe_e.budget_treasury - tb_swe_e.budget_treasury > 11.59);
    assert(tr_swe_e.budget_treasury - tb_swe_e.budget_treasury < 11.61);
    assert(tr_den_e.food_stock - tb_den_e.food_stock > 0.49);
    assert(tb_swe_e.food_stock - tr_swe_e.food_stock > 0.49);

    DbTradeContract tr_list[16];
    int tr_cnt = 0;
    int rom_fuel_surp = 0;
    assert(db_get_nation_trade_surplus(tr_conn, tr_rom.id, "FUEL", &rom_fuel_surp) == 0);
    assert(rom_fuel_surp >= 2);
    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_rom.id, "FUEL", 2, msg, (int)sizeof(msg)) == 0);
    assert(sqlite3_exec(tr_conn,
        "UPDATE nation_resources SET budget_treasury = 0.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'DEN');",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(tr_db) == 0);
    assert(db_load_trade_contracts(tr_conn, tr_list, 16, &tr_cnt) == 0);
    assert(tr_cnt == 0);

    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_swe.id, "RAW", 2, msg, (int)sizeof(msg)) == 0);
    assert(engine_set_embargo(tr_db, tr_swe.id, tr_den.id, 1, msg, (int)sizeof(msg)) == 0);
    assert(db_is_embargoed(tr_conn, tr_swe.id, tr_den.id) == 1);
    assert(db_load_trade_contracts(tr_conn, tr_list, 16, &tr_cnt) == 0);
    assert(tr_cnt == 0);
    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_swe.id, "RAW", 2, msg, (int)sizeof(msg)) == -1);
    DbEvent tr_ev[128];
    int tr_ev_cnt = 0;
    assert(db_load_events(tr_db, tr_ev, 128, &tr_ev_cnt) == 0);
    bool found_emb_ev = false;
    for (int i = 0; i < tr_ev_cnt; i++) {
        if (strcmp(tr_ev[i].event_type, "EMBARGO") == 0) found_emb_ev = true;
    }
    assert(found_emb_ev);

    assert(engine_set_embargo(tr_db, tr_swe.id, tr_den.id, 0, msg, (int)sizeof(msg)) == 0);
    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_swe.id, "RAW", 2, msg, (int)sizeof(msg)) == 0);
    assert(sqlite3_exec(tr_conn, "UPDATE nations SET political_power = 100.0 WHERE tag = 'SWE';", NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_set_diplomacy(tr_db, tr_swe.id, tr_den.id, "WAR", msg, sizeof(msg)) == 0);
    assert(engine_set_trade_contract(tr_db, tr_den.id, tr_swe.id, "RAW", 2, msg, (int)sizeof(msg)) == -1);
    assert(engine_step_day(tr_db) == 0);
    assert(db_load_trade_contracts(tr_conn, tr_list, 16, &tr_cnt) == 0);
    assert(tr_cnt == 0);
    db_close(tr_db);
    db_close(tr_base);

    HoIDB *dec_a = NULL;
    HoIDB *dec_b = NULL;
    assert(db_open(&dec_a, ":memory:") == 0);
    assert(db_init_world(dec_a, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(db_open(&dec_b, ":memory:") == 0);
    assert(db_init_world(dec_b, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation dec_ger0 = {0}, dec_ger1 = {0};
    assert(db_get_nation_by_tag(dec_a, "GER", &dec_ger0) == 0);
    assert(engine_enact_decision(dec_a, dec_ger0.id, "UNKNOWN", msg, (int)sizeof(msg)) == -1);
    assert(sqlite3_exec(db_raw_handle(dec_a),
        "UPDATE nations SET political_power = 100.0, stability = 70.0 WHERE tag = 'GER';",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(sqlite3_exec(db_raw_handle(dec_b),
        "UPDATE nations SET political_power = 100.0, stability = 70.0 WHERE tag = 'GER';",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_enact_decision(dec_a, dec_ger0.id, "CIVILIAN_RATION", msg, (int)sizeof(msg)) == 0);
    assert(db_get_nation_by_tag(dec_a, "GER", &dec_ger1) == 0);
    assert(dec_ger1.political_power > 49.99 && dec_ger1.political_power < 50.01);
    assert(dec_ger1.stability > 59.99 && dec_ger1.stability < 60.01);
    assert(db_get_nation_decision_active(db_raw_handle(dec_a), dec_ger0.id, "CIVILIAN_RATION") == 1);
    assert(db_get_nation_decision_days_left(db_raw_handle(dec_a), dec_ger0.id, "CIVILIAN_RATION") == 120);
    assert(engine_enact_decision(dec_a, dec_ger0.id, "CIVILIAN_RATION", msg, (int)sizeof(msg)) == -1);
    DbEvent dec_ev[128];
    int dec_ev_cnt = 0;
    assert(db_load_events(dec_a, dec_ev, 128, &dec_ev_cnt) == 0);
    bool found_dec_ev = false;
    for (int i = 0; i < dec_ev_cnt; i++) {
        if (strcmp(dec_ev[i].event_type, "DECISION") == 0) found_dec_ev = true;
    }
    assert(found_dec_ev);
    assert(engine_step_day(dec_a) == 0);
    assert(db_get_nation_decision_active(db_raw_handle(dec_a), dec_ger0.id, "CIVILIAN_RATION") == 1);
    assert(db_get_nation_decision_days_left(db_raw_handle(dec_a), dec_ger0.id, "CIVILIAN_RATION") == 119);
    assert(engine_step_day(dec_b) == 0);
    DbNationEconomy dec_ea = {0}, dec_eb = {0};
    assert(db_get_nation_economy(dec_a, dec_ger0.id, &dec_ea) == 0);
    assert(db_get_nation_economy(dec_b, dec_ger0.id, &dec_eb) == 0);
    assert(dec_ea.food_stock > dec_eb.food_stock + 0.01);
    for (int d = 0; d < 118; d++) {
        assert(engine_step_day(dec_a) == 0);
    }
    assert(db_get_nation_decision_active(db_raw_handle(dec_a), dec_ger0.id, "CIVILIAN_RATION") == 1);
    assert(db_get_nation_decision_days_left(db_raw_handle(dec_a), dec_ger0.id, "CIVILIAN_RATION") == 1);
    assert(engine_step_day(dec_a) == 0);
    assert(db_get_nation_decision_active(db_raw_handle(dec_a), dec_ger0.id, "CIVILIAN_RATION") == 0);
    assert(db_get_nation_decision_days_left(db_raw_handle(dec_a), dec_ger0.id, "CIVILIAN_RATION") == 0);
    db_close(dec_a);
    db_close(dec_b);

    HoIDB *stv_fed = NULL;
    HoIDB *stv_low = NULL;
    assert(db_open(&stv_fed, ":memory:") == 0);
    assert(db_init_world(stv_fed, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(db_open(&stv_low, ":memory:") == 0);
    assert(db_init_world(stv_low, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    assert(sqlite3_exec(db_raw_handle(stv_fed),
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 21, 30, 0.0, 60.0, 100.0, 1.0, 0),"
        "(6, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(sqlite3_exec(db_raw_handle(stv_low),
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
        "DELETE FROM units;"
        "UPDATE nation_resources SET food_stock = 0.0 WHERE nation_id = 1;"
        "UPDATE nations SET initial_manpower = 10000000 WHERE id = 1;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 21, 30, 0.0, 60.0, 100.0, 1.0, 0),"
        "(6, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(stv_fed) == 0);
    assert(engine_step_day(stv_low) == 0);
    DbUnit sf_u[8], sl_u[8];
    int sf_c = 0, sl_c = 0;
    assert(db_load_units(stv_fed, sf_u, 8, &sf_c) == 0);
    assert(db_load_units(stv_low, sl_u, 8, &sl_c) == 0);
    double sf_def_org = 0.0, sl_def_org = 0.0;
    for (int i = 0; i < sf_c; i++) if (sf_u[i].nation_id == 6) sf_def_org = sf_u[i].org;
    for (int i = 0; i < sl_c; i++) if (sl_u[i].nation_id == 6) sl_def_org = sl_u[i].org;
    assert(sl_def_org > sf_def_org);
    db_close(stv_fed);
    db_close(stv_low);

    HoIDB *ae_db = NULL;
    assert(db_open(&ae_db, ":memory:") == 0);
    assert(db_init_world(ae_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation ae_ger = {0};
    assert(db_get_nation_by_tag(ae_db, "GER", &ae_ger) == 0);
    sqlite3 *ae_conn = db_raw_handle(ae_db);
    assert(sqlite3_exec(ae_conn,
        "UPDATE nation_threat SET threat_level = 0.0;"
        "DELETE FROM diplomacy WHERE relation_type = 'WAR';"
        "DELETE FROM trade_embargoes;",
        NULL, NULL, NULL) == SQLITE_OK);
    sqlite3_stmt *ae_st = NULL;
    assert(sqlite3_prepare_v2(ae_conn,
        "INSERT INTO nation_threat (nation_id, threat_level, threat_delta) VALUES (?1, 65.0, 0.0) "
        "ON CONFLICT(nation_id) DO UPDATE SET threat_level = 65.0;",
        -1, &ae_st, NULL) == SQLITE_OK);
    sqlite3_bind_int(ae_st, 1, ae_ger.id);
    assert(sqlite3_step(ae_st) == SQLITE_DONE);
    sqlite3_finalize(ae_st);
    assert(db_set_game_day(ae_db, 14) == 0);
    assert(engine_step_day(ae_db) == 0);
    DbTradeEmbargo ae_emb[16];
    int ae_emb_cnt = 0;
    assert(db_load_embargoes(ae_conn, ae_emb, 16, &ae_emb_cnt) == 0);
    assert(ae_emb_cnt == 1);
    assert(ae_emb[0].target_id == ae_ger.id);
    assert(ae_emb[0].issuer_id != ae_ger.id);
    db_close(ae_db);

    HoIDB *hw_db = NULL;
    assert(db_open(&hw_db, ":memory:") == 0);
    assert(db_init_world(hw_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation hw_ger = {0}, hw_pol = {0}, hw_eng = {0}, hw_fra = {0};
    assert(db_get_nation_by_tag(hw_db, "GER", &hw_ger) == 0);
    assert(db_get_nation_by_tag(hw_db, "POL", &hw_pol) == 0);
    assert(db_get_nation_by_tag(hw_db, "ENG", &hw_eng) == 0);
    assert(db_get_nation_by_tag(hw_db, "FRA", &hw_fra) == 0);
    char hw_rel[16] = {0};
    assert(db_get_diplomacy_relation(hw_db, hw_ger.id, hw_pol.id, hw_rel, sizeof(hw_rel)) == 0);
    assert(strcmp(hw_rel, "NEUTRAL") == 0);
    assert(db_set_game_day(hw_db, 243) == 0);
    assert(engine_step_day(hw_db) == 0);
    int hw_day = 0;
    char hw_date[32] = {0};
    assert(db_get_game_date(hw_db, &hw_day, hw_date, sizeof(hw_date)) == 0);
    assert(hw_day == 244 && strcmp(hw_date, "01.09.39") == 0);
    assert(db_get_diplomacy_relation(hw_db, hw_ger.id, hw_pol.id, hw_rel, sizeof(hw_rel)) == 0);
    assert(strcmp(hw_rel, "WAR") == 0);
    assert(db_get_diplomacy_relation(hw_db, hw_ger.id, hw_eng.id, hw_rel, sizeof(hw_rel)) == 0);
    assert(strcmp(hw_rel, "WAR") == 0);
    assert(db_get_diplomacy_relation(hw_db, hw_ger.id, hw_fra.id, hw_rel, sizeof(hw_rel)) == 0);
    assert(strcmp(hw_rel, "WAR") == 0);
    DbEvent hw_ev[128];
    int hw_ev_cnt = 0;
    assert(db_load_events(hw_db, hw_ev, 128, &hw_ev_cnt) == 0);
    bool found_hw_ev = false;
    for (int i = 0; i < hw_ev_cnt; i++) {
        if (strcmp(hw_ev[i].event_type, "WAR") == 0 &&
            strstr(hw_ev[i].description, "01.09.39: Germany invades Poland") != NULL) {
            found_hw_ev = true;
        }
    }
    assert(found_hw_ev);
    db_close(hw_db);

    HoIDB *bal_db = NULL;
    assert(db_open(&bal_db, ":memory:") == 0);
    assert(db_init_world(bal_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation bal_pol = {0}, bal_ger = {0}, bal_sov = {0};
    assert(db_get_nation_by_tag(bal_db, "POL", &bal_pol) == 0);
    assert(db_get_nation_by_tag(bal_db, "GER", &bal_ger) == 0);
    assert(db_get_nation_by_tag(bal_db, "SOV", &bal_sov) == 0);
    assert(!bal_pol.is_player);
    assert(engine_step_day(bal_db) == 0);
    int bal_lvl = -1;
    double bal_prog = -1.0;
    assert(db_get_nation_tech_entry(db_raw_handle(bal_db), bal_pol.id, "MIL_INF_KIT", &bal_lvl, &bal_prog) == 0);
    assert(bal_lvl == 0 && bal_prog > 0.0);
    DbConstructionItem bal_cq[16];
    int bal_cq_cnt = 0;
    assert(db_load_construction_queue(bal_db, bal_pol.id, bal_cq, 16, &bal_cq_cnt) == 0);
    assert(bal_cq_cnt >= 1);
    db_close(bal_db);

    HoIDB *mp_db = NULL;
    assert(db_open(&mp_db, ":memory:") == 0);
    assert(db_init_world(mp_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation mp_pol = {0};
    assert(db_get_nation_by_tag(mp_db, "POL", &mp_pol) == 0);
    assert(!mp_pol.is_player);
    assert(sqlite3_exec(db_raw_handle(mp_db),
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(6, 1, 31, 80, 0.55, 60.0, 100.0, 1.0, 0),"
        "(6, 1, 30, NULL, 0.0, 5.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(engine_step_day(mp_db) == 0);
    DbUnit mp_u[8];
    int mp_uc = 0;
    assert(db_load_units(mp_db, mp_u, 8, &mp_uc) == 0);
    assert(mp_uc == 2);
    for (int i = 0; i < mp_uc; i++) {
        if (mp_u[i].province_id == 31) {
            assert(mp_u[i].target_province_id == 80);
            assert(mp_u[i].move_progress > 0.55);
        } else if (mp_u[i].province_id == 30) {
            assert(mp_u[i].target_province_id == 0);
        }
    }
    db_close(mp_db);

    HoIDB *cap_db = NULL;
    assert(db_open(&cap_db, ":memory:") == 0);
    assert(db_init_world(cap_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
    DbNation cap_pol = {0}, cap_ger = {0}, cap_sov = {0};
    assert(db_get_nation_by_tag(cap_db, "POL", &cap_pol) == 0);
    assert(db_get_nation_by_tag(cap_db, "GER", &cap_ger) == 0);
    assert(db_get_nation_by_tag(cap_db, "SOV", &cap_sov) == 0);
    assert(cap_ger.id < cap_sov.id);
    sqlite3 *cap_conn = db_raw_handle(cap_db);
    assert(sqlite3_exec(cap_conn,
        "DELETE FROM units;"
        "UPDATE nations SET morale = 10.0 WHERE tag = 'POL';",
        NULL, NULL, NULL) == SQLITE_OK);
    int cap_a1 = cap_ger.id < cap_pol.id ? cap_ger.id : cap_pol.id;
    int cap_b1 = cap_ger.id < cap_pol.id ? cap_pol.id : cap_ger.id;
    int cap_a2 = cap_sov.id < cap_pol.id ? cap_sov.id : cap_pol.id;
    int cap_b2 = cap_sov.id < cap_pol.id ? cap_pol.id : cap_sov.id;
    sqlite3_stmt *cap_st = NULL;
    assert(sqlite3_prepare_v2(cap_conn,
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES (?1, ?2, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;",
        -1, &cap_st, NULL) == SQLITE_OK);
    sqlite3_bind_int(cap_st, 1, cap_a1);
    sqlite3_bind_int(cap_st, 2, cap_b1);
    assert(sqlite3_step(cap_st) == SQLITE_DONE);
    sqlite3_reset(cap_st);
    sqlite3_bind_int(cap_st, 1, cap_a2);
    sqlite3_bind_int(cap_st, 2, cap_b2);
    assert(sqlite3_step(cap_st) == SQLITE_DONE);
    sqlite3_finalize(cap_st);
    assert(db_set_province_controller(cap_db, 31, cap_sov.id) == 0);
    assert(db_set_province_controller(cap_db, 32, cap_sov.id) == 0);
    assert(db_set_province_controller(cap_db, 30, cap_ger.id) == 0);
    assert(engine_step_day(cap_db) == 0);
    DbProvince cap_provs[256];
    int cap_pcnt = 0;
    assert(db_load_provinces(cap_db, cap_provs, 256, &cap_pcnt) == 0);
    int pol_held_by_sov = 0;
    int pol_held_by_ger = 0;
    for (int i = 0; i < cap_pcnt; i++) {
        if (cap_provs[i].id == 31 || cap_provs[i].id == 32 || cap_provs[i].id == 79 ||
            cap_provs[i].id == 80 || cap_provs[i].id == 81) {
            assert(cap_provs[i].controller_id == cap_sov.id);
            pol_held_by_sov++;
        } else if (cap_provs[i].id == 30) {
            assert(cap_provs[i].controller_id == cap_ger.id);
            pol_held_by_ger++;
        }
    }
    assert(pol_held_by_sov == 5);
    assert(pol_held_by_ger == 1);
    db_close(cap_db);

    {
        HoIDB *ft_db = NULL;
        assert(db_open(&ft_db, ":memory:") == 0);
        assert(db_init_world(ft_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation ft_den = {0}, ft_swe = {0};
        assert(db_get_nation_by_tag(ft_db, "DEN", &ft_den) == 0);
        assert(db_get_nation_by_tag(ft_db, "SWE", &ft_swe) == 0);
        assert(!ft_den.is_player);
        sqlite3 *ft_conn = db_raw_handle(ft_db);
        assert(sqlite3_exec(ft_conn,
            "DELETE FROM trade_contracts;"
            "DELETE FROM trade_embargoes;"
            "DELETE FROM diplomacy WHERE relation_type = 'WAR';"
            "UPDATE nation_resources SET food_stock = 20.0, budget_treasury = 100.0 "
            "WHERE nation_id = (SELECT id FROM nations WHERE tag = 'DEN');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(ft_db, 14) == 0);
        assert(engine_step_day(ft_db) == 0);
        DbTradeContract ft_list[64];
        int ft_cnt = 0;
        assert(db_load_trade_contracts(ft_conn, ft_list, 64, &ft_cnt) == 0);
        bool den_bought_food = false;
        for (int i = 0; i < ft_cnt; i++) {
            if (ft_list[i].buyer_id == ft_den.id &&
                strcmp(ft_list[i].resource_type, "FOOD") == 0 &&
                ft_list[i].amount >= 1 && ft_list[i].amount <= 6) {
                den_bought_food = true;
            }
        }
        assert(den_bought_food);
        db_close(ft_db);
    }

    {
        HoIDB *ed_db = NULL;
        assert(db_open(&ed_db, ":memory:") == 0);
        assert(db_init_world(ed_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation ed_swe = {0}, ed_den = {0};
        assert(db_get_nation_by_tag(ed_db, "SWE", &ed_swe) == 0);
        assert(db_get_nation_by_tag(ed_db, "DEN", &ed_den) == 0);
        assert(engine_set_embargo(ed_db, ed_swe.id, ed_den.id, 1, msg, (int)sizeof(msg)) == 0);
        assert(engine_set_embargo(ed_db, ed_swe.id, ed_den.id, 1, msg, (int)sizeof(msg)) == 0);
        assert(engine_set_embargo(ed_db, ed_swe.id, ed_den.id, 0, msg, (int)sizeof(msg)) == 0);
        assert(engine_set_embargo(ed_db, ed_swe.id, ed_den.id, 0, msg, (int)sizeof(msg)) == 0);
        DbEvent ed_ev[128];
        int ed_ev_cnt = 0;
        assert(db_load_events(ed_db, ed_ev, 128, &ed_ev_cnt) == 0);
        int emb_ev_count = 0;
        for (int i = 0; i < ed_ev_cnt; i++) {
            if (strcmp(ed_ev[i].event_type, "EMBARGO") == 0) {
                emb_ev_count++;
            }
        }
        assert(emb_ev_count == 1);
        db_close(ed_db);
    }

    {
        HoIDB *at_db = NULL;
        assert(db_open(&at_db, ":memory:") == 0);
        assert(db_init_world(at_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation at_pol = {0};
        assert(db_get_nation_by_tag(at_db, "POL", &at_pol) == 0);
        assert(!at_pol.is_player);
        sqlite3 *at_conn = db_raw_handle(at_db);
        assert(sqlite3_exec(at_conn,
            "DELETE FROM units WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');"
            "DELETE FROM training_queue WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');"
            "UPDATE nations SET initial_manpower = 100000, manpower = 80000 WHERE tag = 'POL';"
            "UPDATE equipment_stockpile SET inf_kit = 3000.0, trucks = 20.0, tanks = 10.0 "
            "WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(at_db, 16) == 0);
        assert(engine_step_day(at_db) == 0);
        DbTrainingItem at_tq[32];
        int at_tq_cnt = 0;
        assert(db_load_training_queue(at_db, at_pol.id, at_tq, 32, &at_tq_cnt) == 0);
        assert(at_tq_cnt == 1);

        assert(sqlite3_exec(at_conn,
            "UPDATE nations SET manpower = 25000 WHERE tag = 'POL';"
            "UPDATE equipment_stockpile SET inf_kit = 3000.0 "
            "WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(at_db, 31) == 0);
        assert(engine_step_day(at_db) == 0);
        assert(db_load_training_queue(at_db, at_pol.id, at_tq, 32, &at_tq_cnt) == 0);
        assert(at_tq_cnt == 1);

        assert(sqlite3_exec(at_conn,
            "UPDATE nations SET manpower = 80000 WHERE tag = 'POL';"
            "UPDATE equipment_stockpile SET inf_kit = 1100.0 "
            "WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(at_db, 46) == 0);
        assert(engine_step_day(at_db) == 0);
        assert(db_load_training_queue(at_db, at_pol.id, at_tq, 32, &at_tq_cnt) == 0);
        assert(at_tq_cnt == 1);
        db_close(at_db);
    }

    {
        HoIDB *tc_db = NULL;
        assert(db_open(&tc_db, ":memory:") == 0);
        assert(db_init_world(tc_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation tc_swe = {0}, tc_den = {0}, tc_ger = {0};
        assert(db_get_nation_by_tag(tc_db, "SWE", &tc_swe) == 0);
        assert(db_get_nation_by_tag(tc_db, "DEN", &tc_den) == 0);
        assert(db_get_nation_by_tag(tc_db, "GER", &tc_ger) == 0);
        sqlite3 *tc_conn = db_raw_handle(tc_db);
        assert(engine_set_trade_contract(tc_db, tc_den.id, tc_swe.id, "RAW", 2, msg, (int)sizeof(msg)) == 0);
        sqlite3_stmt *tc_st = NULL;
        assert(sqlite3_prepare_v2(tc_conn,
            "UPDATE provinces SET controller_id = ?1 WHERE controller_id = ?2;",
            -1, &tc_st, NULL) == SQLITE_OK);
        sqlite3_bind_int(tc_st, 1, tc_ger.id);
        sqlite3_bind_int(tc_st, 2, tc_swe.id);
        assert(sqlite3_step(tc_st) == SQLITE_DONE);
        sqlite3_finalize(tc_st);
        DbNationEconomy tc_swe_before = {0}, tc_swe_after = {0};
        assert(db_get_nation_economy(tc_db, tc_swe.id, &tc_swe_before) == 0);
        assert(tc_swe_before.provinces_controlled == 0);
        assert(engine_step_day(tc_db) == 0);
        DbTradeContract tc_list[16];
        int tc_cnt = 0;
        assert(db_load_trade_contracts(tc_conn, tc_list, 16, &tc_cnt) == 0);
        assert(tc_cnt == 0);
        assert(db_get_nation_economy(tc_db, tc_swe.id, &tc_swe_after) == 0);
        assert(tc_swe_after.budget_treasury == tc_swe_before.budget_treasury);
        db_close(tc_db);
    }

    {
        HoIDB *fc_db = NULL;
        assert(db_open(&fc_db, ":memory:") == 0);
        assert(db_init_world(fc_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation fc_den = {0}, fc_swe = {0};
        assert(db_get_nation_by_tag(fc_db, "DEN", &fc_den) == 0);
        assert(db_get_nation_by_tag(fc_db, "SWE", &fc_swe) == 0);
        sqlite3 *fc_conn = db_raw_handle(fc_db);
        assert(sqlite3_exec(fc_conn,
            "DELETE FROM trade_contracts;"
            "DELETE FROM trade_embargoes;"
            "DELETE FROM diplomacy WHERE relation_type = 'WAR';"
            "UPDATE nation_resources SET food_stock = 130.0, budget_treasury = 200.0 "
            "WHERE nation_id = (SELECT id FROM nations WHERE tag = 'DEN');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_upsert_trade_contract(fc_conn, fc_den.id, fc_swe.id, "FOOD", 4, 0.70) == 0);
        assert(db_set_game_day(fc_db, 14) == 0);
        assert(engine_step_day(fc_db) == 0);
        DbTradeContract fc_list[32];
        int fc_cnt = 0;
        assert(db_load_trade_contracts(fc_conn, fc_list, 32, &fc_cnt) == 0);
        int found_amt = -1;
        for (int i = 0; i < fc_cnt; i++) {
            if (fc_list[i].buyer_id == fc_den.id &&
                fc_list[i].seller_id == fc_swe.id &&
                strcmp(fc_list[i].resource_type, "FOOD") == 0) {
                found_amt = fc_list[i].amount;
            }
        }
        assert(found_amt == 2);
        assert(sqlite3_exec(fc_conn,
            "UPDATE nation_resources SET food_stock = 130.0 "
            "WHERE nation_id = (SELECT id FROM nations WHERE tag = 'DEN');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(fc_db, 29) == 0);
        assert(engine_step_day(fc_db) == 0);
        assert(db_load_trade_contracts(fc_conn, fc_list, 32, &fc_cnt) == 0);
        bool still_exists = false;
        for (int i = 0; i < fc_cnt; i++) {
            if (fc_list[i].buyer_id == fc_den.id &&
                fc_list[i].seller_id == fc_swe.id &&
                strcmp(fc_list[i].resource_type, "FOOD") == 0) {
                still_exists = true;
            }
        }
        assert(!still_exists);
        db_close(fc_db);
    }

    {
        HoIDB *ea_db = NULL;
        assert(db_open(&ea_db, ":memory:") == 0);
        assert(db_init_world(ea_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation ea_swe = {0}, ea_den = {0}, ea_ger = {0};
        assert(db_get_nation_by_tag(ea_db, "SWE", &ea_swe) == 0);
        assert(db_get_nation_by_tag(ea_db, "DEN", &ea_den) == 0);
        assert(db_get_nation_by_tag(ea_db, "GER", &ea_ger) == 0);
        sqlite3 *ea_conn = db_raw_handle(ea_db);
        assert(sqlite3_exec(ea_conn,
            "UPDATE nations SET political_power = 100.0 WHERE tag = 'SWE';",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(engine_set_diplomacy(ea_db, ea_swe.id, ea_den.id, "ALLIANCE", msg, sizeof(msg)) == 0);
        assert(engine_set_embargo(ea_db, ea_swe.id, ea_den.id, 1, msg, (int)sizeof(msg)) == -1);
        assert(sqlite3_exec(ea_conn,
            "UPDATE nation_threat SET threat_level = 0.0;"
            "DELETE FROM diplomacy WHERE relation_type = 'WAR';"
            "DELETE FROM trade_embargoes;"
            "UPDATE diplomacy SET opinion = 25 WHERE relation_type != 'WAR';",
            NULL, NULL, NULL) == SQLITE_OK);
        sqlite3_stmt *ea_st = NULL;
        assert(sqlite3_prepare_v2(ea_conn,
            "INSERT INTO nation_threat (nation_id, threat_level, threat_delta) VALUES (?1, 65.0, 0.0) "
            "ON CONFLICT(nation_id) DO UPDATE SET threat_level = 65.0;",
            -1, &ea_st, NULL) == SQLITE_OK);
        sqlite3_bind_int(ea_st, 1, ea_ger.id);
        assert(sqlite3_step(ea_st) == SQLITE_DONE);
        sqlite3_finalize(ea_st);
        DbNation ea_all[64];
        int ea_ncnt = 0;
        assert(db_load_nations(ea_db, ea_all, 64, &ea_ncnt) == 0);
        assert(sqlite3_prepare_v2(ea_conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES (?1, ?2, 'NEUTRAL', 25) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'NEUTRAL', opinion = 25;",
            -1, &ea_st, NULL) == SQLITE_OK);
        for (int i = 0; i < ea_ncnt; i++) {
            if (ea_all[i].id == ea_ger.id) continue;
            int a = ea_all[i].id < ea_ger.id ? ea_all[i].id : ea_ger.id;
            int b = ea_all[i].id < ea_ger.id ? ea_ger.id : ea_all[i].id;
            sqlite3_reset(ea_st);
            sqlite3_bind_int(ea_st, 1, a);
            sqlite3_bind_int(ea_st, 2, b);
            assert(sqlite3_step(ea_st) == SQLITE_DONE);
        }
        sqlite3_finalize(ea_st);
        assert(db_set_game_day(ea_db, 14) == 0);
        assert(engine_step_day(ea_db) == 0);
        DbTradeEmbargo ea_emb[16];
        int ea_emb_cnt = 0;
        assert(db_load_embargoes(ea_conn, ea_emb, 16, &ea_emb_cnt) == 0);
        assert(ea_emb_cnt == 0);
        db_close(ea_db);
    }

    {
        HoIDB *aa_db = NULL;
        assert(db_open(&aa_db, ":memory:") == 0);
        assert(db_init_world(aa_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation aa_pol = {0}, aa_ger = {0};
        assert(db_get_nation_by_tag(aa_db, "POL", &aa_pol) == 0);
        assert(db_get_nation_by_tag(aa_db, "GER", &aa_ger) == 0);
        assert(!aa_pol.is_player);
        sqlite3 *aa_conn = db_raw_handle(aa_db);
        assert(sqlite3_exec(aa_conn,
            "DELETE FROM units WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');"
            "DELETE FROM armies WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');"
            "DELETE FROM training_queue WHERE nation_id = (SELECT id FROM nations WHERE tag = 'POL');"
            "INSERT INTO training_queue (nation_id, template_id, deploy_province_id, alloc_inf_kit, alloc_truck, alloc_tank, req_inf_kit, req_truck, req_tank, training_progress, created_day) "
            "VALUES ((SELECT id FROM nations WHERE tag = 'POL'), 1, 30, 1000, 0, 0, 1000, 0, 0, 100.0, 1);"
            "UPDATE nation_threat SET threat_level = 55.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'GER');",
            NULL, NULL, NULL) == SQLITE_OK);
        int aa_a = aa_pol.id < aa_ger.id ? aa_pol.id : aa_ger.id;
        int aa_b = aa_pol.id < aa_ger.id ? aa_ger.id : aa_pol.id;
        sqlite3_stmt *aa_st = NULL;
        assert(sqlite3_prepare_v2(aa_conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES (?1, ?2, 'WAR', -100) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;",
            -1, &aa_st, NULL) == SQLITE_OK);
        sqlite3_bind_int(aa_st, 1, aa_a);
        sqlite3_bind_int(aa_st, 2, aa_b);
        assert(sqlite3_step(aa_st) == SQLITE_DONE);
        sqlite3_finalize(aa_st);
        assert(db_set_game_day(aa_db, 16) == 0);
        assert(engine_step_day(aa_db) == 0);
        DbTrainingItem aa_tq[16];
        int aa_tq_cnt = 0;
        assert(db_load_training_queue(aa_db, aa_pol.id, aa_tq, 16, &aa_tq_cnt) == 0);
        for (int i = 0; i < aa_tq_cnt; i++) {
            assert(aa_tq[i].training_progress < 100.0);
        }
        DbArmy aa_armies[16];
        int aa_acnt = 0;
        assert(db_load_armies(aa_conn, aa_pol.id, aa_armies, 16, &aa_acnt) == 0);
        assert(aa_acnt >= 1);
        DbUnit aa_units[512];
        int aa_ucnt = 0;
        assert(db_load_units(aa_db, aa_units, 512, &aa_ucnt) == 0);
        bool pol_unit_in_army = false;
        for (int i = 0; i < aa_ucnt; i++) {
            if (aa_units[i].nation_id == aa_pol.id && aa_units[i].army_id == aa_armies[0].id) {
                pol_unit_in_army = true;
            }
        }
        assert(pol_unit_in_army);
        DbArmyFrontline aa_fls[16];
        int aa_fl_cnt = 0;
        assert(db_load_army_frontlines(aa_conn, aa_pol.id, aa_fls, 16, &aa_fl_cnt) == 0);
        assert(aa_fl_cnt >= 1);
        assert(aa_fls[0].army_id == aa_armies[0].id);
        assert(aa_fls[0].target_nation_id == aa_ger.id);
        db_close(aa_db);
    }

    {
        HoIDB *cap_db = NULL;
        assert(db_open(&cap_db, ":memory:") == 0);
        assert(db_init_world(cap_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation cap_swe = {0};
        assert(db_get_nation_by_tag(cap_db, "SWE", &cap_swe) == 0);
        assert(!cap_swe.is_player);
        sqlite3 *cap_conn = db_raw_handle(cap_db);
        assert(sqlite3_exec(cap_conn,
            "DELETE FROM units WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
            "DELETE FROM training_queue WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
            "UPDATE nations SET manpower = 500000, initial_manpower = 500000 WHERE tag = 'SWE';"
            "UPDATE equipment_stockpile SET inf_kit = 20000.0, trucks = 5000.0, tanks = 5000.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
            "UPDATE nation_resources SET food_stock = 200.0, budget_treasury = 500.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
            "UPDATE provinces SET controller_id = 1 WHERE controller_id = (SELECT id FROM nations WHERE tag = 'SWE') AND id NOT IN (49, 50, 51);"
            "UPDATE provinces SET controller_id = (SELECT id FROM nations WHERE tag = 'SWE'), terrain = 'MOUNTAIN', factories_civ = 10, factories_mil = 10 WHERE id IN (49, 50, 51);"
            "UPDATE nations SET capital_province_id = 49, manpower = 300000, initial_manpower = 300000 WHERE tag = 'SWE';",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(sqlite3_exec(cap_conn,
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "((SELECT id FROM nations WHERE tag = 'SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "((SELECT id FROM nations WHERE tag = 'SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "((SELECT id FROM nations WHERE tag = 'SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "((SELECT id FROM nations WHERE tag = 'SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "((SELECT id FROM nations WHERE tag = 'SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "((SELECT id FROM nations WHERE tag = 'SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(cap_db, 16) == 0);
        assert(engine_step_day(cap_db) == 0);
        DbTrainingItem cap_tq[16];
        int cap_tq_cnt = 0;
        assert(db_load_training_queue(cap_db, cap_swe.id, cap_tq, 16, &cap_tq_cnt) == 0);
        assert(cap_tq_cnt == 0);

        assert(sqlite3_exec(cap_conn,
            "DELETE FROM units WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
            "DELETE FROM training_queue WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
            "UPDATE provinces SET terrain = 'MOUNTAIN', factories_civ = 0, factories_mil = 10 WHERE id IN (49, 50, 51);"
            "UPDATE nations SET manpower = 1200000, initial_manpower = 1200000 WHERE tag = 'SWE';"
            "UPDATE nation_resources SET food_stock = 200.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(cap_db, 16) == 0);
        assert(engine_step_day(cap_db) == 0);
        assert(db_load_training_queue(cap_db, cap_swe.id, cap_tq, 16, &cap_tq_cnt) == 0);
        assert(cap_tq_cnt == 0);

        assert(sqlite3_exec(cap_conn,
            "UPDATE provinces SET terrain = 'PLAINS', factories_civ = 0, factories_mil = 10 WHERE id IN (49, 50, 51);"
            "UPDATE nations SET manpower = 100000, initial_manpower = 100000 WHERE tag = 'SWE';"
            "UPDATE nation_resources SET food_stock = 200.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "((SELECT id FROM nations WHERE tag = 'SWE'), 1, 49, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(cap_db, 16) == 0);
        assert(engine_step_day(cap_db) == 0);
        assert(db_load_training_queue(cap_db, cap_swe.id, cap_tq, 16, &cap_tq_cnt) == 0);
        assert(cap_tq_cnt == 0);

        assert(sqlite3_exec(cap_conn,
            "DELETE FROM units WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
            "UPDATE provinces SET terrain = 'PLAINS', factories_civ = 10, factories_mil = 10 WHERE id IN (49, 50, 51);"
            "UPDATE nations SET manpower = 100000, initial_manpower = 100000 WHERE tag = 'SWE';"
            "UPDATE nation_resources SET food_stock = 200.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_set_game_day(cap_db, 16) == 0);
        assert(engine_step_day(cap_db) == 0);
        assert(db_load_training_queue(cap_db, cap_swe.id, cap_tq, 16, &cap_tq_cnt) == 0);
        assert(cap_tq_cnt >= 1 && cap_tq_cnt <= 4);
        db_close(cap_db);
    }

    {
        HoIDB *cov_db = NULL;
        assert(db_open(&cov_db, ":memory:") == 0);
        assert(db_init_world(cov_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation cov_ger = {0}, cov_pol = {0};
        assert(db_get_nation_by_tag(cov_db, "GER", &cov_ger) == 0);
        assert(db_get_nation_by_tag(cov_db, "POL", &cov_pol) == 0);
        sqlite3 *cov_conn = db_raw_handle(cov_db);
        assert(sqlite3_exec(cov_conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
            "(1, 6, 'WAR', -100) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
            "DELETE FROM province_neighbors;"
            "INSERT INTO province_neighbors (province_a_id, province_b_id, has_river) VALUES "
            "(16, 17, 0),(17, 16, 0),(17, 18, 0),(18, 17, 0),(18, 19, 0),(19, 18, 0),"
            "(16, 30, 0),(30, 16, 0),(17, 30, 0),(30, 17, 0),(18, 30, 0),(30, 18, 0),(19, 30, 0),(30, 19, 0);"
            "UPDATE provinces SET controller_id = 1 WHERE id IN (16, 17, 18, 19);"
            "UPDATE provinces SET controller_id = 6 WHERE id = 30;"
            "DELETE FROM units;"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
            NULL, NULL, NULL) == SQLITE_OK);
        DbUnit cov_u[8];
        int cov_ucnt = 0;
        assert(db_load_units(cov_db, cov_u, 8, &cov_ucnt) == 0);
        assert(cov_ucnt == 4);
        int cov_uids[4];
        for (int i = 0; i < 4; i++) cov_uids[i] = cov_u[i].id;
        int cov_army = 0;
        assert(db_create_army(cov_conn, cov_ger.id, "Cover Army", "#C94A38", &cov_army) == 0);
        assert(db_assign_units_to_army(cov_conn, cov_ger.id, cov_uids, 4, cov_army) == 0);
        assert(engine_distribute_army_to_frontline(cov_db, cov_ger.id, cov_army, cov_pol.id, msg, (int)sizeof(msg)) == 0);
        assert(db_load_units(cov_db, cov_u, 8, &cov_ucnt) == 0);
        int dest_counts[25] = {0};
        for (int i = 0; i < cov_ucnt; i++) {
            int final_p = cov_u[i].target_province_id > 0 ? cov_u[i].target_province_id : cov_u[i].province_id;
            int wps[16];
            int wp_cnt = 0;
            if (db_load_unit_waypoints(cov_conn, cov_u[i].id, wps, 16, &wp_cnt) == 0 && wp_cnt > 0) {
                final_p = wps[wp_cnt - 1];
            }
            assert(final_p >= 16 && final_p <= 19);
            dest_counts[final_p]++;
        }
        assert(dest_counts[16] == 1 && dest_counts[17] == 1 && dest_counts[18] == 1 && dest_counts[19] == 1);

        assert(sqlite3_exec(cov_conn,
            "DELETE FROM unit_waypoints;"
            "DELETE FROM units;"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(1, 1, 17, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(db_load_units(cov_db, cov_u, 8, &cov_ucnt) == 0);
        assert(cov_ucnt == 3);
        int cov_uids2[3];
        for (int i = 0; i < 3; i++) cov_uids2[i] = cov_u[i].id;
        assert(db_assign_units_to_army(cov_conn, cov_ger.id, cov_uids2, 3, cov_army) == 0);
        assert(engine_distribute_army_to_frontline(cov_db, cov_ger.id, cov_army, cov_pol.id, msg, (int)sizeof(msg)) == 0);
        assert(db_load_units(cov_db, cov_u, 8, &cov_ucnt) == 0);
        int dest_counts2[25] = {0};
        for (int i = 0; i < cov_ucnt; i++) {
            int final_p = cov_u[i].target_province_id > 0 ? cov_u[i].target_province_id : cov_u[i].province_id;
            int wps[16];
            int wp_cnt = 0;
            if (db_load_unit_waypoints(cov_conn, cov_u[i].id, wps, 16, &wp_cnt) == 0 && wp_cnt > 0) {
                final_p = wps[wp_cnt - 1];
            }
            assert(final_p >= 16 && final_p <= 19);
            dest_counts2[final_p]++;
        }
        assert(dest_counts2[16] == 1 && dest_counts2[17] == 1);
        assert(dest_counts2[18] + dest_counts2[19] == 1);
        assert(dest_counts2[18] <= 1 && dest_counts2[19] <= 1);
        db_close(cov_db);
    }

    {
        HoIDB *sp_db = NULL;
        assert(db_open(&sp_db, ":memory:") == 0);
        assert(db_init_world(sp_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation sp_ger = {0}, sp_fra = {0};
        assert(db_get_nation_by_tag(sp_db, "GER", &sp_ger) == 0);
        assert(db_get_nation_by_tag(sp_db, "FRA", &sp_fra) == 0);
        sqlite3 *sp_conn = db_raw_handle(sp_db);
        assert(sqlite3_exec(sp_conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
            "(1, 3, 'WAR', -100) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
            "DELETE FROM units;"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "(3, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 1);",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(engine_step_day(sp_db) == 0);
        DbProvince sp_provs[256];
        int sp_pcnt = 0;
        assert(db_load_provinces(sp_db, sp_provs, 256, &sp_pcnt) == 0);
        int p16_ctrl = 0;
        for (int i = 0; i < sp_pcnt; i++) {
            if (sp_provs[i].id == 16) p16_ctrl = sp_provs[i].controller_id;
        }
        assert(p16_ctrl == sp_fra.id);

        assert(sqlite3_exec(sp_conn,
            "UPDATE provinces SET controller_id = 1 WHERE id = 16;"
            "DELETE FROM units;"
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
            "(1, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 0),"
            "(3, 1, 16, NULL, 0.0, 60.0, 100.0, 1.0, 1);",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(engine_step_day(sp_db) == 0);
        DbUnit sp_u[8];
        int sp_ucnt = 0;
        assert(db_load_units(sp_db, sp_u, 8, &sp_ucnt) == 0);
        int fought = 0;
        for (int i = 0; i < sp_ucnt; i++) {
            if (sp_u[i].province_id == 16 && sp_u[i].org < sp_u[i].max_org - 0.5) fought++;
        }
        assert(fought == 2);
        db_close(sp_db);
    }

    {
        HoIDB *cta_db = NULL;
        assert(db_open(&cta_db, ":memory:") == 0);
        assert(db_init_world(cta_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation cta_swe = {0}, cta_den = {0}, cta_nor = {0};
        assert(db_get_nation_by_tag(cta_db, "SWE", &cta_swe) == 0);
        assert(db_get_nation_by_tag(cta_db, "DEN", &cta_den) == 0);
        assert(db_get_nation_by_tag(cta_db, "NOR", &cta_nor) == 0);
        sqlite3 *cta_conn = db_raw_handle(cta_db);
        assert(sqlite3_exec(cta_conn,
            "UPDATE nations SET political_power = 200.0 WHERE tag IN ('SWE', 'DEN', 'NOR');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(engine_set_diplomacy(cta_db, cta_swe.id, cta_den.id, "ALLIANCE", msg, sizeof(msg)) == 0);
        assert(engine_set_diplomacy(cta_db, cta_nor.id, cta_swe.id, "WAR", msg, sizeof(msg)) == 0);
        char cta_rel[16] = {0};
        assert(db_get_diplomacy_relation(cta_db, cta_den.id, cta_nor.id, cta_rel, sizeof(cta_rel)) == 0);
        assert(strcmp(cta_rel, "WAR") == 0);
        sqlite3_stmt *s_ev = NULL;
        int cta_war_ev = 0;
        assert(sqlite3_prepare_v2(cta_conn,
                "SELECT COUNT(*) FROM event_log WHERE event_type = 'WAR' AND description LIKE '%joins the war alongside%';",
                -1, &s_ev, NULL) == SQLITE_OK);
        if (sqlite3_step(s_ev) == SQLITE_ROW) {
            cta_war_ev = sqlite3_column_int(s_ev, 0);
        }
        sqlite3_finalize(s_ev);
        assert(cta_war_ev >= 1);
        db_close(cta_db);
    }

    {
        HoIDB *bloc_db = NULL;
        assert(db_open(&bloc_db, ":memory:") == 0);
        assert(db_init_world(bloc_db, "sql/schema.sql", "sql/seed_europe.sql") == 0);
        DbNation b_ger = {0}, b_eng = {0}, b_fra = {0}, b_bel = {0};
        assert(db_get_nation_by_tag(bloc_db, "GER", &b_ger) == 0);
        assert(db_get_nation_by_tag(bloc_db, "ENG", &b_eng) == 0);
        assert(db_get_nation_by_tag(bloc_db, "FRA", &b_fra) == 0);
        assert(db_get_nation_by_tag(bloc_db, "BEL", &b_bel) == 0);
        sqlite3 *bloc_conn = db_raw_handle(bloc_db);
        assert(sqlite3_exec(bloc_conn,
            "UPDATE nations SET political_power = 200.0 WHERE tag IN ('GER', 'ENG', 'FRA', 'BEL');",
            NULL, NULL, NULL) == SQLITE_OK);
        assert(engine_set_diplomacy(bloc_db, b_ger.id, b_eng.id, "WAR", msg, sizeof(msg)) == 0);
        assert(engine_set_diplomacy(bloc_db, b_bel.id, b_eng.id, "ALLIANCE", msg, sizeof(msg)) == 0);
        char b_rel[16] = {0};
        assert(db_get_diplomacy_relation(bloc_db, b_eng.id, b_fra.id, b_rel, sizeof(b_rel)) == 0);
        assert(strcmp(b_rel, "ALLIANCE") == 0);
        assert(db_get_diplomacy_relation(bloc_db, b_bel.id, b_fra.id, b_rel, sizeof(b_rel)) == 0);
        assert(strcmp(b_rel, "ALLIANCE") == 0);
        assert(db_get_diplomacy_relation(bloc_db, b_bel.id, b_ger.id, b_rel, sizeof(b_rel)) == 0);
        assert(strcmp(b_rel, "WAR") == 0);
        sqlite3_stmt *s_bev = NULL;
        int b_war_ev = 0;
        assert(sqlite3_prepare_v2(bloc_conn,
                "SELECT COUNT(*) FROM event_log WHERE event_type = 'WAR' AND description LIKE '%Belgium joins the war%';",
                -1, &s_bev, NULL) == SQLITE_OK);
        if (sqlite3_step(s_bev) == SQLITE_ROW) {
            b_war_ev = sqlite3_column_int(s_bev, 0);
        }
        sqlite3_finalize(s_bev);
        assert(b_war_ev >= 1);
        db_close(bloc_db);
    }

    db_close(db);
    printf("Stage 3 & 4 engine tests passed: date=%s, Krakow captured, war summary (GER losses=%d, sides=%d vs %d), stacked combat/lethal pocket/equip OK.\n",
           date_str, side_a[0].manpower_lost, ca, cb);
    return 0;
}
