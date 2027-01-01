#include "db.h"

#include <stdio.h>
#include <string.h>

static int run(sqlite3 *db, const char *sql) {
    return sqlite3_exec(db, sql, NULL, NULL, NULL) == SQLITE_OK ? 0 : -1;
}

static int reconcile(sqlite3 *db, int nation, const char *zone, int movement,
                     const char *type, int desired) {
    if (desired < 0) desired = 0;
    const char *where = "nation_id=?1 AND ship_type=?4 AND "
        "((?3=0 AND movement_id IS NULL AND sea_zone=?2) OR movement_id=?3)";
    char sql[512];
    sqlite3_stmt *stmt = NULL;
    snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM naval_ships WHERE %s;", where);
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, nation); sqlite3_bind_text(stmt, 2, zone, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, movement); sqlite3_bind_text(stmt, 4, type, -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    int actual = rc == SQLITE_ROW ? sqlite3_column_int(stmt, 0) : -1;
    sqlite3_finalize(stmt);
    if (actual < 0) return -1;
    if (actual > desired) {
        snprintf(sql, sizeof(sql), "DELETE FROM naval_ships WHERE id IN (SELECT id FROM naval_ships "
            "WHERE %s ORDER BY (port_id IS NULL) DESC,(task_force_id IS NULL) DESC,id DESC LIMIT ?5);", where);
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int(stmt, 1, nation); sqlite3_bind_text(stmt, 2, zone, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, movement); sqlite3_bind_text(stmt, 4, type, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 5, actual - desired);
        rc = sqlite3_step(stmt); sqlite3_finalize(stmt);
        return rc == SQLITE_DONE ? 0 : -1;
    }
    if (actual == desired) return 0;
    if (sqlite3_prepare_v2(db, "INSERT INTO naval_ships(nation_id,sea_zone,movement_id,ship_type) "
        "VALUES(?1,?2,?3,?4);", -1, &stmt, NULL) != SQLITE_OK) return -1;
    for (int i = actual; i < desired; i++) {
        sqlite3_reset(stmt); sqlite3_clear_bindings(stmt);
        sqlite3_bind_int(stmt, 1, nation);
        if (movement > 0) sqlite3_bind_int(stmt, 3, movement);
        else sqlite3_bind_text(stmt, 2, zone, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, type, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) != SQLITE_DONE) { sqlite3_finalize(stmt); return -1; }
    }
    sqlite3_finalize(stmt);
    return 0;
}

int db_sync_naval_ships(sqlite3 *db) {
    if (!db || run(db, "SAVEPOINT sync_naval_identity;") != 0) return -1;
    int ok = run(db, "INSERT OR IGNORE INTO naval_admirals(nation_id,slot,skill) "
        "SELECT n.id,s.slot,s.slot FROM nations n CROSS JOIN "
        "(SELECT 1 AS slot UNION ALL SELECT 2 UNION ALL SELECT 3) s;");
    for (int moving = 0; moving < 2 && ok == 0; moving++) {
        sqlite3_stmt *stmt = NULL;
        const char *sql = moving
            ? "SELECT nation_id,'',id,destroyers,battleships FROM fleet_movements;"
            : "SELECT nation_id,sea_zone,0,destroyers,battleships FROM nation_fleets;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) { ok = -1; break; }
        int rc;
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            int nation = sqlite3_column_int(stmt, 0), movement = sqlite3_column_int(stmt, 2);
            const char *zone = (const char *)sqlite3_column_text(stmt, 1);
            if (reconcile(db, nation, zone, movement, "DESTROYER", sqlite3_column_int(stmt, 3)) != 0 ||
                reconcile(db, nation, zone, movement, "BATTLESHIP", sqlite3_column_int(stmt, 4)) != 0) {
                ok = -1; break;
            }
        }
        if (rc != SQLITE_DONE) ok = -1;
        sqlite3_finalize(stmt);
    }
    if (ok != 0) run(db, "ROLLBACK TO sync_naval_identity;");
    if (run(db, "RELEASE sync_naval_identity;") != 0) return -1;
    return ok;
}

