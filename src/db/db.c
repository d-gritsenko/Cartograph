#include "db.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct HoIDB {
    sqlite3 *conn;
    sqlite3_stmt *stmt_update_supply;
    sqlite3_stmt *stmt_supplied_provinces;
    sqlite3_stmt *stmt_set_controller;
    sqlite3_stmt *stmt_get_day;
    sqlite3_stmt *stmt_set_day;
    char err_msg[512];
};

static void set_err(HoIDB *db, const char *msg) {
    if (!db) {
        return;
    }
    if (msg) {
        snprintf(db->err_msg, sizeof(db->err_msg), "%s", msg);
    } else if (db->conn) {
        snprintf(db->err_msg, sizeof(db->err_msg), "%s", sqlite3_errmsg(db->conn));
    } else {
        db->err_msg[0] = '\0';
    }
}

static void copy_str(char *dst, size_t dst_sz, const unsigned char *src) {
    if (!dst || dst_sz == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, dst_sz, "%s", (const char *)src);
}

static int exec_simple(HoIDB *db, const char *sql) {
    char *errmsg = NULL;
    int rc = sqlite3_exec(db->conn, sql, NULL, NULL, &errmsg);
    if (rc != SQLITE_OK) {
        set_err(db, errmsg ? errmsg : sqlite3_errmsg(db->conn));
        sqlite3_free(errmsg);
        return -1;
    }
    return 0;
}

static int prepare_cached_statements(HoIDB *db) {
    const char *sql_supply =
        "WITH RECURSIVE supply_net(nation_id, province_id) AS ("
        "    SELECT n.id, n.capital_province_id "
        "    FROM nations n "
        "    JOIN provinces p ON p.id = n.capital_province_id "
        "    WHERE n.capital_province_id IS NOT NULL "
        "      AND p.controller_id = n.id "
        "    UNION "
        "    SELECT n.id, ( "
        "        SELECT p2.id FROM provinces p2 "
        "        WHERE p2.controller_id = n.id AND (p2.has_supply_hub = 1 OR p2.terrain = 'URBAN') "
        "        ORDER BY p2.has_supply_hub DESC, (p2.factories_civ + p2.factories_mil) DESC, p2.id ASC "
        "        LIMIT 1 "
        "    ) "
        "    FROM nations n "
        "    WHERE NOT EXISTS ( "
        "        SELECT 1 FROM provinces cp WHERE cp.id = n.capital_province_id AND cp.controller_id = n.id "
        "    ) "
        "    AND EXISTS ( "
        "        SELECT 1 FROM provinces p2 "
        "        WHERE p2.controller_id = n.id AND (p2.has_supply_hub = 1 OR p2.terrain = 'URBAN') "
        "    ) "
        "    UNION "
        "    SELECT n.id, ally.capital_province_id "
        "    FROM nations n "
        "    JOIN diplomacy d ON (d.nation_a_id = n.id OR d.nation_b_id = n.id) "
        "                    AND d.relation_type = 'ALLIANCE' "
        "    JOIN nations ally ON ally.id = CASE WHEN d.nation_a_id = n.id THEN d.nation_b_id ELSE d.nation_a_id END "
        "    JOIN provinces ap ON ap.id = ally.capital_province_id "
        "    WHERE ally.capital_province_id IS NOT NULL "
        "      AND ap.controller_id = ally.id "
        "    UNION "
        "    SELECT s.nation_id, pn.province_b_id "
        "    FROM supply_net s "
        "    JOIN province_neighbors pn ON pn.province_a_id = s.province_id "
        "    JOIN provinces p ON p.id = pn.province_b_id "
        "    WHERE p.controller_id = s.nation_id "
        "       OR EXISTS ("
        "           SELECT 1 FROM diplomacy d "
        "           WHERE d.relation_type = 'ALLIANCE' "
        "             AND ((d.nation_a_id = s.nation_id AND d.nation_b_id = p.controller_id) "
        "               OR (d.nation_b_id = s.nation_id AND d.nation_a_id = p.controller_id))"
        "       )"
        ") "
        "UPDATE units "
        "SET is_encircled = CASE "
        "    WHEN EXISTS ("
        "        SELECT 1 FROM supply_net s "
        "        WHERE s.nation_id = units.nation_id "
        "          AND s.province_id = units.province_id"
        "    ) THEN 0 "
        "    ELSE 1 "
        "END;";

    const char *sql_supplied_for_nation =
        "WITH RECURSIVE supply_net(province_id) AS ("
        "    SELECT n.capital_province_id "
        "    FROM nations n "
        "    JOIN provinces p ON p.id = n.capital_province_id "
        "    WHERE n.id = ?1 "
        "      AND n.capital_province_id IS NOT NULL "
        "      AND p.controller_id = n.id "
        "    UNION "
        "    SELECT p2.id "
        "    FROM provinces p2 "
        "    WHERE p2.controller_id = ?1 "
        "      AND (p2.has_supply_hub = 1 OR p2.terrain = 'URBAN') "
        "      AND NOT EXISTS ( "
        "          SELECT 1 FROM nations n "
        "          JOIN provinces cp ON cp.id = n.capital_province_id "
        "          WHERE n.id = ?1 AND cp.controller_id = n.id "
        "      ) "
        "    UNION "
        "    SELECT ally.capital_province_id "
        "    FROM diplomacy d "
        "    JOIN nations ally ON ally.id = CASE WHEN d.nation_a_id = ?1 THEN d.nation_b_id ELSE d.nation_a_id END "
        "    JOIN provinces ap ON ap.id = ally.capital_province_id "
        "    WHERE (d.nation_a_id = ?1 OR d.nation_b_id = ?1) "
        "      AND d.relation_type = 'ALLIANCE' "
        "      AND ally.capital_province_id IS NOT NULL "
        "      AND ap.controller_id = ally.id "
        "    UNION "
        "    SELECT pn.province_b_id "
        "    FROM supply_net s "
        "    JOIN province_neighbors pn ON pn.province_a_id = s.province_id "
        "    JOIN provinces p ON p.id = pn.province_b_id "
        "    WHERE p.controller_id = ?1 "
        "       OR EXISTS ("
        "           SELECT 1 FROM diplomacy d "
        "           WHERE d.relation_type = 'ALLIANCE' "
        "             AND ((d.nation_a_id = ?1 AND d.nation_b_id = p.controller_id) "
        "               OR (d.nation_b_id = ?1 AND d.nation_a_id = p.controller_id))"
        "       )"
        ") "
        "SELECT province_id FROM supply_net ORDER BY province_id;";

    const char *sql_set_ctrl =
        "UPDATE provinces SET controller_id = ?2 WHERE id = ?1;";

    const char *sql_get_day =
        "SELECT current_day FROM game_state WHERE id = 1;";

    const char *sql_set_day =
        "UPDATE game_state SET current_day = ?1 WHERE id = 1;";

    if (sqlite3_prepare_v2(db->conn, sql_supply, -1, &db->stmt_update_supply, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(db->conn, sql_supplied_for_nation, -1, &db->stmt_supplied_provinces, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(db->conn, sql_set_ctrl, -1, &db->stmt_set_controller, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(db->conn, sql_get_day, -1, &db->stmt_get_day, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(db->conn, sql_set_day, -1, &db->stmt_set_day, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    return 0;
}

static void finalize_cached_statements(HoIDB *db) {
    sqlite3_finalize(db->stmt_update_supply);
    sqlite3_finalize(db->stmt_supplied_provinces);
    sqlite3_finalize(db->stmt_set_controller);
    sqlite3_finalize(db->stmt_get_day);
    sqlite3_finalize(db->stmt_set_day);
    db->stmt_update_supply = NULL;
    db->stmt_supplied_provinces = NULL;
    db->stmt_set_controller = NULL;
    db->stmt_get_day = NULL;
    db->stmt_set_day = NULL;
}

int db_open(HoIDB **out_db, const char *db_path) {
    if (!out_db || !db_path) {
        return -1;
    }
    HoIDB *db = calloc(1, sizeof(HoIDB));
    if (!db) {
        return -1;
    }

    if (sqlite3_open(db_path, &db->conn) != SQLITE_OK) {
        set_err(db, NULL);
        db_close(db);
        return -1;
    }

    if (exec_simple(db, "PRAGMA foreign_keys = ON;") != 0 ||
        exec_simple(db, "PRAGMA journal_mode = WAL;") != 0 ||
        exec_simple(db, "PRAGMA synchronous = NORMAL;") != 0) {
        db_close(db);
        return -1;
    }

    *out_db = db;
    return 0;
}

void db_close(HoIDB *db) {
    if (!db) {
        return;
    }
    finalize_cached_statements(db);
    if (db->conn) {
        sqlite3_close(db->conn);
        db->conn = NULL;
    }
    free(db);
}

sqlite3 *db_raw_handle(HoIDB *db) {
    return db ? db->conn : NULL;
}

const char *db_last_error(const HoIDB *db) {
    return db ? db->err_msg : "null db handle";
}

int db_exec_file(HoIDB *db, const char *sql_path) {
    if (!db || !sql_path) {
        return -1;
    }
    FILE *fp = fopen(sql_path, "rb");
    if (!fp) {
        snprintf(db->err_msg, sizeof(db->err_msg), "failed to open SQL file: %s", sql_path);
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        set_err(db, "fseek failed");
        return -1;
    }
    long len = ftell(fp);
    if (len < 0) {
        fclose(fp);
        set_err(db, "ftell failed");
        return -1;
    }
    rewind(fp);

    char *buf = malloc((size_t)len + 1);
    if (!buf) {
        fclose(fp);
        set_err(db, "out of memory");
        return -1;
    }
    size_t nread = fread(buf, 1, (size_t)len, fp);
    fclose(fp);
    buf[nread] = '\0';

    int rc = exec_simple(db, buf);
    free(buf);
    return rc;
}

static bool ensure_column_exists(HoIDB *db, const char *table, const char *column, const char *def_sql) {
    char pragma[128];
    snprintf(pragma, sizeof(pragma), "PRAGMA table_info(%s);", table);
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, pragma, -1, &stmt, NULL) != SQLITE_OK) {
        return false;
    }
    bool found = false;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char *cname = sqlite3_column_text(stmt, 1);
        if (cname && strcmp((const char *)cname, column) == 0) {
            found = true;
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (!found) {
        char alter[256];
        snprintf(alter, sizeof(alter), "ALTER TABLE %s ADD COLUMN %s %s;", table, column, def_sql);
        exec_simple(db, alter);
        return true;
    }
    return false;
}

static void ensure_construction_infra_check(HoIDB *db) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn,
            "SELECT sql FROM sqlite_master WHERE type='table' AND name='construction_queue';",
            -1, &stmt, NULL) != SQLITE_OK) {
        return;
    }
    bool needs_rebuild = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char *sql_txt = sqlite3_column_text(stmt, 0);
        if (sql_txt && (strstr((const char *)sql_txt, "RAIL") == NULL ||
                        strstr((const char *)sql_txt, "target_province_id") == NULL)) {
            needs_rebuild = true;
        }
    }
    sqlite3_finalize(stmt);
    if (needs_rebuild) {
        exec_simple(db,
            "BEGIN TRANSACTION;"
            "ALTER TABLE construction_queue RENAME TO construction_queue_old;"
            "CREATE TABLE construction_queue ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
            "  province_id INTEGER NOT NULL REFERENCES provinces(id) ON DELETE CASCADE,"
            "  target_province_id INTEGER REFERENCES provinces(id) ON DELETE CASCADE,"
            "  building_type TEXT NOT NULL CHECK (building_type IN ('CIV', 'MIL', 'INFRA', 'RAIL', 'HUB')),"
            "  progress REAL NOT NULL DEFAULT 0.0,"
            "  cost REAL NOT NULL DEFAULT 600.0"
            ");"
            "INSERT INTO construction_queue (id, nation_id, province_id, target_province_id, building_type, progress, cost) "
            "SELECT id, nation_id, province_id, NULL, building_type, progress, cost FROM construction_queue_old;"
            "DROP TABLE construction_queue_old;"
            "CREATE INDEX IF NOT EXISTS idx_construction_queue_nation_id ON construction_queue(nation_id);"
            "COMMIT;");
    }
}

static void ensure_trade_contracts_check(HoIDB *db) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn,
            "SELECT sql FROM sqlite_master WHERE type='table' AND name='trade_contracts';",
            -1, &stmt, NULL) != SQLITE_OK) {
        return;
    }
    bool needs_rebuild = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char *sql_txt = sqlite3_column_text(stmt, 0);
        if (sql_txt && (strstr((const char *)sql_txt, "STEEL") != NULL ||
                        strstr((const char *)sql_txt, "RAW") == NULL)) {
            needs_rebuild = true;
        }
    }
    sqlite3_finalize(stmt);
    if (needs_rebuild) {
        exec_simple(db,
            "BEGIN TRANSACTION;"
            "DROP TABLE IF EXISTS trade_contracts;"
            "CREATE TABLE trade_contracts ("
            "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "    buyer_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
            "    seller_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
            "    resource_type TEXT NOT NULL CHECK (resource_type IN ('RAW', 'FUEL', 'FOOD')),"
            "    amount INTEGER NOT NULL CHECK (amount > 0),"
            "    price_per_unit REAL NOT NULL DEFAULT 1.0,"
            "    UNIQUE(buyer_id, seller_id, resource_type)"
            ");"
            "COMMIT;");
    }
}

static int backfill_nation_leaders(HoIDB *db) {
    static const struct {
        const char *tag;
        const char *leader_name;
        const char *leader_title;
    } leaders[] = {
        { "GER", "Adolf Hitler", "Führer" },
        { "SOV", "Joseph Stalin", "General Secretary" },
        { "FRA", "Édouard Daladier", "Prime Minister" },
        { "ENG", "Neville Chamberlain", "Prime Minister" },
        { "ITA", "Benito Mussolini", "Duce" },
        { "POL", "Ignacy Mościcki", "President" },
        { "SPA", "Francisco Franco", "Caudillo" },
        { "POR", "António de Oliveira Salazar", "Prime Minister" },
        { "IRE", "Éamon de Valera", "Taoiseach" },
        { "BEL", "Hubert Pierlot", "Prime Minister" },
        { "HOL", "Dirk Jan de Geer", "Prime Minister" },
        { "SWI", "Philipp Etter", "Federal President" },
        { "DEN", "Thorvald Stauning", "Prime Minister" },
        { "NOR", "Johan Nygaardsvold", "Prime Minister" },
        { "SWE", "Per Albin Hansson", "Prime Minister" },
        { "FIN", "Kyösti Kallio", "President" },
        { "BAL", "Kārlis Ulmanis", "President" },
        { "HUN", "Miklós Horthy", "Regent" },
        { "ROM", "Carol II", "King" },
        { "YUG", "Prince Paul", "Prince Regent" },
        { "BUL", "Boris III", "Tsar" },
        { "GRE", "Ioannis Metaxas", "Prime Minister" },
        { "TUR", "İsmet İnönü", "President" }
    };
    const char *sql =
        "UPDATE nations SET leader_name = ?1, leader_title = ?2 "
        "WHERE tag = ?3 AND leader_name = '';";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    size_t n = sizeof(leaders) / sizeof(leaders[0]);
    for (size_t i = 0; i < n; i++) {
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
        sqlite3_bind_text(stmt, 1, leaders[i].leader_name, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 2, leaders[i].leader_title, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 3, leaders[i].tag, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            set_err(db, NULL);
            sqlite3_finalize(stmt);
            return -1;
        }
    }
    sqlite3_finalize(stmt);
    return 0;
}

static int migrate_local_fleet_routes(HoIDB *db) {
    sqlite3_stmt *stmt=NULL;
    if (sqlite3_prepare_v2(db->conn,"SELECT sql FROM sqlite_master WHERE name='fleet_movements';",-1,&stmt,NULL)!=SQLITE_OK) return -1;
    bool old=false;
    if (sqlite3_step(stmt)==SQLITE_ROW) {
        const char *sql=(const char *)sqlite3_column_text(stmt,0);
        old=sql && strstr(sql,"from_zone <> to_zone AND")!=NULL;
    }
    sqlite3_finalize(stmt);
    if (!old) return 0;
    if (!sqlite3_get_autocommit(db->conn) || exec_simple(db,"PRAGMA foreign_keys=OFF;")!=0) return -1;
    int rc=exec_simple(db,
        "BEGIN; CREATE TABLE fleet_movements_new ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "from_zone TEXT NOT NULL CHECK(from_zone IN ('CHANNEL','NORTH_SEA','BALTIC','MED')),"
        "to_zone TEXT NOT NULL CHECK(to_zone IN ('CHANNEL','NORTH_SEA','BALTIC','MED')),"
        "destroyers INTEGER NOT NULL CHECK(destroyers>=0),battleships INTEGER NOT NULL CHECK(battleships>=0),"
        "from_port_id INTEGER REFERENCES provinces(id),destination_port_id INTEGER REFERENCES provinces(id),"
        "elapsed_days INTEGER NOT NULL DEFAULT 0 CHECK(elapsed_days BETWEEN 0 AND travel_days),"
        "travel_days INTEGER NOT NULL CHECK(travel_days>0),"
        "CHECK((from_zone<>to_zone OR COALESCE(from_port_id,0)<>COALESCE(destination_port_id,0)) AND destroyers+battleships>0));"
        "INSERT INTO fleet_movements_new SELECT id,nation_id,from_zone,to_zone,destroyers,battleships,"
        "from_port_id,destination_port_id,elapsed_days,travel_days FROM fleet_movements;"
        "DROP TABLE fleet_movements; ALTER TABLE fleet_movements_new RENAME TO fleet_movements; COMMIT;");
    if (rc!=0) exec_simple(db,"ROLLBACK;");
    if (exec_simple(db,"PRAGMA foreign_keys=ON;")!=0) return -1;
    return rc;
}

