#include "engine/engine.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static double terrain_move_factor(const char *terrain) {
    if (strcmp(terrain, "MOUNTAIN") == 0) return 0.55;
    if (strcmp(terrain, "MARSH") == 0)    return 0.65;
    if (strcmp(terrain, "FOREST") == 0)   return 0.78;
    if (strcmp(terrain, "HILLS") == 0)    return 0.80;
    return 1.0;
}

static double terrain_defense_bonus(const char *terrain) {
    if (strcmp(terrain, "MOUNTAIN") == 0) return 1.45;
    if (strcmp(terrain, "URBAN") == 0)    return 1.25;
    if (strcmp(terrain, "HILLS") == 0)    return 1.20;
    if (strcmp(terrain, "MARSH") == 0)    return 1.20;
    if (strcmp(terrain, "FOREST") == 0)   return 1.15;
    return 1.0;
}

static double template_speed_mult(const char *tpl_name) {
    if (strstr(tpl_name, "Panzer"))    return 1.40;
    if (strstr(tpl_name, "Motorized")) return 1.30;
    if (strstr(tpl_name, "Garrison"))  return 0.80;
    return 1.0;
}

static int find_province_idx(const DbProvince *provs, int n, int id) {
    for (int i = 0; i < n; i++) {
        if (provs[i].id == id) return i;
    }
    return -1;
}

static int find_nation_idx(const DbNation *nations, int n, int id) {
    for (int i = 0; i < n; i++) {
        if (nations[i].id == id) return i;
    }
    return -1;
}

static int find_retreat_province(HoIDB *db,
                                 int nation_id,
                                 int from_prov_id,
                                 const DbNeighbor *neighbors,
                                 int neighbor_count,
                                 const DbProvince *provs,
                                 int prov_count) {
    (void)db;
    for (int i = 0; i < neighbor_count; i++) {
        int cand = 0;
        if (neighbors[i].province_a_id == from_prov_id) cand = neighbors[i].province_b_id;
        else if (neighbors[i].province_b_id == from_prov_id) cand = neighbors[i].province_a_id;
        if (cand <= 0) continue;

        int pi = find_province_idx(provs, prov_count, cand);
        if (pi >= 0 && provs[pi].controller_id == nation_id) {
            return cand;
        }
    }
    return 0;
}

