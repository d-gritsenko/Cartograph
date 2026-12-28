#include "db/db.h"
#include "engine/engine.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const char *db_path = "build/test_engine.db";
    remove(db_path);
    remove("build/test_engine.db-wal");
    remove("build/test_engine.db-shm");

    HoIDB *db = NULL;
    assert(db_open(&db, db_path) == 0);
    assert(db_init_world(db, "sql/schema.sql", "sql/seed_europe.sql") == 0);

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
    assert(silesia_cnt == 3);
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
    assert(tq[0].training_progress >= 20.0);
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

    
    assert(db_get_equipment_stock(db, ger.id, &eq_after) == 0);
    assert(eq_after.inf_kit >= 0.0 && eq_after.trucks >= 0.0 && eq_after.tanks >= 0.0);
    (void)eq_before;

    int day = 0;
    char date_str[32] = {0};
    assert(db_get_game_date(db, &day, date_str, sizeof(date_str)) == 0);
    assert(day == 11);
    assert(strcmp(date_str, "11.09.39") == 0);

    DbProvince provs[128];
    int pcount = 0;
    assert(db_load_provinces(db, provs, 128, &pcount) == 0);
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
    assert(db_get_game_date(db, &day, date_str, sizeof(date_str)) == 0);
    assert(day == 21);
    assert(strcmp(date_str, "21.09.39") == 0);

    DbNation ger_c0 = {0}, ger_c1 = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger_c0) == 0);
    int mil_before = 0;
    assert(db_load_provinces(db, provs, 128, &pcount) == 0);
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

    
    for (int d = 0; d < 40; d++) {
        assert(engine_step_day(db) == 0);
    }
    assert(db_load_construction_queue(db, ger.id, cq, 16, &cq_cnt) == 0);
    assert(cq_cnt == 0);
    assert(db_load_provinces(db, provs, 128, &pcount) == 0);
    int mil_after = 0, bav_infra_after = 0;
    for (int i = 0; i < pcount; i++) {
        if (provs[i].id == 17) mil_after = provs[i].factories_mil;
        if (provs[i].id == 16) bav_infra_after = provs[i].infrastructure;
    }
    assert(mil_after == mil_before + 1);
    assert(bav_infra_after == 5);

    
    DbNeighbor nbrs_b[512];
    int nb_cnt = 0;
    assert(db_load_neighbors(db, nbrs_b, 512, &nb_cnt) == 0);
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

    for (int d = 0; d < 35; d++) {
        assert(engine_step_day(db) == 0);
    }
    assert(db_load_construction_queue(db, ger.id, cq, 16, &cq_cnt) == 0);
    assert(cq_cnt == 0);

    assert(db_load_neighbors(db, nbrs_b, 512, &nb_cnt) == 0);
    int rail_after = -1;
    for (int i = 0; i < nb_cnt; i++) {
        if ((nbrs_b[i].province_a_id == 16 && nbrs_b[i].province_b_id == 20) ||
            (nbrs_b[i].province_a_id == 20 && nbrs_b[i].province_b_id == 16)) {
            rail_after = nbrs_b[i].rail_level;
            break;
        }
    }
    assert(rail_after == rail_before + 1);

    assert(db_load_provinces(db, provs, 128, &pcount) == 0);
    int aus_hub = 0;
    for (int i = 0; i < pcount; i++) if (provs[i].id == 20) aus_hub = provs[i].has_supply_hub;
    assert(aus_hub == 1);

    
    DbWarParticipant side_a[16], side_b[16];
    int ca = 0, cb = 0;
    bool at_war = false;
    assert(db_load_war_summary(db, ger.id, side_a, 16, &ca, side_b, 16, &cb, &at_war) == 0);
    assert(at_war == true);
    assert(ca == 2); 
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
    for (int d = 0; d < 5; d++) {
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
    assert(engine_set_diplomacy(mor_db, swe0.id, den0.id, "PEACE", msg, sizeof(msg)) == 0);

    assert(sqlite3_exec(db_raw_handle(mor_db),
        "UPDATE nation_resources SET food_stock = 0.0 WHERE nation_id = (SELECT id FROM nations WHERE tag = 'SWE');"
        "UPDATE nations SET food_deficit_days = 0 WHERE tag = 'SWE';"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, is_encircled) VALUES "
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
    DbProvince adv_provs[128];
    int adv_pcnt = 0;
    assert(db_load_provinces(adv_db, adv_provs, 128, &adv_pcnt) == 0);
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
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES (?1, ?2, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;",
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
    assert(rt_wp_cnt == 2);
    assert(rt_wps[0] == 19 && rt_wps[1] == 18);

    assert(engine_append_move_waypoint(route_db, rt_ger.id, &rt_uid, 1, 20, msg, (int)sizeof(msg)) == 0);
    assert(db_load_unit_waypoints(rt_conn, rt_uid, rt_wps, 16, &rt_wp_cnt) == 0);
    assert(rt_wp_cnt == 4);
    assert(rt_wps[2] == 19 && rt_wps[3] == 20);

    bool stepped_to_next = false;
    for (int d = 0; d < 10; d++) {
        assert(engine_step_day(route_db) == 0);
        assert(db_load_units(route_db, rt_units, 8, &rt_ucnt) == 0);
        if (rt_units[0].province_id == 17) {
            assert(rt_units[0].target_province_id == 19);
            assert(db_load_unit_waypoints(rt_conn, rt_uid, rt_wps, 16, &rt_wp_cnt) == 0);
            assert(rt_wp_cnt == 3);
            assert(rt_wps[0] == 18 && rt_wps[1] == 19 && rt_wps[2] == 20);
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
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 21, 30, 0.0, 60.0, 100.0, 1.0, 0),"
        "(6, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(sqlite3_exec(db_raw_handle(cmb2_db),
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 21, 30, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 17, 30, 0.0, 60.0, 100.0, 1.0, 0),"
        "(6, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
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

    db_close(db);
    printf("Stage 3 & 4 engine tests passed: date=%s, Krakow captured, war summary (GER losses=%d, sides=%d vs %d), stacked combat/lethal pocket/equip OK.\n",
           date_str, side_a[0].manpower_lost, ca, cb);
    return 0;
}