int db_init_world(HoIDB *db, const char *schema_path, const char *seed_path) {
    if (!db || !schema_path || !seed_path) {
        return -1;
    }
    if (db_exec_file(db, schema_path) != 0) {
        return -1;
    }

    ensure_column_exists(db,"fleet_movements","from_port_id","INTEGER REFERENCES provinces(id)");
    ensure_column_exists(db,"fleet_movements","destination_port_id","INTEGER REFERENCES provinces(id)");
    ensure_column_exists(db,"ship_production","port_id","INTEGER REFERENCES provinces(id)");
    ensure_column_exists(db,"naval_ships","port_id","INTEGER REFERENCES provinces(id)");
    ensure_column_exists(db,"naval_ships","pending_task_force_id","INTEGER REFERENCES naval_task_forces(id) ON DELETE SET NULL");
    ensure_column_exists(db,"naval_ships","hp","REAL NOT NULL DEFAULT 100 CHECK(hp BETWEEN 0 AND 100)");
    if (migrate_local_fleet_routes(db)!=0) return -1;

    bool added_infra = ensure_column_exists(db, "provinces", "infrastructure", "INTEGER NOT NULL DEFAULT 3");
    bool added_hub   = ensure_column_exists(db, "provinces", "has_supply_hub", "INTEGER NOT NULL DEFAULT 0");
    bool added_rail  = ensure_column_exists(db, "province_neighbors", "rail_level", "INTEGER NOT NULL DEFAULT 1");
    bool added_stab  = ensure_column_exists(db, "nations", "stability", "REAL NOT NULL DEFAULT 65.0");
    ensure_column_exists(db, "nations", "morale", "REAL NOT NULL DEFAULT 65.0");
    ensure_column_exists(db, "nations", "resolve_base", "REAL NOT NULL DEFAULT 65.0");
    ensure_column_exists(db, "nations", "initial_manpower", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "nations", "recent_casualties", "REAL NOT NULL DEFAULT 0.0");
    ensure_column_exists(db, "nations", "food_deficit_days", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "nations", "rally_bonus_applied", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "nations", "leader_name", "TEXT NOT NULL DEFAULT ''");
    ensure_column_exists(db, "nations", "leader_title", "TEXT NOT NULL DEFAULT ''");
    ensure_column_exists(db, "provinces", "airfield_level", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "equipment_stockpile", "fighters", "REAL NOT NULL DEFAULT 0.0");
    ensure_column_exists(db, "equipment_stockpile", "cas", "REAL NOT NULL DEFAULT 0.0");
    ensure_column_exists(db, "equipment_stockpile", "strat", "REAL NOT NULL DEFAULT 0.0");
    ensure_column_exists(db, "nations", "conscription_law", "TEXT NOT NULL DEFAULT 'LIMITED'");
    ensure_column_exists(db, "nations", "economy_law", "TEXT NOT NULL DEFAULT 'CIVILIAN'");
    ensure_construction_infra_check(db);
    ensure_column_exists(db, "units", "equip_ratio", "REAL NOT NULL DEFAULT 1.0");
    ensure_column_exists(db, "war_casualties", "inf_kit_lost", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "war_casualties", "trucks_lost", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "war_casualties", "tanks_lost", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "unit_templates", "soft_attack", "REAL NOT NULL DEFAULT 18.0");
    ensure_column_exists(db, "unit_templates", "soft_defense", "REAL NOT NULL DEFAULT 25.0");
    ensure_column_exists(db, "unit_templates", "hard_attack", "REAL NOT NULL DEFAULT 4.0");
    ensure_column_exists(db, "unit_templates", "hard_defense", "REAL NOT NULL DEFAULT 6.0");
    ensure_column_exists(db, "unit_templates", "max_hp", "REAL NOT NULL DEFAULT 100.0");
    ensure_column_exists(db, "unit_templates", "req_inf_kit", "INTEGER NOT NULL DEFAULT 800");
    ensure_column_exists(db, "unit_templates", "req_truck", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "unit_templates", "req_tank", "INTEGER NOT NULL DEFAULT 0");
    ensure_column_exists(db, "unit_templates", "speed", "REAL NOT NULL DEFAULT 1.0");
    exec_simple(db,
        "CREATE TABLE IF NOT EXISTS nation_tech ("
        "    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    tech_code TEXT NOT NULL,"
        "    level INTEGER NOT NULL DEFAULT 0,"
        "    progress REAL NOT NULL DEFAULT 0.0,"
        "    PRIMARY KEY (nation_id, tech_code)"
        ");");
    exec_simple(db,
        "CREATE TABLE IF NOT EXISTS commanders ("
        "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    name TEXT NOT NULL,"
        "    attack_bonus REAL NOT NULL DEFAULT 0.0,"
        "    defense_bonus REAL NOT NULL DEFAULT 0.0,"
        "    speed_bonus REAL NOT NULL DEFAULT 0.0,"
        "    supply_bonus REAL NOT NULL DEFAULT 0.0"
        ");"
        "CREATE TABLE IF NOT EXISTS armies ("
        "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    commander_id INTEGER REFERENCES commanders(id) ON DELETE SET NULL,"
        "    name TEXT NOT NULL,"
        "    color_hex TEXT NOT NULL DEFAULT '#D4A843'"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_commanders_nation_id ON commanders(nation_id);"
        "CREATE INDEX IF NOT EXISTS idx_armies_nation_id ON armies(nation_id);");
    ensure_column_exists(db, "units", "army_id", "INTEGER REFERENCES armies(id) ON DELETE SET NULL");
    exec_simple(db, "CREATE INDEX IF NOT EXISTS idx_units_army_id ON units(army_id);");
    exec_simple(db,
        "CREATE TABLE IF NOT EXISTS unit_waypoints ("
        "    unit_id INTEGER NOT NULL REFERENCES units(id) ON DELETE CASCADE,"
        "    step_order INTEGER NOT NULL,"
        "    province_id INTEGER NOT NULL REFERENCES provinces(id) ON DELETE CASCADE,"
        "    PRIMARY KEY (unit_id, step_order)"
        ");"
        "CREATE TABLE IF NOT EXISTS trade_contracts ("
        "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "    buyer_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    seller_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    resource_type TEXT NOT NULL CHECK (resource_type IN ('RAW', 'FUEL', 'FOOD')),"
        "    amount INTEGER NOT NULL CHECK (amount > 0),"
        "    price_per_unit REAL NOT NULL DEFAULT 1.0,"
        "    UNIQUE(buyer_id, seller_id, resource_type)"
        ");"
        "CREATE TABLE IF NOT EXISTS trade_embargoes ("
        "    issuer_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    target_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    PRIMARY KEY (issuer_id, target_id)"
        ");"
        "CREATE TABLE IF NOT EXISTS nation_decisions ("
        "    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    decision_code TEXT NOT NULL,"
        "    active INTEGER NOT NULL DEFAULT 0 CHECK (active IN (0, 1)),"
        "    days_left INTEGER NOT NULL DEFAULT 0,"
        "    PRIMARY KEY (nation_id, decision_code)"
        ");"
        "CREATE TABLE IF NOT EXISTS army_frontlines ("
        "    army_id INTEGER PRIMARY KEY REFERENCES armies(id) ON DELETE CASCADE,"
        "    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    target_nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "    autoplan INTEGER NOT NULL DEFAULT 0 CHECK (autoplan IN (0, 1))"
        ");");
    ensure_column_exists(db, "nation_decisions", "days_left", "INTEGER NOT NULL DEFAULT 0");
    ensure_trade_contracts_check(db);

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, "SELECT COUNT(*) FROM nations;", -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    int count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);

    if (count == 0) {
        if (db_exec_file(db, seed_path) != 0) {
            return -1;
        }
    }

    if (count == 0 || added_infra) {
        const char *sql_infra =
            "UPDATE provinces SET infrastructure = CASE id "
            "  WHEN 2 THEN 5 WHEN 8 THEN 5 WHEN 14 THEN 5 WHEN 17 THEN 5 "
            "  WHEN 1 THEN 4 WHEN 7 THEN 4 WHEN 9 THEN 4 WHEN 10 THEN 4 WHEN 11 THEN 4 WHEN 12 THEN 4 "
            "  WHEN 15 THEN 4 WHEN 16 THEN 4 WHEN 18 THEN 4 WHEN 19 THEN 4 WHEN 22 THEN 4 WHEN 44 THEN 4 "
            "  WHEN 5 THEN 3 WHEN 13 THEN 3 WHEN 20 THEN 3 WHEN 23 THEN 3 WHEN 25 THEN 3 WHEN 27 THEN 3 "
            "  WHEN 31 THEN 3 WHEN 32 THEN 3 WHEN 34 THEN 3 WHEN 36 THEN 3 WHEN 42 THEN 3 WHEN 45 THEN 3 WHEN 46 THEN 3 "
            "  WHEN 3 THEN 2 WHEN 4 THEN 2 WHEN 6 THEN 2 WHEN 21 THEN 2 WHEN 24 THEN 2 WHEN 28 THEN 2 "
            "  WHEN 30 THEN 2 WHEN 33 THEN 2 WHEN 35 THEN 2 WHEN 37 THEN 2 WHEN 38 THEN 2 WHEN 39 THEN 2 "
            "  WHEN 43 THEN 2 WHEN 47 THEN 2 "
            "  WHEN 26 THEN 1 WHEN 29 THEN 1 WHEN 40 THEN 1 WHEN 41 THEN 1 "
            "  WHEN 48 THEN 1 WHEN 49 THEN 2 WHEN 50 THEN 3 WHEN 51 THEN 1 WHEN 52 THEN 3 WHEN 53 THEN 1 "
            "  WHEN 54 THEN 2 WHEN 55 THEN 3 WHEN 56 THEN 3 WHEN 57 THEN 3 WHEN 58 THEN 3 WHEN 59 THEN 2 "
            "  WHEN 60 THEN 2 WHEN 61 THEN 4 WHEN 62 THEN 2 WHEN 63 THEN 4 WHEN 64 THEN 3 WHEN 65 THEN 2 "
            "  ELSE 3 "
            "END;";
        if (exec_simple(db, sql_infra) != 0) {
            return -1;
        }
    }

    if (exec_simple(db, "UPDATE nations SET initial_manpower = MAX(10000, manpower) WHERE initial_manpower <= 0;") != 0) {
        return -1;
    }
    if (backfill_nation_leaders(db) != 0) {
        return -1;
    }
    if (count == 0 || added_stab) {
        const char *sql_stab =
            "UPDATE nations SET "
            "  stability = CASE tag "
            "    WHEN 'GER' THEN 78.0 WHEN 'SOV' THEN 72.0 WHEN 'ENG' THEN 76.0 "
            "    WHEN 'FRA' THEN 54.0 WHEN 'ITA' THEN 66.0 WHEN 'POL' THEN 62.0 "
            "    WHEN 'SPA' THEN 48.0 WHEN 'SWI' THEN 84.0 WHEN 'SWE' THEN 82.0 "
            "    WHEN 'NOR' THEN 80.0 WHEN 'DEN' THEN 80.0 "
            "    ELSE 65.0 END, "
            "  morale = CASE tag "
            "    WHEN 'GER' THEN 78.0 WHEN 'SOV' THEN 68.0 WHEN 'POL' THEN 70.0 "
            "    WHEN 'ENG' THEN 64.0 WHEN 'FRA' THEN 52.0 WHEN 'ITA' THEN 58.0 "
            "    WHEN 'SPA' THEN 50.0 "
            "    ELSE 60.0 END, "
            "  resolve_base = CASE tag "
            "    WHEN 'GER' THEN 78.0 WHEN 'SOV' THEN 68.0 WHEN 'POL' THEN 70.0 "
            "    WHEN 'ENG' THEN 64.0 WHEN 'FRA' THEN 52.0 WHEN 'ITA' THEN 58.0 "
            "    WHEN 'SPA' THEN 50.0 "
            "    ELSE 60.0 END;";
        if (exec_simple(db, sql_stab) != 0) {
            return -1;
        }
    }

    if (count == 0 || added_hub) {
        const char *sql_hubs =
            "UPDATE provinces SET has_supply_hub = 1 "
            "WHERE id IN (SELECT capital_province_id FROM nations WHERE capital_province_id IS NOT NULL) "
            "   OR id IN (9, 10, 14, 15, 16, 18, 19, 21, 30, 32, 35, 42, 45, 46, 47, 52, 56, 57, 58, 59, 61, 63, 64);";
        if (exec_simple(db, sql_hubs) != 0) {
            return -1;
        }
    }
    if (count == 0 || added_rail) {
        const char *sql_rails =
            "UPDATE province_neighbors "
            "SET rail_level = MIN(5, MAX(1, MIN("
            "    (SELECT infrastructure FROM provinces WHERE id = province_a_id),"
            "    (SELECT infrastructure FROM provinces WHERE id = province_b_id)"
            ")));"
            "UPDATE province_neighbors SET rail_level = 2 "
            "WHERE (province_a_id=2 AND province_b_id=3) OR (province_a_id=3 AND province_b_id=2) "
            "   OR (province_a_id=2 AND province_b_id=8) OR (province_a_id=8 AND province_b_id=2) "
            "   OR (province_a_id=24 AND province_b_id=64) OR (province_a_id=64 AND province_b_id=24) "
            "   OR (province_a_id=25 AND province_b_id=27) OR (province_a_id=27 AND province_b_id=25) "
            "   OR (province_a_id=27 AND province_b_id=28) OR (province_a_id=28 AND province_b_id=27) "
            "   OR (province_a_id=40 AND province_b_id=41) OR (province_a_id=41 AND province_b_id=40);";
        if (exec_simple(db, sql_rails) != 0) {
            return -1;
        }
    }

    const char *sql_seed_extra =
        "INSERT OR IGNORE INTO nation_resources (nation_id, budget_treasury, food_stock) "
        "SELECT id, 250.0, 100.0 FROM nations;"
        "INSERT OR IGNORE INTO escalation_regions (id, code, level) VALUES "
        "(1, 'WEST_EUROPE', 58.0),"
        "(2, 'SCANDINAVIA', 8.0),"
        "(3, 'BALKANS', 22.0),"
        "(4, 'EAST_EUROPE', 72.0);"
        "INSERT OR IGNORE INTO nation_threat (nation_id, threat_level, threat_delta) "
        "SELECT id, "
        "CASE tag "
        "  WHEN 'GER' THEN 78.0 "
        "  WHEN 'SOV' THEN 42.0 "
        "  WHEN 'ITA' THEN 28.0 "
        "  WHEN 'FRA' THEN 18.0 "
        "  WHEN 'ENG' THEN 16.0 "
        "  WHEN 'POL' THEN 12.0 "
        "  ELSE 4.0 "
        "END, "
        "CASE tag "
        "  WHEN 'GER' THEN 12.0 "
        "  WHEN 'SOV' THEN 4.0 "
        "  WHEN 'ITA' THEN 2.0 "
        "  ELSE 0.0 "
        "END "
        "FROM nations;"
        "INSERT OR IGNORE INTO war_casualties (nation_id, manpower_lost, divisions_lost) "
        "SELECT id, 0, 0 FROM nations;"
        "INSERT OR IGNORE INTO equipment_stockpile (nation_id, inf_kit, trucks, tanks) "
        "SELECT n.id, "
        "  COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) * 180.0 + 400.0, "
        "  COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) * 18.0 + 40.0, "
        "  COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) * 6.0 "
        "    + CASE WHEN n.tag IN ('GER', 'SOV') THEN 80.0 WHEN n.tag IN ('FRA', 'ENG') THEN 40.0 ELSE 10.0 END "
        "FROM nations n;"
        "INSERT OR IGNORE INTO equipment_production (nation_id, equip_type, factories_assigned) "
        "SELECT n.id, 'INF_KIT', "
        "  CASE WHEN COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) >= 6 "
        "       THEN CAST(COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) * 0.55 AS INTEGER) "
        "       ELSE COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) END "
        "FROM nations n;"
        "INSERT OR IGNORE INTO equipment_production (nation_id, equip_type, factories_assigned) "
        "SELECT n.id, 'TRUCK', "
        "  CASE WHEN COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) >= 6 "
        "       THEN CAST(COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) * 0.20 AS INTEGER) "
        "       ELSE 0 END "
        "FROM nations n;"
        "INSERT OR IGNORE INTO equipment_production (nation_id, equip_type, factories_assigned) "
        "SELECT n.id, 'TANK', "
        "  CASE WHEN COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) >= 10 "
        "       THEN CAST(COALESCE((SELECT SUM(p.factories_mil) FROM provinces p WHERE p.controller_id = n.id), 0) * 0.20 AS INTEGER) "
        "       ELSE 0 END "
        "FROM nations n;"
        "UPDATE unit_templates SET soft_attack=18.4, soft_defense=25.2, hard_attack=3.8, hard_defense=6.4, max_hp=108.0, req_inf_kit=800, req_truck=0, req_tank=0 "
        "WHERE name='Infantry Division' AND hard_attack=4.0 AND req_tank=0 AND req_truck=0;"
        "UPDATE unit_templates SET soft_attack=22.6, soft_defense=28.2, hard_attack=5.9, hard_defense=9.5, max_hp=120.0, req_inf_kit=700, req_truck=60, req_tank=0 "
        "WHERE name='Motorized Infantry' AND hard_attack=4.0 AND req_tank=0 AND req_truck=0;"
        "UPDATE unit_templates SET soft_attack=29.4, soft_defense=28.5, hard_attack=31.4, hard_defense=30.2, max_hp=129.0, req_inf_kit=400, req_truck=50, req_tank=60 "
        "WHERE name='Panzer Division' AND hard_attack=4.0 AND req_tank=0 AND req_truck=0;"
        "UPDATE unit_templates SET soft_attack=20.2, soft_defense=27.6, hard_attack=4.2, hard_defense=7.0, max_hp=114.0, req_inf_kit=900, req_truck=0, req_tank=0 "
        "WHERE name='Mountain Infantry' AND hard_attack=4.0 AND req_tank=0 AND req_truck=0;"
        "UPDATE unit_templates SET soft_attack=11.2, soft_defense=15.6, hard_attack=2.4, hard_defense=4.2, max_hp=84.0, req_inf_kit=400, req_truck=0, req_tank=0 "
        "WHERE name='Garrison Brigade' AND hard_attack=4.0 AND req_tank=0 AND req_truck=0;"
        "CREATE TABLE IF NOT EXISTS nation_template_modifiers ("
        "nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,"
        "template_id INTEGER NOT NULL REFERENCES unit_templates(id) ON DELETE CASCADE,"
        "attack_mult REAL NOT NULL DEFAULT 1.0,"
        "defense_mult REAL NOT NULL DEFAULT 1.0,"
        "max_org_mult REAL NOT NULL DEFAULT 1.0,"
        "supply_mult REAL NOT NULL DEFAULT 1.0,"
        "prod_cost_mult REAL NOT NULL DEFAULT 1.0,"
        "hp_mult REAL NOT NULL DEFAULT 1.0,"
        "equip_mult REAL NOT NULL DEFAULT 1.0,"
        "manpower_mult REAL NOT NULL DEFAULT 1.0,"
        "speed_mult REAL NOT NULL DEFAULT 1.0,"
        "PRIMARY KEY (nation_id, template_id)"
        ");";
    if (exec_simple(db, sql_seed_extra) != 0) {
        return -1;
    }

    finalize_cached_statements(db);
    if (exec_simple(db,"INSERT OR IGNORE INTO naval_port_regions(province_id,sea_zone) SELECT v.column1,v.column2 FROM (VALUES (2,'CHANNEL'),(3,'CHANNEL'),(7,'CHANNEL'),(8,'CHANNEL'),(11,'CHANNEL'),(55,'CHANNEL'),(74,'CHANNEL'),(78,'CHANNEL'),(83,'CHANNEL'),(1,'NORTH_SEA'),(12,'NORTH_SEA'),(15,'NORTH_SEA'),(25,'NORTH_SEA'),(26,'NORTH_SEA'),(51,'NORTH_SEA'),(61,'NORTH_SEA'),(67,'NORTH_SEA'),(82,'NORTH_SEA'),(84,'NORTH_SEA'),(101,'NORTH_SEA'),(102,'NORTH_SEA'),(110,'NORTH_SEA'),(21,'BALTIC'),(27,'BALTIC'),(28,'BALTIC'),(30,'BALTIC'),(33,'BALTIC'),(42,'BALTIC'),(49,'BALTIC'),(60,'BALTIC'),(69,'BALTIC'),(96,'BALTIC'),(103,'BALTIC'),(104,'BALTIC'),(105,'BALTIC'),(4,'MED'),(6,'MED'),(10,'MED'),(23,'MED'),(24,'MED'),(40,'MED'),(41,'MED'),(58,'MED'),(59,'MED'),(63,'MED'),(64,'MED'),(65,'MED'),(86,'MED'),(88,'MED'),(89,'MED'),(91,'MED'),(92,'MED'),(100,'MED'),(108,'MED'),(123,'MED'),(132,'MED')) v JOIN provinces p ON p.id=v.column1;")!=0) return -1;
    if (db_sync_naval_ships(db->conn) != 0) return -1;
    return prepare_cached_statements(db);
}