int db_load_naval_ships(sqlite3 *db, int nation_id, DbNavalShip *out, int capacity, int *out_count) {
    if (!db || !out || !out_count || capacity <= 0) return -1;
    *out_count = 0;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT id,nation_id,COALESCE(movement_id,0),COALESCE(task_force_id,0),"
        "ship_type,COALESCE(sea_zone,''),COALESCE(port_id,0),hp,COALESCE(pending_task_force_id,0) FROM naval_ships WHERE nation_id=?1 "
        "ORDER BY ship_type,id LIMIT ?2;", -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, nation_id); sqlite3_bind_int(stmt, 2, capacity);
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        DbNavalShip *ship = &out[(*out_count)++];
        ship->id = sqlite3_column_int(stmt, 0); ship->nation_id = sqlite3_column_int(stmt, 1);
        ship->movement_id = sqlite3_column_int(stmt, 2); ship->task_force_id = sqlite3_column_int(stmt, 3);
        snprintf(ship->ship_type, sizeof(ship->ship_type), "%s", sqlite3_column_text(stmt, 4));
        snprintf(ship->sea_zone, sizeof(ship->sea_zone), "%s", sqlite3_column_text(stmt, 5));
        ship->port_id=sqlite3_column_int(stmt,6); ship->hp=sqlite3_column_double(stmt,7);
        ship->pending_task_force_id=sqlite3_column_int(stmt,8);
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_naval_task_forces(sqlite3 *db, int nation_id, DbNavalTaskForce *out, int capacity, int *out_count) {
    if (!db || !out || !out_count || capacity <= 0) return -1;
    *out_count = 0;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT f.id,f.nation_id,COALESCE(f.admiral_id,0),COUNT(s.id) "
        "FROM naval_task_forces f LEFT JOIN naval_ships s ON s.task_force_id=f.id "
        "WHERE f.nation_id=?1 GROUP BY f.id ORDER BY f.id LIMIT ?2;", -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, nation_id); sqlite3_bind_int(stmt, 2, capacity);
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        DbNavalTaskForce *f = &out[(*out_count)++];
        f->id = sqlite3_column_int(stmt, 0); f->nation_id = sqlite3_column_int(stmt, 1);
        f->admiral_id = sqlite3_column_int(stmt, 2); f->ship_count = sqlite3_column_int(stmt, 3);
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_load_naval_admirals(sqlite3 *db, int nation_id, DbNavalAdmiral *out, int capacity, int *out_count) {
    if (!db || !out || !out_count || capacity <= 0) return -1;
    *out_count = 0;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT id,nation_id,slot,skill FROM naval_admirals WHERE nation_id=?1 "
        "ORDER BY slot LIMIT ?2;", -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, nation_id); sqlite3_bind_int(stmt, 2, capacity);
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        DbNavalAdmiral *a = &out[(*out_count)++];
        a->id = sqlite3_column_int(stmt, 0); a->nation_id = sqlite3_column_int(stmt, 1);
        a->slot = sqlite3_column_int(stmt, 2); a->skill = sqlite3_column_int(stmt, 3);
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_validate_naval_selection(sqlite3 *db, int nation_id, const int *ids, int count,
                                char zone[16], int *out_port_id, int *out_dd, int *out_bb) {
    if (!db || nation_id <= 0 || !ids || count <= 0 || count > 1024 || !zone || !out_dd || !out_bb) return -1;
    int port_id=0;
    if (out_port_id) *out_port_id=0;
    *out_dd = *out_bb = 0; zone[0] = '\0';
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT sea_zone,ship_type,COALESCE(port_id,0) FROM naval_ships "
        "WHERE id=?1 AND nation_id=?2 AND movement_id IS NULL;", -1, &stmt, NULL) != SQLITE_OK) return -1;
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < i; j++) if (ids[j] == ids[i]) { sqlite3_finalize(stmt); return -1; }
        sqlite3_reset(stmt); sqlite3_bind_int(stmt, 1, ids[i]); sqlite3_bind_int(stmt, 2, nation_id);
        if (sqlite3_step(stmt) != SQLITE_ROW) { sqlite3_finalize(stmt); return -1; }
        const char *location = (const char *)sqlite3_column_text(stmt, 0);
        if (i==0) { snprintf(zone,16,"%s",location); port_id=sqlite3_column_int(stmt,2); }
        else if (port_id!=sqlite3_column_int(stmt,2)) { sqlite3_finalize(stmt); return -1; }
        else if (strcmp(zone, location) != 0) { sqlite3_finalize(stmt); return -1; }
        if (strcmp((const char *)sqlite3_column_text(stmt, 1), "BATTLESHIP") == 0) (*out_bb)++;
        else (*out_dd)++;
    }
    sqlite3_finalize(stmt);
    if (out_port_id) *out_port_id=port_id;
    return 0;
}

