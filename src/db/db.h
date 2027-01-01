#ifndef HOI_DB_H
#define HOI_DB_H

#include <stdbool.h>
#include <stddef.h>
#include <sqlite3.h>

typedef struct HoIDB HoIDB;

typedef struct {
    int id;
    char tag[8];
    char name[64];
    char color_hex[16];
    char ideology[24];
    double political_power;
    int manpower;
    int initial_manpower;
    double stability;
    double morale;
    double resolve_base;
    double recent_casualties;
    int food_deficit_days;
    int rally_bonus_applied;
    int capital_province_id;
    int is_player;
    char leader_name[64];
    char leader_title[48];
    int puppet_master_id;
    int is_capitulated;
    char conscription_law[24];
    char economy_law[24];
} DbNation;

typedef struct {
    int nation_id;
    char tag[8];
    char name[64];
    int provinces_controlled;
    int factories_civ;
    int factories_mil;
    int dockyards;
    int has_port;
    int is_coastal;
    int airfield_level;
    int infrastructure;
    int has_supply_hub;
    int steel;
    int oil;
    int rubber;
    int assigned_mil_factories;
    int raw_materials;
    int fuel;
    int food;
    int food_demand;
    int budget_income;
    int army_upkeep;
    double budget_treasury;
    double food_stock;
} DbNationEconomy;

typedef struct {
    int id;
    char code[24];
    double level;
} DbEscalationRegion;

typedef struct {
    int nation_id;
    char tag[8];
    char name[64];
    char color_hex[16];
    double threat_level;
    double threat_delta;
} DbNationThreat;

typedef struct {
    int nation_id;
    char tag[8];
    char name[64];
    char color_hex[16];
    int divisions;
    int factories_civ;
    int factories_mil;
    int total_factories;
    int manpower_lost;
    int divisions_lost;
    int inf_kit_lost;
    int trucks_lost;
    int tanks_lost;
    double war_score;
} DbWarParticipant;

typedef struct {
    int nation_id;
    double inf_kit;
    double trucks;
    double tanks;
    double fighters;
    double cas;
    double strat;
} DbEquipmentStock;

typedef struct {
    int id;
    int nation_id;
    char equip_type[16];
    int factories_assigned;
    double daily_output;
} DbEquipProduction;

typedef struct {
    int id;
    int nation_id;
    int template_id;
    char template_name[48];
    int deploy_province_id;
    int alloc_inf_kit;
    int alloc_truck;
    int alloc_tank;
    int req_inf_kit;
    int req_truck;
    int req_tank;
    double training_progress;
    int created_day;
} DbTrainingItem;

typedef struct {
    int province_id;
    int hops;
    int path_rail;
    double capacity;
    double demand;
    double ratio;
} DbProvinceSupply;

typedef struct {
    int id;
    int nation_id;
    int province_id;
    int target_province_id;
    char province_name[64];
    char target_name[64];
    char building_type[8];
    double progress;
    double cost;
    int assigned_civ;
    int province_infra;
} DbConstructionItem;

typedef struct {
    int id;
    char name[64];
    int owner_id;
    int controller_id;
    char terrain[16];
    int factories_civ;
    int factories_mil;
    int dockyards;
    int has_port;
    int is_coastal;
    int airfield_level;
    int infrastructure;
    int has_supply_hub;
    int steel;
    int oil;
    int rubber;
    double center_x;
    double center_y;
    char polygon_json[2048];
} DbProvince;

typedef struct {
    int id;
    int nation_id;
    int template_id;
    char template_name[48];
    int province_id;
    int target_province_id;
    double move_progress;
    double org;
    double max_org;
    double hp;
    double max_hp;
    double equip_ratio;
    double attack;
    double defense;
    double soft_attack;
    double soft_defense;
    double hard_attack;
    double hard_defense;
    int req_inf_kit;
    int req_truck;
    int req_tank;
    double speed;
    int is_encircled;
    int army_id;
} DbUnit;

typedef struct {
    int id;
    int nation_id;
    char name[64];
    double attack_bonus;
    double defense_bonus;
    double speed_bonus;
    double supply_bonus;
} DbCommander;

typedef struct {
    int id;
    int nation_id;
    int commander_id;
    char commander_name[64];
    char name[64];
    char color_hex[16];
    double attack_bonus;
    double defense_bonus;
    double speed_bonus;
    double supply_bonus;
    int unit_count;
} DbArmy;