int db_begin(HoIDB *db) {
    return exec_simple(db, "BEGIN TRANSACTION;");
}

int db_commit(HoIDB *db) {
    return exec_simple(db, "COMMIT;");
}

int db_rollback(HoIDB *db) {
    return exec_simple(db, "ROLLBACK;");
}

int db_get_game_day(HoIDB *db, int *out_day) {
    if (!db || !out_day || !db->stmt_get_day) {
        return -1;
    }
    sqlite3_reset(db->stmt_get_day);
    int rc = sqlite3_step(db->stmt_get_day);
    if (rc != SQLITE_ROW) {
        set_err(db, NULL);
        return -1;
    }
    *out_day = sqlite3_column_int(db->stmt_get_day, 0);
    return 0;
}

int db_get_game_date(HoIDB *db, int *out_day, char *out_date, size_t date_sz) {
    if (!db || !out_day || !out_date || date_sz == 0) {
        return -1;
    }
    const char *sql =
        "SELECT current_day, "
        "strftime('%d.%m.', date(start_date, '+' || (current_day - 1) || ' days')) || "
        "substr(strftime('%Y', date(start_date, '+' || (current_day - 1) || ' days')), 3, 2) "
        "FROM game_state WHERE id = 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    int rc = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        *out_day = sqlite3_column_int(stmt, 0);
        copy_str(out_date, date_sz, sqlite3_column_text(stmt, 1));
        rc = 0;
    } else {
        set_err(db, "game_state row missing");
    }
    sqlite3_finalize(stmt);
    return rc;
}

int db_set_game_day(HoIDB *db, int day) {
    if (!db || !db->stmt_set_day) {
        return -1;
    }
    sqlite3_reset(db->stmt_set_day);
    sqlite3_bind_int(db->stmt_set_day, 1, day);
    if (sqlite3_step(db->stmt_set_day) != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    return 0;
}

int db_update_supply(HoIDB *db, int *out_encircled_count) {
    if (!db || !db->stmt_update_supply) {
        return -1;
    }
    sqlite3_reset(db->stmt_update_supply);
    if (sqlite3_step(db->stmt_update_supply) != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }

    if (out_encircled_count) {
        sqlite3_stmt *stmt = NULL;
        if (sqlite3_prepare_v2(db->conn, "SELECT COUNT(*) FROM units WHERE is_encircled = 1;", -1, &stmt, NULL) != SQLITE_OK) {
            set_err(db, NULL);
            return -1;
        }
        *out_encircled_count = 0;
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            *out_encircled_count = sqlite3_column_int(stmt, 0);
        }
        sqlite3_finalize(stmt);
    }
    return 0;
}

