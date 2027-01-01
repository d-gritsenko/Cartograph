#include "engine/engine.h"
#include "ui/formation_strip.h"
#include "ui/navy_panel.h"
#include "ui/i18n.h"

#include <stdio.h>
#include <string.h>

static const Color bg = {26,30,37,248}, card = {31,36,44,250};
static const Color border = {72,83,98,255}, text = {225,231,237,255};
static const Color dim = {153,167,182,255}, accent = {229,192,123,255}, green = {132,210,140,255};

void navy_clear_selection(HudState *hud) {
    hud->selected_fleet_zone = MAP_SEA_NONE;
    hud->selected_fleet_movement_id = 0;
    hud->selected_fleet_port_id=0;
    hud->selected_ship_count = 0;
    hud->selected_task_force_id = 0;
    hud->naval_ship_scroll = 0;
    hud->admiral_popup = false;
    hud->naval_panel_opening = false;
}

static bool in_context(const HudState *hud, const WorldSnapshot *world, const DbNavalShip *ship) {
    if (ship->nation_id != world->player_nation.id) return false;
    if (hud->selected_fleet_movement_id > 0) return ship->movement_id == hud->selected_fleet_movement_id;
    const MapSeaRegion *region = map_sea_region(hud->selected_fleet_zone);
    return region && ship->movement_id == 0 && ship->port_id==hud->selected_fleet_port_id && strcmp(ship->sea_zone,region->code) == 0;
}

static bool ship_selected(const HudState *hud, int id) {
    for (int i=0;i<hud->selected_ship_count;i++) if (hud->selected_ship_ids[i]==id) return true;
    return false;
}

static void infer_force(HudState *hud,const WorldSnapshot *world);

void navy_select_fleet(HudState *hud, const WorldSnapshot *world, MapSeaZone zone, int movement_id, int force_id, int port_id) {
    navy_clear_selection(hud);
    hud->selected_fleet_zone = zone;
    hud->selected_fleet_movement_id = movement_id;
    hud->selected_fleet_port_id=port_id;
    hud->selected_task_force_id = force_id;
    hud->naval_force_count = world->task_force_count;
    hud->naval_panel_opening = true;
    hud->selected_unit_count = 0;
    hud->selected_naval_battle_id = 0;
    if (force_id > 0) {
        for (int i=0;i<world->naval_ship_count;i++) {
            const DbNavalShip *ship=&world->naval_ships[i];
            if (ship->nation_id != world->player_nation.id || ship->task_force_id != force_id) continue;
            hud->selected_fleet_movement_id = ship->movement_id;
            hud->selected_fleet_port_id=ship->port_id;
            const DbFleetMovement *move=map_player_fleet_movement(world,ship->movement_id);
            const char *code=move ? move->to_zone : ship->sea_zone;
            for (int z=0;z<MAP_SEA_COUNT;z++) {
                if (strcmp(map_sea_region((MapSeaZone)z)->code,code)==0) hud->selected_fleet_zone=(MapSeaZone)z;
            }
            break;
        }
    }
    hud->selected_sea_zone = hud->selected_fleet_zone;
    for (int i=0;i<world->naval_ship_count && hud->selected_ship_count<MAP_MAX_NAVAL_SHIPS;i++) {
        const DbNavalShip *ship=&world->naval_ships[i];
        if (in_context(hud,world,ship) && (force_id<=0 || ship->task_force_id==force_id)) {
            hud->selected_ship_ids[hud->selected_ship_count++]=ship->id;
        }
    }
    if (force_id<=0 && hud->selected_ship_count>0) infer_force(hud,world);
}


void navy_reconcile_selection(HudState *hud, const WorldSnapshot *world) {
    int kept=0;
    for (int i=0;i<hud->selected_ship_count;i++) {
        for (int j=0;j<world->naval_ship_count;j++) {
            const DbNavalShip *ship=&world->naval_ships[j];
            if (ship->id==hud->selected_ship_ids[i] && in_context(hud,world,ship)) {
                hud->selected_ship_ids[kept++]=ship->id; break;
            }
        }
    }
    hud->selected_ship_count=kept;
    if (kept>0) infer_force(hud,world);
    if (hud->selected_task_force_id>0) {
        bool found=false;
        for (int i=0;i<world->task_force_count;i++) if (world->task_forces[i].id==hud->selected_task_force_id) found=true;
        if (!found) { hud->selected_task_force_id=0; hud->admiral_popup=false; }
    }
}