typedef struct {
    int nation_id;
    char nation_tag[8];
    int province_id;
    char province_name[64];
    int enemy_nation_id;
    char enemy_tag[8];
    int enemy_province_id;
    char enemy_province_name[64];
    int has_river;
    int friendly_units;
    int enemy_units;
} DbFrontlineEdge;

typedef struct {
    int id;
    int game_day;
    char event_type[24];
    char description[256];
} DbEvent;

typedef struct {
    int province_a_id;
    int province_b_id;
    int has_river;
    int rail_level;
} DbNeighbor;

typedef struct {
    int nation_a_id;
    int nation_b_id;
    char tag_a[8];
    char tag_b[8];
    char relation_type[16];
    int opinion;
    int war_start_day;
    double war_score_a;
    double war_score_b;
} DbDiplomacy;

typedef struct {
    int id;
    char name[48];
    double attack;
    double defense;
    double max_org;
    double supply_use;
    double prod_cost;
    double soft_attack;
    double soft_defense;
    double hard_attack;
    double hard_defense;
    double max_hp;
    int req_inf_kit;
    int req_truck;
    int req_tank;
    int req_manpower;
    double speed;
} DbUnitTemplate;

typedef struct {
    int id;
    int nation_id;
    int template_id;
    char template_name[48];
    double prod_cost;
    int factories_assigned;
    double progress;
} DbProductionLine;

int db_open(HoIDB **out_db, const char *db_path);
void db_close(HoIDB *db);
sqlite3 *db_raw_handle(HoIDB *db);
const char *db_last_error(const HoIDB *db);

int db_exec_file(HoIDB *db, const char *sql_path);
int db_init_world(HoIDB *db, const char *schema_path, const char *seed_path);

int db_begin(HoIDB *db);
int db_commit(HoIDB *db);
int db_rollback(HoIDB *db);

int db_get_game_day(HoIDB *db, int *out_day);
int db_get_game_date(HoIDB *db, int *out_day, char *out_date, size_t date_sz);
int db_set_game_day(HoIDB *db, int day);

int db_update_supply(HoIDB *db, int *out_encircled_count);
int db_get_supplied_provinces(HoIDB *db, int nation_id, int *out_ids, int max_ids, int *out_count);
int db_compute_nation_supply(HoIDB *db, int nation_id, DbProvinceSupply *out_arr, int max_count, int *out_count);

int db_set_province_controller(HoIDB *db, int province_id, int new_controller_id);
int db_get_nation_by_tag(HoIDB *db, const char *tag, DbNation *out_nation);
int db_get_player_nation(HoIDB *db, DbNation *out_nation);
int db_set_player_nation(HoIDB *db, int nation_id);
int db_checkpoint(HoIDB *db);
int db_save_to_file(HoIDB *db, const char *file_path);
int db_load_from_file(HoIDB *db, const char *file_path);
int db_get_nation_economy(HoIDB *db, int nation_id, DbNationEconomy *out_econ);

int db_set_nation_conscription_law(sqlite3 *db, int nation_id, const char *law_code);
int db_set_nation_economy_law(sqlite3 *db, int nation_id, const char *law_code);
int db_load_nations(HoIDB *db, DbNation *out_arr, int max_count, int *out_count);
int db_load_provinces(HoIDB *db, DbProvince *out_arr, int max_count, int *out_count);
int db_load_neighbors(HoIDB *db, DbNeighbor *out_arr, int max_count, int *out_count);
int db_load_units(HoIDB *db, DbUnit *out_arr, int max_count, int *out_count);
int db_load_frontline(HoIDB *db, int nation_id, DbFrontlineEdge *out_arr, int max_count, int *out_count);
int db_load_diplomacy(HoIDB *db, int nation_id, DbDiplomacy *out_arr, int max_count, int *out_count);
int db_load_production_lines(HoIDB *db, int nation_id, DbProductionLine *out_arr, int max_count, int *out_count);
int db_load_unit_templates(HoIDB *db, DbUnitTemplate *out_arr, int max_count, int *out_count);
int db_load_unit_templates_for_nation(HoIDB *db, int nation_id, DbUnitTemplate *out_arr, int max_count, int *out_count);
int db_load_events(HoIDB *db, DbEvent *out_arr, int max_count, int *out_count);