int engine_issue_move_order(HoIDB *db,
                            int nation_id,
                            const int *unit_ids,
                            int unit_count,
                            int target_province_id,
                            char *out_msg,
                            size_t msg_sz) {
    if (!db || !unit_ids || unit_count <= 0 || target_province_id <= 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "No division selected");
        return -1;
    }

    DbProvince provs[128];
    int prov_count = 0;
    if (db_load_provinces(db, provs, 128, &prov_count) != 0) {
        return -1;
    }
    int t_idx = find_province_idx(provs, prov_count, target_province_id);
    if (t_idx < 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "Invalid target province");
        return -1;
    }
    int target_ctrl = provs[t_idx].controller_id;
    char rel[16] = {0};
    if (db_get_diplomacy_relation(db, nation_id, target_ctrl, rel, sizeof(rel)) != 0) {
        return -1;
    }
    if (target_ctrl != nation_id &&
        strcmp(rel, "WAR") != 0 &&
        strcmp(rel, "ALLIANCE") != 0) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "Cannot enter %s: not at war", provs[t_idx].name);
        }
        return -1;
    }

    DbUnit units[256];
    int all_count = 0;
    if (db_load_units(db, units, 256, &all_count) != 0) {
        return -1;
    }

    if (db_begin(db) != 0) {
        return -1;
    }

    sqlite3_stmt *stmt_set = NULL;
    sqlite3_stmt *stmt_clr = NULL;
    const char *sql_set =
        "UPDATE units SET target_province_id = ?1, move_progress = 0.0 WHERE id = ?2;";
    const char *sql_clr =
        "UPDATE units SET target_province_id = NULL, move_progress = 0.0 WHERE id = ?1;";

    if (sqlite3_prepare_v2(db_raw_handle(db), sql_set, -1, &stmt_set, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(db_raw_handle(db), sql_clr, -1, &stmt_clr, NULL) != SQLITE_OK) {
        sqlite3_finalize(stmt_set);
        sqlite3_finalize(stmt_clr);
        db_rollback(db);
        return -1;
    }

    int ordered = 0;
    int cancelled = 0;
    for (int i = 0; i < unit_count; i++) {
        int uid = unit_ids[i];
        const DbUnit *u = NULL;
        for (int k = 0; k < all_count; k++) {
            if (units[k].id == uid && units[k].nation_id == nation_id) {
                u = &units[k];
                break;
            }
        }
        if (!u) continue;

        if (u->province_id == target_province_id) {
            sqlite3_reset(stmt_clr);
            sqlite3_bind_int(stmt_clr, 1, uid);
            sqlite3_step(stmt_clr);
            cancelled++;
            continue;
        }

        if (db_are_neighbors(db, u->province_id, target_province_id, NULL) == 1) {
            sqlite3_reset(stmt_set);
            sqlite3_bind_int(stmt_set, 1, target_province_id);
            sqlite3_bind_int(stmt_set, 2, uid);
            sqlite3_step(stmt_set);
            ordered++;
        }
    }

    sqlite3_finalize(stmt_set);
    sqlite3_finalize(stmt_clr);

    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }

    if (ordered > 0) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s %s (%d div)",
                     strcmp(rel, "WAR") == 0 ? "Attacking" : "Moving to",
                     provs[t_idx].name, ordered);
        }
        return 0;
    }
    if (cancelled > 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "Movement halted (%d div)", cancelled);
        return 0;
    }
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, "%s is not adjacent", provs[t_idx].name);
    }
    return -1;
}