int db_attach_ships_to_movement(sqlite3 *db, int nation_id, const char *zone, int movement_id,
                                int dd, int bb, const int *ids, int count) {
    sqlite3_stmt *stmt = NULL;
    const char *sql = ids
        ? "UPDATE naval_ships SET movement_id=?1,sea_zone=NULL,port_id=NULL WHERE id=?2 AND nation_id=?3 AND sea_zone=?4 AND movement_id IS NULL;"
        : "UPDATE naval_ships SET movement_id=?1,sea_zone=NULL,port_id=NULL WHERE id IN (SELECT id FROM naval_ships "
          "WHERE nation_id=?3 AND sea_zone=?4 AND movement_id IS NULL AND port_id IS NULL AND ship_type=?2 ORDER BY id LIMIT ?5);";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    for (int i = 0; i < (ids ? count : 2); i++) {
        int expected = ids ? 1 : (i == 0 ? dd : bb);
        if (!expected) continue;
        sqlite3_reset(stmt); sqlite3_clear_bindings(stmt);
        sqlite3_bind_int(stmt, 1, movement_id);
        if (ids) sqlite3_bind_int(stmt, 2, ids[i]);
        else sqlite3_bind_text(stmt, 2, i == 0 ? "DESTROYER" : "BATTLESHIP", -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 3, nation_id); sqlite3_bind_text(stmt, 4, zone, -1, SQLITE_TRANSIENT);
        if (!ids) sqlite3_bind_int(stmt, 5, expected);
        if (sqlite3_step(stmt) != SQLITE_DONE || sqlite3_changes(db) != expected) { sqlite3_finalize(stmt); return -1; }
    }
    sqlite3_finalize(stmt);
    // A partial departure leaves the old formation behind; a full formation retains its identity.
    if (sqlite3_prepare_v2(db, "UPDATE naval_ships AS s SET task_force_id=NULL WHERE movement_id=?1 "
        "AND EXISTS(SELECT 1 FROM naval_ships o WHERE o.task_force_id=s.task_force_id "
        "AND (o.movement_id IS NULL OR o.movement_id<>?1));", -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, movement_id);
    int rc = sqlite3_step(stmt); sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_assign_naval_task_force(sqlite3 *db, int nation, int force, const int *ids, int count) {
    char zone[16]; int dd,bb,port;
    if (db_validate_naval_selection(db, nation, ids, count, zone, &port, &dd, &bb) != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT 1 FROM naval_task_forces f WHERE f.id=?1 AND f.nation_id=?2 "
        "AND NOT EXISTS(SELECT 1 FROM naval_ships s WHERE s.task_force_id=f.id "
        "AND (s.movement_id IS NOT NULL OR s.sea_zone<>?3 OR COALESCE(s.port_id,0)<>?4));", -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, force); sqlite3_bind_int(stmt, 2, nation);
    sqlite3_bind_text(stmt, 3, zone, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt,4,port);
    int rc = sqlite3_step(stmt); sqlite3_finalize(stmt);
    if (rc != SQLITE_ROW || run(db, "SAVEPOINT assign_naval_force;") != 0) return -1;
    if (sqlite3_prepare_v2(db, "UPDATE naval_ships SET task_force_id=?1,pending_task_force_id=NULL WHERE id=?2 AND nation_id=?3;", -1, &stmt, NULL) != SQLITE_OK) {
        run(db, "ROLLBACK TO assign_naval_force; RELEASE assign_naval_force;"); return -1;
    }
    int ok = 0;
    for (int i = 0; i < count; i++) {
        sqlite3_reset(stmt); sqlite3_bind_int(stmt, 1, force);
        sqlite3_bind_int(stmt, 2, ids[i]); sqlite3_bind_int(stmt, 3, nation);
        if (sqlite3_step(stmt) != SQLITE_DONE || sqlite3_changes(db) != 1) { ok = -1; break; }
    }
    sqlite3_finalize(stmt);
    if (ok) run(db, "ROLLBACK TO assign_naval_force;");
    if (run(db, "RELEASE assign_naval_force;") != 0) return -1;
    return ok;
}

int db_create_naval_task_force(sqlite3 *db, int nation, const int *ids, int count, int *out_id) {
    if (out_id) *out_id = 0;
    char zone[16]; int dd, bb;
    if (db_validate_naval_selection(db, nation, ids, count, zone, NULL, &dd, &bb) != 0 ||
        run(db, "SAVEPOINT create_naval_force;") != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    int ok = -1, id = 0;
    if (sqlite3_prepare_v2(db, "INSERT INTO naval_task_forces(nation_id) VALUES(?1);", -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, nation);
        if (sqlite3_step(stmt) == SQLITE_DONE) {
            id = (int)sqlite3_last_insert_rowid(db);
            ok = db_assign_naval_task_force(db, nation, id, ids, count);
        }
        sqlite3_finalize(stmt);
    }
    if (ok) run(db, "ROLLBACK TO create_naval_force;");
    if (run(db, "RELEASE create_naval_force;") != 0) return -1;
    if (!ok && out_id) *out_id = id;
    return ok;
}

int db_disband_naval_task_force(sqlite3 *db, int nation, int force) {
    sqlite3_stmt *stmt = NULL;
    if (!db || sqlite3_prepare_v2(db, "DELETE FROM naval_task_forces WHERE id=?1 AND nation_id=?2;", -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, force); sqlite3_bind_int(stmt, 2, nation);
    int rc = sqlite3_step(stmt), changed = sqlite3_changes(db); sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && changed == 1 ? 0 : -1;
}

int db_assign_naval_admiral(sqlite3 *db, int nation, int force, int admiral) {
    sqlite3_stmt *stmt = NULL;
    if (!db || admiral < 0 || sqlite3_prepare_v2(db, "UPDATE naval_task_forces SET admiral_id=NULLIF(?3,0) "
        "WHERE id=?1 AND nation_id=?2 AND (?3=0 OR EXISTS(SELECT 1 FROM naval_admirals WHERE id=?3 AND nation_id=?2));",
        -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(stmt, 1, force); sqlite3_bind_int(stmt, 2, nation); sqlite3_bind_int(stmt, 3, admiral);
    int rc = sqlite3_step(stmt), changed = sqlite3_changes(db); sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && changed == 1 ? 0 : -1;
}

double db_naval_command_bonus(sqlite3 *db, int nation, const char *zone) {
    sqlite3_stmt *stmt = NULL;
    if (!db || !zone || sqlite3_prepare_v2(db, "SELECT COALESCE(SUM(w*skill)/NULLIF(SUM(w),0),0)*0.02 FROM "
        "(SELECT CASE WHEN s.ship_type='BATTLESHIP' THEN 70.0 ELSE 10.0 END AS w,COALESCE(a.skill,0) AS skill "
        "FROM naval_ships s LEFT JOIN naval_task_forces f ON f.id=s.task_force_id AND f.nation_id=s.nation_id "
        "LEFT JOIN naval_admirals a ON a.id=f.admiral_id AND a.nation_id=s.nation_id "
        "WHERE s.nation_id=?1 AND s.sea_zone=?2 AND s.movement_id IS NULL AND s.port_id IS NULL);", -1, &stmt, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(stmt, 1, nation); sqlite3_bind_text(stmt, 2, zone, -1, SQLITE_TRANSIENT);
    double bonus = sqlite3_step(stmt) == SQLITE_ROW ? sqlite3_column_double(stmt, 0) : 0;
    sqlite3_finalize(stmt);
    return bonus;
}

int db_load_active_fleets(sqlite3 *db,int nation,DbFleet *out,int capacity,int *out_count) {
    if (!db || !out || !out_count || capacity<=0) return -1;
    *out_count=0; sqlite3_stmt *stmt=NULL;
    if (sqlite3_prepare_v2(db,"SELECT nation_id,sea_zone,SUM(ship_type='DESTROYER'),SUM(ship_type='BATTLESHIP') "
        "FROM naval_ships WHERE movement_id IS NULL AND port_id IS NULL AND (?1<=0 OR nation_id=?1) "
        "GROUP BY nation_id,sea_zone ORDER BY nation_id,sea_zone LIMIT ?2;",-1,&stmt,NULL)!=SQLITE_OK) return -1;
    sqlite3_bind_int(stmt,1,nation); sqlite3_bind_int(stmt,2,capacity); int rc;
    while ((rc=sqlite3_step(stmt))==SQLITE_ROW) {
        DbFleet *f=&out[(*out_count)++]; f->nation_id=sqlite3_column_int(stmt,0);
        snprintf(f->sea_zone,sizeof(f->sea_zone),"%s",sqlite3_column_text(stmt,1));
        f->destroyers=sqlite3_column_int(stmt,2); f->battleships=sqlite3_column_int(stmt,3);
    }
    sqlite3_finalize(stmt); return rc==SQLITE_DONE ? 0 : -1;
}

int db_load_naval_ports(sqlite3 *db,int nation,DbNavalPort *out,int capacity,int *out_count) {
    if (!db || !out || !out_count || capacity<=0) return -1;
    *out_count=0; sqlite3_stmt *stmt=NULL;
    if (sqlite3_prepare_v2(db,"SELECT p.id,p.controller_id,r.sea_zone,p.center_x,p.center_y "
        "FROM provinces p JOIN naval_port_regions r ON r.province_id=p.id "
        "WHERE p.has_port=1 AND p.is_coastal=1 AND (?1<=0 OR p.controller_id=?1) ORDER BY p.id LIMIT ?2;",-1,&stmt,NULL)!=SQLITE_OK) return -1;
    sqlite3_bind_int(stmt,1,nation); sqlite3_bind_int(stmt,2,capacity); int rc;
    while ((rc=sqlite3_step(stmt))==SQLITE_ROW) {
        DbNavalPort *p=&out[(*out_count)++]; p->province_id=sqlite3_column_int(stmt,0); p->nation_id=sqlite3_column_int(stmt,1);
        snprintf(p->sea_zone,sizeof(p->sea_zone),"%s",sqlite3_column_text(stmt,2));
        p->x=sqlite3_column_double(stmt,3); p->y=sqlite3_column_double(stmt,4);
    }
    sqlite3_finalize(stmt); return rc==SQLITE_DONE ? 0 : -1;
}

int db_get_naval_port(sqlite3 *db,int nation,int province,DbNavalPort *out) {
    DbNavalPort ports[256]; int count=0;
    if (!out || db_load_naval_ports(db,nation,ports,256,&count)!=0) return -1;
    for (int i=0;i<count;i++) if (ports[i].province_id==province) { *out=ports[i]; return 0; }
    return -1;
}

int db_find_naval_port(sqlite3 *db,int nation,const char *zone) {
    if (!db || !zone) return 0;
    sqlite3_stmt *stmt=NULL;
    if (sqlite3_prepare_v2(db,"SELECT p.id FROM provinces p JOIN naval_port_regions r ON r.province_id=p.id "
        "WHERE p.controller_id=?1 AND p.has_port=1 AND p.is_coastal=1 AND r.sea_zone=?2 "
        "ORDER BY p.dockyards DESC,p.id LIMIT 1;",-1,&stmt,NULL)!=SQLITE_OK) return 0;
    sqlite3_bind_int(stmt,1,nation); sqlite3_bind_text(stmt,2,zone,-1,SQLITE_TRANSIENT);
    int id=sqlite3_step(stmt)==SQLITE_ROW ? sqlite3_column_int(stmt,0) : 0;
    sqlite3_finalize(stmt); return id;
}

int db_spawn_port_ship(sqlite3 *db,int nation,const char *zone,const char *type,int port_id) {
    DbNavalPort port;
    if (!zone || !type || db_get_naval_port(db,nation,port_id,&port)!=0 || strcmp(port.sea_zone,zone)!=0) return -1;
    bool bb=strcmp(type,"BATTLESHIP")==0;
    if (!bb && strcmp(type,"DESTROYER")!=0) return -1;
    if (run(db,"SAVEPOINT spawn_port_ship;")!=0) return -1;
    if (db_upsert_fleet(db,nation,zone,bb ? 0 : 1,bb ? 1 : 0)!=0) {
        run(db,"ROLLBACK TO spawn_port_ship; RELEASE spawn_port_ship;"); return -1;
    }
    sqlite3_stmt *stmt=NULL;
    if (sqlite3_prepare_v2(db,"INSERT INTO naval_ships(nation_id,ship_type,sea_zone,port_id,hp) VALUES(?1,?2,?3,?4,100);",-1,&stmt,NULL)!=SQLITE_OK) {
        run(db,"ROLLBACK TO spawn_port_ship; RELEASE spawn_port_ship;"); return -1;
    }
    sqlite3_bind_int(stmt,1,nation); sqlite3_bind_text(stmt,2,type,-1,SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt,3,zone,-1,SQLITE_TRANSIENT); sqlite3_bind_int(stmt,4,port_id);
    int rc=sqlite3_step(stmt); sqlite3_finalize(stmt);
    if (rc!=SQLITE_DONE) run(db,"ROLLBACK TO spawn_port_ship;");
    if (run(db,"RELEASE spawn_port_ship;")!=0) return -1;
    return rc==SQLITE_DONE ? 0 : -1;
}

int db_service_naval_ports(sqlite3 *db) {
    return run(db,"UPDATE naval_ships SET port_id=NULL WHERE port_id IS NOT NULL AND NOT EXISTS "
        "(SELECT 1 FROM provinces p JOIN naval_port_regions r ON r.province_id=p.id "
        "WHERE p.id=naval_ships.port_id AND p.has_port=1 AND p.controller_id=naval_ships.nation_id AND r.sea_zone=naval_ships.sea_zone);"
        "UPDATE naval_ships SET hp=MIN(100,hp+10) WHERE port_id IS NOT NULL AND movement_id IS NULL;"
        "UPDATE naval_ships AS s SET task_force_id=pending_task_force_id,pending_task_force_id=NULL "
        "WHERE s.pending_task_force_id IS NOT NULL AND s.movement_id IS NULL AND EXISTS "
        "(SELECT 1 FROM naval_task_forces f WHERE f.id=s.pending_task_force_id AND f.nation_id=s.nation_id "
        "AND NOT EXISTS(SELECT 1 FROM naval_ships o WHERE o.task_force_id=f.id "
        "AND (o.movement_id IS NOT NULL OR o.sea_zone<>s.sea_zone OR COALESCE(o.port_id,0)<>COALESCE(s.port_id,0))));");
}

int db_apply_naval_damage(sqlite3 *db,int nation,const char *zone,double damage,double dd_armor,double bb_armor,
                          int *out_dd_lost,int *out_bb_lost) {
    if (!db || !zone || !out_dd_lost || !out_bb_lost || damage<0 || dd_armor<=0 || bb_armor<=0) return -1;
    *out_dd_lost=*out_bb_lost=0;
    sqlite3_stmt *select=NULL,*update=NULL,*remove=NULL;
    if (sqlite3_prepare_v2(db,"SELECT id,ship_type,hp FROM naval_ships WHERE nation_id=?1 AND sea_zone=?2 "
        "AND movement_id IS NULL AND port_id IS NULL ORDER BY (ship_type='BATTLESHIP'),id LIMIT 1;",-1,&select,NULL)!=SQLITE_OK ||
        sqlite3_prepare_v2(db,"UPDATE naval_ships SET hp=?1 WHERE id=?2;",-1,&update,NULL)!=SQLITE_OK ||
        sqlite3_prepare_v2(db,"DELETE FROM naval_ships WHERE id=?1;",-1,&remove,NULL)!=SQLITE_OK) {
        sqlite3_finalize(select); sqlite3_finalize(update); sqlite3_finalize(remove); return -1;
    }
    int ok=0;
    while (damage>0) {
        sqlite3_reset(select); sqlite3_bind_int(select,1,nation); sqlite3_bind_text(select,2,zone,-1,SQLITE_TRANSIENT);
        int rc=sqlite3_step(select);
        if (rc==SQLITE_DONE) break;
        if (rc!=SQLITE_ROW) { ok=-1; break; }
        int id=sqlite3_column_int(select,0);
        bool bb=strcmp((const char *)sqlite3_column_text(select,1),"BATTLESHIP")==0;
        double hp=sqlite3_column_double(select,2),armor=bb ? bb_armor : dd_armor;
        double remaining=hp*armor/100.0;
        sqlite3_reset(select);
        if (damage+1e-9>=remaining) {
            sqlite3_reset(remove); sqlite3_bind_int(remove,1,id);
            if (sqlite3_step(remove)!=SQLITE_DONE) { ok=-1; break; }
            if (bb) (*out_bb_lost)++; else (*out_dd_lost)++;
            damage-=remaining;
        } else {
            sqlite3_reset(update); sqlite3_bind_double(update,1,hp-damage*100.0/armor); sqlite3_bind_int(update,2,id);
            if (sqlite3_step(update)!=SQLITE_DONE) ok=-1;
            break;
        }
    }
    sqlite3_finalize(select); sqlite3_finalize(update); sqlite3_finalize(remove);
    if (ok!=0) return -1;
    return db_upsert_fleet(db,nation,zone,-*out_dd_lost,-*out_bb_lost);
}
