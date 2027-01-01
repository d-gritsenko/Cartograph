#include "db/db.h"
#include "engine/engine.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static DbNavalShip ships[1024];
static int ship_count;

static void load(sqlite3 *db) {
    assert(db_load_naval_ships(db,1,ships,1024,&ship_count)==0);
}

static DbNavalShip ship(sqlite3 *db,int id) {
    load(db);
    for (int i=0;i<ship_count;i++) if (ships[i].id==id) return ships[i];
    assert(0 && "Ship vanished"); return (DbNavalShip){0};
}

static void advance(HoIDB *db,int days) {
    for (int i=0;i<days;i++) {
        assert(db_begin(db)==0);
        assert(db_step_fleet_movements(db_raw_handle(db))==0);
        assert(db_service_naval_ports(db_raw_handle(db))==0);
        assert(db_commit(db)==0);
    }
}

static void test_old_movement_migration(void) {
    HoIDB *db=NULL;
    assert(db_open(&db,":memory:")==0);
    assert(db_init_world(db,"sql/schema.sql","sql/seed_europe.sql")==0);
    sqlite3 *raw=db_raw_handle(db); load(raw);
    int id=0;
    for (int i=0;i<ship_count;i++) if (strcmp(ships[i].sea_zone,"NORTH_SEA")==0) { id=ships[i].id; break; }
    int move=0; char msg[256];
    assert(engine_order_ships_move(db,1,&id,1,"BALTIC",&move,msg,sizeof(msg))==0);
    assert(sqlite3_exec(raw,"PRAGMA foreign_keys=OFF; BEGIN; CREATE TABLE old_routes ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,nation_id INTEGER NOT NULL REFERENCES nations(id),"
        "from_zone TEXT NOT NULL,to_zone TEXT NOT NULL,destroyers INTEGER NOT NULL,battleships INTEGER NOT NULL,"
        "elapsed_days INTEGER NOT NULL,travel_days INTEGER NOT NULL,"
        "CHECK (from_zone <> to_zone AND destroyers+battleships>0));"
        "INSERT INTO old_routes SELECT id,nation_id,from_zone,to_zone,destroyers,battleships,elapsed_days,travel_days FROM fleet_movements;"
        "DROP TABLE fleet_movements; ALTER TABLE old_routes RENAME TO fleet_movements; COMMIT; PRAGMA foreign_keys=ON;",
        NULL,NULL,NULL)==SQLITE_OK);
    assert(db_init_world(db,"sql/schema.sql","sql/seed_europe.sql")==0);
    assert(ship(raw,id).movement_id==move);
    sqlite3_stmt *fk=NULL;
    assert(sqlite3_prepare_v2(raw,"PRAGMA foreign_key_check;",-1,&fk,NULL)==SQLITE_OK);
    assert(sqlite3_step(fk)==SQLITE_DONE); sqlite3_finalize(fk);
    advance(db,2);
    assert(strcmp(ship(raw,id).sea_zone,"BALTIC")==0);
    db_close(db);
}