int db_get_diplomacy_relation(HoIDB *db, int nation_a, int nation_b, char *out_rel, size_t rel_sz);
int db_are_neighbors(HoIDB *db, int prov_a, int prov_b, int *out_has_river);

typedef struct {
    char nation_tag[8];
    char nation_name[64];
    char color_hex[16];
    char game_date[32];
    int game_day;
    int provinces_controlled;
} DbSaveInfo;

int db_peek_save_info(const char *db_path, DbSaveInfo *out_info);

int db_province_region_id(int province_id);
int db_province_food_yield(const char *terrain);
int db_province_budget_yield(int factories_civ, const char *terrain);

int db_load_escalation_regions(HoIDB *db, DbEscalationRegion *out_arr, int max_count, int *out_count);
int db_load_nation_threats(HoIDB *db, DbNationThreat *out_arr, int max_count, int *out_count);
int db_get_global_escalation(HoIDB *db, double *out_level);

int db_add_casualties(HoIDB *db, int nation_id, int manpower_lost, int divisions_lost);
int db_add_equipment_casualties(HoIDB *db, int nation_id, int inf_kit_lost, int trucks_lost, int tanks_lost);
int db_load_war_summary(HoIDB *db,
                        int nation_id,
                        DbWarParticipant *out_side_a,
                        int max_a,
                        int *out_count_a,
                        DbWarParticipant *out_side_b,
                        int max_b,
                        int *out_count_b,
                        bool *out_at_war);

double db_equip_output_per_factory(const char *equip_type);
int db_get_equipment_stock(HoIDB *db, int nation_id, DbEquipmentStock *out_stock);
int db_load_equip_production(HoIDB *db, int nation_id, DbEquipProduction *out_arr, int max_count, int *out_count);
int db_load_training_queue(HoIDB *db, int nation_id, DbTrainingItem *out_arr, int max_count, int *out_count);
int db_load_construction_queue(HoIDB *db, int nation_id, DbConstructionItem *out_arr, int max_count, int *out_count);
int db_update_unit_template(HoIDB *db, const DbUnitTemplate *tpl);
int db_assign_ai_equipment_factory(sqlite3 *db, int nation_id, const char *eq_type, int factories_delta);
typedef struct {
    int nation_id;
    char tech_code[32];
    int level;
    double progress;
} DbNationTech;

int db_get_nation_tech_level(sqlite3 *db, int nation_id, const char *tech_code);
int db_get_nation_tech_entry(sqlite3 *db, int nation_id, const char *tech_code, int *out_level, double *out_progress);
int db_load_nation_techs(sqlite3 *db, int nation_id, DbNationTech *out, int max_count, int *out_count);
int db_set_nation_tech(sqlite3 *db, int nation_id, const char *tech_code, int level, double progress);

int db_load_commanders(sqlite3 *db, int nation_id, DbCommander *out, int max_count, int *out_count);
int db_load_armies(sqlite3 *db, int nation_id, DbArmy *out, int max_count, int *out_count);
int db_create_army(sqlite3 *db, int nation_id, const char *name, const char *color_hex, int *out_army_id);
int db_delete_army(sqlite3 *db, int nation_id, int army_id);
int db_assign_army_commander(sqlite3 *db, int nation_id, int army_id, int commander_id);
int db_assign_units_to_army(sqlite3 *db, int nation_id, const int *unit_ids, int unit_count, int army_id);

typedef struct {
    int unit_id;
    int step_order;
    int province_id;
} DbUnitWaypoint;

int db_clear_unit_waypoints(sqlite3 *db, int unit_id);
int db_push_unit_waypoint(sqlite3 *db, int unit_id, int province_id);
int db_pop_unit_waypoint(sqlite3 *db, int unit_id, int *out_province_id);
int db_load_unit_waypoints(sqlite3 *db, int unit_id, int *out_province_ids, int max_count, int *out_count);
int db_load_all_waypoints(sqlite3 *db, DbUnitWaypoint *out, int max_count, int *out_count);

typedef struct {
    int id;
    int buyer_id;
    int seller_id;
    char resource_type[16];
    int amount;
    double price_per_unit;
} DbTradeContract;

typedef struct {
    int issuer_id;
    int target_id;
} DbTradeEmbargo;