bool navy_panel_visible(const HudState *hud) {
    return hud->selected_fleet_port_id>0 || hud->selected_fleet_zone!=MAP_SEA_NONE || hud->selected_fleet_movement_id>0 || hud->selected_task_force_id>0;
}

bool navy_view_active(const HudState *hud) {
    return hud->active_drawer==HUD_DRAWER_NAVY || (hud->active_drawer==HUD_DRAWER_NONE && navy_panel_visible(hud));
}

static Rectangle inspector(int screen_h) {
    float y=(float)ui_s(92), h=(float)ui_s(336);
    float available=(float)screen_h-y-ui_s(110);
    if (h>available) h=available;
    return (Rectangle){(float)ui_s(12),y,(float)ui_s(414),h};
}

static Rectangle strip(const HudState *hud, int sw, int sh) {
    int min_x=ui_s(12);
    if (hud->active_drawer!=HUD_DRAWER_NONE) min_x=ui_s(470);
    else if (navy_panel_visible(hud)) min_x=ui_s(438);
    return formation_strip_bounds(hud->naval_force_count,
        hud->selected_ship_count>0 || hud->active_drawer==HUD_DRAWER_NAVY,min_x,sw,sh);
}

static Rectangle admiral_popup(const HudState *hud,int sw,int sh) {
    Rectangle bar=strip(hud,sw,sh);
    float w=(float)ui_s(310),h=(float)ui_s(172);
    return (Rectangle){bar.x,bar.y-h-ui_s(6),w,h};
}

bool navy_panel_wants_mouse(const HudState *hud, Vector2 mouse, int sw, int sh) {
    if (!navy_view_active(hud)) return false;
    if (navy_panel_visible(hud) && hud->active_drawer==HUD_DRAWER_NONE && CheckCollisionPointRec(mouse,inspector(sh))) return true;
    if ((navy_panel_visible(hud) || hud->active_drawer==HUD_DRAWER_NAVY) &&
        CheckCollisionPointRec(mouse,strip(hud,sw,sh))) return true;
    return hud->admiral_popup && CheckCollisionPointRec(mouse,admiral_popup(hud,sw,sh));
}