int main(void) {
    test_old_movement_migration();
    HoIDB *db=NULL;
    assert(db_open(&db,":memory:")==0);
    assert(db_init_world(db,"sql/schema.sql","sql/seed_europe.sql")==0);
    sqlite3 *raw=db_raw_handle(db); load(raw);
    assert(db_find_naval_port(raw,1,"NORTH_SEA")==15);
    assert(db_find_naval_port(raw,1,"BALTIC")==69);
    int north[8],nn=0,baltic[8],bn=0;
    for (int i=0;i<ship_count;i++) {
        if (strcmp(ships[i].sea_zone,"NORTH_SEA")==0) north[nn++]=ships[i].id;
        if (strcmp(ships[i].sea_zone,"BALTIC")==0) baltic[bn++]=ships[i].id;
    }
    assert(nn==5 && bn==5);
    int id=north[0],movement=0; char msg[256];
    char sql[160]; snprintf(sql,sizeof(sql),"UPDATE naval_ships SET hp=40 WHERE id=%d;",id);
    assert(sqlite3_exec(raw,sql,NULL,NULL,NULL)==SQLITE_OK);
    assert(engine_order_ships_to_port(db,1,&id,1,2,&movement,msg,sizeof(msg))!=0);
    assert(engine_order_ships_to_port(db,1,&id,1,15,&movement,msg,sizeof(msg))==0);
    assert(ship(raw,id).movement_id==movement && ship(raw,id).port_id==0);
    DbFleetMovement moves[8]; int count=0;
    assert(db_load_fleet_movements(raw,1,moves,8,&count)==0 && count==1);
    assert(moves[0].travel_days==1 && moves[0].destination_port_id==15);
    assert(strcmp(moves[0].from_zone,moves[0].to_zone)==0);
    advance(db,1);
    assert(ship(raw,id).port_id==15 && fabs(ship(raw,id).hp-50)<1e-9);
    DbFleet active[8]; int active_count=0;
    assert(db_load_active_fleets(raw,1,active,8,&active_count)==0);
    int at_sea=0;
    for (int i=0;i<active_count;i++) at_sea+=active[i].destroyers+active[i].battleships;
    assert(at_sea==9);
    assert(db_begin(db)==0);
    int dd_lost=0,bb_lost=0;
    assert(db_apply_naval_damage(raw,1,"NORTH_SEA",5,10,100,&dd_lost,&bb_lost)==0);
    assert(db_commit(db)==0);
    assert(dd_lost==0 && bb_lost==0 && fabs(ship(raw,id).hp-50)<1e-9);
    assert(db_save_to_file(db,"build/test_port_save.db")==0);
    db_close(db);
    assert(db_open(&db,"build/test_port_save.db")==0);
    assert(db_init_world(db,"sql/schema.sql","sql/seed_europe.sql")==0);
    raw=db_raw_handle(db);
    assert(ship(raw,id).port_id==15 && fabs(ship(raw,id).hp-50)<1e-9);
    assert(engine_order_ships_move(db,1,&id,1,"NORTH_SEA",&movement,msg,sizeof(msg))==0);
    assert(db_service_naval_ports(raw)==0 && fabs(ship(raw,id).hp-50)<1e-9);
    advance(db,1);
    assert(ship(raw,id).port_id==0 && fabs(ship(raw,id).hp-50)<1e-9);

    int force=0;
    assert(db_create_naval_task_force(raw,1,baltic,1,&force)==0);
    assert(engine_join_naval_task_force(db,1,force,&id,1,&movement,msg,sizeof(msg))==0 && movement>0);
    assert(ship(raw,id).pending_task_force_id==force && ship(raw,id).task_force_id==0);
    advance(db,2);
    assert(ship(raw,id).task_force_id==force && ship(raw,id).pending_task_force_id==0);
    assert(engine_join_naval_task_force(db,1,force,baltic+1,1,&movement,msg,sizeof(msg))==0 && movement==0);
    assert(ship(raw,baltic[1]).task_force_id==force);
    int group[]={baltic[0],baltic[1],id};
    assert(engine_order_ships_to_port(db,1,group,3,69,&movement,msg,sizeof(msg))==0);
    advance(db,1);
    assert(ship(raw,id).port_id==69 && ship(raw,id).task_force_id==force);
    int follower=north[1];
    assert(engine_join_naval_task_force(db,1,force,&follower,1,&movement,msg,sizeof(msg))==0 && movement>0);
    advance(db,3);
    assert(ship(raw,follower).port_id==69 && ship(raw,follower).task_force_id==force);
    int stranded=north[2];
    assert(engine_order_ships_to_port(db,1,&stranded,1,15,&movement,msg,sizeof(msg))==0);
    assert(sqlite3_exec(raw,"UPDATE provinces SET controller_id=4 WHERE id=15;",NULL,NULL,NULL)==SQLITE_OK);
    advance(db,1);
    assert(ship(raw,stranded).port_id==0 && ship(raw,stranded).movement_id==0);
    assert(sqlite3_exec(raw,"UPDATE provinces SET controller_id=1 WHERE id=15; DELETE FROM diplomacy; DELETE FROM ship_production;",NULL,NULL,NULL)==SQLITE_OK);
    load(raw); int before=ship_count;
    assert(db_add_ship_production(raw,1,"DESTROYER","BALTIC",1,1)==0);
    assert(engine_step_day(db)==0); load(raw); assert(ship_count==before+1);
    int newborn=0;
    for (int i=0;i<ship_count;i++) if (ships[i].port_id==69 && ships[i].task_force_id==0 && strcmp(ships[i].ship_type,"DESTROYER")==0) newborn=ships[i].id;
    assert(newborn>0 && ship(raw,newborn).hp==100);
    assert(engine_queue_ship(db,1,"DESTROYER","MED",1,msg,sizeof(msg))!=0);
    assert(db_add_ship_production(raw,1,"DESTROYER","MED",1,1)==0);
    assert(engine_step_day(db)==0);
    DbShipProduction production[8]; int orders=0;
    assert(db_load_ship_production(raw,1,production,8,&orders)==0 && orders==1 && production[0].progress==1);
    assert(sqlite3_exec(raw,"UPDATE provinces SET controller_id=1 WHERE id=10;",NULL,NULL,NULL)==SQLITE_OK);
    assert(engine_step_day(db)==0);
    assert(db_load_ship_production(raw,1,production,8,&orders)==0 && orders==0);
    load(raw); bool mediterranean_delivery=false;
    for (int i=0;i<ship_count;i++) if (ships[i].port_id==10) mediterranean_delivery=true;
    assert(mediterranean_delivery);
    db_close(db);
    puts("Ports passed: old-save migration, docking, repairs, departure, rendezvous, capture and ship delivery.");
    return 0;
}