int db_load_trade_contracts(sqlite3 *db, DbTradeContract *out, int max_count, int *out_count);
int db_upsert_trade_contract(sqlite3 *db, int buyer_id, int seller_id, const char *resource_type, int amount, double price_per_unit);
int db_delete_trade_contract(sqlite3 *db, int buyer_id, int seller_id, const char *resource_type);
int db_delete_trade_between(sqlite3 *db, int nation_a, int nation_b);
int db_is_embargoed(sqlite3 *db, int nation_a, int nation_b);
int db_set_embargo(sqlite3 *db, int issuer_id, int target_id, int active);
int db_load_embargoes(sqlite3 *db, DbTradeEmbargo *out, int max_count, int *out_count);

int db_get_nation_decision_active(sqlite3 *db, int nation_id, const char *code);
int db_get_nation_decision_days_left(sqlite3 *db, int nation_id, const char *code);
int db_set_nation_decision(sqlite3 *db, int nation_id, const char *code, int active);
int db_set_nation_decision_days(sqlite3 *db, int nation_id, const char *code, int active, int days_left);
int db_get_nation_trade_surplus(sqlite3 *db, int nation_id, const char *resource_type, int *out_surplus);

typedef struct {
    int army_id;
    int nation_id;
    int target_nation_id;
    int autoplan;
} DbArmyFrontline;

int db_load_army_frontlines(sqlite3 *db, int nation_id, DbArmyFrontline *out, int max_count, int *out_count);
int db_upsert_army_frontline(sqlite3 *db, int nation_id, int army_id, int target_nation_id, int autoplan);
int db_delete_army_frontline(sqlite3 *db, int army_id);

typedef struct {
    int id;
    int victor_id;
    int loser_id;
    double war_score_left;
    int round;
    int active;
} DbPeaceConference;

typedef struct {
    int payer_id;
    int receiver_id;
    double daily_amount;
    int days_left;
} DbWarReparation;

int db_load_peace_conferences(sqlite3 *db, int victor_id, DbPeaceConference *out, int max_count, int *out_count);
int db_upsert_peace_conference(sqlite3 *db, int victor_id, int loser_id, double war_score);
int db_spend_peace_conference_score(sqlite3 *db, int conf_id, double cost, int close_if_done);
int db_close_peace_conference(sqlite3 *db, int conf_id);
int db_set_peace_conference_round(sqlite3 *db, int conf_id, int round);
int db_set_nation_puppet(sqlite3 *db, int nation_id, int master_id);
int db_set_nation_ideology(sqlite3 *db, int nation_id, const char *ideology);
int db_set_nation_capitulated(sqlite3 *db, int nation_id, int is_cap);
int db_add_war_reparations(sqlite3 *db, int payer_id, int receiver_id, double daily_amount, int days_left);
int db_load_war_reparations(sqlite3 *db, DbWarReparation *out, int max_count, int *out_count);
int db_delete_war_reparation(sqlite3 *db, int payer_id, int receiver_id);
int db_decrement_war_reparation(sqlite3 *db, int payer_id, int receiver_id, int days_left);
int db_load_diplomacy_war_entry(sqlite3 *db, int a_id, int b_id, int *out_start_day, double *out_score_a, double *out_score_b);
int db_add_war_score(sqlite3 *db, int attacker_id, int defender_id, double delta);
int db_set_war_start_day(sqlite3 *db, int nation_a, int nation_b, int start_day);

typedef struct {
    int nation_id;
    char sea_zone[16];
    int destroyers;
    int battleships;
} DbFleet;

typedef struct {
    int id, nation_id;
    char from_zone[16], to_zone[16];
    int destroyers, battleships;
    int elapsed_days, travel_days;
    int from_port_id, destination_port_id;
    double from_port_x, from_port_y, destination_port_x, destination_port_y;
} DbFleetMovement;

int db_add_fleet_movement(sqlite3 *db, const DbFleetMovement *movement, int *out_id);
int db_load_fleet_movements(sqlite3 *db, int nation_id, DbFleetMovement *out, int max_count, int *out_count);
// Runs within the simulation day's transaction, including arrivals and fleet merging.
int db_step_fleet_movements(sqlite3 *db);

typedef struct {
    int id, nation_id, movement_id, task_force_id, pending_task_force_id, port_id;
    double hp;
    char ship_type[16], sea_zone[16];
} DbNavalShip;

typedef struct {
    int id, nation_id, admiral_id, ship_count;
} DbNavalTaskForce;