static int step_economy_and_production(HoIDB *db,
                                       const DbNation *nations,
                                       int nation_count,
                                       const DbProvince *provs,
                                       int prov_count) {
    sqlite3 *conn = db_raw_handle(db);
    char *err = NULL;

    /* Daily PP and Manpower income for active nations */
    const char *sql_income =
        "UPDATE nations "
        "SET political_power = political_power + 0.5, "
        "    manpower = manpower + 250 "
        "WHERE EXISTS (SELECT 1 FROM provinces p WHERE p.controller_id = nations.id);";
    if (sqlite3_exec(conn, sql_income, NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
        return -1;
    }

    /* Advance production lines */
    const char *sql_prod_adv =
        "UPDATE production_lines "
        "SET progress = progress + factories_assigned * 2.2 "
        "WHERE factories_assigned > 0 "
        "  AND EXISTS (SELECT 1 FROM provinces p WHERE p.controller_id = production_lines.nation_id);";
    if (sqlite3_exec(conn, sql_prod_adv, NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
        return -1;
    }

    /* Deploy completed divisions */
    const char *sql_ready =
        "SELECT pl.id, pl.nation_id, pl.template_id, ut.prod_cost, ut.max_org "
        "FROM production_lines pl "
        "JOIN unit_templates ut ON ut.id = pl.template_id "
        "WHERE pl.progress >= ut.prod_cost;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(conn, sql_ready, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int pl_id = sqlite3_column_int(stmt, 0);
        int nid = sqlite3_column_int(stmt, 1);
        int tid = sqlite3_column_int(stmt, 2);
        double cost = sqlite3_column_double(stmt, 3);
        double max_org = sqlite3_column_double(stmt, 4);

        int ni = find_nation_idx(nations, nation_count, nid);
        if (ni < 0 || nations[ni].manpower < 10000) {
            continue;
        }

        int deploy_prov = 0;
        int cap_idx = find_province_idx(provs, prov_count, nations[ni].capital_province_id);
        if (cap_idx >= 0 && provs[cap_idx].controller_id == nid) {
            deploy_prov = provs[cap_idx].id;
        } else {
            for (int p = 0; p < prov_count; p++) {
                if (provs[p].controller_id == nid) {
                    deploy_prov = provs[p].id;
                    break;
                }
            }
        }
        if (deploy_prov == 0) {
            continue;
        }

        sqlite3_stmt *s_ins = NULL;
        if (sqlite3_prepare_v2(conn,
                "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, is_encircled) "
                "VALUES (?1, ?2, ?3, NULL, 0.0, ?4, 100.0, 0);",
                -1, &s_ins, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_ins, 1, nid);
            sqlite3_bind_int(s_ins, 2, tid);
            sqlite3_bind_int(s_ins, 3, deploy_prov);
            sqlite3_bind_double(s_ins, 4, max_org);
            sqlite3_step(s_ins);
            sqlite3_finalize(s_ins);
        }

        sqlite3_stmt *s_upd = NULL;
        if (sqlite3_prepare_v2(conn,
                "UPDATE production_lines SET progress = progress - ?1 WHERE id = ?2;",
                -1, &s_upd, NULL) == SQLITE_OK) {
            sqlite3_bind_double(s_upd, 1, cost);
            sqlite3_bind_int(s_upd, 2, pl_id);
            sqlite3_step(s_upd);
            sqlite3_finalize(s_upd);
        }

        sqlite3_stmt *s_mp = NULL;
        if (sqlite3_prepare_v2(conn,
                "UPDATE nations SET manpower = manpower - 10000 WHERE id = ?1;",
                -1, &s_mp, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_mp, 1, nid);
            sqlite3_step(s_mp);
            sqlite3_finalize(s_mp);
        }
    }
    sqlite3_finalize(stmt);
    return 0;
}

static int step_ai_orders(HoIDB *db,
                          const DbNation *nations,
                          int nation_count,
                          const DbProvince *provs,
                          int prov_count,
                          DbUnit *units,
                          int unit_count) {
    sqlite3 *conn = db_raw_handle(db);
    sqlite3_stmt *stmt_set = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE units SET target_province_id = ?1, move_progress = 0.0 WHERE id = ?2;",
            -1, &stmt_set, NULL) != SQLITE_OK) {
        return -1;
    }

    for (int ni = 0; ni < nation_count; ni++) {
        if (nations[ni].is_player) continue;

        DbFrontlineEdge edges[128];
        int edge_count = 0;
        if (db_load_frontline(db, nations[ni].id, edges, 128, &edge_count) != 0 || edge_count == 0) {
            continue;
        }

        for (int u = 0; u < unit_count; u++) {
            if (units[u].nation_id != nations[ni].id ||
                units[u].target_province_id > 0 ||
                units[u].org < 25.0 ||
                units[u].is_encircled) {
                continue;
            }

            /* Prefer advancing from current province into weakest adjacent enemy province */
            int best_target = 0;
            int best_score = 9999;
            for (int e = 0; e < edge_count; e++) {
                if (edges[e].province_id != units[u].province_id) continue;
                int score = edges[e].enemy_units * 10 + (edges[e].has_river ? 3 : 0);
                if (edges[e].friendly_units >= edges[e].enemy_units && score < best_score) {
                    best_score = score;
                    best_target = edges[e].enemy_province_id;
                }
            }

            /* If not on frontline, move one step toward a friendly frontline province */
            if (best_target == 0) {
                for (int e = 0; e < edge_count; e++) {
                    if (db_are_neighbors(db, units[u].province_id, edges[e].province_id, NULL) == 1) {
                        int pi = find_province_idx(provs, prov_count, edges[e].province_id);
                        if (pi >= 0 && provs[pi].controller_id == nations[ni].id) {
                            best_target = edges[e].province_id;
                            break;
                        }
                    }
                }
            }

            if (best_target > 0) {
                units[u].target_province_id = best_target;
                sqlite3_reset(stmt_set);
                sqlite3_bind_int(stmt_set, 1, best_target);
                sqlite3_bind_int(stmt_set, 2, units[u].id);
                sqlite3_step(stmt_set);
            }
        }
    }

    sqlite3_finalize(stmt_set);
    return 0;
}

