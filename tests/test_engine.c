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
    assert(strcmp(date_str, "11.01.39") == 0);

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
    assert(strcmp(date_str, "21.01.39") == 0);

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

    for (int d = 0; d < 45; d++) {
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
    assert(rt_wp_cnt == 3);
    assert(rt_wps[0] == 19 && rt_wps[1] == 70 && rt_wps[2] == 18);

    assert(engine_append_move_waypoint(route_db, rt_ger.id, &rt_uid, 1, 20, msg, (int)sizeof(msg)) == 0);
    assert(db_load_unit_waypoints(rt_conn, rt_uid, rt_wps, 16, &rt_wp_cnt) == 0);
    assert(rt_wp_cnt == 6);
    assert(rt_wps[3] == 70 && rt_wps[4] == 19 && rt_wps[5] == 20);

    bool stepped_to_next = false;
    for (int d = 0; d < 10; d++) {
        assert(engine_step_day(route_db) == 0);
        assert(db_load_units(route_db, rt_units, 8, &rt_ucnt) == 0);
        if (rt_units[0].province_id == 17) {
            assert(rt_units[0].target_province_id == 19);
            assert(db_load_unit_waypoints(rt_conn, rt_uid, rt_wps, 16, &rt_wp_cnt) == 0);
            assert(rt_wp_cnt == 5);
            assert(rt_wps[0] == 70 && rt_wps[1] == 18 && rt_wps[2] == 70 && rt_wps[3] == 19 && rt_wps[4] == 20);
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
        "(1, 1, 21, 30, 0.0, 60.0, 100.0, 1.0, 0),"
        "(6, 1, 30, NULL, 0.0, 60.0, 100.0, 1.0, 0);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(sqlite3_exec(db_raw_handle(cmb2_db),
        "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) VALUES "
        "(1, 6, 'WAR', -100) "
        "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'WAR', opinion = -100;"
        "DELETE FROM units;"
        "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) VALUES "
        "(1, 1, 21, 30, 0.0, 60.0, 100.0, 1.0, 0),"
        "(1, 1, 69, 30, 0.0, 60.0, 100.0, 1.0, 0),"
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

    db_close(db);
    printf("Stage 3 & 4 engine tests passed: date=%s, Krakow captured, war summary (GER losses=%d, sides=%d vs %d), stacked combat/lethal pocket/equip OK.\n",
           date_str, side_a[0].manpower_lost, ca, cb);
    return 0;
}
