#ifndef HOI_ENGINE_H
#define HOI_ENGINE_H

#include "db/db.h"
#include <stdbool.h>
#include <stddef.h>

void engine_set_lang(int is_ru);

int engine_issue_move_order(HoIDB *db,
                            int nation_id,
                            const int *unit_ids,
                            int unit_count,
                            int target_province_id,
                            char *out_msg,
                            size_t msg_sz);

int engine_append_move_waypoint(HoIDB *db,
                                int nation_id,
                                const int *unit_ids,
                                int unit_count,
                                int dest_province_id,
                                char *msg,
                                int msg_len);

int engine_set_diplomacy(HoIDB *db,
                         int actor_id,
                         int target_id,
                         const char *action,
                         char *out_msg,
                         size_t msg_sz);

int engine_adjust_production(HoIDB *db,
                             int nation_id,
                             int line_id,
                             int delta,
                             char *out_msg,
                             size_t msg_sz);

int engine_add_production_line(HoIDB *db,
                               int nation_id,
                               int template_id,
                               char *out_msg,
                               size_t msg_sz);

int engine_remove_production_line(HoIDB *db,
                                  int nation_id,
                                  int line_id,
                                  char *out_msg,
                                  size_t msg_sz);

void engine_recalc_template_stats(DbUnitTemplate *tpl);

int engine_adjust_equip_production(HoIDB *db,
                                   int nation_id,
                                   const char *equip_type,
                                   int delta,
                                   char *out_msg,
                                   size_t msg_sz);

int engine_adjust_template_equip(HoIDB *db,
                                 int template_id,
                                 const char *equip_type,
                                 int delta,
                                 char *out_msg,
                                 size_t msg_sz);

int engine_recruit_division(HoIDB *db,
                            int nation_id,
                            int template_id,
                            int province_id,
                            char *out_msg,
                            size_t msg_sz);

int engine_queue_training(HoIDB *db,
                          int nation_id,
                          int template_id,
                          int deploy_province_id,
                          char *out_msg,
                          size_t msg_sz);

int engine_deploy_training(HoIDB *db,
                           int nation_id,
                           int queue_id,
                           int preferred_province_id,
                           int *out_province_id,
                           int *out_unit_id,
                           char *out_msg,
                           size_t msg_sz);

int engine_cancel_training(HoIDB *db,
                           int nation_id,
                           int queue_id,
                           char *out_msg,
                           size_t msg_sz);

int engine_build_factory(HoIDB *db,
                         int nation_id,
                         int province_id,
                         bool is_mil,
                         char *out_msg,
                         size_t msg_sz);

int engine_queue_construction(HoIDB *db,
                              int nation_id,
                              int province_id,
                              const char *building_type,
                              char *out_msg,
                              size_t msg_sz);

int engine_queue_rail_construction(HoIDB *db,
                                   int nation_id,
                                   int province_a_id,
                                   int province_b_id,
                                   char *out_msg,
                                   size_t msg_sz);

int engine_cancel_construction(HoIDB *db,
                               int nation_id,
                               int queue_id,
                               char *out_msg,
                               size_t msg_sz);

int engine_province_slot_limit(sqlite3 *db, int nation_id, const char *terrain);

int engine_start_research(sqlite3 *db, int nation_id, const char *tech_code, char *msg, int msg_len);

int engine_distribute_army_to_frontline(HoIDB *db,
                                        int nation_id,
                                        int army_id,
                                        int target_nation_id,
                                        char *msg,
                                        int msg_len);

int engine_advance_army_frontline(HoIDB *db,
                                  int nation_id,
                                  int army_id,
                                  int target_nation_id,
                                  char *msg,
                                  int msg_len);

int engine_set_trade_contract(HoIDB *db,
                              int buyer_id,
                              int seller_id,
                              const char *resource_type,
                              int amount,
                              char *msg,
                              int msg_len);

int engine_set_embargo(HoIDB *db,
                       int issuer_id,
                       int target_id,
                       int active,
                       char *msg,
                       int msg_len);

