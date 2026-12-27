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

    /* Stage 4: Diplomacy actions (Alliance with ITA, War with DEN/SWE check) */
    char msg[96] = {0};
    assert(engine_set_diplomacy(db, ger.id, ita.id, "ALLIANCE", msg, sizeof(msg)) == 0);
    char rel[16] = {0};
    assert(db_get_diplomacy_relation(db, ger.id, ita.id, rel, sizeof(rel)) == 0);
    assert(strcmp(rel, "ALLIANCE") == 0);

    /* Neutral Sweden (27) cannot be entered before war */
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

    /* Stage 4: Production management + factory construction + division deployment */
    DbProductionLine lines[16];
    int lcount = 0;
    assert(db_load_production_lines(db, ger.id, lines, 16, &lcount) == 0);
    assert(lcount == 2);
    assert(engine_adjust_production(db, ger.id, lines[0].id, 1, msg, sizeof(msg)) == 0);
    assert(engine_add_production_line(db, ger.id, 4, msg, sizeof(msg)) == 0);
    assert(db_load_production_lines(db, ger.id, lines, 16, &lcount) == 0);
    assert(lcount == 3);
    assert(engine_remove_production_line(db, ger.id, lines[2].id, msg, sizeof(msg)) == 0);

    /* Stage 2: Equipment production & unified template stats */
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
    /* Infantry (id=1) hard attack/defense must be much lower than Panzer (id=3) */
    assert(tpls[0].hard_attack < tpls[2].hard_attack * 0.3);
    assert(tpls[0].hard_defense < tpls[2].hard_defense * 0.4);
    double old_hard = tpls[0].hard_attack;
    assert(engine_adjust_template_equip(db, tpls[0].id, "TANK", 1, msg, sizeof(msg)) == 0);
    assert(db_load_unit_templates(db, tpls, 16, &tcount) == 0);
    assert(tpls[0].hard_attack > old_hard);
    /* Restore Infantry template back to pure infantry before combat test */
    assert(engine_adjust_template_equip(db, tpls[0].id, "TANK", -1, msg, sizeof(msg)) == 0);

    /* Deploy a new Infantry division in Brandenburg (17) -> costs 25 PP and 10K MP */
    assert(engine_recruit_division(db, ger.id, 1, 17, msg, sizeof(msg)) == 0);
    int prev_units = unit_count;
    assert(db_load_units(db, units, 256, &unit_count) == 0);
    assert(unit_count == prev_units + 1);

    /* Order GER divisions in Silesia (18) to attack Krakow (32) and run 10 days */
    assert(engine_issue_move_order(db, ger.id, silesia_ids, silesia_cnt, 32, msg, sizeof(msg)) == 0);
    for (int d = 0; d < 10; d++) {
        assert(engine_step_day(db) == 0);
    }
    assert(db_get_equipment_stock(db, ger.id, &eq_after) == 0);
    assert(eq_after.inf_kit > eq_before.inf_kit);
    assert(eq_after.trucks > eq_before.trucks);
    assert(eq_after.tanks > eq_before.tanks);

    int day = 0;
    char date_str[32] = {0};
    assert(db_get_game_date(db, &day, date_str, sizeof(date_str)) == 0);
    assert(day == 11);
    assert(strcmp(date_str, "11.09.39") == 0);

    DbProvince provs[64];
    int pcount = 0;
    assert(db_load_provinces(db, provs, 64, &pcount) == 0);
    int krakow_ctrl = 0;
    for (int i = 0; i < pcount; i++) {
        if (provs[i].id == 32) {
            krakow_ctrl = provs[i].controller_id;
            break;
        }
    }
    assert(krakow_ctrl == ger.id);

    /* Advance 10 more days and build +1 MIL factory in Brandenburg (17) */
    for (int d = 0; d < 10; d++) {
        assert(engine_step_day(db) == 0);
    }
    assert(db_get_game_date(db, &day, date_str, sizeof(date_str)) == 0);
    assert(day == 21);
    assert(strcmp(date_str, "21.09.39") == 0);
    assert(engine_build_factory(db, ger.id, 17, true, msg, sizeof(msg)) == 0);

    /* War summary & equipment casualties check */
    DbWarParticipant side_a[16], side_b[16];
    int ca = 0, cb = 0;
    bool at_war = false;
    assert(db_load_war_summary(db, ger.id, side_a, 16, &ca, side_b, 16, &cb, &at_war) == 0);
    assert(at_war == true);
    assert(ca == 2); /* GER + allied ITA */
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

    db_close(db);
    printf("Stage 3 & 4 engine tests passed: date=%s, Krakow captured, war summary (GER losses=%d, sides=%d vs %d), diplomacy/production/recruit/AI OK.\n",
           date_str, side_a[0].manpower_lost, ca, cb);
    return 0;
}