int db_get_supplied_provinces(HoIDB *db, int nation_id, int *out_ids, int max_ids, int *out_count) {
    if (!db || !db->stmt_supplied_provinces || !out_ids || !out_count) {
        return -1;
    }
    sqlite3_reset(db->stmt_supplied_provinces);
    sqlite3_bind_int(db->stmt_supplied_provinces, 1, nation_id);

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(db->stmt_supplied_provinces)) == SQLITE_ROW) {
        if (count < max_ids) {
            out_ids[count++] = sqlite3_column_int(db->stmt_supplied_provinces, 0);
        } else {
            break;
        }
    }
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_set_province_controller(HoIDB *db, int province_id, int new_controller_id) {
    if (!db || !db->stmt_set_controller) {
        return -1;
    }
    sqlite3_reset(db->stmt_set_controller);
    sqlite3_bind_int(db->stmt_set_controller, 1, province_id);
    sqlite3_bind_int(db->stmt_set_controller, 2, new_controller_id);
    if (sqlite3_step(db->stmt_set_controller) != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    return 0;
}

static void read_nation_row(sqlite3_stmt *stmt, DbNation *n) {
    memset(n, 0, sizeof(*n));
    n->id = sqlite3_column_int(stmt, 0);
    copy_str(n->tag, sizeof(n->tag), sqlite3_column_text(stmt, 1));
    copy_str(n->name, sizeof(n->name), sqlite3_column_text(stmt, 2));
    copy_str(n->color_hex, sizeof(n->color_hex), sqlite3_column_text(stmt, 3));
    copy_str(n->ideology, sizeof(n->ideology), sqlite3_column_text(stmt, 4));
    n->political_power = sqlite3_column_double(stmt, 5);
    n->manpower = sqlite3_column_int(stmt, 6);
    n->capital_province_id = sqlite3_column_int(stmt, 7);
    n->is_player = sqlite3_column_int(stmt, 8);
    n->initial_manpower = sqlite3_column_int(stmt, 9);
    n->stability = sqlite3_column_double(stmt, 10);
    n->morale = sqlite3_column_double(stmt, 11);
    n->resolve_base = sqlite3_column_double(stmt, 12);
    n->recent_casualties = sqlite3_column_double(stmt, 13);
    n->food_deficit_days = sqlite3_column_int(stmt, 14);
    n->rally_bonus_applied = sqlite3_column_int(stmt, 15);
    copy_str(n->leader_name, sizeof(n->leader_name), sqlite3_column_text(stmt, 16));
    copy_str(n->leader_title, sizeof(n->leader_title), sqlite3_column_text(stmt, 17));
    n->puppet_master_id = sqlite3_column_int(stmt, 18);
    n->is_capitulated = sqlite3_column_int(stmt, 19);
    copy_str(n->conscription_law, sizeof(n->conscription_law), sqlite3_column_text(stmt, 20));
    copy_str(n->economy_law, sizeof(n->economy_law), sqlite3_column_text(stmt, 21));
    if (n->conscription_law[0] == '\0') copy_str(n->conscription_law, sizeof(n->conscription_law), (const unsigned char *)"LIMITED");
    if (n->economy_law[0] == '\0') copy_str(n->economy_law, sizeof(n->economy_law), (const unsigned char *)"CIVILIAN");
}

int db_set_nation_conscription_law(sqlite3 *db, int nation_id, const char *law_code) {
    if (!db || nation_id <= 0 || !law_code) return -1;
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db, "UPDATE nations SET conscription_law = ?1 WHERE id = ?2;", -1, &s, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_text(s, 1, law_code, -1, SQLITE_STATIC);
    sqlite3_bind_int(s, 2, nation_id);
    int rc = sqlite3_step(s);
    sqlite3_finalize(s);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_nation_economy_law(sqlite3 *db, int nation_id, const char *law_code) {
    if (!db || nation_id <= 0 || !law_code) return -1;
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db, "UPDATE nations SET economy_law = ?1 WHERE id = ?2;", -1, &s, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_text(s, 1, law_code, -1, SQLITE_STATIC);
    sqlite3_bind_int(s, 2, nation_id);
    int rc = sqlite3_step(s);
    sqlite3_finalize(s);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_get_nation_by_tag(HoIDB *db, const char *tag, DbNation *out_nation) {
    if (!db || !tag || !out_nation) {
        return -1;
    }
    const char *sql =
        "SELECT id, tag, name, color_hex, ideology, political_power, manpower, "
        "COALESCE(capital_province_id, 0), is_player, "
        "initial_manpower, stability, morale, resolve_base, recent_casualties, food_deficit_days, rally_bonus_applied, "
        "leader_name, leader_title, COALESCE(puppet_master_id, 0), COALESCE(is_capitulated, 0), "
        "COALESCE(conscription_law, 'LIMITED'), COALESCE(economy_law, 'CIVILIAN') "
        "FROM nations WHERE tag = ?1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_text(stmt, 1, tag, -1, SQLITE_STATIC);

    int found = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        read_nation_row(stmt, out_nation);
        found = 0;
    } else {
        set_err(db, "nation not found");
    }
    sqlite3_finalize(stmt);
    return found;
}

int db_get_player_nation(HoIDB *db, DbNation *out_nation) {
    if (!db || !out_nation) {
        return -1;
    }
    const char *sql =
        "SELECT id, tag, name, color_hex, ideology, political_power, manpower, "
        "COALESCE(capital_province_id, 0), is_player, "
        "initial_manpower, stability, morale, resolve_base, recent_casualties, food_deficit_days, rally_bonus_applied, "
        "leader_name, leader_title, COALESCE(puppet_master_id, 0), COALESCE(is_capitulated, 0), "
        "COALESCE(conscription_law, 'LIMITED'), COALESCE(economy_law, 'CIVILIAN') "
        "FROM nations WHERE is_player = 1 ORDER BY id LIMIT 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    int found = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        read_nation_row(stmt, out_nation);
        found = 0;
    } else {
        set_err(db, "player nation not found");
    }
    sqlite3_finalize(stmt);
    return found;
}

int db_set_player_nation(HoIDB *db, int nation_id) {
    if (!db || nation_id <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn,
            "UPDATE nations SET is_player = CASE WHEN id = ?1 THEN 1 ELSE 0 END;",
            -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    int rc = sqlite3_step(stmt) == SQLITE_DONE ? 0 : -1;
    if (rc != 0) {
        set_err(db, NULL);
    }
    sqlite3_finalize(stmt);
    return rc;
}

int db_checkpoint(HoIDB *db) {
    if (!db || !db->conn) {
        return -1;
    }
    return sqlite3_wal_checkpoint_v2(db->conn, NULL, SQLITE_CHECKPOINT_TRUNCATE, NULL, NULL) == SQLITE_OK ? 0 : -1;
}

int db_save_to_file(HoIDB *db, const char *file_path) {
    if (!db || !db->conn || !file_path || file_path[0] == '\0') {
        return -1;
    }
    sqlite3 *dst = NULL;
    if (sqlite3_open(file_path, &dst) != SQLITE_OK) {
        if (dst) {
            set_err(db, sqlite3_errmsg(dst));
            sqlite3_close(dst);
        }
        return -1;
    }
    sqlite3_busy_timeout(dst, 5000);

    sqlite3_backup *bk = sqlite3_backup_init(dst, "main", db->conn, "main");
    if (!bk) {
        set_err(db, sqlite3_errmsg(dst));
        sqlite3_close(dst);
        return -1;
    }
    int step_rc = sqlite3_backup_step(bk, -1);
    int fin_rc = sqlite3_backup_finish(bk);
    if (step_rc != SQLITE_DONE || fin_rc != SQLITE_OK) {
        set_err(db, sqlite3_errmsg(dst));
        sqlite3_close(dst);
        return -1;
    }

    sqlite3_wal_checkpoint_v2(dst, NULL, SQLITE_CHECKPOINT_TRUNCATE, NULL, NULL);
    sqlite3_close(dst);
    return 0;
}

int db_load_from_file(HoIDB *db, const char *file_path) {
    if (!db || !db->conn || !file_path || file_path[0] == '\0') {
        return -1;
    }
    sqlite3 *src = NULL;
    int open_rc = sqlite3_open_v2(file_path, &src, SQLITE_OPEN_READWRITE, NULL);
    if (open_rc != SQLITE_OK) {
        if (src) sqlite3_close(src);
        src = NULL;
        open_rc = sqlite3_open_v2(file_path, &src, SQLITE_OPEN_READONLY, NULL);
    }
    if (open_rc != SQLITE_OK) {
        if (src) {
            set_err(db, sqlite3_errmsg(src));
            sqlite3_close(src);
        }
        return -1;
    }
    sqlite3_busy_timeout(src, 5000);

    sqlite3_backup *bk = sqlite3_backup_init(db->conn, "main", src, "main");
    if (!bk) {
        set_err(db, sqlite3_errmsg(db->conn));
        sqlite3_close(src);
        return -1;
    }
    int step_rc = sqlite3_backup_step(bk, -1);
    int fin_rc = sqlite3_backup_finish(bk);
    sqlite3_close(src);
    if (step_rc != SQLITE_DONE || fin_rc != SQLITE_OK) {
        set_err(db, sqlite3_errmsg(db->conn));
        return -1;
    }

    exec_simple(db, "PRAGMA foreign_keys = ON;");
    return 0;
}

int db_get_nation_economy(HoIDB *db, int nation_id, DbNationEconomy *out_econ) {
    if (!db || !out_econ) {
        return -1;
    }
    const char *sql =
        "SELECT nation_id, tag, name, provinces_controlled, factories_civ, factories_mil, "
        "steel, oil, rubber, assigned_mil_factories, "
        "raw_materials, fuel, food, food_demand, budget_income, army_upkeep, budget_treasury, food_stock "
        "FROM v_nation_economy WHERE nation_id = ?1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int found = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        memset(out_econ, 0, sizeof(*out_econ));
        out_econ->nation_id = sqlite3_column_int(stmt, 0);
        copy_str(out_econ->tag, sizeof(out_econ->tag), sqlite3_column_text(stmt, 1));
        copy_str(out_econ->name, sizeof(out_econ->name), sqlite3_column_text(stmt, 2));
        out_econ->provinces_controlled = sqlite3_column_int(stmt, 3);
        out_econ->factories_civ = sqlite3_column_int(stmt, 4);
        out_econ->factories_mil = sqlite3_column_int(stmt, 5);
        out_econ->steel = sqlite3_column_int(stmt, 6);
        out_econ->oil = sqlite3_column_int(stmt, 7);
        out_econ->rubber = sqlite3_column_int(stmt, 8);
        out_econ->assigned_mil_factories = sqlite3_column_int(stmt, 9);
        out_econ->raw_materials = sqlite3_column_int(stmt, 10);
        out_econ->fuel = sqlite3_column_int(stmt, 11);
        out_econ->food = sqlite3_column_int(stmt, 12);
        out_econ->food_demand = sqlite3_column_int(stmt, 13);
        out_econ->budget_income = sqlite3_column_int(stmt, 14);
        out_econ->army_upkeep = sqlite3_column_int(stmt, 15);
        out_econ->budget_treasury = sqlite3_column_double(stmt, 16);
        out_econ->food_stock = sqlite3_column_double(stmt, 17);
        found = 0;
    }
    sqlite3_finalize(stmt);
    return found;
}

int db_load_nations(HoIDB *db, DbNation *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT id, tag, name, color_hex, ideology, political_power, manpower, "
        "COALESCE(capital_province_id, 0), is_player, "
        "initial_manpower, stability, morale, resolve_base, recent_casualties, food_deficit_days, rally_bonus_applied, "
        "leader_name, leader_title, COALESCE(puppet_master_id, 0), COALESCE(is_capitulated, 0), "
        "COALESCE(conscription_law, 'LIMITED'), COALESCE(economy_law, 'CIVILIAN') "
        "FROM nations ORDER BY id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            read_nation_row(stmt, &out_arr[count]);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_provinces(HoIDB *db, DbProvince *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT id, name, owner_id, controller_id, terrain, factories_civ, factories_mil, "
        "infrastructure, has_supply_hub, steel, oil, rubber, center_x, center_y, polygon_json, "
        "COALESCE(dockyards, 0), COALESCE(is_coastal, 0), COALESCE(has_port, 0), COALESCE(airfield_level, 0) "
        "FROM provinces ORDER BY id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbProvince *p = &out_arr[count];
            memset(p, 0, sizeof(*p));
            p->id = sqlite3_column_int(stmt, 0);
            copy_str(p->name, sizeof(p->name), sqlite3_column_text(stmt, 1));
            p->owner_id = sqlite3_column_int(stmt, 2);
            p->controller_id = sqlite3_column_int(stmt, 3);
            copy_str(p->terrain, sizeof(p->terrain), sqlite3_column_text(stmt, 4));
            p->factories_civ = sqlite3_column_int(stmt, 5);
            p->factories_mil = sqlite3_column_int(stmt, 6);
            p->infrastructure = sqlite3_column_int(stmt, 7);
            p->has_supply_hub = sqlite3_column_int(stmt, 8);
            p->steel = sqlite3_column_int(stmt, 9);
            p->oil = sqlite3_column_int(stmt, 10);
            p->rubber = sqlite3_column_int(stmt, 11);
            p->center_x = sqlite3_column_double(stmt, 12);
            p->center_y = sqlite3_column_double(stmt, 13);
            copy_str(p->polygon_json, sizeof(p->polygon_json), sqlite3_column_text(stmt, 14));
            p->dockyards = sqlite3_column_int(stmt, 15);
            p->is_coastal = sqlite3_column_int(stmt, 16);
            p->has_port = sqlite3_column_int(stmt, 17);
            p->airfield_level = sqlite3_column_int(stmt, 18);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_units(HoIDB *db, DbUnit *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT u.id, u.nation_id, u.template_id, ut.name, u.province_id, "
        "COALESCE(u.target_province_id, 0), u.move_progress, u.org, "
        "ut.max_org * COALESCE(m.max_org_mult, 1.0), "
        "u.hp, ut.max_hp * COALESCE(m.hp_mult, 1.0), u.equip_ratio, "
        "ut.attack * COALESCE(m.attack_mult, 1.0), "
        "ut.defense * COALESCE(m.defense_mult, 1.0), "
        "ut.soft_attack * COALESCE(m.attack_mult, 1.0), "
        "ut.soft_defense * COALESCE(m.defense_mult, 1.0), "
        "ut.hard_attack * COALESCE(m.attack_mult, 1.0), "
        "ut.hard_defense * COALESCE(m.defense_mult, 1.0), "
        "CAST(ut.req_inf_kit * COALESCE(m.equip_mult, 1.0) + 0.5 AS INTEGER), "
        "CAST(ut.req_truck * COALESCE(m.equip_mult, 1.0) + 0.5 AS INTEGER), "
        "CAST(ut.req_tank * COALESCE(m.equip_mult, 1.0) + 0.5 AS INTEGER), "
        "ut.speed * COALESCE(m.speed_mult, 1.0), "
        "u.is_encircled, COALESCE(u.army_id, 0) "
        "FROM units u "
        "JOIN unit_templates ut ON ut.id = u.template_id "
        "LEFT JOIN nation_template_modifiers m ON m.nation_id = u.nation_id AND m.template_id = u.template_id "
        "ORDER BY u.id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbUnit *u = &out_arr[count];
            memset(u, 0, sizeof(*u));
            u->id = sqlite3_column_int(stmt, 0);
            u->nation_id = sqlite3_column_int(stmt, 1);
            u->template_id = sqlite3_column_int(stmt, 2);
            copy_str(u->template_name, sizeof(u->template_name), sqlite3_column_text(stmt, 3));
            u->province_id = sqlite3_column_int(stmt, 4);
            u->target_province_id = sqlite3_column_int(stmt, 5);
            u->move_progress = sqlite3_column_double(stmt, 6);
            u->org = sqlite3_column_double(stmt, 7);
            u->max_org = sqlite3_column_double(stmt, 8);
            u->hp = sqlite3_column_double(stmt, 9);
            u->max_hp = sqlite3_column_double(stmt, 10);
            u->equip_ratio = sqlite3_column_double(stmt, 11);
            if (u->equip_ratio < 0.0) u->equip_ratio = 0.0;
            if (u->equip_ratio > 1.0) u->equip_ratio = 1.0;
            u->attack = sqlite3_column_double(stmt, 12);
            u->defense = sqlite3_column_double(stmt, 13);
            u->soft_attack = sqlite3_column_double(stmt, 14);
            u->soft_defense = sqlite3_column_double(stmt, 15);
            u->hard_attack = sqlite3_column_double(stmt, 16);
            u->hard_defense = sqlite3_column_double(stmt, 17);
            u->req_inf_kit = sqlite3_column_int(stmt, 18);
            u->req_truck = sqlite3_column_int(stmt, 19);
            u->req_tank = sqlite3_column_int(stmt, 20);
            u->speed = sqlite3_column_double(stmt, 21);
            u->is_encircled = sqlite3_column_int(stmt, 22);
            u->army_id = sqlite3_column_int(stmt, 23);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_frontline(HoIDB *db, int nation_id, DbFrontlineEdge *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT nation_id, nation_tag, province_id, province_name, enemy_nation_id, "
        "enemy_tag, enemy_province_id, enemy_province_name, has_river, friendly_units, enemy_units "
        "FROM v_frontline_status WHERE nation_id = ?1 ORDER BY province_id, enemy_province_id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbFrontlineEdge *f = &out_arr[count];
            memset(f, 0, sizeof(*f));
            f->nation_id = sqlite3_column_int(stmt, 0);
            copy_str(f->nation_tag, sizeof(f->nation_tag), sqlite3_column_text(stmt, 1));
            f->province_id = sqlite3_column_int(stmt, 2);
            copy_str(f->province_name, sizeof(f->province_name), sqlite3_column_text(stmt, 3));
            f->enemy_nation_id = sqlite3_column_int(stmt, 4);
            copy_str(f->enemy_tag, sizeof(f->enemy_tag), sqlite3_column_text(stmt, 5));
            f->enemy_province_id = sqlite3_column_int(stmt, 6);
            copy_str(f->enemy_province_name, sizeof(f->enemy_province_name), sqlite3_column_text(stmt, 7));
            f->has_river = sqlite3_column_int(stmt, 8);
            f->friendly_units = sqlite3_column_int(stmt, 9);
            f->enemy_units = sqlite3_column_int(stmt, 10);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_neighbors(HoIDB *db, DbNeighbor *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT province_a_id, province_b_id, has_river, rail_level "
        "FROM province_neighbors "
        "WHERE province_a_id < province_b_id "
        "ORDER BY province_a_id, province_b_id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbNeighbor *nb = &out_arr[count];
            nb->province_a_id = sqlite3_column_int(stmt, 0);
            nb->province_b_id = sqlite3_column_int(stmt, 1);
            nb->has_river = sqlite3_column_int(stmt, 2);
            nb->rail_level = sqlite3_column_int(stmt, 3);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_diplomacy(HoIDB *db, int nation_id, DbDiplomacy *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT d.nation_a_id, d.nation_b_id, na.tag, nb.tag, d.relation_type, d.opinion, "
        "COALESCE(d.war_start_day, 0), COALESCE(d.war_score_a, 0.0), COALESCE(d.war_score_b, 0.0) "
        "FROM diplomacy d "
        "JOIN nations na ON na.id = d.nation_a_id "
        "JOIN nations nb ON nb.id = d.nation_b_id "
        "WHERE d.nation_a_id = ?1 OR d.nation_b_id = ?1 "
        "ORDER BY CASE d.relation_type WHEN 'WAR' THEN 0 WHEN 'ALLIANCE' THEN 1 ELSE 2 END, d.opinion DESC;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbDiplomacy *d = &out_arr[count];
            memset(d, 0, sizeof(*d));
            d->nation_a_id = sqlite3_column_int(stmt, 0);
            d->nation_b_id = sqlite3_column_int(stmt, 1);
            copy_str(d->tag_a, sizeof(d->tag_a), sqlite3_column_text(stmt, 2));
            copy_str(d->tag_b, sizeof(d->tag_b), sqlite3_column_text(stmt, 3));
            copy_str(d->relation_type, sizeof(d->relation_type), sqlite3_column_text(stmt, 4));
            d->opinion = sqlite3_column_int(stmt, 5);
            d->war_start_day = sqlite3_column_int(stmt, 6);
            d->war_score_a = sqlite3_column_double(stmt, 7);
            d->war_score_b = sqlite3_column_double(stmt, 8);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_production_lines(HoIDB *db, int nation_id, DbProductionLine *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT pl.id, pl.nation_id, pl.template_id, ut.name, ut.prod_cost, "
        "pl.factories_assigned, pl.progress "
        "FROM production_lines pl "
        "JOIN unit_templates ut ON ut.id = pl.template_id "
        "WHERE pl.nation_id = ?1 ORDER BY pl.id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbProductionLine *pl = &out_arr[count];
            memset(pl, 0, sizeof(*pl));
            pl->id = sqlite3_column_int(stmt, 0);
            pl->nation_id = sqlite3_column_int(stmt, 1);
            pl->template_id = sqlite3_column_int(stmt, 2);
            copy_str(pl->template_name, sizeof(pl->template_name), sqlite3_column_text(stmt, 3));
            pl->prod_cost = sqlite3_column_double(stmt, 4);
            pl->factories_assigned = sqlite3_column_int(stmt, 5);
            pl->progress = sqlite3_column_double(stmt, 6);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_unit_templates(HoIDB *db, DbUnitTemplate *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT id, name, attack, defense, max_org, supply_use, prod_cost, "
        "soft_attack, soft_defense, hard_attack, hard_defense, max_hp, "
        "req_inf_kit, req_truck, req_tank, speed "
        "FROM unit_templates ORDER BY id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbUnitTemplate *ut = &out_arr[count];
            memset(ut, 0, sizeof(*ut));
            ut->id = sqlite3_column_int(stmt, 0);
            copy_str(ut->name, sizeof(ut->name), sqlite3_column_text(stmt, 1));
            ut->attack = sqlite3_column_double(stmt, 2);
            ut->defense = sqlite3_column_double(stmt, 3);
            ut->max_org = sqlite3_column_double(stmt, 4);
            ut->supply_use = sqlite3_column_double(stmt, 5);
            ut->prod_cost = sqlite3_column_double(stmt, 6);
            ut->soft_attack = sqlite3_column_double(stmt, 7);
            ut->soft_defense = sqlite3_column_double(stmt, 8);
            ut->hard_attack = sqlite3_column_double(stmt, 9);
            ut->hard_defense = sqlite3_column_double(stmt, 10);
            ut->max_hp = sqlite3_column_double(stmt, 11);
            ut->req_inf_kit = sqlite3_column_int(stmt, 12);
            ut->req_truck = sqlite3_column_int(stmt, 13);
            ut->req_tank = sqlite3_column_int(stmt, 14);
            ut->req_manpower = 10000;
            ut->speed = sqlite3_column_double(stmt, 15);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_unit_templates_for_nation(HoIDB *db, int nation_id, DbUnitTemplate *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    if (nation_id <= 0) {
        return db_load_unit_templates(db, out_arr, max_count, out_count);
    }
    const char *sql =
        "SELECT ut.id, ut.name, "
        "ut.attack * COALESCE(m.attack_mult, 1.0), "
        "ut.defense * COALESCE(m.defense_mult, 1.0), "
        "ut.max_org * COALESCE(m.max_org_mult, 1.0), "
        "ut.supply_use * COALESCE(m.supply_mult, 1.0), "
        "ut.prod_cost * COALESCE(m.prod_cost_mult, 1.0), "
        "ut.soft_attack * COALESCE(m.attack_mult, 1.0), "
        "ut.soft_defense * COALESCE(m.defense_mult, 1.0), "
        "ut.hard_attack * COALESCE(m.attack_mult, 1.0), "
        "ut.hard_defense * COALESCE(m.defense_mult, 1.0), "
        "ut.max_hp * COALESCE(m.hp_mult, 1.0), "
        "CAST(ut.req_inf_kit * COALESCE(m.equip_mult, 1.0) + 0.5 AS INTEGER), "
        "CAST(ut.req_truck * COALESCE(m.equip_mult, 1.0) + 0.5 AS INTEGER), "
        "CAST(ut.req_tank * COALESCE(m.equip_mult, 1.0) + 0.5 AS INTEGER), "
        "CAST(10000.0 * COALESCE(m.manpower_mult, 1.0) + 0.5 AS INTEGER), "
        "ut.speed * COALESCE(m.speed_mult, 1.0) "
        "FROM unit_templates ut "
        "LEFT JOIN nation_template_modifiers m ON m.nation_id = ?1 AND m.template_id = ut.id "
        "ORDER BY ut.id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbUnitTemplate *ut = &out_arr[count];
            memset(ut, 0, sizeof(*ut));
            ut->id = sqlite3_column_int(stmt, 0);
            copy_str(ut->name, sizeof(ut->name), sqlite3_column_text(stmt, 1));
            ut->attack = sqlite3_column_double(stmt, 2);
            ut->defense = sqlite3_column_double(stmt, 3);
            ut->max_org = sqlite3_column_double(stmt, 4);
            ut->supply_use = sqlite3_column_double(stmt, 5);
            ut->prod_cost = sqlite3_column_double(stmt, 6);
            ut->soft_attack = sqlite3_column_double(stmt, 7);
            ut->soft_defense = sqlite3_column_double(stmt, 8);
            ut->hard_attack = sqlite3_column_double(stmt, 9);
            ut->hard_defense = sqlite3_column_double(stmt, 10);
            ut->max_hp = sqlite3_column_double(stmt, 11);
            ut->req_inf_kit = sqlite3_column_int(stmt, 12);
            ut->req_truck = sqlite3_column_int(stmt, 13);
            ut->req_tank = sqlite3_column_int(stmt, 14);
            ut->req_manpower = sqlite3_column_int(stmt, 15);
            ut->speed = sqlite3_column_double(stmt, 16);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_events(HoIDB *db, DbEvent *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) {
        return -1;
    }
    const char *sql =
        "SELECT id, game_day, event_type, description "
        "FROM event_log ORDER BY id DESC LIMIT 128;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbEvent *e = &out_arr[count];
            memset(e, 0, sizeof(*e));
            e->id = sqlite3_column_int(stmt, 0);
            e->game_day = sqlite3_column_int(stmt, 1);
            copy_str(e->event_type, sizeof(e->event_type), sqlite3_column_text(stmt, 2));
            copy_str(e->description, sizeof(e->description), sqlite3_column_text(stmt, 3));
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_get_diplomacy_relation(HoIDB *db, int nation_a, int nation_b, char *out_rel, size_t rel_sz) {
    if (!db || !out_rel || rel_sz == 0) {
        return -1;
    }
    if (nation_a == nation_b) {
        snprintf(out_rel, rel_sz, "%s", "SELF");
        return 0;
    }
    int a = nation_a < nation_b ? nation_a : nation_b;
    int b = nation_a < nation_b ? nation_b : nation_a;
    const char *sql = "SELECT relation_type FROM diplomacy WHERE nation_a_id = ?1 AND nation_b_id = ?2;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, a);
    sqlite3_bind_int(stmt, 2, b);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        copy_str(out_rel, rel_sz, sqlite3_column_text(stmt, 0));
    } else {
        snprintf(out_rel, rel_sz, "%s", "NEUTRAL");
    }
    sqlite3_finalize(stmt);
    return 0;
}

int db_are_neighbors(HoIDB *db, int prov_a, int prov_b, int *out_has_river) {
    if (!db) {
        return -1;
    }
    const char *sql =
        "SELECT has_river FROM province_neighbors "
        "WHERE province_a_id = ?1 AND province_b_id = ?2;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, prov_a);
    sqlite3_bind_int(stmt, 2, prov_b);
    int found = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        found = 1;
        if (out_has_river) {
            *out_has_river = sqlite3_column_int(stmt, 0);
        }
    }
    sqlite3_finalize(stmt);
    return found ? 1 : 0;
}

int db_peek_save_info(const char *db_path, DbSaveInfo *out_info) {
    if (!db_path || !out_info) {
        return -1;
    }
    memset(out_info, 0, sizeof(*out_info));

    sqlite3 *conn = NULL;
    if (sqlite3_open_v2(db_path, &conn, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        if (conn) sqlite3_close(conn);
        return -1;
    }

    const char *sql =
        "SELECT n.tag, n.name, n.color_hex, "
        "gs.current_day, "
        "strftime('%d.%m.', date(gs.start_date, '+' || (gs.current_day - 1) || ' days')) || "
        "substr(strftime('%Y', date(gs.start_date, '+' || (gs.current_day - 1) || ' days')), 3, 2), "
        "(SELECT COUNT(*) FROM provinces p WHERE p.controller_id = n.id) "
        "FROM game_state gs "
        "JOIN nations n ON n.is_player = 1 "
        "WHERE gs.id = 1 LIMIT 1;";

    sqlite3_stmt *stmt = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(conn, sql, -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            copy_str(out_info->nation_tag, sizeof(out_info->nation_tag), sqlite3_column_text(stmt, 0));
            copy_str(out_info->nation_name, sizeof(out_info->nation_name), sqlite3_column_text(stmt, 1));
            copy_str(out_info->color_hex, sizeof(out_info->color_hex), sqlite3_column_text(stmt, 2));
            out_info->game_day = sqlite3_column_int(stmt, 3);
            copy_str(out_info->game_date, sizeof(out_info->game_date), sqlite3_column_text(stmt, 4));
            out_info->provinces_controlled = sqlite3_column_int(stmt, 5);
            rc = 0;
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(conn);
    return rc;
}

int db_province_region_id(int province_id) {
    if ((province_id >= 25 && province_id <= 29) || province_id == 49 || province_id == 51 || province_id == 54) return 2;
    if ((province_id >= 22 && province_id <= 24) || (province_id >= 34 && province_id <= 41) ||
        province_id == 53 || (province_id >= 62 && province_id <= 65)) return 3;
    if ((province_id >= 17 && province_id <= 21) || (province_id >= 30 && province_id <= 33) ||
        (province_id >= 42 && province_id <= 48) || province_id == 50 || province_id == 52 ||
        province_id == 56 || province_id == 57 || province_id == 60 ||
        (province_id >= 69 && province_id <= 73) || (province_id >= 79 && province_id <= 81)) return 4;
    return 1;
}

int db_province_food_yield(const char *terrain) {
    if (!terrain) return 3;
    if (strcmp(terrain, "PLAINS") == 0) return 7;
    if (strcmp(terrain, "HILLS") == 0)  return 5;
    if (strcmp(terrain, "FOREST") == 0) return 4;
    if (strcmp(terrain, "URBAN") == 0)  return 3;
    if (strcmp(terrain, "MARSH") == 0)  return 3;
    return 3;
}

int db_province_budget_yield(int factories_civ, const char *terrain) {
    return factories_civ * 4 + (terrain && strcmp(terrain, "URBAN") == 0 ? 4 : 1);
}

int db_load_escalation_regions(HoIDB *db, DbEscalationRegion *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) return -1;
    const char *sql = "SELECT id, code, level FROM escalation_regions ORDER BY level DESC, id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbEscalationRegion *r = &out_arr[count];
            r->id = sqlite3_column_int(stmt, 0);
            copy_str(r->code, sizeof(r->code), sqlite3_column_text(stmt, 1));
            r->level = sqlite3_column_double(stmt, 2);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_nation_threats(HoIDB *db, DbNationThreat *out_arr, int max_count, int *out_count) {
    if (!db || !out_arr || !out_count) return -1;
    const char *sql =
        "SELECT nt.nation_id, n.tag, n.name, n.color_hex, nt.threat_level, nt.threat_delta "
        "FROM nation_threat nt "
        "JOIN nations n ON n.id = nt.nation_id "
        "WHERE EXISTS (SELECT 1 FROM provinces p WHERE p.controller_id = n.id) "
        "ORDER BY nt.threat_level DESC, nt.threat_delta DESC, n.id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbNationThreat *t = &out_arr[count];
            t->nation_id = sqlite3_column_int(stmt, 0);
            copy_str(t->tag, sizeof(t->tag), sqlite3_column_text(stmt, 1));
            copy_str(t->name, sizeof(t->name), sqlite3_column_text(stmt, 2));
            copy_str(t->color_hex, sizeof(t->color_hex), sqlite3_column_text(stmt, 3));
            t->threat_level = sqlite3_column_double(stmt, 4);
            t->threat_delta = sqlite3_column_double(stmt, 5);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_get_global_escalation(HoIDB *db, double *out_level) {
    if (!db || !out_level) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, "SELECT COALESCE(MAX(level), 0.0) FROM escalation_regions;", -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    *out_level = 0.0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        *out_level = sqlite3_column_double(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return 0;
}

int db_add_casualties(HoIDB *db, int nation_id, int manpower_lost, int divisions_lost) {
    if (!db || nation_id <= 0 || (manpower_lost <= 0 && divisions_lost <= 0)) {
        return 0;
    }
    if (manpower_lost < 0) manpower_lost = 0;
    if (divisions_lost < 0) divisions_lost = 0;

    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO war_casualties (nation_id, manpower_lost, divisions_lost) "
        "VALUES (?1, ?2, ?3) "
        "ON CONFLICT(nation_id) DO UPDATE SET "
        "    manpower_lost = manpower_lost + excluded.manpower_lost, "
        "    divisions_lost = divisions_lost + excluded.divisions_lost;";
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_int(stmt, 2, manpower_lost);
    sqlite3_bind_int(stmt, 3, divisions_lost);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    return 0;
}

static void fill_war_participant(sqlite3_stmt *stmt, DbWarParticipant *p) {
    memset(p, 0, sizeof(*p));
    p->nation_id = sqlite3_column_int(stmt, 0);
    copy_str(p->tag, sizeof(p->tag), sqlite3_column_text(stmt, 1));
    copy_str(p->name, sizeof(p->name), sqlite3_column_text(stmt, 2));
    copy_str(p->color_hex, sizeof(p->color_hex), sqlite3_column_text(stmt, 3));
    p->divisions = sqlite3_column_int(stmt, 4);
    p->factories_civ = sqlite3_column_int(stmt, 5);
    p->factories_mil = sqlite3_column_int(stmt, 6);
    p->total_factories = sqlite3_column_int(stmt, 7);
    p->manpower_lost = sqlite3_column_int(stmt, 8);
    p->divisions_lost = sqlite3_column_int(stmt, 9);
    p->inf_kit_lost = sqlite3_column_int(stmt, 10);
    p->trucks_lost = sqlite3_column_int(stmt, 11);
    p->tanks_lost = sqlite3_column_int(stmt, 12);
}

int db_add_equipment_casualties(HoIDB *db, int nation_id, int inf_kit_lost, int trucks_lost, int tanks_lost) {
    if (!db || nation_id <= 0 || (inf_kit_lost <= 0 && trucks_lost <= 0 && tanks_lost <= 0)) {
        return 0;
    }
    if (inf_kit_lost < 0) inf_kit_lost = 0;
    if (trucks_lost < 0) trucks_lost = 0;
    if (tanks_lost < 0) tanks_lost = 0;

    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO war_casualties (nation_id, inf_kit_lost, trucks_lost, tanks_lost) "
        "VALUES (?1, ?2, ?3, ?4) "
        "ON CONFLICT(nation_id) DO UPDATE SET "
        "    inf_kit_lost = inf_kit_lost + excluded.inf_kit_lost, "
        "    trucks_lost = trucks_lost + excluded.trucks_lost, "
        "    tanks_lost = tanks_lost + excluded.tanks_lost;";
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_int(stmt, 2, inf_kit_lost);
    sqlite3_bind_int(stmt, 3, trucks_lost);
    sqlite3_bind_int(stmt, 4, tanks_lost);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    return 0;
}

double db_equip_output_per_factory(const char *equip_type) {
    if (!equip_type) return 0.0;
    if (strcmp(equip_type, "INF_KIT") == 0) return 3.5;
    if (strcmp(equip_type, "TRUCK") == 0)   return 1.25;
    if (strcmp(equip_type, "TANK") == 0)    return 0.4;
    if (strcmp(equip_type, "FIGHTER") == 0) return 0.3;
    if (strcmp(equip_type, "CAS") == 0)     return 0.2;
    if (strcmp(equip_type, "STRAT") == 0)   return 0.1;
    return 0.0;
}

int db_get_equipment_stock(HoIDB *db, int nation_id, DbEquipmentStock *out_stock) {
    if (!db || nation_id <= 0 || !out_stock) return -1;
    memset(out_stock, 0, sizeof(*out_stock));
    out_stock->nation_id = nation_id;

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn,
            "SELECT inf_kit, trucks, tanks, COALESCE(fighters, 0.0), COALESCE(cas, 0.0), COALESCE(strat, 0.0) FROM equipment_stockpile WHERE nation_id = ?1;",
            -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        out_stock->inf_kit = sqlite3_column_double(stmt, 0);
        out_stock->trucks = sqlite3_column_double(stmt, 1);
        out_stock->tanks = sqlite3_column_double(stmt, 2);
        out_stock->fighters = sqlite3_column_double(stmt, 3);
        out_stock->cas = sqlite3_column_double(stmt, 4);
        out_stock->strat = sqlite3_column_double(stmt, 5);
    }
    sqlite3_finalize(stmt);
    return 0;
}

int db_load_equip_production(HoIDB *db, int nation_id, DbEquipProduction *out_arr, int max_count, int *out_count) {
    if (!db || nation_id <= 0 || !out_arr || !out_count) return -1;
    const char *sql =
        "SELECT id, nation_id, equip_type, factories_assigned "
        "FROM equipment_production "
        "WHERE nation_id = ?1 "
        "ORDER BY CASE equip_type WHEN 'INF_KIT' THEN 0 WHEN 'TRUCK' THEN 1 WHEN 'TANK' THEN 2 WHEN 'FIGHTER' THEN 3 WHEN 'CAS' THEN 4 ELSE 5 END;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbEquipProduction *ep = &out_arr[count];
            memset(ep, 0, sizeof(*ep));
            ep->id = sqlite3_column_int(stmt, 0);
            ep->nation_id = sqlite3_column_int(stmt, 1);
            copy_str(ep->equip_type, sizeof(ep->equip_type), sqlite3_column_text(stmt, 2));
            ep->factories_assigned = sqlite3_column_int(stmt, 3);
            ep->daily_output = (double)ep->factories_assigned * db_equip_output_per_factory(ep->equip_type);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_training_queue(HoIDB *db, int nation_id, DbTrainingItem *out_arr, int max_count, int *out_count) {
    if (!db || nation_id <= 0 || !out_arr || !out_count) return -1;
    const char *sql =
        "SELECT tq.id, tq.nation_id, tq.template_id, ut.name, COALESCE(tq.deploy_province_id, 0), "
        "       tq.alloc_inf_kit, tq.alloc_truck, tq.alloc_tank, "
        "       tq.req_inf_kit, tq.req_truck, tq.req_tank, "
        "       tq.training_progress, tq.created_day "
        "FROM training_queue tq "
        "JOIN unit_templates ut ON ut.id = tq.template_id "
        "WHERE tq.nation_id = ?1 "
        "ORDER BY tq.id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbTrainingItem *it = &out_arr[count];
            memset(it, 0, sizeof(*it));
            it->id = sqlite3_column_int(stmt, 0);
            it->nation_id = sqlite3_column_int(stmt, 1);
            it->template_id = sqlite3_column_int(stmt, 2);
            copy_str(it->template_name, sizeof(it->template_name), sqlite3_column_text(stmt, 3));
            it->deploy_province_id = sqlite3_column_int(stmt, 4);
            it->alloc_inf_kit = sqlite3_column_int(stmt, 5);
            it->alloc_truck = sqlite3_column_int(stmt, 6);
            it->alloc_tank = sqlite3_column_int(stmt, 7);
            it->req_inf_kit = sqlite3_column_int(stmt, 8);
            it->req_truck = sqlite3_column_int(stmt, 9);
            it->req_tank = sqlite3_column_int(stmt, 10);
            it->training_progress = sqlite3_column_double(stmt, 11);
            it->created_day = sqlite3_column_int(stmt, 12);
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_construction_queue(HoIDB *db, int nation_id, DbConstructionItem *out_arr, int max_count, int *out_count) {
    if (!db || nation_id <= 0 || !out_arr || !out_count) return -1;

    DbNationEconomy econ = {0};
    int civ_left = 0;
    if (db_get_nation_economy(db, nation_id, &econ) == 0) {
        civ_left = econ.factories_civ;
    }

    const char *sql =
        "SELECT cq.id, cq.nation_id, cq.province_id, COALESCE(cq.target_province_id, 0), "
        "       p.name, COALESCE(tp.name, ''), cq.building_type, cq.progress, cq.cost, p.infrastructure "
        "FROM construction_queue cq "
        "JOIN provinces p ON p.id = cq.province_id "
        "LEFT JOIN provinces tp ON tp.id = cq.target_province_id "
        "WHERE cq.nation_id = ?1 "
        "ORDER BY cq.id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbConstructionItem *it = &out_arr[count];
            memset(it, 0, sizeof(*it));
            it->id = sqlite3_column_int(stmt, 0);
            it->nation_id = sqlite3_column_int(stmt, 1);
            it->province_id = sqlite3_column_int(stmt, 2);
            it->target_province_id = sqlite3_column_int(stmt, 3);
            copy_str(it->province_name, sizeof(it->province_name), sqlite3_column_text(stmt, 4));
            copy_str(it->target_name, sizeof(it->target_name), sqlite3_column_text(stmt, 5));
            copy_str(it->building_type, sizeof(it->building_type), sqlite3_column_text(stmt, 6));
            it->progress = sqlite3_column_double(stmt, 7);
            it->cost = sqlite3_column_double(stmt, 8);
            it->province_infra = sqlite3_column_int(stmt, 9);
            int take = civ_left >= 10 ? 10 : (civ_left > 0 ? civ_left : 0);
            it->assigned_civ = take;
            civ_left -= take;
            count++;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_compute_nation_supply(HoIDB *db, int nation_id, DbProvinceSupply *out_arr, int max_count, int *out_count) {
    if (!db || nation_id <= 0 || !out_arr || !out_count || max_count <= 0) return -1;
    *out_count = 0;

    DbProvince provs[256];
    int pcount = 0;
    DbNeighbor nbrs[1024];
    int ncount = 0;
    if (db_load_provinces(db, provs, 256, &pcount) != 0 ||
        db_load_neighbors(db, nbrs, 1024, &ncount) != 0) {
        return -1;
    }

    int cap_id = 0;
    sqlite3_stmt *sc = NULL;
    if (sqlite3_prepare_v2(db->conn, "SELECT COALESCE(capital_province_id, 0) FROM nations WHERE id = ?1;",
                           -1, &sc, NULL) == SQLITE_OK) {
        sqlite3_bind_int(sc, 1, nation_id);
        if (sqlite3_step(sc) == SQLITE_ROW) cap_id = sqlite3_column_int(sc, 0);
        sqlite3_finalize(sc);
    }

    double demand[256];
    memset(demand, 0, sizeof(demand));
    sqlite3_stmt *sd = NULL;
    if (sqlite3_prepare_v2(db->conn,
            "SELECT u.province_id, SUM(ut.supply_use * COALESCE(m.supply_mult, 1.0)) "
            "FROM units u "
            "JOIN unit_templates ut ON ut.id = u.template_id "
            "LEFT JOIN nation_template_modifiers m ON m.nation_id = u.nation_id AND m.template_id = u.template_id "
            "WHERE u.nation_id = ?1 GROUP BY u.province_id;",
            -1, &sd, NULL) == SQLITE_OK) {
        sqlite3_bind_int(sd, 1, nation_id);
        while (sqlite3_step(sd) == SQLITE_ROW) {
            int pid = sqlite3_column_int(sd, 0);
            double use = sqlite3_column_double(sd, 1);
            for (int i = 0; i < pcount; i++) {
                if (provs[i].id == pid) { demand[i] = use; break; }
            }
        }
        sqlite3_finalize(sd);
    }

    double best_cap[256];
    int best_hops[256];
    int best_rail[256];
    bool settled[256];
    for (int i = 0; i < pcount; i++) {
        best_cap[i] = -1.0;
        best_hops[i] = -1;
        best_rail[i] = 0;
        settled[i] = false;
    }

    int cap_idx = -1;
    for (int i = 0; i < pcount; i++) {
        if (provs[i].id == cap_id && provs[i].controller_id == nation_id) {
            cap_idx = i;
            break;
        }
    }
    if (cap_idx >= 0) {
        best_hops[cap_idx] = 0;
        best_rail[cap_idx] = 5;
        best_cap[cap_idx]  = 6.0 + 5.0 * 3.0;

        for (int iter = 0; iter < pcount; iter++) {
            int u = -1;
            double u_best = -1.0;
            for (int i = 0; i < pcount; i++) {
                if (!settled[i] && provs[i].controller_id == nation_id && best_cap[i] > u_best) {
                    u_best = best_cap[i];
                    u = i;
                }
            }
            if (u < 0) break;
            settled[u] = true;

            for (int e = 0; e < ncount; e++) {
                int other_id = 0;
                if (nbrs[e].province_a_id == provs[u].id) other_id = nbrs[e].province_b_id;
                else if (nbrs[e].province_b_id == provs[u].id) other_id = nbrs[e].province_a_id;
                if (other_id == 0) continue;

                int v = -1;
                for (int i = 0; i < pcount; i++) {
                    if (provs[i].id == other_id) { v = i; break; }
                }
                if (v < 0 || provs[v].controller_id != nation_id || settled[v]) continue;

                int edge_rail = nbrs[e].rail_level;
                if (edge_rail < 0) edge_rail = 0;
                if (edge_rail > 5) edge_rail = 5;
                int c_rail = best_rail[u] < edge_rail ? best_rail[u] : edge_rail;
                int c_hops = best_hops[u] + 1;
                double base = (provs[v].id == cap_id) ? 6.0 : (provs[v].has_supply_hub ? 4.5 : 2.0);
                double c_cap = base + (double)c_rail * 3.0 - (double)c_hops * 0.8;
                if (c_cap < 2.0) c_cap = 2.0;

                if (c_cap > best_cap[v]) {
                    best_cap[v] = c_cap;
                    best_hops[v] = c_hops;
                    best_rail[v] = c_rail;
                }
            }
        }
    }

    int out_n = 0;
    for (int i = 0; i < pcount && out_n < max_count; i++) {
        if (provs[i].controller_id != nation_id) continue;
        DbProvinceSupply *ps = &out_arr[out_n++];
        ps->province_id = provs[i].id;
        ps->hops = best_hops[i];
        ps->path_rail = best_rail[i];
        ps->capacity = best_cap[i] > 0.0 ? best_cap[i] : 0.0;
        ps->demand = demand[i];
        if (ps->capacity <= 0.0) {
            ps->ratio = 0.0;
        } else if (ps->demand <= ps->capacity || ps->demand <= 0.01) {
            ps->ratio = 1.0;
        } else {
            double r = ps->capacity / ps->demand;
            if (r < 0.15) r = 0.15;
            if (r > 1.0) r = 1.0;
            ps->ratio = r;
        }
    }
    *out_count = out_n;
    return 0;
}

int db_update_unit_template(HoIDB *db, const DbUnitTemplate *tpl) {
    if (!db || !tpl || tpl->id <= 0) return -1;
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "UPDATE unit_templates "
        "SET attack=?1, defense=?2, max_org=?3, supply_use=?4, prod_cost=?5, "
        "    soft_attack=?6, soft_defense=?7, hard_attack=?8, hard_defense=?9, "
        "    max_hp=?10, req_inf_kit=?11, req_truck=?12, req_tank=?13, speed=?14 "
        "WHERE id=?15;";
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_double(stmt, 1, tpl->attack);
    sqlite3_bind_double(stmt, 2, tpl->defense);
    sqlite3_bind_double(stmt, 3, tpl->max_org);
    sqlite3_bind_double(stmt, 4, tpl->supply_use);
    sqlite3_bind_double(stmt, 5, tpl->prod_cost);
    sqlite3_bind_double(stmt, 6, tpl->soft_attack);
    sqlite3_bind_double(stmt, 7, tpl->soft_defense);
    sqlite3_bind_double(stmt, 8, tpl->hard_attack);
    sqlite3_bind_double(stmt, 9, tpl->hard_defense);
    sqlite3_bind_double(stmt, 10, tpl->max_hp);
    sqlite3_bind_int(stmt, 11, tpl->req_inf_kit);
    sqlite3_bind_int(stmt, 12, tpl->req_truck);
    sqlite3_bind_int(stmt, 13, tpl->req_tank);
    sqlite3_bind_double(stmt, 14, tpl->speed);
    sqlite3_bind_int(stmt, 15, tpl->id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }
    return 0;
}

int db_load_war_summary(HoIDB *db,
                        int nation_id,
                        DbWarParticipant *out_side_a,
                        int max_a,
                        int *out_count_a,
                        DbWarParticipant *out_side_b,
                        int max_b,
                        int *out_count_b,
                        bool *out_at_war) {
    if (!db || nation_id <= 0 || !out_side_a || !out_count_a ||
        !out_side_b || !out_count_b || !out_at_war) {
        return -1;
    }
    *out_count_a = 0;
    *out_count_b = 0;
    *out_at_war = false;

    const char *sql_enemies =
        "SELECT w.nation_id, w.tag, w.name, w.color_hex, w.divisions, "
        "       w.factories_civ, w.factories_mil, w.total_factories, "
        "       w.manpower_lost, w.divisions_lost, w.inf_kit_lost, w.trucks_lost, w.tanks_lost "
        "FROM v_war_summary w "
        "JOIN diplomacy d ON d.nation_a_id = MIN(?1, w.nation_id) "
        "                AND d.nation_b_id = MAX(?1, w.nation_id) "
        "WHERE w.nation_id <> ?1 "
        "  AND d.relation_type = 'WAR' "
        "  AND EXISTS (SELECT 1 FROM provinces p WHERE p.controller_id = w.nation_id) "
        "ORDER BY w.total_factories DESC, w.divisions DESC, w.nation_id;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db->conn, sql_enemies, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int cb = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (cb < max_b) {
            fill_war_participant(stmt, &out_side_b[cb++]);
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }

    if (cb == 0) {
        return 0;
    }

    const char *sql_allies =
        "SELECT w.nation_id, w.tag, w.name, w.color_hex, w.divisions, "
        "       w.factories_civ, w.factories_mil, w.total_factories, "
        "       w.manpower_lost, w.divisions_lost, w.inf_kit_lost, w.trucks_lost, w.tanks_lost "
        "FROM v_war_summary w "
        "WHERE (w.nation_id = ?1 OR EXISTS ("
        "    SELECT 1 FROM diplomacy d "
        "    WHERE d.nation_a_id = MIN(?1, w.nation_id) "
        "      AND d.nation_b_id = MAX(?1, w.nation_id) "
        "      AND d.relation_type = 'ALLIANCE'"
        ")) "
        "AND EXISTS (SELECT 1 FROM provinces p WHERE p.controller_id = w.nation_id) "
        "ORDER BY CASE WHEN w.nation_id = ?1 THEN 0 ELSE 1 END, "
        "         w.total_factories DESC, w.divisions DESC, w.nation_id;";

    if (sqlite3_prepare_v2(db->conn, sql_allies, -1, &stmt, NULL) != SQLITE_OK) {
        set_err(db, NULL);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);

    int ca = 0;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (ca < max_a) {
            fill_war_participant(stmt, &out_side_a[ca++]);
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        set_err(db, NULL);
        return -1;
    }

    for (int i = 0; i < ca; i++) {
        double ws = 0.0;
        for (int j = 0; j < cb; j++) {
            double sa = 0.0, sb = 0.0;
            if (db_load_diplomacy_war_entry(db->conn, out_side_a[i].nation_id, out_side_b[j].nation_id, NULL, &sa, &sb) == 0) {
                ws += sa;
            }
        }
        out_side_a[i].war_score = ws;
    }
    for (int i = 0; i < cb; i++) {
        double ws = 0.0;
        for (int j = 0; j < ca; j++) {
            double sa = 0.0, sb = 0.0;
            if (db_load_diplomacy_war_entry(db->conn, out_side_b[i].nation_id, out_side_a[j].nation_id, NULL, &sa, &sb) == 0) {
                ws += sa;
            }
        }
        out_side_b[i].war_score = ws;
    }

    *out_count_a = ca;
    *out_count_b = cb;
    *out_at_war = true;
    return 0;
}

int db_assign_ai_equipment_factory(sqlite3 *db, int nation_id, const char *eq_type, int factories_delta) {
    if (!db || nation_id <= 0 || !eq_type || eq_type[0] == '\0' || factories_delta <= 0) {
        return -1;
    }
    const char *sql =
        "INSERT INTO equipment_production (nation_id, equip_type, factories_assigned) "
        "VALUES (?1, ?2, ?3) "
        "ON CONFLICT(nation_id, equip_type) DO UPDATE SET "
        "factories_assigned = factories_assigned + excluded.factories_assigned;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, eq_type, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, factories_delta);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_get_nation_tech_level(sqlite3 *db, int nation_id, const char *tech_code) {
    if (!db || nation_id <= 0 || !tech_code || tech_code[0] == '\0') {
        return 0;
    }
    const char *sql = "SELECT level FROM nation_tech WHERE nation_id = ?1 AND tech_code = ?2;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, tech_code, -1, SQLITE_STATIC);
    int level = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        level = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return level;
}

int db_get_nation_tech_entry(sqlite3 *db, int nation_id, const char *tech_code, int *out_level, double *out_progress) {
    if (!db || nation_id <= 0 || !tech_code || tech_code[0] == '\0') {
        return -1;
    }
    if (out_level) {
        *out_level = 0;
    }
    if (out_progress) {
        *out_progress = 0.0;
    }
    const char *sql = "SELECT level, progress FROM nation_tech WHERE nation_id = ?1 AND tech_code = ?2;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, tech_code, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        if (out_level) {
            *out_level = sqlite3_column_int(stmt, 0);
        }
        if (out_progress) {
            *out_progress = sqlite3_column_double(stmt, 1);
        }
        sqlite3_finalize(stmt);
        return 0;
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_nation_techs(sqlite3 *db, int nation_id, DbNationTech *out, int max_count, int *out_count) {
    if (!db || nation_id <= 0 || !out_count || max_count < 0 || (max_count > 0 && !out)) {
        return -1;
    }
    *out_count = 0;
    if (max_count == 0) {
        return 0;
    }
    const char *sql =
        "SELECT nation_id, tech_code, level, progress "
        "FROM nation_tech WHERE nation_id = ?1 ORDER BY tech_code;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbNationTech *item = &out[count++];
            memset(item, 0, sizeof(*item));
            item->nation_id = sqlite3_column_int(stmt, 0);
            copy_str(item->tech_code, sizeof(item->tech_code), sqlite3_column_text(stmt, 1));
            item->level = sqlite3_column_int(stmt, 2);
            item->progress = sqlite3_column_double(stmt, 3);
        } else {
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_set_nation_tech(sqlite3 *db, int nation_id, const char *tech_code, int level, double progress) {
    if (!db || nation_id <= 0 || !tech_code || tech_code[0] == '\0') {
        return -1;
    }
    const char *sql =
        "INSERT INTO nation_tech (nation_id, tech_code, level, progress) "
        "VALUES (?1, ?2, ?3, ?4) "
        "ON CONFLICT(nation_id, tech_code) DO UPDATE SET "
        "level = excluded.level, progress = excluded.progress;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, tech_code, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, level);
    sqlite3_bind_double(stmt, 4, progress);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_commanders(sqlite3 *db, int nation_id, DbCommander *out, int max_count, int *out_count) {
    if (!db || nation_id <= 0 || !out_count || max_count < 0 || (max_count > 0 && !out)) {
        return -1;
    }
    *out_count = 0;
    if (max_count == 0) {
        return 0;
    }
    const char *sql =
        "SELECT id, nation_id, name, attack_bonus, defense_bonus, speed_bonus, supply_bonus "
        "FROM commanders WHERE nation_id = ?1 ORDER BY id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbCommander *c = &out[count++];
            memset(c, 0, sizeof(*c));
            c->id = sqlite3_column_int(stmt, 0);
            c->nation_id = sqlite3_column_int(stmt, 1);
            copy_str(c->name, sizeof(c->name), sqlite3_column_text(stmt, 2));
            c->attack_bonus = sqlite3_column_double(stmt, 3);
            c->defense_bonus = sqlite3_column_double(stmt, 4);
            c->speed_bonus = sqlite3_column_double(stmt, 5);
            c->supply_bonus = sqlite3_column_double(stmt, 6);
        } else {
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_armies(sqlite3 *db, int nation_id, DbArmy *out, int max_count, int *out_count) {
    if (!db || nation_id <= 0 || !out_count || max_count < 0 || (max_count > 0 && !out)) {
        return -1;
    }
    *out_count = 0;
    if (max_count == 0) {
        return 0;
    }
    const char *sql =
        "SELECT a.id, a.nation_id, COALESCE(a.commander_id, 0), COALESCE(c.name, ''), "
        "       a.name, a.color_hex, "
        "       COALESCE(c.attack_bonus, 0.0), COALESCE(c.defense_bonus, 0.0), "
        "       COALESCE(c.speed_bonus, 0.0), COALESCE(c.supply_bonus, 0.0), "
        "       (SELECT COUNT(*) FROM units u WHERE u.army_id = a.id) "
        "FROM armies a "
        "LEFT JOIN commanders c ON c.id = a.commander_id "
        "WHERE a.nation_id = ?1 "
        "ORDER BY a.id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbArmy *a = &out[count++];
            memset(a, 0, sizeof(*a));
            a->id = sqlite3_column_int(stmt, 0);
            a->nation_id = sqlite3_column_int(stmt, 1);
            a->commander_id = sqlite3_column_int(stmt, 2);
            copy_str(a->commander_name, sizeof(a->commander_name), sqlite3_column_text(stmt, 3));
            copy_str(a->name, sizeof(a->name), sqlite3_column_text(stmt, 4));
            copy_str(a->color_hex, sizeof(a->color_hex), sqlite3_column_text(stmt, 5));
            a->attack_bonus = sqlite3_column_double(stmt, 6);
            a->defense_bonus = sqlite3_column_double(stmt, 7);
            a->speed_bonus = sqlite3_column_double(stmt, 8);
            a->supply_bonus = sqlite3_column_double(stmt, 9);
            a->unit_count = sqlite3_column_int(stmt, 10);
        } else {
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_create_army(sqlite3 *db, int nation_id, const char *name, const char *color_hex, int *out_army_id) {
    if (!db || nation_id <= 0 || !name || name[0] == '\0') {
        return -1;
    }
    const char *color = (color_hex && color_hex[0] != '\0') ? color_hex : "#D4A843";
    const char *sql = "INSERT INTO armies (nation_id, name, color_hex) VALUES (?1, ?2, ?3);";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, color, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        return -1;
    }
    if (out_army_id) {
        *out_army_id = (int)sqlite3_last_insert_rowid(db);
    }
    return 0;
}

int db_delete_army(sqlite3 *db, int nation_id, int army_id) {
    if (!db || nation_id <= 0 || army_id <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE units SET army_id = NULL WHERE nation_id = ?1 AND army_id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_int(stmt, 2, army_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        return -1;
    }
    if (sqlite3_prepare_v2(db,
            "DELETE FROM armies WHERE id = ?1 AND nation_id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, army_id);
    sqlite3_bind_int(stmt, 2, nation_id);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_assign_army_commander(sqlite3 *db, int nation_id, int army_id, int commander_id) {
    if (!db || nation_id <= 0 || army_id <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (commander_id > 0) {
        if (sqlite3_prepare_v2(db,
                "SELECT 1 FROM commanders WHERE id = ?1 AND nation_id = ?2;",
                -1, &stmt, NULL) != SQLITE_OK) {
            return -1;
        }
        sqlite3_bind_int(stmt, 1, commander_id);
        sqlite3_bind_int(stmt, 2, nation_id);
        int found = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
        if (!found) {
            return -1;
        }
        if (sqlite3_prepare_v2(db,
                "SELECT 1 FROM armies WHERE nation_id = ?1 AND commander_id = ?2 AND id != ?3;",
                -1, &stmt, NULL) != SQLITE_OK) {
            return -1;
        }
        sqlite3_bind_int(stmt, 1, nation_id);
        sqlite3_bind_int(stmt, 2, commander_id);
        sqlite3_bind_int(stmt, 3, army_id);
        int taken = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
        if (taken) {
            return -1;
        }
    }
    const char *sql = "UPDATE armies SET commander_id = ?1 WHERE id = ?2 AND nation_id = ?3;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    if (commander_id <= 0) {
        sqlite3_bind_null(stmt, 1);
    } else {
        sqlite3_bind_int(stmt, 1, commander_id);
    }
    sqlite3_bind_int(stmt, 2, army_id);
    sqlite3_bind_int(stmt, 3, nation_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_assign_units_to_army(sqlite3 *db, int nation_id, const int *unit_ids, int unit_count, int army_id) {
    if (!db || nation_id <= 0 || unit_count < 0 || (unit_count > 0 && !unit_ids)) {
        return -1;
    }
    if (unit_count == 0) {
        return 0;
    }
    sqlite3_stmt *stmt = NULL;
    if (army_id > 0) {
        if (sqlite3_prepare_v2(db,
                "SELECT 1 FROM armies WHERE id = ?1 AND nation_id = ?2;",
                -1, &stmt, NULL) != SQLITE_OK) {
            return -1;
        }
        sqlite3_bind_int(stmt, 1, army_id);
        sqlite3_bind_int(stmt, 2, nation_id);
        int found = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
        if (!found) {
            return -1;
        }
    }
    const char *sql = "UPDATE units SET army_id = ?1 WHERE id = ?2 AND nation_id = ?3;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    for (int i = 0; i < unit_count; i++) {
        if (unit_ids[i] <= 0) {
            continue;
        }
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
        if (army_id <= 0) {
            sqlite3_bind_null(stmt, 1);
        } else {
            sqlite3_bind_int(stmt, 1, army_id);
        }
        sqlite3_bind_int(stmt, 2, unit_ids[i]);
        sqlite3_bind_int(stmt, 3, nation_id);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            sqlite3_finalize(stmt);
            return -1;
        }
    }
    sqlite3_finalize(stmt);
    return 0;
}

int db_clear_unit_waypoints(sqlite3 *db, int unit_id) {
    if (!db || unit_id <= 0) {
        return -1;
    }
    const char *sql = "DELETE FROM unit_waypoints WHERE unit_id = ?1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, unit_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_push_unit_waypoint(sqlite3 *db, int unit_id, int province_id) {
    if (!db || unit_id <= 0 || province_id <= 0) {
        return -1;
    }
    const char *sql =
        "INSERT INTO unit_waypoints (unit_id, step_order, province_id) "
        "VALUES (?1, COALESCE((SELECT MAX(step_order) + 1 FROM unit_waypoints WHERE unit_id = ?1), 0), ?2);";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, unit_id);
    sqlite3_bind_int(stmt, 2, province_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_pop_unit_waypoint(sqlite3 *db, int unit_id, int *out_province_id) {
    if (!db || unit_id <= 0 || !out_province_id) {
        return -1;
    }
    *out_province_id = 0;
    const char *sql_sel =
        "SELECT step_order, province_id FROM unit_waypoints "
        "WHERE unit_id = ?1 ORDER BY step_order ASC LIMIT 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql_sel, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, unit_id);
    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_DONE) {
        sqlite3_finalize(stmt);
        return 0;
    }
    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return -1;
    }
    int step_order = sqlite3_column_int(stmt, 0);
    int province_id = sqlite3_column_int(stmt, 1);
    sqlite3_finalize(stmt);

    const char *sql_del =
        "DELETE FROM unit_waypoints WHERE unit_id = ?1 AND step_order = ?2;";
    if (sqlite3_prepare_v2(db, sql_del, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, unit_id);
    sqlite3_bind_int(stmt, 2, step_order);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        return -1;
    }
    *out_province_id = province_id;
    return 1;
}

int db_load_unit_waypoints(sqlite3 *db, int unit_id, int *out_province_ids, int max_count, int *out_count) {
    if (!db || unit_id <= 0 || !out_count || max_count < 0 || (max_count > 0 && !out_province_ids)) {
        return -1;
    }
    *out_count = 0;
    if (max_count == 0) {
        return 0;
    }
    const char *sql =
        "SELECT province_id FROM unit_waypoints "
        "WHERE unit_id = ?1 ORDER BY step_order ASC;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, unit_id);
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            out_province_ids[count++] = sqlite3_column_int(stmt, 0);
        } else {
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_all_waypoints(sqlite3 *db, DbUnitWaypoint *out, int max_count, int *out_count) {
    if (!db || !out_count || max_count < 0 || (max_count > 0 && !out)) {
        return -1;
    }
    *out_count = 0;
    if (max_count == 0) {
        return 0;
    }
    const char *sql =
        "SELECT unit_id, step_order, province_id FROM unit_waypoints "
        "ORDER BY unit_id ASC, step_order ASC;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbUnitWaypoint *wp = &out[count++];
            wp->unit_id = sqlite3_column_int(stmt, 0);
            wp->step_order = sqlite3_column_int(stmt, 1);
            wp->province_id = sqlite3_column_int(stmt, 2);
        } else {
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_load_trade_contracts(sqlite3 *db, DbTradeContract *out, int max_count, int *out_count) {
    if (!db || !out_count || max_count < 0 || (max_count > 0 && !out)) {
        return -1;
    }
    *out_count = 0;
    if (max_count == 0) {
        return 0;
    }
    const char *sql =
        "SELECT id, buyer_id, seller_id, resource_type, amount, price_per_unit "
        "FROM trade_contracts ORDER BY id ASC;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbTradeContract *c = &out[count++];
            memset(c, 0, sizeof(*c));
            c->id = sqlite3_column_int(stmt, 0);
            c->buyer_id = sqlite3_column_int(stmt, 1);
            c->seller_id = sqlite3_column_int(stmt, 2);
            copy_str(c->resource_type, sizeof(c->resource_type), sqlite3_column_text(stmt, 3));
            c->amount = sqlite3_column_int(stmt, 4);
            c->price_per_unit = sqlite3_column_double(stmt, 5);
        } else {
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_upsert_trade_contract(sqlite3 *db, int buyer_id, int seller_id, const char *resource_type, int amount, double price_per_unit) {
    if (!db || buyer_id <= 0 || seller_id <= 0 || buyer_id == seller_id || !resource_type || resource_type[0] == '\0' || amount <= 0) {
        return -1;
    }
    const char *sql =
        "INSERT INTO trade_contracts (buyer_id, seller_id, resource_type, amount, price_per_unit) "
        "VALUES (?1, ?2, ?3, ?4, ?5) "
        "ON CONFLICT(buyer_id, seller_id, resource_type) DO UPDATE SET "
        "amount = excluded.amount, price_per_unit = excluded.price_per_unit;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, buyer_id);
    sqlite3_bind_int(stmt, 2, seller_id);
    sqlite3_bind_text(stmt, 3, resource_type, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 4, amount);
    sqlite3_bind_double(stmt, 5, price_per_unit);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_delete_trade_contract(sqlite3 *db, int buyer_id, int seller_id, const char *resource_type) {
    if (!db || buyer_id <= 0 || seller_id <= 0 || !resource_type || resource_type[0] == '\0') {
        return -1;
    }
    const char *sql =
        "DELETE FROM trade_contracts "
        "WHERE buyer_id = ?1 AND seller_id = ?2 AND resource_type = ?3;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, buyer_id);
    sqlite3_bind_int(stmt, 2, seller_id);
    sqlite3_bind_text(stmt, 3, resource_type, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_delete_trade_between(sqlite3 *db, int nation_a, int nation_b) {
    if (!db || nation_a <= 0 || nation_b <= 0) {
        return -1;
    }
    const char *sql =
        "DELETE FROM trade_contracts "
        "WHERE (buyer_id = ?1 AND seller_id = ?2) OR (buyer_id = ?2 AND seller_id = ?1);";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_a);
    sqlite3_bind_int(stmt, 2, nation_b);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_is_embargoed(sqlite3 *db, int nation_a, int nation_b) {
    if (!db || nation_a <= 0 || nation_b <= 0) {
        return 0;
    }
    const char *sql =
        "SELECT 1 FROM trade_embargoes "
        "WHERE (issuer_id = ?1 AND target_id = ?2) OR (issuer_id = ?2 AND target_id = ?1) "
        "LIMIT 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_int(stmt, 1, nation_a);
    sqlite3_bind_int(stmt, 2, nation_b);
    int found = (sqlite3_step(stmt) == SQLITE_ROW) ? 1 : 0;
    sqlite3_finalize(stmt);
    return found;
}

int db_set_embargo(sqlite3 *db, int issuer_id, int target_id, int active) {
    if (!db || issuer_id <= 0 || target_id <= 0 || issuer_id == target_id) {
        return -1;
    }
    const char *sql = active
        ? "INSERT OR IGNORE INTO trade_embargoes (issuer_id, target_id) VALUES (?1, ?2);"
        : "DELETE FROM trade_embargoes WHERE issuer_id = ?1 AND target_id = ?2;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, issuer_id);
    sqlite3_bind_int(stmt, 2, target_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_embargoes(sqlite3 *db, DbTradeEmbargo *out, int max_count, int *out_count) {
    if (!db || !out_count || max_count < 0 || (max_count > 0 && !out)) {
        return -1;
    }
    *out_count = 0;
    if (max_count == 0) {
        return 0;
    }
    const char *sql =
        "SELECT issuer_id, target_id FROM trade_embargoes "
        "ORDER BY issuer_id ASC, target_id ASC;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbTradeEmbargo *e = &out[count++];
            e->issuer_id = sqlite3_column_int(stmt, 0);
            e->target_id = sqlite3_column_int(stmt, 1);
        } else {
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_get_nation_decision_active(sqlite3 *db, int nation_id, const char *code) {
    if (!db || nation_id <= 0 || !code || code[0] == '\0') {
        return 0;
    }
    const char *sql =
        "SELECT active FROM nation_decisions "
        "WHERE nation_id = ?1 AND decision_code = ?2 LIMIT 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, code, -1, SQLITE_STATIC);
    int active = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        active = sqlite3_column_int(stmt, 0) != 0 ? 1 : 0;
    }
    sqlite3_finalize(stmt);
    return active;
}

int db_get_nation_decision_days_left(sqlite3 *db, int nation_id, const char *code) {
    if (!db || nation_id <= 0 || !code || code[0] == '\0') {
        return 0;
    }
    const char *sql =
        "SELECT active, days_left FROM nation_decisions "
        "WHERE nation_id = ?1 AND decision_code = ?2 LIMIT 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, code, -1, SQLITE_STATIC);
    int days_left = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        int active = sqlite3_column_int(stmt, 0);
        int dl = sqlite3_column_int(stmt, 1);
        if (active != 0 && dl > 0) {
            days_left = dl;
        }
    }
    sqlite3_finalize(stmt);
    return days_left;
}

int db_set_nation_decision(sqlite3 *db, int nation_id, const char *code, int active) {
    if (!db || nation_id <= 0 || !code || code[0] == '\0') {
        return -1;
    }
    const char *sql =
        "INSERT INTO nation_decisions (nation_id, decision_code, active) "
        "VALUES (?1, ?2, ?3) "
        "ON CONFLICT(nation_id, decision_code) DO UPDATE SET active = excluded.active;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, code, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, active ? 1 : 0);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_nation_decision_days(sqlite3 *db, int nation_id, const char *code, int active, int days_left) {
    if (!db || nation_id <= 0 || !code || code[0] == '\0') {
        return -1;
    }
    const char *sql =
        "INSERT INTO nation_decisions (nation_id, decision_code, active, days_left) "
        "VALUES (?1, ?2, ?3, ?4) "
        "ON CONFLICT(nation_id, decision_code) DO UPDATE SET "
        "active = excluded.active, days_left = excluded.days_left;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, code, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, active ? 1 : 0);
    sqlite3_bind_int(stmt, 4, days_left > 0 ? days_left : 0);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_get_nation_trade_surplus(sqlite3 *db, int nation_id, const char *resource_type, int *out_surplus) {
    if (!db || nation_id <= 0 || !resource_type || !out_surplus) {
        return -1;
    }
    *out_surplus = 0;
    int is_raw = (strcmp(resource_type, "RAW") == 0);
    int is_fuel = (strcmp(resource_type, "FUEL") == 0);
    int is_food = (strcmp(resource_type, "FOOD") == 0);
    if (!is_raw && !is_fuel && !is_food) {
        return -1;
    }

    int exports = 0;
    sqlite3_stmt *stmt = NULL;
    const char *sql_exp =
        "SELECT COALESCE(SUM(amount), 0) FROM trade_contracts "
        "WHERE seller_id = ?1 AND resource_type = ?2;";
    if (sqlite3_prepare_v2(db, sql_exp, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, resource_type, -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        exports = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);

    int unit_count = 0;
    if (is_fuel || is_food) {
        const char *sql_units = "SELECT COUNT(*) FROM units WHERE nation_id = ?1;";
        if (sqlite3_prepare_v2(db, sql_units, -1, &stmt, NULL) != SQLITE_OK) {
            return -1;
        }
        sqlite3_bind_int(stmt, 1, nation_id);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            unit_count = sqlite3_column_int(stmt, 0);
        }
        sqlite3_finalize(stmt);
    }

    if (is_raw) {
        const char *sql_raw =
            "SELECT COALESCE(SUM(steel + rubber), 0), COALESCE(SUM(factories_mil), 0) "
            "FROM provinces WHERE controller_id = ?1;";
        if (sqlite3_prepare_v2(db, sql_raw, -1, &stmt, NULL) != SQLITE_OK) {
            return -1;
        }
        sqlite3_bind_int(stmt, 1, nation_id);
        int raw = 0;
        int mil = 0;
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            raw = sqlite3_column_int(stmt, 0);
            mil = sqlite3_column_int(stmt, 1);
        }
        sqlite3_finalize(stmt);
        int surplus = raw - mil - exports;
        *out_surplus = surplus > 0 ? surplus : 0;
        return 0;
    }

    if (is_fuel) {
        const char *sql_fuel =
            "SELECT COALESCE(SUM(oil), 0) FROM provinces WHERE controller_id = ?1;";
        if (sqlite3_prepare_v2(db, sql_fuel, -1, &stmt, NULL) != SQLITE_OK) {
            return -1;
        }
        sqlite3_bind_int(stmt, 1, nation_id);
        int oil = 0;
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            oil = sqlite3_column_int(stmt, 0);
        }
        sqlite3_finalize(stmt);
        int surplus = oil - unit_count - exports;
        *out_surplus = surplus > 0 ? surplus : 0;
        return 0;
    }

    const char *sql_food =
        "SELECT "
        "  COALESCE(SUM(CASE terrain "
        "    WHEN 'PLAINS' THEN 7 "
        "    WHEN 'HILLS' THEN 5 "
        "    WHEN 'FOREST' THEN 4 "
        "    WHEN 'URBAN' THEN 3 "
        "    WHEN 'MARSH' THEN 3 "
        "    ELSE 3 END), 0) "
        "FROM provinces WHERE controller_id = ?1;";
    if (sqlite3_prepare_v2(db, sql_food, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    int food_yield = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        food_yield = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);

    int initial_manpower = 0;
    const char *sql_mp =
        "SELECT CASE WHEN initial_manpower > 0 THEN initial_manpower ELSE manpower END "
        "FROM nations WHERE id = ?1;";
    if (sqlite3_prepare_v2(db, sql_mp, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        initial_manpower = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);

    double food_prod = (double)food_yield;
    double civ_food_use = (double)initial_manpower / 100000.0;
    if (db_get_nation_decision_active(db, nation_id, "CIVILIAN_RATION")) {
        civ_food_use *= 0.65;
    }
    double army_food_use = (double)unit_count * 1.0;
    int surplus = (int)(food_prod - civ_food_use - army_food_use - (double)exports);
    *out_surplus = surplus > 0 ? surplus : 0;
    return 0;
}

int db_load_army_frontlines(sqlite3 *db, int nation_id, DbArmyFrontline *out, int max_count, int *out_count) {
    if (!db || nation_id <= 0 || !out_count || max_count < 0 || (max_count > 0 && !out)) {
        return -1;
    }
    *out_count = 0;
    if (max_count == 0) {
        return 0;
    }
    const char *sql =
        "SELECT army_id, nation_id, target_nation_id, autoplan "
        "FROM army_frontlines "
        "WHERE nation_id = ?1 "
        "ORDER BY army_id ASC;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    int count = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count < max_count) {
            DbArmyFrontline *fl = &out[count++];
            fl->army_id = sqlite3_column_int(stmt, 0);
            fl->nation_id = sqlite3_column_int(stmt, 1);
            fl->target_nation_id = sqlite3_column_int(stmt, 2);
            fl->autoplan = sqlite3_column_int(stmt, 3) != 0 ? 1 : 0;
        } else {
            break;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return -1;
    }
    *out_count = count;
    return 0;
}

int db_upsert_army_frontline(sqlite3 *db, int nation_id, int army_id, int target_nation_id, int autoplan) {
    if (!db || nation_id <= 0 || army_id <= 0 || target_nation_id <= 0) {
        return -1;
    }
    const char *sql =
        "INSERT INTO army_frontlines (army_id, nation_id, target_nation_id, autoplan) "
        "VALUES (?1, ?2, ?3, ?4) "
        "ON CONFLICT(army_id) DO UPDATE SET "
        "nation_id = excluded.nation_id, "
        "target_nation_id = excluded.target_nation_id, "
        "autoplan = excluded.autoplan;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, army_id);
    sqlite3_bind_int(stmt, 2, nation_id);
    sqlite3_bind_int(stmt, 3, target_nation_id);
    sqlite3_bind_int(stmt, 4, autoplan ? 1 : 0);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_delete_army_frontline(sqlite3 *db, int army_id) {
    if (!db || army_id <= 0) {
        return -1;
    }
    const char *sql = "DELETE FROM army_frontlines WHERE army_id = ?1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, army_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_peace_conferences(sqlite3 *db, int victor_id, DbPeaceConference *out, int max_count, int *out_count) {
    if (!db || !out || !out_count || max_count <= 0) {
        return -1;
    }
    const char *sql =
        "SELECT id, victor_id, loser_id, war_score_left, COALESCE(round, 1), active "
        "FROM peace_conferences WHERE active = 1 AND (?1 <= 0 OR victor_id = ?1) ORDER BY id;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, victor_id);
    int count = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW && count < max_count) {
        out[count].id = sqlite3_column_int(stmt, 0);
        out[count].victor_id = sqlite3_column_int(stmt, 1);
        out[count].loser_id = sqlite3_column_int(stmt, 2);
        out[count].war_score_left = sqlite3_column_double(stmt, 3);
        out[count].round = sqlite3_column_int(stmt, 4);
        out[count].active = sqlite3_column_int(stmt, 5);
        count++;
    }
    sqlite3_finalize(stmt);
    *out_count = count;
    return 0;
}

int db_upsert_peace_conference(sqlite3 *db, int victor_id, int loser_id, double war_score) {
    if (!db || victor_id <= 0 || loser_id <= 0 || victor_id == loser_id) {
        return -1;
    }
    sqlite3_stmt *s_chk = NULL;
    int existing_id = 0;
    if (sqlite3_prepare_v2(db,
            "SELECT id FROM peace_conferences WHERE victor_id = ?1 AND loser_id = ?2 AND active = 1 LIMIT 1;",
            -1, &s_chk, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_chk, 1, victor_id);
        sqlite3_bind_int(s_chk, 2, loser_id);
        if (sqlite3_step(s_chk) == SQLITE_ROW) {
            existing_id = sqlite3_column_int(s_chk, 0);
        }
        sqlite3_finalize(s_chk);
    }
    if (existing_id > 0) {
        sqlite3_stmt *s_upd = NULL;
        if (sqlite3_prepare_v2(db,
                "UPDATE peace_conferences SET war_score_left = MAX(war_score_left, ?1) WHERE id = ?2;",
                -1, &s_upd, NULL) != SQLITE_OK) {
            return -1;
        }
        sqlite3_bind_double(s_upd, 1, war_score);
        sqlite3_bind_int(s_upd, 2, existing_id);
        int rc = sqlite3_step(s_upd);
        sqlite3_finalize(s_upd);
        return rc == SQLITE_DONE ? 0 : -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "INSERT INTO peace_conferences (victor_id, loser_id, war_score_left, active) VALUES (?1, ?2, ?3, 1);",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, victor_id);
    sqlite3_bind_int(stmt, 2, loser_id);
    sqlite3_bind_double(stmt, 3, war_score);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_spend_peace_conference_score(sqlite3 *db, int conf_id, double cost, int close_if_done) {
    if (!db || conf_id <= 0 || cost < 0.0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE peace_conferences SET war_score_left = MAX(0.0, war_score_left - ?1), "
            "active = CASE WHEN (?2 <> 0 AND war_score_left - ?1 <= 0.01) THEN 0 ELSE active END "
            "WHERE id = ?3;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_double(stmt, 1, cost);
    sqlite3_bind_int(stmt, 2, close_if_done ? 1 : 0);
    sqlite3_bind_int(stmt, 3, conf_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_close_peace_conference(sqlite3 *db, int conf_id) {
    if (!db || conf_id <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE peace_conferences SET active = 0 WHERE id = ?1;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, conf_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_peace_conference_round(sqlite3 *db, int conf_id, int round) {
    if (!db || conf_id <= 0 || round < 1) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE peace_conferences SET round = ?1 WHERE id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, round);
    sqlite3_bind_int(stmt, 2, conf_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_nation_puppet(sqlite3 *db, int nation_id, int master_id) {
    if (!db || nation_id <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE nations SET puppet_master_id = NULLIF(?1, 0) WHERE id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, master_id);
    sqlite3_bind_int(stmt, 2, nation_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_nation_ideology(sqlite3 *db, int nation_id, const char *ideology) {
    if (!db || nation_id <= 0 || !ideology) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE nations SET ideology = ?1 WHERE id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_text(stmt, 1, ideology, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 2, nation_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_nation_capitulated(sqlite3 *db, int nation_id, int is_cap) {
    if (!db || nation_id <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE nations SET is_capitulated = ?1 WHERE id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, is_cap ? 1 : 0);
    sqlite3_bind_int(stmt, 2, nation_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_add_war_reparations(sqlite3 *db, int payer_id, int receiver_id, double daily_amount, int days_left) {
    if (!db || payer_id <= 0 || receiver_id <= 0 || payer_id == receiver_id || daily_amount <= 0.0 || days_left <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "INSERT INTO war_reparations (payer_id, receiver_id, daily_amount, days_left) "
            "VALUES (?1, ?2, ?3, ?4) "
            "ON CONFLICT(payer_id, receiver_id) DO UPDATE SET "
            "daily_amount = excluded.daily_amount, days_left = excluded.days_left;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, payer_id);
    sqlite3_bind_int(stmt, 2, receiver_id);
    sqlite3_bind_double(stmt, 3, daily_amount);
    sqlite3_bind_int(stmt, 4, days_left);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_war_reparations(sqlite3 *db, DbWarReparation *out, int max_count, int *out_count) {
    if (!db || !out || !out_count || max_count <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT payer_id, receiver_id, daily_amount, days_left FROM war_reparations;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    int count = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW && count < max_count) {
        out[count].payer_id = sqlite3_column_int(stmt, 0);
        out[count].receiver_id = sqlite3_column_int(stmt, 1);
        out[count].daily_amount = sqlite3_column_double(stmt, 2);
        out[count].days_left = sqlite3_column_int(stmt, 3);
        count++;
    }
    sqlite3_finalize(stmt);
    *out_count = count;
    return 0;
}

int db_delete_war_reparation(sqlite3 *db, int payer_id, int receiver_id) {
    if (!db || payer_id <= 0 || receiver_id <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "DELETE FROM war_reparations WHERE payer_id = ?1 AND receiver_id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, payer_id);
    sqlite3_bind_int(stmt, 2, receiver_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_decrement_war_reparation(sqlite3 *db, int payer_id, int receiver_id, int days_left) {
    if (!db || payer_id <= 0 || receiver_id <= 0) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE war_reparations SET days_left = ?1 WHERE payer_id = ?2 AND receiver_id = ?3;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, days_left);
    sqlite3_bind_int(stmt, 2, payer_id);
    sqlite3_bind_int(stmt, 3, receiver_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_diplomacy_war_entry(sqlite3 *db, int a_id, int b_id, int *out_start_day, double *out_score_a, double *out_score_b) {
    if (!db || a_id <= 0 || b_id <= 0 || a_id == b_id) {
        return -1;
    }
    int lo = a_id < b_id ? a_id : b_id;
    int hi = a_id < b_id ? b_id : a_id;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT COALESCE(war_start_day, 0), COALESCE(war_score_a, 0.0), COALESCE(war_score_b, 0.0) "
            "FROM diplomacy WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, lo);
    sqlite3_bind_int(stmt, 2, hi);
    int found = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        if (out_start_day) *out_start_day = sqlite3_column_int(stmt, 0);
        if (out_score_a) *out_score_a = (a_id == lo) ? sqlite3_column_double(stmt, 1) : sqlite3_column_double(stmt, 2);
        if (out_score_b) *out_score_b = (a_id == lo) ? sqlite3_column_double(stmt, 2) : sqlite3_column_double(stmt, 1);
        found = 0;
    }
    sqlite3_finalize(stmt);
    return found;
}

int db_add_war_score(sqlite3 *db, int attacker_id, int defender_id, double delta) {
    if (!db || attacker_id <= 0 || defender_id <= 0 || attacker_id == defender_id || delta <= 0.0) {
        return -1;
    }
    int lo = attacker_id < defender_id ? attacker_id : defender_id;
    int hi = attacker_id < defender_id ? defender_id : attacker_id;
    sqlite3_stmt *stmt = NULL;
    const char *sql = (attacker_id == lo)
        ? "UPDATE diplomacy SET war_score_a = war_score_a + ?1 WHERE nation_a_id = ?2 AND nation_b_id = ?3;"
        : "UPDATE diplomacy SET war_score_b = war_score_b + ?1 WHERE nation_a_id = ?2 AND nation_b_id = ?3;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_double(stmt, 1, delta);
    sqlite3_bind_int(stmt, 2, lo);
    sqlite3_bind_int(stmt, 3, hi);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_war_start_day(sqlite3 *db, int nation_a, int nation_b, int start_day) {
    if (!db || nation_a <= 0 || nation_b <= 0 || nation_a == nation_b) {
        return -1;
    }
    int lo = nation_a < nation_b ? nation_a : nation_b;
    int hi = nation_a < nation_b ? nation_b : nation_a;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE diplomacy SET war_start_day = ?1 WHERE nation_a_id = ?2 AND nation_b_id = ?3 AND war_start_day = 0;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, start_day);
    sqlite3_bind_int(stmt, 2, lo);
    sqlite3_bind_int(stmt, 3, hi);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_fleets(sqlite3 *db, int nation_id, DbFleet *out, int max_count, int *out_count) {
    if (!db || !out || !out_count || max_count <= 0) return -1;
    sqlite3_stmt *stmt = NULL;
    const char *sql = (nation_id > 0)
        ? "SELECT nation_id, sea_zone, destroyers, battleships FROM nation_fleets WHERE nation_id = ?1 ORDER BY sea_zone;"
        : "SELECT nation_id, sea_zone, destroyers, battleships FROM nation_fleets ORDER BY nation_id, sea_zone;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    if (nation_id > 0) sqlite3_bind_int(stmt, 1, nation_id);
    int cnt = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW && cnt < max_count) {
        out[cnt].nation_id = sqlite3_column_int(stmt, 0);
        copy_str(out[cnt].sea_zone, sizeof(out[cnt].sea_zone), sqlite3_column_text(stmt, 1));
        out[cnt].destroyers = sqlite3_column_int(stmt, 2);
        out[cnt].battleships = sqlite3_column_int(stmt, 3);
        cnt++;
    }
    sqlite3_finalize(stmt);
    *out_count = cnt;
    return 0;
}

int db_add_fleet_movement(sqlite3 *db, const DbFleetMovement *movement, int *out_id) {
    if (out_id) *out_id = 0;
    if (!db || !movement) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "INSERT INTO fleet_movements "
        "(nation_id,from_zone,to_zone,destroyers,battleships,elapsed_days,travel_days,from_port_id,destination_port_id) "
        "VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9);", -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, movement->nation_id);
    sqlite3_bind_text(stmt, 2, movement->from_zone, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, movement->to_zone, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, movement->destroyers);
    sqlite3_bind_int(stmt, 5, movement->battleships);
    sqlite3_bind_int(stmt, 6, movement->elapsed_days);
    sqlite3_bind_int(stmt, 7, movement->travel_days);
    if (movement->from_port_id>0) sqlite3_bind_int(stmt,8,movement->from_port_id);
    if (movement->destination_port_id>0) sqlite3_bind_int(stmt,9,movement->destination_port_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return -1;
    if (out_id) *out_id = (int)sqlite3_last_insert_rowid(db);
    return 0;
}

int db_load_fleet_movements(sqlite3 *db, int nation_id, DbFleetMovement *out, int max_count, int *out_count) {
    if (!db || !out || !out_count || max_count <= 0) return -1;
    *out_count = 0;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT m.id,m.nation_id,from_zone,to_zone,destroyers,battleships,elapsed_days,travel_days,"
        "COALESCE(from_port_id,0),COALESCE(destination_port_id,0),COALESCE(f.center_x,0),COALESCE(f.center_y,0),"
        "COALESCE(t.center_x,0),COALESCE(t.center_y,0) FROM fleet_movements m "
        "LEFT JOIN provinces f ON f.id=m.from_port_id LEFT JOIN provinces t ON t.id=m.destination_port_id "
        "WHERE (?1 <= 0 OR m.nation_id = ?1) ORDER BY m.id LIMIT ?2;",
        -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, nation_id); sqlite3_bind_int(stmt, 2, max_count);
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        DbFleetMovement *m = &out[(*out_count)++];
        m->id = sqlite3_column_int(stmt, 0); m->nation_id = sqlite3_column_int(stmt, 1);
        copy_str(m->from_zone, sizeof(m->from_zone), sqlite3_column_text(stmt, 2));
        copy_str(m->to_zone, sizeof(m->to_zone), sqlite3_column_text(stmt, 3));
        m->destroyers = sqlite3_column_int(stmt, 4); m->battleships = sqlite3_column_int(stmt, 5);
        m->elapsed_days = sqlite3_column_int(stmt, 6); m->travel_days = sqlite3_column_int(stmt, 7);
        m->from_port_id=sqlite3_column_int(stmt,8); m->destination_port_id=sqlite3_column_int(stmt,9);
        m->from_port_x=sqlite3_column_double(stmt,10); m->from_port_y=sqlite3_column_double(stmt,11);
        m->destination_port_x=sqlite3_column_double(stmt,12); m->destination_port_y=sqlite3_column_double(stmt,13);
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_step_fleet_movements(sqlite3 *db) {
    if (!db) return -1;
    if (sqlite3_exec(db, "UPDATE fleet_movements SET elapsed_days = elapsed_days + 1;", NULL, NULL, NULL) != SQLITE_OK) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT nation_id,to_zone,destroyers,battleships FROM fleet_movements "
        "WHERE elapsed_days >= travel_days ORDER BY id;", -1, &stmt, NULL) != SQLITE_OK) return -1;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (db_upsert_fleet(db, sqlite3_column_int(stmt, 0), (const char *)sqlite3_column_text(stmt, 1),
                            sqlite3_column_int(stmt, 2), sqlite3_column_int(stmt, 3)) != 0) {
            sqlite3_finalize(stmt); return -1;
        }
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return -1;
    if (sqlite3_exec(db, "UPDATE naval_ships SET sea_zone=(SELECT to_zone FROM fleet_movements WHERE id=movement_id),"
        "port_id=(SELECT m.destination_port_id FROM fleet_movements m JOIN provinces p ON p.id=m.destination_port_id "
        "WHERE m.id=movement_id AND p.controller_id=naval_ships.nation_id AND p.has_port=1),"
        "movement_id=NULL WHERE movement_id IN (SELECT id FROM fleet_movements WHERE elapsed_days>=travel_days);"
        "DELETE FROM fleet_movements WHERE elapsed_days >= travel_days;", NULL, NULL, NULL) != SQLITE_OK) return -1;
    return db_sync_naval_ships(db);
}

int db_record_naval_battle(sqlite3 *db, const DbNavalBattle *battle) {
    if (!db || !battle) return -1;
    sqlite3_stmt *stmt = NULL;
    const char *sql = "INSERT INTO naval_battles (game_day,sea_zone,nation_a,nation_b,"
        "a_dd,a_bb,b_dd,b_bb,a_dd_lost,a_bb_lost,b_dd_lost,b_bb_lost) "
        "VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12);";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, battle->game_day);
    sqlite3_bind_text(stmt, 2, battle->sea_zone, -1, SQLITE_TRANSIENT);
    const int values[] = {battle->nation_a, battle->nation_b,
        battle->a_dd, battle->a_bb, battle->b_dd, battle->b_bb,
        battle->a_dd_lost, battle->a_bb_lost, battle->b_dd_lost, battle->b_bb_lost};
    for (int i = 0; i < 10; i++) sqlite3_bind_int(stmt, i + 3, values[i]);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_naval_battles(sqlite3 *db, int nation_id, int min_day,
                          DbNavalBattle *out, int max_count, int *out_count) {
    if (!db || !out || !out_count || max_count <= 0) return -1;
    *out_count = 0;
    sqlite3_stmt *stmt = NULL;
    const char *sql = "SELECT id,game_day,sea_zone,nation_a,nation_b,a_dd,a_bb,b_dd,b_bb,"
        "a_dd_lost,a_bb_lost,b_dd_lost,b_bb_lost FROM naval_battles "
        "WHERE game_day >= ?1 AND (?2 <= 0 OR nation_a = ?2 OR nation_b = ?2) "
        "ORDER BY game_day DESC, id DESC LIMIT ?3;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, min_day);
    sqlite3_bind_int(stmt, 2, nation_id);
    sqlite3_bind_int(stmt, 3, max_count);
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        DbNavalBattle *b = &out[(*out_count)++];
        b->id = sqlite3_column_int(stmt, 0);
        b->game_day = sqlite3_column_int(stmt, 1);
        copy_str(b->sea_zone, sizeof(b->sea_zone), sqlite3_column_text(stmt, 2));
        b->nation_a = sqlite3_column_int(stmt, 3); b->nation_b = sqlite3_column_int(stmt, 4);
        b->a_dd = sqlite3_column_int(stmt, 5); b->a_bb = sqlite3_column_int(stmt, 6);
        b->b_dd = sqlite3_column_int(stmt, 7); b->b_bb = sqlite3_column_int(stmt, 8);
        b->a_dd_lost = sqlite3_column_int(stmt, 9); b->a_bb_lost = sqlite3_column_int(stmt, 10);
        b->b_dd_lost = sqlite3_column_int(stmt, 11); b->b_bb_lost = sqlite3_column_int(stmt, 12);
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_upsert_fleet(sqlite3 *db, int nation_id, const char *sea_zone, int dd_delta, int bb_delta) {
    if (!db || nation_id <= 0 || !sea_zone) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "INSERT INTO nation_fleets (nation_id, sea_zone, destroyers, battleships) "
            "VALUES (?1, ?2, MAX(0, ?3), MAX(0, ?4)) "
            "ON CONFLICT(nation_id, sea_zone) DO UPDATE SET "
            "destroyers = MAX(0, nation_fleets.destroyers + ?3), "
            "battleships = MAX(0, nation_fleets.battleships + ?4);",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, sea_zone, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, dd_delta);
    sqlite3_bind_int(stmt, 4, bb_delta);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_fleet_counts(sqlite3 *db, int nation_id, const char *sea_zone, int dd, int bb) {
    if (!db || nation_id <= 0 || !sea_zone) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "INSERT INTO nation_fleets (nation_id, sea_zone, destroyers, battleships) "
            "VALUES (?1, ?2, MAX(0, ?3), MAX(0, ?4)) "
            "ON CONFLICT(nation_id, sea_zone) DO UPDATE SET "
            "destroyers = MAX(0, ?3), battleships = MAX(0, ?4);",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, sea_zone, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, dd);
    sqlite3_bind_int(stmt, 4, bb);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_ship_production(sqlite3 *db, int nation_id, DbShipProduction *out, int max_count, int *out_count) {
    if (!db || !out || !out_count || max_count <= 0) return -1;
    sqlite3_stmt *stmt = NULL;
    const char *sql = (nation_id > 0)
        ? "SELECT id, nation_id, ship_type, sea_zone, dockyards_assigned, progress, cost, COALESCE(port_id,0) FROM ship_production WHERE nation_id = ?1 ORDER BY id;"
        : "SELECT id, nation_id, ship_type, sea_zone, dockyards_assigned, progress, cost, COALESCE(port_id,0) FROM ship_production ORDER BY id;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    if (nation_id > 0) sqlite3_bind_int(stmt, 1, nation_id);
    int cnt = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW && cnt < max_count) {
        out[cnt].id = sqlite3_column_int(stmt, 0);
        out[cnt].nation_id = sqlite3_column_int(stmt, 1);
        copy_str(out[cnt].ship_type, sizeof(out[cnt].ship_type), sqlite3_column_text(stmt, 2));
        copy_str(out[cnt].sea_zone, sizeof(out[cnt].sea_zone), sqlite3_column_text(stmt, 3));
        out[cnt].dockyards_assigned = sqlite3_column_int(stmt, 4);
        out[cnt].progress = sqlite3_column_double(stmt, 5);
        out[cnt].cost = sqlite3_column_double(stmt, 6);
        out[cnt].port_id = sqlite3_column_int(stmt, 7);
        cnt++;
    }
    sqlite3_finalize(stmt);
    *out_count = cnt;
    return 0;
}

int db_add_ship_production(sqlite3 *db, int nation_id, const char *ship_type, const char *sea_zone, int dockyards, double cost) {
    if (!db || nation_id <= 0 || !ship_type || !sea_zone || dockyards < 0 || cost <= 0.0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "INSERT INTO ship_production (nation_id, ship_type, sea_zone, dockyards_assigned, progress, cost,port_id) "
            "VALUES (?1, ?2, ?3, ?4, 0.0, ?5,?6);",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_text(stmt, 2, ship_type, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, sea_zone, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 4, dockyards);
    sqlite3_bind_double(stmt, 5, cost);
    int port=db_find_naval_port(db,nation_id,sea_zone);
    if (port>0) sqlite3_bind_int(stmt,6,port);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_update_ship_production(sqlite3 *db, int id, int dockyards, double progress) {
    if (!db || id <= 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
            "UPDATE ship_production SET dockyards_assigned = ?1, progress = ?2 WHERE id = ?3;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, dockyards);
    sqlite3_bind_double(stmt, 2, progress);
    sqlite3_bind_int(stmt, 3, id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_delete_ship_production(sqlite3 *db, int id) {
    if (!db || id <= 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "DELETE FROM ship_production WHERE id = ?1;", -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_get_nation_dockyards(sqlite3 *db, int nation_id, int *out_total, int *out_assigned) {
    if (!db || nation_id <= 0) return -1;
    int tot = 0, asg = 0;
    sqlite3_stmt *s1 = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT COALESCE(SUM(dockyards), 0) FROM provinces WHERE controller_id = ?1;",
            -1, &s1, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s1, 1, nation_id);
        if (sqlite3_step(s1) == SQLITE_ROW) tot = sqlite3_column_int(s1, 0);
        sqlite3_finalize(s1);
    }
    sqlite3_stmt *s2 = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT COALESCE(SUM(dockyards_assigned), 0) FROM ship_production WHERE nation_id = ?1;",
            -1, &s2, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s2, 1, nation_id);
        if (sqlite3_step(s2) == SQLITE_ROW) asg = sqlite3_column_int(s2, 0);
        sqlite3_finalize(s2);
    }
    if (out_total) *out_total = tot;
    if (out_assigned) *out_assigned = asg;
    return 0;
}

int db_load_air_wings(sqlite3 *db, int nation_id, DbAirWing *out, int max_count, int *out_count) {
    if (!db || !out || max_count <= 0 || !out_count) return -1;
    const char *sql = (nation_id > 0)
        ? "SELECT nation_id, region_id, fighters, cas, strat FROM nation_air_wings WHERE nation_id = ?1 ORDER BY region_id;"
        : "SELECT nation_id, region_id, fighters, cas, strat FROM nation_air_wings ORDER BY nation_id, region_id;";
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &s, NULL) != SQLITE_OK) return -1;
    if (nation_id > 0) sqlite3_bind_int(s, 1, nation_id);
    int n = 0;
    while (sqlite3_step(s) == SQLITE_ROW && n < max_count) {
        out[n].nation_id = sqlite3_column_int(s, 0);
        out[n].region_id = sqlite3_column_int(s, 1);
        out[n].fighters = sqlite3_column_int(s, 2);
        out[n].cas = sqlite3_column_int(s, 3);
        out[n].strat = sqlite3_column_int(s, 4);
        n++;
    }
    sqlite3_finalize(s);
    *out_count = n;
    return 0;
}

int db_upsert_air_wing(sqlite3 *db, int nation_id, int region_id, int f_delta, int c_delta, int s_delta) {
    if (!db || nation_id <= 0 || region_id < 1 || region_id > 4) return -1;
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db,
            "INSERT INTO nation_air_wings (nation_id, region_id, fighters, cas, strat) "
            "VALUES (?1, ?2, MAX(0, ?3), MAX(0, ?4), MAX(0, ?5)) "
            "ON CONFLICT(nation_id, region_id) DO UPDATE SET "
            "fighters = MAX(0, nation_air_wings.fighters + ?3), "
            "cas = MAX(0, nation_air_wings.cas + ?4), "
            "strat = MAX(0, nation_air_wings.strat + ?5);",
            -1, &s, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(s, 1, nation_id);
    sqlite3_bind_int(s, 2, region_id);
    sqlite3_bind_int(s, 3, f_delta);
    sqlite3_bind_int(s, 4, c_delta);
    sqlite3_bind_int(s, 5, s_delta);
    int rc = sqlite3_step(s);
    sqlite3_finalize(s);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_set_air_wing_counts(sqlite3 *db, int nation_id, int region_id, int fighters, int cas, int strat) {
    if (!db || nation_id <= 0 || region_id < 1 || region_id > 4) return -1;
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db,
            "INSERT INTO nation_air_wings (nation_id, region_id, fighters, cas, strat) "
            "VALUES (?1, ?2, MAX(0, ?3), MAX(0, ?4), MAX(0, ?5)) "
            "ON CONFLICT(nation_id, region_id) DO UPDATE SET "
            "fighters = MAX(0, ?3), cas = MAX(0, ?4), strat = MAX(0, ?5);",
            -1, &s, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(s, 1, nation_id);
    sqlite3_bind_int(s, 2, region_id);
    sqlite3_bind_int(s, 3, fighters);
    sqlite3_bind_int(s, 4, cas);
    sqlite3_bind_int(s, 5, strat);
    int rc = sqlite3_step(s);
    sqlite3_finalize(s);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_get_nation_airfield_capacity(sqlite3 *db, int nation_id, int region_id) {
    if (!db || nation_id <= 0) return 0;
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db,
            "SELECT id, COALESCE(airfield_level, 0) FROM provinces WHERE controller_id = ?1 AND airfield_level > 0;",
            -1, &s, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(s, 1, nation_id);
    int cap = 0;
    while (sqlite3_step(s) == SQLITE_ROW) {
        int pid = sqlite3_column_int(s, 0);
        int lvl = sqlite3_column_int(s, 1);
        if (region_id <= 0 || db_province_region_id(pid) == region_id) {
            cap += lvl * 200;
        }
    }
    sqlite3_finalize(s);
    return cap;
}