typedef struct { int id, nation_id, slot, skill; } DbNavalAdmiral;
typedef struct { int province_id, nation_id; char sea_zone[16]; double x,y; } DbNavalPort;

int db_sync_naval_ships(sqlite3 *db);
int db_load_naval_ships(sqlite3 *db, int nation_id, DbNavalShip *out, int capacity, int *out_count);
int db_load_naval_task_forces(sqlite3 *db, int nation_id, DbNavalTaskForce *out, int capacity, int *out_count);
int db_load_naval_admirals(sqlite3 *db, int nation_id, DbNavalAdmiral *out, int capacity, int *out_count);
int db_validate_naval_selection(sqlite3 *db, int nation_id, const int *ids, int count,
                                char zone[16], int *out_port_id, int *out_dd, int *out_bb);
int db_attach_ships_to_movement(sqlite3 *db, int nation_id, const char *zone, int movement_id,
                                int dd, int bb, const int *ids, int count);
int db_create_naval_task_force(sqlite3 *db, int nation_id, const int *ship_ids, int count, int *out_id);
int db_assign_naval_task_force(sqlite3 *db, int nation_id, int force_id, const int *ship_ids, int count);
int db_disband_naval_task_force(sqlite3 *db, int nation_id, int force_id);
int db_assign_naval_admiral(sqlite3 *db, int nation_id, int force_id, int admiral_id);
double db_naval_command_bonus(sqlite3 *db, int nation_id, const char *zone);
int db_load_active_fleets(sqlite3 *db, int nation_id, DbFleet *out, int capacity, int *out_count);
int db_load_naval_ports(sqlite3 *db, int nation_id, DbNavalPort *out, int capacity, int *out_count);
int db_get_naval_port(sqlite3 *db, int nation_id, int province_id, DbNavalPort *out);
int db_find_naval_port(sqlite3 *db, int nation_id, const char *zone);
int db_spawn_port_ship(sqlite3 *db, int nation_id, const char *zone, const char *type, int port_id);
int db_service_naval_ports(sqlite3 *db);
int db_apply_naval_damage(sqlite3 *db, int nation_id, const char *zone, double damage,
                          double dd_armor, double bb_armor, int *out_dd_lost, int *out_bb_lost);

typedef struct {
    int id;
    int game_day;
    char sea_zone[16];
    int nation_a, nation_b;
    int a_dd, a_bb, b_dd, b_bb;
    int a_dd_lost, a_bb_lost, b_dd_lost, b_bb_lost;
} DbNavalBattle;

int db_record_naval_battle(sqlite3 *db, const DbNavalBattle *battle);
int db_load_naval_battles(sqlite3 *db, int nation_id, int min_day,
                          DbNavalBattle *out, int max_count, int *out_count);

typedef struct {
    int id;
    int nation_id;
    char ship_type[16];
    char sea_zone[16];
    int port_id;
    int dockyards_assigned;
    double progress;
    double cost;
} DbShipProduction;

int db_load_fleets(sqlite3 *db, int nation_id, DbFleet *out, int max_count, int *out_count);
int db_upsert_fleet(sqlite3 *db, int nation_id, const char *sea_zone, int dd_delta, int bb_delta);
int db_set_fleet_counts(sqlite3 *db, int nation_id, const char *sea_zone, int dd, int bb);
int db_load_ship_production(sqlite3 *db, int nation_id, DbShipProduction *out, int max_count, int *out_count);
int db_add_ship_production(sqlite3 *db, int nation_id, const char *ship_type, const char *sea_zone, int dockyards, double cost);
int db_update_ship_production(sqlite3 *db, int id, int dockyards, double progress);
int db_delete_ship_production(sqlite3 *db, int id);
int db_get_nation_dockyards(sqlite3 *db, int nation_id, int *out_total, int *out_assigned);

typedef struct {
    int nation_id;
    int region_id;
    int fighters;
    int cas;
    int strat;
} DbAirWing;

int db_load_air_wings(sqlite3 *db, int nation_id, DbAirWing *out, int max_count, int *out_count);
int db_upsert_air_wing(sqlite3 *db, int nation_id, int region_id, int f_delta, int c_delta, int s_delta);
int db_set_air_wing_counts(sqlite3 *db, int nation_id, int region_id, int fighters, int cas, int strat);
int db_get_nation_airfield_capacity(sqlite3 *db, int nation_id, int region_id);

#endif