int engine_enact_decision(HoIDB *db,
                          int nation_id,
                          const char *decision_code,
                          char *msg,
                          int msg_len);

int engine_set_conscription_law(HoIDB *db,
                                int nation_id,
                                const char *law_code,
                                char *msg,
                                int msg_len);

int engine_set_economy_law(HoIDB *db,
                           int nation_id,
                           const char *law_code,
                           char *msg,
                           int msg_len);

int engine_step_day(HoIDB *db);

bool engine_is_major_nation(HoIDB *db, int nation_id);

int engine_request_white_peace(HoIDB *db,
                               int actor_id,
                               int target_id,
                               char *out_msg,
                               size_t msg_sz);

int engine_peace_annex_province(HoIDB *db,
                                int conf_id,
                                int province_id,
                                char *out_msg,
                                size_t msg_sz);

int engine_peace_puppet(HoIDB *db,
                        int conf_id,
                        char *out_msg,
                        size_t msg_sz);

int engine_peace_change_gov(HoIDB *db,
                            int conf_id,
                            char *out_msg,
                            size_t msg_sz);

int engine_peace_reparations(HoIDB *db,
                             int conf_id,
                             char *out_msg,
                             size_t msg_sz);

int engine_peace_next_round(HoIDB *db,
                            int conf_id,
                            char *out_msg,
                            size_t msg_sz);

int engine_peace_finish(HoIDB *db,
                        int conf_id,
                        char *out_msg,
                        size_t msg_sz);

typedef struct {
    char code[32];
    int nation_id;
    int days_left;
    int ai_choice;
    int has_opt_b;
    char title[128];
    char body[320];
    char opt_a[96];
    char opt_b[96];
    char tip_a[192];
    char tip_b[192];
} EnginePendingEvent;

int engine_load_pending_event(HoIDB *db, int nation_id, EnginePendingEvent *out_ev);
int engine_resolve_event(HoIDB *db, int nation_id, const char *event_code, int choice, char *out_msg, size_t msg_sz);

int engine_get_season(int game_day);
int engine_get_province_season(int game_day, double center_y);
const char *engine_season_name(int game_day);

double engine_naval_superiority(HoIDB *db, int nation_id, const char *sea_zone);
int engine_queue_ship(HoIDB *db, int nation_id, const char *ship_type, const char *sea_zone, int dockyards, char *out_msg, size_t msg_sz);
int engine_adjust_ship_dockyards(HoIDB *db, int nation_id, int prod_id, int delta, char *out_msg, size_t msg_sz);
int engine_cancel_ship_production(HoIDB *db, int nation_id, int prod_id, char *out_msg, size_t msg_sz);
int engine_transfer_fleet(HoIDB *db, int nation_id, const char *from_zone, const char *to_zone, int dd, int bb, char *out_msg, size_t msg_sz);
int engine_order_fleet_move(HoIDB *db, int nation_id, const char *from_zone, const char *to_zone,
                            int dd, int bb, int *out_movement_id, char *out_msg, size_t msg_sz);
int engine_order_ships_move(HoIDB *db, int nation_id, const int *ship_ids, int count,
                            const char *to_zone, int *out_movement_id, char *out_msg, size_t msg_sz);
int engine_order_ships_to_port(HoIDB *db,int nation_id,const int *ship_ids,int count,int port_id,
                               int *out_movement_id,char *out_msg,size_t msg_sz);
int engine_join_naval_task_force(HoIDB *db,int nation_id,int force_id,const int *ship_ids,int count,
                                 int *out_movement_id,char *out_msg,size_t msg_sz);

double engine_air_superiority(HoIDB *db, int nation_id, int region_id);
int engine_deploy_aircraft(HoIDB *db, int nation_id, int region_id, const char *air_type, int amount, char *out_msg, size_t msg_sz);
int engine_transfer_air_wing(HoIDB *db, int nation_id, int from_region, int to_region, int fighters, int cas, int strat, char *out_msg, size_t msg_sz);

#endif
