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

    DbNation ger = {0};
    assert(db_get_nation_by_tag(db, "GER", &ger) == 0);

    /* Order GER divisions in Silesia (18) to attack Krakow (32) */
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

    char msg[96] = {0};
    assert(engine_issue_move_order(db, ger.id, silesia_ids, silesia_cnt, 32, msg, sizeof(msg)) == 0);

    /* Neutral Sweden (27) cannot be entered */
    assert(engine_issue_move_order(db, ger.id, silesia_ids, silesia_cnt, 27, msg, sizeof(msg)) != 0);

    /* Simulate 20 days and verify date advances in dd.mm.yy format and combat resolves */
    for (int d = 0; d < 20; d++) {
        assert(engine_step_day(db) == 0);
    }

    int day = 0;
    char date_str[32] = {0};
    assert(db_get_game_date(db, &day, date_str, sizeof(date_str)) == 0);
    assert(day == 21);
    assert(strcmp(date_str, "21.09.39") == 0);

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

    db_close(db);
    printf("Stage 3 simulation engine test passed: date=%s (day %d), Krakow captured by GER.\n",
           date_str, day);
    return 0;
}