static bool button(const HudState *hud,Rectangle r,const char *label,bool enabled) {
    bool hover=enabled && !hud->modal_active && !hud->naval_panel_opening && CheckCollisionPointRec(GetMousePosition(),r);
    DrawRectangleRec(r,hover ? (Color){48,61,72,255} : card);
    DrawRectangleLinesEx(r,1,hover ? accent : border);
    int tw=ui_measure_text(label,11);
    ui_draw_text(label,(int)(r.x+(r.width-tw)/2),(int)(r.y+(r.height-ui_s(11))/2),11,enabled ? text : dim);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static void status(HudState *hud,int rc,const char *ok) {
    snprintf(hud->status_msg,sizeof(hud->status_msg),"%s",rc==0 ? ok :
        i18n_t("Unavailable: select your stationary ships in one region",
               "Недоступно: выберите свои корабли в одной области"));
    hud->status_timer=3;
}

static bool create_force(HudState *hud,HoIDB *db,const WorldSnapshot *world) {
    int id=0;
    int rc=db_create_naval_task_force(db_raw_handle(db),world->player_nation.id,
        hud->selected_ship_ids,hud->selected_ship_count,&id);
    status(hud,rc,i18n_t("Task force created","Соединение создано"));
    if (rc==0) hud->selected_task_force_id=id;
    return rc==0;
}

static bool join_force(HudState *hud,HoIDB *db,const WorldSnapshot *world,int force_id) {
    int movement=0;
    int rc=engine_join_naval_task_force(db,world->player_nation.id,force_id,hud->selected_ship_ids,
                                      hud->selected_ship_count,&movement,hud->status_msg,sizeof(hud->status_msg));
    hud->status_timer=3;
    if (rc!=0) return false;
    if (movement>0) {
        hud->selected_fleet_movement_id=movement;
        hud->selected_fleet_port_id=0;
        hud->selected_task_force_id=0;
    } else hud->selected_task_force_id=force_id;
    return true;
}

static void infer_force(HudState *hud,const WorldSnapshot *world) {
    int common=-1;
    for (int i=0;i<world->naval_ship_count;i++) {
        const DbNavalShip *ship=&world->naval_ships[i];
        if (!ship_selected(hud,ship->id)) continue;
        if (common<0) common=ship->task_force_id;
        else if (common!=ship->task_force_id) { common=0; break; }
    }
    hud->selected_task_force_id=common>0 ? common : 0;
}

static const DbNavalTaskForce *find_force(const WorldSnapshot *world,int id) {
    for (int i=0;i<world->task_force_count;i++) if (world->task_forces[i].id==id) return &world->task_forces[i];
    return NULL;
}

bool navy_panel_draw(HudState *hud,HoIDB *db,const WorldSnapshot *world,int sw,int sh) {
    if (!navy_view_active(hud)) return false;
    bool dirty=false;
    Vector2 mouse=GetMousePosition();
    if (navy_panel_visible(hud) && hud->active_drawer==HUD_DRAWER_NONE) {
        Rectangle box=inspector(sh);
        DrawRectangleRec(box,bg); DrawRectangleLinesEx(box,1.5f,accent);
        int x=(int)box.x+ui_s(10), y=(int)box.y+ui_s(8), w=(int)box.width-ui_s(20);
        ui_draw_text(i18n_t("Selected fleet","Выбранный флот"),x,y,14,text); y+=ui_s(23);
        const MapSeaRegion *region=map_sea_region(hud->selected_fleet_zone);
        char line[160];
        snprintf(line,sizeof(line),"%s%s",region ? i18n_t(region->name_en,region->name_ru) : "",
            hud->selected_fleet_movement_id>0 ? i18n_t(" — underway"," — в пути") : "");
        if (hud->selected_fleet_port_id>0 && hud->selected_fleet_movement_id==0) {
            const DbProvince *port=world_find_province(world,hud->selected_fleet_port_id);
            snprintf(line,sizeof(line),i18n_t("Port: %s", "Порт: %s"),port ? i18n_province_name(port->name) : "?");
        }
        ui_draw_text(line,x,y,11,dim); y+=ui_s(18);
        int total=0;
        for (int i=0;i<world->naval_ship_count;i++) if (in_context(hud,world,&world->naval_ships[i])) total++;
        snprintf(line,sizeof(line),i18n_t("Selected: %d / %d ships","Выбрано: %d / %d кораблей"),hud->selected_ship_count,total);
        ui_draw_text(line,x,y,11,green); y+=ui_s(20);
        if (button(hud,(Rectangle){(float)x,(float)y,(float)ui_s(62),(float)ui_s(23)},i18n_t("All","Все"),total>0)) {
            navy_select_fleet(hud,world,hud->selected_fleet_zone,hud->selected_fleet_movement_id,0,hud->selected_fleet_port_id);
        }
        if (button(hud,(Rectangle){(float)(x+ui_s(67)),(float)y,(float)ui_s(68),(float)ui_s(23)},
            i18n_t("Clear","Снять"),hud->selected_ship_count>0)) { hud->selected_ship_count=0; hud->selected_task_force_id=0; }
        if (button(hud,(Rectangle){(float)(x+ui_s(140)),(float)y,(float)ui_s(54),(float)ui_s(23)},
            "+",hud->selected_ship_count>0 && hud->selected_fleet_movement_id==0)) {
            dirty|=create_force(hud,db,world);
        }
        y+=ui_s(29);
        if (hud->selected_task_force_id>0) {
            snprintf(line,sizeof(line),i18n_t("Force %d","Соединение %d"),hud->selected_task_force_id);
            ui_draw_text(line,x,y+ui_s(5),11,accent);
            if (button(hud,(Rectangle){(float)(x+ui_s(150)),(float)y,(float)ui_s(110),(float)ui_s(22)},
                i18n_t("Admiral","Адмирал"),true)) hud->admiral_popup=!hud->admiral_popup;
            if (button(hud,(Rectangle){(float)(x+ui_s(265)),(float)y,(float)ui_s(110),(float)ui_s(22)},
                i18n_t("Disband","Расформ."),true)) {
                int rc=db_disband_naval_task_force(db_raw_handle(db),world->player_nation.id,hud->selected_task_force_id);
                status(hud,rc,i18n_t("Formation disbanded","Соединение расформировано"));
                if (rc==0) { dirty=true; hud->selected_task_force_id=0; hud->admiral_popup=false; }
            }
            y+=ui_s(27);
        }
        int row_h=ui_s(22), visible=((int)(box.y+box.height)-ui_s(8)-y)/row_h;
        if (visible<1) visible=1;
        Rectangle list={(float)x,(float)y,(float)w,(float)(visible*row_h)};
        if (!hud->modal_active && !hud->admiral_popup && CheckCollisionPointRec(mouse,list))
            hud->naval_ship_scroll-=(int)GetMouseWheelMove();
        int max_scroll=total>visible ? total-visible : 0;
        if (hud->naval_ship_scroll<0) hud->naval_ship_scroll=0;
        if (hud->naval_ship_scroll>max_scroll) hud->naval_ship_scroll=max_scroll;
        int index=0,shown=0;
        BeginScissorMode(x,y,w,visible*row_h);
        for (int i=0;i<world->naval_ship_count && shown<visible;i++) {
            const DbNavalShip *ship=&world->naval_ships[i];
            if (!in_context(hud,world,ship)) continue;
            if (index++<hud->naval_ship_scroll) continue;
            Rectangle row={(float)x,(float)(y+shown*row_h),(float)w,(float)(row_h-ui_s(2))};
            bool selected=ship_selected(hud,ship->id);
            bool hover=!hud->modal_active && !hud->admiral_popup && !hud->naval_panel_opening && CheckCollisionPointRec(mouse,row);
            DrawRectangleRec(row,selected ? (Color){38,58,46,255} : hover ? (Color){41,50,62,255} : card);
            Rectangle check={row.x+ui_s(4),row.y+ui_s(4),(float)ui_s(11),(float)ui_s(11)};
            DrawRectangleLinesEx(check,1,selected ? green : dim);
            if (selected) ui_draw_text("+",(int)check.x,(int)check.y-ui_s(1),11,green);
            bool bb=strcmp(ship->ship_type,"BATTLESHIP")==0;
            snprintf(line,sizeof(line),i18n_t(bb ? "Battleship #%d" : "Destroyer #%d",bb ? "Линкор #%d" : "Эсминец #%d"),ship->id);
            ui_draw_text(line,x+ui_s(24),(int)row.y+ui_s(4),11,text);
            snprintf(line,sizeof(line),"%.0f%%",ship->hp);
            ui_draw_text(line,x+w-ui_s(112),(int)row.y+ui_s(4),11,ship->hp<100 ? accent : green);
            if (ship->task_force_id>0) {
                snprintf(line,sizeof(line),"#%d",ship->task_force_id);
                ui_draw_text(line,x+w-ui_s(64),(int)row.y+ui_s(4),11,accent);
            } else if (ship->pending_task_force_id>0) {
                snprintf(line,sizeof(line),"→#%d",ship->pending_task_force_id);
                ui_draw_text(line,x+w-ui_s(64),(int)row.y+ui_s(4),11,accent);
            }
            if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                if (selected) {
                    int kept=0;
                    for (int j=0;j<hud->selected_ship_count;j++) if (hud->selected_ship_ids[j]!=ship->id)
                        hud->selected_ship_ids[kept++]=hud->selected_ship_ids[j];
                    hud->selected_ship_count=kept;
                } else if (hud->selected_ship_count<MAP_MAX_NAVAL_SHIPS) hud->selected_ship_ids[hud->selected_ship_count++]=ship->id;
                infer_force(hud,world);
            }
            shown++;
        }
        EndScissorMode();
    }

    hud->naval_force_count=world->task_force_count;
    Rectangle bar=strip(hud,sw,sh);
    if (bar.width<=0 || bar.height<=0) { hud->naval_panel_opening=false; return dirty; }
    DrawRectangleRec(bar,(Color){20,24,30,236}); DrawRectangleLinesEx(bar,1,border);
    int pad=ui_s(6),gap=ui_s(6),plus_w=ui_s(54),chip_w=ui_s(182),step=chip_w+gap;
    int chip_h=(int)bar.height-2*pad+ui_s(2);
    int chip_y=(int)(bar.y+(bar.height-chip_h)*0.5f);
    int available=(int)bar.width-2*pad-plus_w-(world->task_force_count>0 ? gap : 0);
    int visible=(available+gap)/step;
    if (visible<1 && world->task_force_count>0 && available>=ui_s(100)) visible=1;
    if (!hud->modal_active && !hud->admiral_popup && CheckCollisionPointRec(mouse,bar))
        hud->naval_force_scroll-=(int)GetMouseWheelMove();
    int max_scroll=world->task_force_count>visible ? world->task_force_count-visible : 0;
    if (hud->naval_force_scroll<0) hud->naval_force_scroll=0;
    if (hud->naval_force_scroll>max_scroll) hud->naval_force_scroll=max_scroll;
    for (int i=hud->naval_force_scroll,j=0;i<world->task_force_count && j<visible;i++,j++) {
        const DbNavalTaskForce *force=&world->task_forces[i];
        float width=(float)chip_w;
        if (width>available-j*step) width=(float)(available-j*step);
        if (width<ui_s(100)) break;
        Rectangle r={bar.x+pad+j*step,(float)chip_y,width,(float)chip_h};
        bool selected=force->id==hud->selected_task_force_id;
        bool popup_here=selected && hud->admiral_popup;
        bool hover=!hud->modal_active && !hud->naval_panel_opening && !hud->admiral_popup && CheckCollisionPointRec(mouse,r);
        DrawRectangleRec(r,selected ? (Color){38,56,44,242} : hover ? (Color){44,52,62,255} : card);
        DrawRectangleLinesEx(r,selected || popup_here ? 1.5f : 1,selected ? green : border);
        const Color colors[]={{113,165,190,255},{168,151,108,255},{129,176,138,255},{174,135,166,255}};
        DrawRectangleRec((Rectangle){r.x,r.y,(float)ui_s(5),r.height},colors[force->id%4]);
        bool show_add=hud->selected_ship_count>0 && hud->selected_fleet_movement_id==0;
        int reserve=show_add ? ui_s(36) : ui_s(5);
        Rectangle add={r.x+r.width-ui_s(33),r.y+ui_s(3),(float)ui_s(30),r.height-ui_s(6)};
        if (show_add && button(hud,add,"+",!hud->admiral_popup)) {
            dirty|=join_force(hud,db,world,force->id);
        }
        char label[96],number[16];
        snprintf(label,sizeof(label),i18n_t("Force %d","Соед. %d"),force->id);
        ui_draw_text(label,(int)r.x+ui_s(9),(int)r.y+ui_s(4),10,selected ? green : text);
        snprintf(number,sizeof(number),"%d",force->ship_count);
        ui_draw_text(number,(int)(r.x+r.width-reserve-ui_measure_text(number,10)),(int)r.y+ui_s(4),10,accent);
        const DbNavalAdmiral *admiral=NULL;
        for (int a=0;a<world->admiral_count;a++) if (world->admirals[a].id==force->admiral_id) admiral=&world->admirals[a];
        if (admiral) snprintf(label,sizeof(label),i18n_t("Admiral %d","Адмирал %d"),admiral->slot);
        else snprintf(label,sizeof(label),"%s",i18n_t("ADM","АДМ"));
        Rectangle adm={r.x+ui_s(8),r.y+ui_s(20),r.width-ui_s(12)-reserve,(float)ui_s(20)};
        if (button(hud,adm,label,true)) {
            bool close=popup_here;
            navy_select_fleet(hud,world,MAP_SEA_NONE,0,force->id,0);
            hud->active_drawer=HUD_DRAWER_NONE;
            hud->admiral_popup=!close;
        }
        if (hover && show_add && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) dirty|=join_force(hud,db,world,force->id);
        if (hover && !CheckCollisionPointRec(mouse,adm) && (!show_add || !CheckCollisionPointRec(mouse,add)) &&
            IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            navy_select_fleet(hud,world,MAP_SEA_NONE,0,force->id,0); hud->active_drawer=HUD_DRAWER_NONE;
        }
    }
    Rectangle plus={bar.x+bar.width-pad-plus_w,(float)chip_y,(float)plus_w,(float)chip_h};
    bool enabled=hud->selected_ship_count>0 && hud->selected_fleet_movement_id==0 && !hud->admiral_popup;
    bool plus_hover=enabled && !hud->modal_active && !hud->naval_panel_opening && CheckCollisionPointRec(mouse,plus);
    DrawRectangleRec(plus,plus_hover ? (Color){54,92,62,255} : (Color){36,42,51,255});
    DrawRectangleLinesEx(plus,plus_hover ? 1.5f : 1,plus_hover ? accent : green);
    int plus_text=ui_measure_text("+",24);
    ui_draw_text("+",(int)(plus.x+(plus.width-plus_text)*0.5f),(int)(plus.y+(plus.height-ui_s(24))*0.5f),24,
        plus_hover ? accent : enabled ? green : dim);
    if (plus_hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) dirty|=create_force(hud,db,world);

    if (hud->admiral_popup && hud->selected_task_force_id>0) {
        Rectangle popup=admiral_popup(hud,sw,sh);
        DrawRectangleRec(popup,bg); DrawRectangleLinesEx(popup,1.5f,accent);
        int x=(int)popup.x+ui_s(8),y=(int)popup.y+ui_s(8),w=(int)popup.width-ui_s(16);
        ui_draw_text(i18n_t("Admiral — select a commander","Адмирал — выбрать командующего"),x,y,11,accent); y+=ui_s(22);
        if (button(hud,(Rectangle){(float)x,(float)y,(float)w,(float)ui_s(24)},i18n_t("No admiral","Без адмирала"),true)) {
            int rc=db_assign_naval_admiral(db_raw_handle(db),world->player_nation.id,hud->selected_task_force_id,0);
            status(hud,rc,i18n_t("Admiral removed","Адмирал снят"));
            if (rc==0) { dirty=true; hud->admiral_popup=false; }
        }
        y+=ui_s(28);
        const DbNavalTaskForce *selected=find_force(world,hud->selected_task_force_id);
        for (int i=0;i<world->admiral_count;i++) {
            const DbNavalAdmiral *a=&world->admirals[i];
            bool busy=false;
            for (int f=0;f<world->task_force_count;f++) if (world->task_forces[f].id!=hud->selected_task_force_id && world->task_forces[f].admiral_id==a->id) busy=true;
            char label[128];
            snprintf(label,sizeof(label),i18n_t("Admiral %d | skill %d%s%s","Адмирал %d | навык %d%s%s"),a->slot,a->skill,
                busy ? i18n_t(" — assigned"," — занят") : "",selected && selected->admiral_id==a->id ? " *" : "");
            if (button(hud,(Rectangle){(float)x,(float)y,(float)w,(float)ui_s(24)},label,!busy)) {
                int rc=db_assign_naval_admiral(db_raw_handle(db),world->player_nation.id,hud->selected_task_force_id,a->id);
                status(hud,rc,i18n_t("Admiral assigned","Адмирал назначен"));
                if (rc==0) { dirty=true; hud->admiral_popup=false; }
            }
            y+=ui_s(28);
        }
    }
    hud->naval_panel_opening=false;
    return dirty;
}