int engine_step_day(HoIDB *db) {
    if (!db) {
        return -1;
    }

    if (db_begin(db) != 0) {
        return -1;
    }

    int day = 1;
    if (db_get_game_day(db, &day) != 0 || db_set_game_day(db, day + 1) != 0) {
        db_rollback(db);
        return -1;
    }

    DbNation nations[32];
    int nation_count = 0;
    DbProvince provs[128];
    int prov_count = 0;
    DbNeighbor neighbors[512];
    int neighbor_count = 0;
    DbUnit units[256];
    int unit_count = 0;

    if (db_load_nations(db, nations, 32, &nation_count) != 0 ||
        db_load_provinces(db, provs, 128, &prov_count) != 0 ||
        db_load_neighbors(db, neighbors, 512, &neighbor_count) != 0 ||
        db_load_units(db, units, 256, &unit_count) != 0) {
        db_rollback(db);
        return -1;
    }

    if (step_economy_and_production(db, nations, nation_count, provs, prov_count) != 0) {
        db_rollback(db);
        return -1;
    }

    /* AI issues orders before movement tick */
    if (step_ai_orders(db, nations, nation_count, provs, prov_count, units, unit_count) != 0) {
        db_rollback(db);
        return -1;
    }

    bool destroyed[256];
    memset(destroyed, 0, sizeof(destroyed));

    /* Attrition & recovery */
    for (int i = 0; i < unit_count; i++) {
        if (units[i].is_encircled) {
            units[i].hp -= 3.5;
            units[i].org -= 4.5;
            if (units[i].hp < 5.0) units[i].hp = 5.0;
            if (units[i].org < 5.0) units[i].org = 5.0;
        } else if (units[i].target_province_id == 0) {
            units[i].org += 3.5;
            units[i].hp += 1.5;
            if (units[i].org > units[i].max_org) units[i].org = units[i].max_org;
            if (units[i].hp > 100.0) units[i].hp = 100.0;
        }
    }

    /* Movement and combat */
    for (int i = 0; i < unit_count; i++) {
        if (destroyed[i] || units[i].target_province_id <= 0) {
            continue;
        }
        int target_id = units[i].target_province_id;
        int tp_idx = find_province_idx(provs, prov_count, target_id);
        int has_river = 0;
        if (tp_idx < 0 || db_are_neighbors(db, units[i].province_id, target_id, &has_river) != 1) {
            units[i].target_province_id = 0;
            units[i].move_progress = 0.0;
            continue;
        }

        char rel[16] = {0};
        db_get_diplomacy_relation(db, units[i].nation_id, provs[tp_idx].controller_id, rel, sizeof(rel));
        bool can_enter = (provs[tp_idx].controller_id == units[i].nation_id) ||
                         (strcmp(rel, "WAR") == 0) ||
                         (strcmp(rel, "ALLIANCE") == 0);
        if (!can_enter) {
            units[i].target_province_id = 0;
            units[i].move_progress = 0.0;
            continue;
        }

        /* Collect defending enemy units in target province */
        int def_indices[64];
        int def_count = 0;
        for (int j = 0; j < unit_count && def_count < 64; j++) {
            if (destroyed[j] || units[j].province_id != target_id) continue;
            char urel[16] = {0};
            db_get_diplomacy_relation(db, units[i].nation_id, units[j].nation_id, urel, sizeof(urel));
            if (strcmp(urel, "WAR") == 0) {
                def_indices[def_count++] = j;
            }
        }

        double speed = 0.34 * terrain_move_factor(provs[tp_idx].terrain)
                            * template_speed_mult(units[i].template_name);
        if (has_river) speed *= 0.75;
        if (units[i].is_encircled) speed *= 0.50;

        if (def_count > 0) {
            /* Daily combat exchange against lead defender */
            int d_idx = def_indices[0];
            double atk_str = units[i].attack * (units[i].hp / 100.0)
                             * (units[i].is_encircled ? 0.50 : 1.0)
                             * (has_river ? 0.75 : 1.0);
            double def_str = units[d_idx].defense * (units[d_idx].hp / 100.0)
                             * (units[d_idx].is_encircled ? 0.50 : 1.0)
                             * terrain_defense_bonus(provs[tp_idx].terrain);

            double org_to_def = (atk_str / (def_str + 8.0)) * 9.5;
            double org_to_atk = (def_str / (atk_str + 8.0)) * 7.5;
            double hp_to_def  = org_to_def * 0.25;
            double hp_to_atk  = org_to_atk * 0.20;

            units[d_idx].org -= org_to_def;
            units[d_idx].hp  -= hp_to_def;
            units[i].org     -= org_to_atk;
            units[i].hp      -= hp_to_atk;

            if (units[d_idx].org <= 0.0 || units[d_idx].hp <= 0.0) {
                int retreat_p = find_retreat_province(db, units[d_idx].nation_id, target_id,
                                                      neighbors, neighbor_count, provs, prov_count);
                if (retreat_p > 0) {
                    units[d_idx].province_id = retreat_p;
                    units[d_idx].target_province_id = 0;
                    units[d_idx].move_progress = 0.0;
                    units[d_idx].org = 10.0;
                    if (units[d_idx].hp < 15.0) units[d_idx].hp = 15.0;
                } else {
                    destroyed[d_idx] = true;
                }
            }

            if (units[i].org <= 0.0 || units[i].hp <= 0.0) {
                units[i].org = 8.0;
                if (units[i].hp < 10.0) units[i].hp = 10.0;
                units[i].target_province_id = 0;
                units[i].move_progress = 0.0;
            } else {
                units[i].move_progress += speed * 0.25;
                if (units[i].move_progress > 0.85) units[i].move_progress = 0.85;
            }
        } else {
            units[i].move_progress += speed;
            if (units[i].move_progress >= 1.0) {
                units[i].province_id = target_id;
                units[i].target_province_id = 0;
                units[i].move_progress = 0.0;

                if (strcmp(rel, "WAR") == 0 && provs[tp_idx].controller_id != units[i].nation_id) {
                    if (db_set_province_controller(db, target_id, units[i].nation_id) != 0) {
                        db_rollback(db);
                        return -1;
                    }
                    provs[tp_idx].controller_id = units[i].nation_id;
                }
            }
        }
    }

    /* Persist updated unit states & deletions */
    sqlite3 *conn = db_raw_handle(db);
    sqlite3_stmt *s_upd = NULL;
    sqlite3_stmt *s_del = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE units SET province_id = ?1, target_province_id = NULLIF(?2, 0), "
            "move_progress = ?3, org = ?4, hp = ?5 WHERE id = ?6;",
            -1, &s_upd, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(conn, "DELETE FROM units WHERE id = ?1;", -1, &s_del, NULL) != SQLITE_OK) {
        sqlite3_finalize(s_upd);
        sqlite3_finalize(s_del);
        db_rollback(db);
        return -1;
    }

    for (int i = 0; i < unit_count; i++) {
        if (destroyed[i]) {
            sqlite3_reset(s_del);
            sqlite3_bind_int(s_del, 1, units[i].id);
            sqlite3_step(s_del);
        } else {
            sqlite3_reset(s_upd);
            sqlite3_bind_int(s_upd, 1, units[i].province_id);
            sqlite3_bind_int(s_upd, 2, units[i].target_province_id);
            sqlite3_bind_double(s_upd, 3, units[i].move_progress);
            sqlite3_bind_double(s_upd, 4, units[i].org);
            sqlite3_bind_double(s_upd, 5, units[i].hp);
            sqlite3_bind_int(s_upd, 6, units[i].id);
            sqlite3_step(s_upd);
        }
    }
    sqlite3_finalize(s_upd);
    sqlite3_finalize(s_del);

    if (db_update_supply(db, NULL) != 0) {
        db_rollback(db);
        return -1;
    }

    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    return 0;
}
