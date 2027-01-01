#include "db/db.h"
#include "engine/engine.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static DbNavalShip ships[1024];

static int load_ships(sqlite3 *db) {
    int count=0;
    assert(db_load_naval_ships(db,1,ships,1024,&count)==0);
    return count;
}

static const DbNavalShip *find_ship(int count,int id) {
    for (int i=0;i<count;i++) if (ships[i].id==id) return &ships[i];
    return NULL;
}

static void advance(HoIDB *db,int days) {
    for (int i=0;i<days;i++) {
        assert(db_begin(db)==0);
        assert(db_step_fleet_movements(db_raw_handle(db))==0);
        assert(db_commit(db)==0);
    }
}

int main(void) {
    HoIDB *db=NULL;
    assert(db_open(&db,":memory:")==0);
    assert(db_init_world(db,"sql/schema.sql","sql/seed_europe.sql")==0);
    sqlite3 *raw=db_raw_handle(db);
    int count=load_ships(raw), north[16], north_count=0, baltic_id=0;
    assert(count==10);
    int original_ids[1024];
    for (int i=0;i<count;i++) {
        original_ids[i]=ships[i].id;
        if (strcmp(ships[i].sea_zone,"NORTH_SEA")==0) north[north_count++]=ships[i].id;
        else baltic_id=ships[i].id;
    }
    assert(north_count==5 && baltic_id>0);
    assert(db_init_world(db,"sql/schema.sql","sql/seed_europe.sql")==0);
    assert(load_ships(raw)==count);
    for (int i=0;i<count;i++) assert(ships[i].id==original_ids[i]);

    int force1=0,force2=0;
    assert(db_create_naval_task_force(raw,1,north,2,&force1)==0 && force1>0);
    assert(db_create_naval_task_force(raw,1,north+2,3,&force2)==0);
    int duplicates[]={north[0],north[0]}, mixed[]={north[0],baltic_id}, rejected=0;
    assert(db_create_naval_task_force(raw,1,duplicates,2,&rejected)!=0 && rejected==0);
    assert(db_create_naval_task_force(raw,1,mixed,2,&rejected)!=0);
    DbNavalShip foreign[128]; int foreign_count=0;
    assert(db_load_naval_ships(raw,4,foreign,128,&foreign_count)==0 && foreign_count>0);
    int enemy_id=foreign[0].id;
    assert(db_create_naval_task_force(raw,1,&enemy_id,1,&rejected)!=0);
    assert(db_assign_naval_task_force(raw,4,force1,&enemy_id,1)!=0);
    assert(db_assign_naval_task_force(raw,1,force1,&baltic_id,1)!=0);

    DbNavalAdmiral admirals[8],enemy_admirals[8]; int admiral_count=0,enemy_admiral_count=0;
    assert(db_load_naval_admirals(raw,1,admirals,8,&admiral_count)==0 && admiral_count==3);
    assert(db_load_naval_admirals(raw,4,enemy_admirals,8,&enemy_admiral_count)==0 && enemy_admiral_count==3);
    assert(db_assign_naval_admiral(raw,1,force1,enemy_admirals[0].id)!=0);
    assert(db_assign_naval_admiral(raw,1,force1,admirals[2].id)==0);
    assert(db_assign_naval_admiral(raw,1,force2,admirals[2].id)!=0);
    assert(db_assign_naval_admiral(raw,1,force2,admirals[0].id)==0);
    double weighted=0,total=0;
    count=load_ships(raw);
    for (int i=0;i<count;i++) if (strcmp(ships[i].sea_zone,"NORTH_SEA")==0) {
        double weight=strcmp(ships[i].ship_type,"BATTLESHIP")==0 ? 70 : 10;
        total+=weight; weighted+=weight*(ships[i].task_force_id==force1 ? 3 : 1);
    }
    assert(fabs(db_naval_command_bonus(raw,1,"NORTH_SEA")-0.02*weighted/total)<1e-9);
    assert(db_naval_command_bonus(raw,4,"NORTH_SEA")==0);

    char msg[256]; int movement=0;
    assert(sqlite3_exec(raw,"CREATE TRIGGER reject_selected_departure BEFORE UPDATE ON nation_fleets "
        "WHEN NEW.nation_id=1 AND NEW.sea_zone='NORTH_SEA' "
        "BEGIN SELECT RAISE(ABORT,'test selected departure failure'); END;",NULL,NULL,NULL)==SQLITE_OK);
    assert(engine_order_ships_move(db,1,north,2,"BALTIC",&movement,msg,sizeof(msg))!=0 && movement==0);
    count=load_ships(raw);
    assert(find_ship(count,north[0])->movement_id==0 && find_ship(count,north[0])->task_force_id==force1);
    DbFleetMovement pending[8]; int pending_count=0;
    assert(db_load_fleet_movements(raw,1,pending,8,&pending_count)==0 && pending_count==0);
    assert(sqlite3_exec(raw,"DROP TRIGGER reject_selected_departure;",NULL,NULL,NULL)==SQLITE_OK);
    assert(engine_order_ships_move(db,1,north,2,"BALTIC",&movement,msg,sizeof(msg))==0 && movement>0);
    count=load_ships(raw);
    for (int i=0;i<2;i++) {
        const DbNavalShip *ship=find_ship(count,north[i]);
        assert(ship && ship->task_force_id==force1 && ship->movement_id==movement);
    }
    assert(db_naval_command_bonus(raw,1,"BALTIC")==0);
    assert(fabs(db_naval_command_bonus(raw,1,"NORTH_SEA")-0.02)<1e-9);
    assert(engine_order_ships_move(db,1,north,1,"MED",&rejected,msg,sizeof(msg))!=0);
    assert(engine_order_ships_move(db,1,&enemy_id,1,"MED",&rejected,msg,sizeof(msg))!=0);
    advance(db,2);
    count=load_ships(raw);
    for (int i=0;i<2;i++) {
        const DbNavalShip *ship=find_ship(count,north[i]);
        assert(ship && ship->task_force_id==force1 && ship->movement_id==0 && strcmp(ship->sea_zone,"BALTIC")==0);
    }
    assert(db_naval_command_bonus(raw,1,"BALTIC")>0);
    // Moving part of a formation detaches only that part; IDs and the remaining formation survive.
    assert(engine_order_ships_move(db,1,north,1,"CHANNEL",&movement,msg,sizeof(msg))==0);
    count=load_ships(raw);
    assert(find_ship(count,north[0])->task_force_id==0);
    assert(find_ship(count,north[1])->task_force_id==force1);
    advance(db,1);
    assert(db_save_to_file(db,"build/test_task_forces.db")==0);
    db_close(db);
    assert(db_open(&db,"build/test_task_forces.db")==0);
    assert(db_init_world(db,"sql/schema.sql","sql/seed_europe.sql")==0);
    raw=db_raw_handle(db);
    count=load_ships(raw);
    assert(find_ship(count,north[0])->movement_id==movement);
    assert(find_ship(count,north[1])->task_force_id==force1);
    DbNavalTaskForce forces[8]; int force_count=0;
    assert(db_load_naval_task_forces(raw,1,forces,8,&force_count)==0 && force_count==2);
    assert(forces[0].id==force1 && forces[0].admiral_id==admirals[2].id);
    advance(db,3);
    count=load_ships(raw);
    assert(strcmp(find_ship(count,north[0])->sea_zone,"CHANNEL")==0);
    assert(db_set_fleet_counts(raw,1,"CHANNEL",0,0)==0);
    assert(db_sync_naval_ships(raw)==0);
    count=load_ships(raw);
    assert(!find_ship(count,north[0]) && find_ship(count,north[1])->task_force_id==force1);
    assert(db_disband_naval_task_force(raw,4,force1)!=0);
    assert(db_disband_naval_task_force(raw,1,force1)==0);
    count=load_ships(raw);
    assert(find_ship(count,north[1])->task_force_id==0);
    assert(db_assign_naval_admiral(raw,1,force2,admirals[2].id)==0);
    assert(db_assign_naval_admiral(raw,1,force2,0)==0);
    assert(db_naval_command_bonus(raw,1,"NORTH_SEA")==0);
    int survivors=load_ships(raw), max_id=0;
    for (int i=0;i<survivors;i++) if (ships[i].id>max_id) max_id=ships[i].id;
    assert(db_upsert_fleet(raw,1,"NORTH_SEA",1,0)==0);
    assert(db_sync_naval_ships(raw)==0);
    assert(load_ships(raw)==survivors+1);
    bool new_ship=false;
    for (int i=0;i<survivors+1;i++) if (ships[i].id>max_id) new_ship=true;
    assert(new_ship);
    db_close(db);
    puts("Navy passed: stable ship IDs, selected orders, formations, admirals, ownership, casualties and save/load.");
    return 0;
}
