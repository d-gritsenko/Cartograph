#include "engine/naval_routes.h"
#include "engine/engine.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_engine_ru = 0;

void engine_set_lang(int is_ru) {
    g_engine_ru = is_ru ? 1 : 0;
}

static const char *et(const char *en, const char *ru) {
    return g_engine_ru ? ru : en;
}

int engine_get_season(int game_day) {
    int doy = (game_day > 0 ? game_day - 1 : 0) % 365;
    if (doy >= 334 || doy < 59) return 0;
    if (doy < 105) return 1;
    if (doy < 151) return 2;
    if (doy < 243) return 3;
    if (doy < 288) return 4;
    return 5;
}

int engine_get_province_season(int game_day, double center_y) {
    int doy = (game_day > 0 ? game_day - 1 : 0) % 365;
    if (center_y < 430.0) {
        if (doy >= 304 || doy < 90) return 0;
        if (doy < 120) return 1;
        if (doy < 151) return 2;
        if (doy < 243) return 3;
        if (doy < 273) return 4;
        return 5;
    }
    if (center_y > 960.0) {
        if (doy >= 334 || doy < 59) return 4;
        return 3;
    }
    return engine_get_season(game_day);
}

const char *engine_season_name(int game_day) {
    int s = engine_get_season(game_day);
    if (s == 0) return et("Winter", "Зима");
    if (s == 1) return et("Early Spring", "Ранняя весна");
    if (s == 2) return et("Late Spring", "Поздняя весна");
    if (s == 3) return et("Summer", "Лето");
    if (s == 4) return et("Early Autumn", "Ранняя осень");
    return et("Late Autumn", "Поздняя осень");
}

static double season_move_mult(int game_day, double center_y) {
    int s = engine_get_province_season(game_day, center_y);
    if (s == 0) return 0.80;
    if (s == 1) return 0.85;
    if (s == 2) return 0.95;
    if (s == 4) return 0.95;
    if (s == 5) return 0.90;
    return 1.00;
}

static double season_attack_mult(int game_day, double center_y) {
    int s = engine_get_province_season(game_day, center_y);
    if (s == 0) return 0.85;
    if (s == 1) return 0.95;
    if (s == 5) return 0.95;
    return 1.00;
}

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

static double template_speed_mult_from_req(int req_inf_kit, int req_truck, int req_tank) {
    double inf = req_inf_kit > 0 ? (double)req_inf_kit : 100.0;
    double truck = req_truck > 0 ? (double)req_truck : 0.0;
    double tank = req_tank > 0 ? (double)req_tank : 0.0;
    double mult = 1.0;
    if (truck == 0.0 && tank == 0.0 && req_inf_kit > 1000) {
        double pen = (double)(req_inf_kit - 1000) / 5000.0;
        if (pen > 0.20) pen = 0.20;
        mult -= pen;
    }
    mult += (truck / inf) * 0.45 + (tank / inf) * 0.55;
    if (mult < 0.80) mult = 0.80;
    if (mult > 1.45) mult = 1.45;
    return mult;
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

static int find_army_idx(const DbArmy *armies, int n, int id) {
    for (int i = 0; i < n; i++) {
        if (armies[i].id == id) return i;
    }
    return -1;
}

static double morale_org_mult(double morale) {
    if (morale >= 75.0) return 1.15;
    if (morale >= 45.0) return 1.00;
    if (morale >= 20.0) return 0.90;
    return 0.75;
}

static double morale_civ_mult(double morale) {
    if (morale >= 45.0) return 1.00;
    if (morale >= 20.0) return 0.90;
    return 0.75;
}

static double morale_combat_mult(double morale) {
    return morale < 20.0 ? 0.85 : 1.00;
}

static double morale_manpower_mult(double morale) {
    if (morale >= 45.0) return 1.00;
    if (morale >= 20.0) return 0.70;
    return 0.40;
}

static int log_event(HoIDB *db, const char *type, const char *desc);
static bool alliance_has_active_major(HoIDB *db,
                                      const DbNation *nations,
                                      int nation_count,
                                      const DbProvince *provs,
                                      int prov_count,
                                      int nation_id);

static void apply_morale_hit(HoIDB *db, int nation_id, double delta, const char *log_desc) {
    sqlite3 *conn = db_raw_handle(db);
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE nations SET morale = MAX(0.0, MIN(100.0, morale + ?1)) WHERE id = ?2;",
            -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_double(s, 1, delta);
        sqlite3_bind_int(s, 2, nation_id);
        sqlite3_step(s);
        sqlite3_finalize(s);
    }
    if (log_desc && log_desc[0] != '\0') {
        log_event(db, "MORALE", log_desc);
    }
}

static void apply_capture_morale_hit(HoIDB *db,
                                     const DbNation *nations,
                                     int nation_count,
                                     const DbProvince *prov,
                                     int old_ctrl) {
    if (!db || !prov || old_ctrl <= 0 || prov->owner_id != old_ctrl) {
        return;
    }
    int ni = find_nation_idx(nations, nation_count, old_ctrl);
    if (ni < 0) {
        return;
    }
    int is_cap = (prov->id == nations[ni].capital_province_id);
    double hit = is_cap ? -10.0 : -2.0;
    if (strcmp(nations[ni].tag, "SOV") == 0) {
        hit = is_cap ? -8.0 : -1.0;
    }
    apply_morale_hit(db, old_ctrl, hit, NULL);
}

static void record_capture_war_score(HoIDB *db,
                                     const DbNation *nations,
                                     int nation_count,
                                     const DbProvince *prov,
                                     int attacker_id,
                                     int old_ctrl) {
    if (!db || !prov || attacker_id <= 0 || old_ctrl <= 0 || attacker_id == old_ctrl) {
        return;
    }
    int ni = find_nation_idx(nations, nation_count, old_ctrl);
    int ai = find_nation_idx(nations, nation_count, attacker_id);
    int is_cap = (ni >= 0 && prov->id == nations[ni].capital_province_id);
    db_add_war_score(db_raw_handle(db), attacker_id, old_ctrl, is_cap ? 12.0 : 4.0);
    if (ai >= 0 && ni >= 0 &&
        strcmp(nations[ai].tag, "GER") == 0 && strcmp(nations[ni].tag, "SOV") == 0) {
        db_set_nation_decision_days(db_raw_handle(db), attacker_id, "BARB_STALL_DAYS", 1, 0);
    }
}

static int find_retreat_province(HoIDB *db,
                                 int nation_id,
                                 int from_prov_id,
                                 const DbNeighbor *neighbors,
                                 int neighbor_count,
                                 const DbProvince *provs,
                                 int prov_count) {
    int cap_idx = -1;
    double cap_x = 0.0, cap_y = 0.0;
    if (db) {
        DbNation ns[64];
        int nc = 0;
        if (db_load_nations(db, ns, 64, &nc) == 0) {
            for (int i = 0; i < nc; i++) {
                if (ns[i].id == nation_id) {
                    cap_idx = find_province_idx(provs, prov_count, ns[i].capital_province_id);
                    if (cap_idx >= 0) {
                        cap_x = provs[cap_idx].center_x;
                        cap_y = provs[cap_idx].center_y;
                    }
                    break;
                }
            }
        }
    }
    int best_own = 0;
    double best_own_score = 1e18;
    int ally_cand = 0;
    for (int i = 0; i < neighbor_count; i++) {
        int cand = 0;
        if (neighbors[i].province_a_id == from_prov_id) cand = neighbors[i].province_b_id;
        else if (neighbors[i].province_b_id == from_prov_id) cand = neighbors[i].province_a_id;
        if (cand <= 0) continue;

        int pi = find_province_idx(provs, prov_count, cand);
        if (pi < 0) continue;
        if (provs[pi].controller_id == nation_id) {
            bool adj_enemy = false;
            for (int j = 0; j < neighbor_count; j++) {
                int nb = 0;
                if (neighbors[j].province_a_id == cand) nb = neighbors[j].province_b_id;
                else if (neighbors[j].province_b_id == cand) nb = neighbors[j].province_a_id;
                if (nb <= 0) continue;
                int npi = find_province_idx(provs, prov_count, nb);
                if (npi >= 0 && provs[npi].controller_id != nation_id && db) {
                    char erel[16] = {0};
                    if (db_get_diplomacy_relation(db, nation_id, provs[npi].controller_id, erel, sizeof(erel)) == 0 &&
                        strcmp(erel, "WAR") == 0) {
                        adj_enemy = true;
                        break;
                    }
                }
            }
            double dist = 0.0;
            if (cap_idx >= 0) {
                double dx = provs[pi].center_x - cap_x;
                double dy = provs[pi].center_y - cap_y;
                dist = dx * dx + dy * dy;
            }
            double sc = dist + (adj_enemy ? 1e12 : 0.0);
            if (sc < best_own_score) {
                best_own_score = sc;
                best_own = cand;
            }
            continue;
        }
        if (ally_cand == 0 && db) {
            char rel[16] = {0};
            if (db_get_diplomacy_relation(db, nation_id, provs[pi].controller_id, rel, sizeof(rel)) == 0 &&
                strcmp(rel, "ALLIANCE") == 0) {
                ally_cand = cand;
            }
        }
    }
    return best_own > 0 ? best_own : ally_cand;
}

static int find_path_bfs(const DbProvince *provs,
                         int prov_count,
                         const DbNeighbor *neighbors,
                         int neighbor_count,
                         int nation_id,
                         const bool *passable,
                         int start_prov_id,
                         int goal_prov_id,
                         bool own_only,
                         int *out_path,
                         int max_steps) {
    if (!provs || !neighbors || !out_path || max_steps <= 0) {
        return 0;
    }
    int start_idx = find_province_idx(provs, prov_count, start_prov_id);
    int goal_idx = find_province_idx(provs, prov_count, goal_prov_id);
    if (start_idx < 0 || goal_idx < 0 || start_idx == goal_idx) {
        return 0;
    }

    int queue[256];
    int parent[256];
    bool visited[256];
    for (int i = 0; i < prov_count; i++) {
        parent[i] = -1;
        visited[i] = false;
    }

    int head = 0;
    int tail = 0;
    queue[tail++] = start_idx;
    visited[start_idx] = true;

    bool found = false;
    while (head < tail) {
        int cur_idx = queue[head++];
        int cur_id = provs[cur_idx].id;
        if (cur_idx == goal_idx) {
            found = true;
            break;
        }
        for (int i = 0; i < neighbor_count; i++) {
            int next_id = 0;
            if (neighbors[i].province_a_id == cur_id) next_id = neighbors[i].province_b_id;
            else if (neighbors[i].province_b_id == cur_id) next_id = neighbors[i].province_a_id;
            if (next_id <= 0) continue;

            int next_idx = find_province_idx(provs, prov_count, next_id);
            if (next_idx < 0 || visited[next_idx]) continue;
            if (next_idx != goal_idx) {
                if (own_only && provs[next_idx].controller_id != nation_id) {
                    continue;
                }
                if (!own_only && passable && !passable[next_idx]) {
                    continue;
                }
            }
            visited[next_idx] = true;
            parent[next_idx] = cur_idx;
            queue[tail++] = next_idx;
        }
    }

    if (!found) {
        return 0;
    }

    int rev[256];
    int len = 0;
    int cur = goal_idx;
    while (cur != -1 && cur != start_idx && len < 256) {
        rev[len++] = provs[cur].id;
        cur = parent[cur];
    }
    if (len == 0 || len > max_steps) {
        return 0;
    }
    for (int i = 0; i < len; i++) {
        out_path[i] = rev[len - 1 - i];
    }
    return len;
}

static void build_passable_mask(HoIDB *db,
                                int nation_id,
                                const DbProvince *provs,
                                int prov_count,
                                bool *out_passable) {
    for (int i = 0; i < prov_count; i++) {
        int ctrl = provs[i].controller_id;
        if (ctrl == nation_id) {
            out_passable[i] = true;
            continue;
        }
        char rel[16] = {0};
        if (db_get_diplomacy_relation(db, nation_id, ctrl, rel, sizeof(rel)) == 0 &&
            (strcmp(rel, "ALLIANCE") == 0 || strcmp(rel, "WAR") == 0)) {
            out_passable[i] = true;
        } else {
            out_passable[i] = false;
        }
    }
}

static int issue_move_order_core(HoIDB *db,
                                 int nation_id,
                                 const int *unit_ids,
                                 int unit_count,
                                 int target_province_id,
                                 char *out_msg,
                                 size_t msg_sz,
                                 bool use_tx) {
    if (!db || !unit_ids || unit_count <= 0 || target_province_id <= 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("No division selected", "Дивизия не выбрана"));
        return -1;
    }

    DbProvince provs[256];
    int prov_count = 0;
    DbNeighbor neighbors[1024];
    int neighbor_count = 0;
    if (db_load_provinces(db, provs, 256, &prov_count) != 0 ||
        db_load_neighbors(db, neighbors, 1024, &neighbor_count) != 0) {
        return -1;
    }
    int t_idx = find_province_idx(provs, prov_count, target_province_id);
    if (t_idx < 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Invalid target province", "Неверная целевая провинция"));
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
            snprintf(out_msg, msg_sz,
                     et("Cannot enter %s: not at war", "Нельзя войти: нет войны"),
                     provs[t_idx].name);
        }
        return -1;
    }

    bool passable[256];
    build_passable_mask(db, nation_id, provs, prov_count, passable);

    DbUnit units[1024];
    int all_count = 0;
    if (db_load_units(db, units, 1024, &all_count) != 0) {
        return -1;
    }

    if (use_tx && db_begin(db) != 0) {
        return -1;
    }

    sqlite3 *conn = db_raw_handle(db);
    sqlite3_stmt *stmt_set = NULL;
    sqlite3_stmt *stmt_clr = NULL;
    const char *sql_set =
        "UPDATE units SET target_province_id = ?1, move_progress = 0.0 WHERE id = ?2;";
    const char *sql_clr =
        "UPDATE units SET target_province_id = NULL, move_progress = 0.0 WHERE id = ?1;";

    if (sqlite3_prepare_v2(conn, sql_set, -1, &stmt_set, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(conn, sql_clr, -1, &stmt_clr, NULL) != SQLITE_OK) {
        sqlite3_finalize(stmt_set);
        sqlite3_finalize(stmt_clr);
        if (use_tx) db_rollback(db);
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
            db_clear_unit_waypoints(conn, uid);
            sqlite3_reset(stmt_clr);
            sqlite3_bind_int(stmt_clr, 1, uid);
            sqlite3_step(stmt_clr);
            cancelled++;
            continue;
        }

        if (db_are_neighbors(db, u->province_id, target_province_id, NULL) == 1) {
            db_clear_unit_waypoints(conn, uid);
            sqlite3_reset(stmt_set);
            sqlite3_bind_int(stmt_set, 1, target_province_id);
            sqlite3_bind_int(stmt_set, 2, uid);
            sqlite3_step(stmt_set);
            ordered++;
        } else {
            int path[256];
            int plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                                     nation_id, passable, u->province_id,
                                     target_province_id, true, path, 256);
            if (plen <= 0) {
                plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                                     nation_id, passable, u->province_id,
                                     target_province_id, false, path, 256);
            }
            if (plen > 0) {
                db_clear_unit_waypoints(conn, uid);
                sqlite3_reset(stmt_set);
                sqlite3_bind_int(stmt_set, 1, path[0]);
                sqlite3_bind_int(stmt_set, 2, uid);
                sqlite3_step(stmt_set);
                for (int s = 1; s < plen; s++) {
                    db_push_unit_waypoint(conn, uid, path[s]);
                }
                ordered++;
            }
        }
    }

    sqlite3_finalize(stmt_set);
    sqlite3_finalize(stmt_clr);

    if (use_tx && db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }

    if (ordered > 0) {
        if (out_msg && msg_sz > 0) {
            if (g_engine_ru) {
                snprintf(out_msg, msg_sz, "%s (%d див.)",
                         strcmp(rel, "WAR") == 0 ? "Приказ на атаку" : "Приказ на движение", ordered);
            } else {
                snprintf(out_msg, msg_sz, "%s %s (%d div)",
                         strcmp(rel, "WAR") == 0 ? "Attacking" : "Moving to",
                         provs[t_idx].name, ordered);
            }
        }
        return 0;
    }
    if (cancelled > 0) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, et("Movement halted (%d div)", "Движение отменено (%d див.)"), cancelled);
        }
        return 0;
    }
    if (out_msg && msg_sz > 0) {
        if (g_engine_ru) {
            snprintf(out_msg, msg_sz, "Нет пути к провинции");
        } else {
            snprintf(out_msg, msg_sz, "No path to %s", provs[t_idx].name);
        }
    }
    return -1;
}

int engine_issue_move_order(HoIDB *db,
                            int nation_id,
                            const int *unit_ids,
                            int unit_count,
                            int target_province_id,
                            char *out_msg,
                            size_t msg_sz) {
    return issue_move_order_core(db, nation_id, unit_ids, unit_count, target_province_id, out_msg, msg_sz, true);
}

int engine_append_move_waypoint(HoIDB *db,
                                int nation_id,
                                const int *unit_ids,
                                int unit_count,
                                int dest_province_id,
                                char *msg,
                                int msg_len) {
    if (!db || !unit_ids || unit_count <= 0 || dest_province_id <= 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("No division selected", "Дивизия не выбрана"));
        }
        return -1;
    }

    DbProvince provs[256];
    int prov_count = 0;
    DbNeighbor neighbors[1024];
    int neighbor_count = 0;
    if (db_load_provinces(db, provs, 256, &prov_count) != 0 ||
        db_load_neighbors(db, neighbors, 1024, &neighbor_count) != 0) {
        return -1;
    }

    int d_idx = find_province_idx(provs, prov_count, dest_province_id);
    if (d_idx < 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Invalid target province", "Неверная целевая провинция"));
        }
        return -1;
    }

    int dest_ctrl = provs[d_idx].controller_id;
    char rel[16] = {0};
    if (db_get_diplomacy_relation(db, nation_id, dest_ctrl, rel, sizeof(rel)) != 0) {
        return -1;
    }
    if (dest_ctrl != nation_id &&
        strcmp(rel, "WAR") != 0 &&
        strcmp(rel, "ALLIANCE") != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len,
                     et("Cannot enter %s: not at war", "Нельзя войти: нет войны"),
                     provs[d_idx].name);
        }
        return -1;
    }

    bool passable[256];
    build_passable_mask(db, nation_id, provs, prov_count, passable);

    DbUnit units[1024];
    int all_count = 0;
    if (db_load_units(db, units, 1024, &all_count) != 0) {
        return -1;
    }

    if (db_begin(db) != 0) {
        return -1;
    }

    sqlite3 *conn = db_raw_handle(db);
    sqlite3_stmt *stmt_set = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE units SET target_province_id = ?1, move_progress = 0.0 WHERE id = ?2;",
            -1, &stmt_set, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }

    int appended = 0;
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

        int existing_wp[256];
        int wp_cnt = 0;
        if (db_load_unit_waypoints(conn, uid, existing_wp, 256, &wp_cnt) != 0) {
            wp_cnt = 0;
        }

        int anchor_prov = u->province_id;
        if (wp_cnt > 0) {
            anchor_prov = existing_wp[wp_cnt - 1];
        } else if (u->target_province_id > 0) {
            anchor_prov = u->target_province_id;
        }

        if (anchor_prov == dest_province_id) {
            continue;
        }

        int path[256];
        int plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                                 nation_id, passable, anchor_prov,
                                 dest_province_id, true, path, 256);
        if (plen <= 0) {
            plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                                 nation_id, passable, anchor_prov,
                                 dest_province_id, false, path, 256);
        }
        if (plen <= 0) {
            continue;
        }

        if (u->target_province_id <= 0) {
            sqlite3_reset(stmt_set);
            sqlite3_bind_int(stmt_set, 1, path[0]);
            sqlite3_bind_int(stmt_set, 2, uid);
            sqlite3_step(stmt_set);
            for (int s = 1; s < plen; s++) {
                db_push_unit_waypoint(conn, uid, path[s]);
            }
        } else {
            for (int s = 0; s < plen; s++) {
                db_push_unit_waypoint(conn, uid, path[s]);
            }
        }
        appended++;
    }

    sqlite3_finalize(stmt_set);

    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }

    if (appended > 0) {
        if (msg && msg_len > 0) {
            if (g_engine_ru) {
                snprintf(msg, (size_t)msg_len, "Маршрут продлён (%d див.)", appended);
            } else {
                snprintf(msg, (size_t)msg_len, "Waypoint queued to %s (%d div)",
                         provs[d_idx].name, appended);
            }
        }
        return 0;
    }
    if (msg && msg_len > 0) {
        if (g_engine_ru) {
            snprintf(msg, (size_t)msg_len, "Нет пути к точке маршрута");
        } else {
            snprintf(msg, (size_t)msg_len, "No path to waypoint %s", provs[d_idx].name);
        }
    }
    return -1;
}

static int log_event(HoIDB *db, const char *type, const char *desc) {
    int day = 1;
    db_get_game_day(db, &day);
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "INSERT INTO event_log (game_day, event_type, description) VALUES (?1, ?2, ?3);",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, day);
    sqlite3_bind_text(stmt, 2, type, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, desc, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(stmt);
    return rc;
}

static void add_region_escalation(HoIDB *db, int region_id, double delta) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "UPDATE escalation_regions SET level = MIN(100.0, MAX(0.0, level + ?1)) WHERE id = ?2;",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_double(stmt, 1, delta);
        sqlite3_bind_int(stmt, 2, region_id);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
}

static void add_nation_threat(HoIDB *db, int nation_id, double delta) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "UPDATE nation_threat "
            "SET threat_level = MIN(100.0, MAX(0.0, threat_level + ?1)), "
            "    threat_delta = threat_delta + ?1 "
            "WHERE nation_id = ?2;",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_double(stmt, 1, delta);
        sqlite3_bind_int(stmt, 2, nation_id);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
}

static int spend_political_power(HoIDB *db, int nation_id, double cost, char *out_msg, size_t msg_sz) {
    sqlite3 *conn = db_raw_handle(db);
    sqlite3_stmt *s_chk = NULL;
    if (sqlite3_prepare_v2(conn, "SELECT political_power FROM nations WHERE id = ?1;", -1, &s_chk, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(s_chk, 1, nation_id);
    double pp = 0.0;
    if (sqlite3_step(s_chk) == SQLITE_ROW) {
        pp = sqlite3_column_double(s_chk, 0);
    }
    sqlite3_finalize(s_chk);

    if (pp < cost) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz,
                     et("Need %.0f PP (have %.0f)", "Нужно %.0f ПВ (есть %.0f)"),
                     cost, pp);
        }
        return -1;
    }

    sqlite3_stmt *s_upd = NULL;
    if (sqlite3_prepare_v2(conn, "UPDATE nations SET political_power = political_power - ?1 WHERE id = ?2;", -1, &s_upd, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_double(s_upd, 1, cost);
    sqlite3_bind_int(s_upd, 2, nation_id);
    int rc = sqlite3_step(s_upd) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(s_upd);
    return rc;
}

static void call_allies_to_war(HoIDB *db, int attacker_id, int defender_id) {
    if (!db || attacker_id <= 0 || defender_id <= 0 || attacker_id == defender_id) {
        return;
    }

    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0 || ncount <= 0) {
        return;
    }
    int limit = ncount < 64 ? ncount : 64;
    sqlite3 *conn = db_raw_handle(db);

    bool alive[64];
    sqlite3_stmt *stmt_alive = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT COUNT(*) FROM provinces WHERE controller_id = ?1;",
            -1, &stmt_alive, NULL) != SQLITE_OK) {
        return;
    }
    for (int i = 0; i < limit; i++) {
        alive[i] = false;
        sqlite3_reset(stmt_alive);
        sqlite3_bind_int(stmt_alive, 1, nations[i].id);
        if (sqlite3_step(stmt_alive) == SQLITE_ROW && sqlite3_column_int(stmt_alive, 0) > 0) {
            alive[i] = true;
        }
    }
    sqlite3_finalize(stmt_alive);

    sqlite3_stmt *stmt_allies = NULL;
    sqlite3_stmt *stmt_war = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT CASE WHEN nation_a_id = ?1 THEN nation_b_id ELSE nation_a_id END "
            "FROM diplomacy "
            "WHERE relation_type = 'ALLIANCE' AND (nation_a_id = ?1 OR nation_b_id = ?1);",
            -1, &stmt_allies, NULL) != SQLITE_OK) {
        return;
    }
    int cur_day = 1;
    db_get_game_day(db, &cur_day);
    if (sqlite3_prepare_v2(conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion, war_start_day) "
            "VALUES (?1, ?2, 'WAR', -100, ?3) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET "
            "relation_type = 'WAR', opinion = -100, "
            "war_start_day = CASE WHEN diplomacy.relation_type = 'WAR' AND diplomacy.war_start_day > 0 "
            "THEN diplomacy.war_start_day ELSE excluded.war_start_day END;",
            -1, &stmt_war, NULL) != SQLITE_OK) {
        sqlite3_finalize(stmt_allies);
        return;
    }

    int q_a[1024];
    int q_b[1024];
    int q_head = 0;
    int q_tail = 0;
    q_a[q_tail] = attacker_id;
    q_b[q_tail] = defender_id;
    q_tail++;

    while (q_head < q_tail) {
        int cur_att = q_a[q_head];
        int cur_def = q_b[q_head];
        q_head++;

        for (int side = 0; side < 2; side++) {
            int lead_id = (side == 0) ? cur_def : cur_att;
            int enemy_id = (side == 0) ? cur_att : cur_def;
            int lead_idx = find_nation_idx(nations, limit, lead_id);
            int enemy_idx = find_nation_idx(nations, limit, enemy_id);
            if (lead_idx < 0 || enemy_idx < 0 || nations[lead_idx].is_player) {
                continue;
            }

            int allies[64];
            int ally_cnt = 0;
            sqlite3_reset(stmt_allies);
            sqlite3_bind_int(stmt_allies, 1, lead_id);
            while (sqlite3_step(stmt_allies) == SQLITE_ROW && ally_cnt < 64) {
                allies[ally_cnt++] = sqlite3_column_int(stmt_allies, 0);
            }
            sqlite3_reset(stmt_allies);

            for (int k = 0; k < ally_cnt; k++) {
                int ally_id = allies[k];
                if (ally_id <= 0 || ally_id == enemy_id || ally_id == lead_id) {
                    continue;
                }
                int ally_idx = find_nation_idx(nations, limit, ally_id);
                if (ally_idx < 0 || !alive[ally_idx]) {
                    continue;
                }

                char rel[16] = {0};
                if (db_get_diplomacy_relation(db, ally_id, enemy_id, rel, sizeof(rel)) != 0) {
                    continue;
                }
                if (strcmp(rel, "WAR") == 0 || strcmp(rel, "ALLIANCE") == 0) {
                    continue;
                }

                int a = ally_id < enemy_id ? ally_id : enemy_id;
                int b = ally_id < enemy_id ? enemy_id : ally_id;
                sqlite3_reset(stmt_war);
                sqlite3_bind_int(stmt_war, 1, a);
                sqlite3_bind_int(stmt_war, 2, b);
                sqlite3_bind_int(stmt_war, 3, cur_day);
                if (sqlite3_step(stmt_war) == SQLITE_DONE) {
                    char desc[192];
                    snprintf(desc, sizeof(desc), "%s joins the war alongside %s against %s",
                             nations[ally_idx].name, nations[lead_idx].name, nations[enemy_idx].name);
                    log_event(db, "WAR", desc);
                    if (q_tail < 1024) {
                        q_a[q_tail] = enemy_id;
                        q_b[q_tail] = ally_id;
                        q_tail++;
                    }
                }
                sqlite3_reset(stmt_war);
            }
        }
    }

    sqlite3_finalize(stmt_allies);
    sqlite3_finalize(stmt_war);
}

static void sync_alliance_bloc(HoIDB *db, int a_id, int b_id) {
    if (!db || a_id <= 0 || b_id <= 0 || a_id == b_id) {
        return;
    }

    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0 || ncount <= 0) {
        return;
    }
    int limit = ncount < 64 ? ncount : 64;
    sqlite3 *conn = db_raw_handle(db);

    bool alive[64];
    sqlite3_stmt *stmt_alive = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT COUNT(*) FROM provinces WHERE controller_id = ?1;",
            -1, &stmt_alive, NULL) != SQLITE_OK) {
        return;
    }
    for (int i = 0; i < limit; i++) {
        alive[i] = false;
        sqlite3_reset(stmt_alive);
        sqlite3_bind_int(stmt_alive, 1, nations[i].id);
        if (sqlite3_step(stmt_alive) == SQLITE_ROW && sqlite3_column_int(stmt_alive, 0) > 0) {
            alive[i] = true;
        }
    }
    sqlite3_finalize(stmt_alive);

    int a_idx = find_nation_idx(nations, limit, a_id);
    int b_idx = find_nation_idx(nations, limit, b_id);
    if (a_idx < 0 || b_idx < 0 || !alive[a_idx] || !alive[b_idx]) {
        return;
    }

    bool in_bloc[64];
    for (int i = 0; i < limit; i++) {
        in_bloc[i] = false;
    }
    int q[64];
    int q_head = 0;
    int q_tail = 0;
    in_bloc[a_idx] = true;
    q[q_tail++] = a_idx;
    if (!in_bloc[b_idx]) {
        in_bloc[b_idx] = true;
        q[q_tail++] = b_idx;
    }

    sqlite3_stmt *stmt_allies = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT CASE WHEN nation_a_id = ?1 THEN nation_b_id ELSE nation_a_id END "
            "FROM diplomacy "
            "WHERE relation_type = 'ALLIANCE' AND (nation_a_id = ?1 OR nation_b_id = ?1);",
            -1, &stmt_allies, NULL) != SQLITE_OK) {
        return;
    }

    while (q_head < q_tail) {
        int cur_idx = q[q_head++];
        int cur_id = nations[cur_idx].id;
        sqlite3_reset(stmt_allies);
        sqlite3_bind_int(stmt_allies, 1, cur_id);
        while (sqlite3_step(stmt_allies) == SQLITE_ROW) {
            int ally_id = sqlite3_column_int(stmt_allies, 0);
            int ally_idx = find_nation_idx(nations, limit, ally_id);
            if (ally_idx >= 0 && alive[ally_idx] && !in_bloc[ally_idx] && q_tail < 64) {
                in_bloc[ally_idx] = true;
                q[q_tail++] = ally_idx;
            }
        }
        sqlite3_reset(stmt_allies);
    }
    sqlite3_finalize(stmt_allies);

    sqlite3_stmt *stmt_ally_ins = NULL;
    if (sqlite3_prepare_v2(conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) "
            "VALUES (?1, ?2, 'ALLIANCE', 75) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET "
            "relation_type = 'ALLIANCE', opinion = MAX(diplomacy.opinion, 75);",
            -1, &stmt_ally_ins, NULL) == SQLITE_OK) {
        for (int i = 0; i < q_tail; i++) {
            for (int j = i + 1; j < q_tail; j++) {
                int id1 = nations[q[i]].id;
                int id2 = nations[q[j]].id;
                char rel[16] = {0};
                if (db_get_diplomacy_relation(db, id1, id2, rel, sizeof(rel)) != 0) {
                    continue;
                }
                if (strcmp(rel, "WAR") == 0 || strcmp(rel, "ALLIANCE") == 0) {
                    continue;
                }
                int lo = id1 < id2 ? id1 : id2;
                int hi = id1 < id2 ? id2 : id1;
                sqlite3_reset(stmt_ally_ins);
                sqlite3_bind_int(stmt_ally_ins, 1, lo);
                sqlite3_bind_int(stmt_ally_ins, 2, hi);
                sqlite3_step(stmt_ally_ins);
            }
        }
        sqlite3_finalize(stmt_ally_ins);
    }

    int war_a[128];
    int war_b[128];
    int war_cnt = 0;
    sqlite3_stmt *stmt_war = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT nation_a_id, nation_b_id FROM diplomacy WHERE relation_type = 'WAR';",
            -1, &stmt_war, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt_war) == SQLITE_ROW && war_cnt < 128) {
            war_a[war_cnt] = sqlite3_column_int(stmt_war, 0);
            war_b[war_cnt] = sqlite3_column_int(stmt_war, 1);
            war_cnt++;
        }
        sqlite3_finalize(stmt_war);
    }

    for (int w = 0; w < war_cnt; w++) {
        int ia = find_nation_idx(nations, limit, war_a[w]);
        int ib = find_nation_idx(nations, limit, war_b[w]);
        if ((ia >= 0 && in_bloc[ia]) || (ib >= 0 && in_bloc[ib])) {
            call_allies_to_war(db, war_a[w], war_b[w]);
        }
    }
}

int engine_set_diplomacy(HoIDB *db,
                         int actor_id,
                         int target_id,
                         const char *action,
                         char *out_msg,
                         size_t msg_sz) {
    if (!db || !action || actor_id <= 0 || target_id <= 0 || actor_id == target_id) {
        return -1;
    }

    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) return -1;
    int ai = find_nation_idx(nations, ncount, actor_id);
    int ti = find_nation_idx(nations, ncount, target_id);
    if (ai < 0 || ti < 0) return -1;

    DbNationEconomy target_econ = {0};
    if (db_get_nation_economy(db, target_id, &target_econ) == 0 && target_econ.provinces_controlled == 0) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, et("%s has capitulated", "Страна (%s) уже капитулировала"), nations[ti].tag);
        }
        return -1;
    }

    char cur_rel[16] = {0};
    if (db_get_diplomacy_relation(db, actor_id, target_id, cur_rel, sizeof(cur_rel)) != 0) return -1;

    double pp_cost = 15.0;
    const char *new_rel = cur_rel;
    int new_opinion_delta = 0;
    int set_opinion = -999;

    if (strcmp(action, "WAR") == 0) {
        if (strcmp(cur_rel, "WAR") == 0) {
            if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, et("Already at war with %s", "Уже война с %s"), nations[ti].tag);
            return -1;
        }
        pp_cost = 20.0;
        new_rel = "WAR";
        set_opinion = -100;
    } else if (strcmp(action, "ALLIANCE") == 0) {
        if (strcmp(cur_rel, "WAR") == 0) {
            if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, et("At war with %s", "Вы воюете с %s"), nations[ti].tag);
            return -1;
        }
        if (strcmp(cur_rel, "ALLIANCE") == 0) {
            if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, et("Already allied with %s", "Уже союз с %s"), nations[ti].tag);
            return -1;
        }
        pp_cost = 30.0;
        new_rel = "ALLIANCE";
        set_opinion = 75;
    } else if (strcmp(action, "PEACE") == 0) {
        return engine_request_white_peace(db, actor_id, target_id, out_msg, msg_sz);
    } else if (strcmp(action, "IMPROVE") == 0) {
        pp_cost = 15.0;
        new_rel = (strcmp(cur_rel, "SELF") == 0) ? "NEUTRAL" : cur_rel;
        new_opinion_delta = 25;
    } else {
        return -1;
    }

    if (db_begin(db) != 0) return -1;

    if (spend_political_power(db, actor_id, pp_cost, out_msg, msg_sz) != 0) {
        db_rollback(db);
        return -1;
    }

    int a = actor_id < target_id ? actor_id : target_id;
    int b = actor_id < target_id ? target_id : actor_id;
    sqlite3 *conn = db_raw_handle(db);
    sqlite3_stmt *stmt = NULL;

    if (new_opinion_delta != 0) {
        const char *sql =
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) "
            "VALUES (?1, ?2, ?3, ?4) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET "
            "opinion = MIN(100, diplomacy.opinion + ?4);";
        if (sqlite3_prepare_v2(conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
            db_rollback(db);
            return -1;
        }
        sqlite3_bind_int(stmt, 1, a);
        sqlite3_bind_int(stmt, 2, b);
        sqlite3_bind_text(stmt, 3, new_rel, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 4, new_opinion_delta);
    } else {
        const char *sql =
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) "
            "VALUES (?1, ?2, ?3, ?4) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET "
            "relation_type = excluded.relation_type, opinion = excluded.opinion;";
        if (sqlite3_prepare_v2(conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
            db_rollback(db);
            return -1;
        }
        sqlite3_bind_int(stmt, 1, a);
        sqlite3_bind_int(stmt, 2, b);
        sqlite3_bind_text(stmt, 3, new_rel, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 4, set_opinion);
    }

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        db_rollback(db);
        return -1;
    }

    if (strcmp(action, "PEACE") == 0) {
        sqlite3_stmt *s_halt = NULL;
        if (sqlite3_prepare_v2(conn,
                "UPDATE units SET target_province_id = NULL, move_progress = 0.0 "
                "WHERE (nation_id = ?1 AND target_province_id IN (SELECT id FROM provinces WHERE controller_id = ?2)) "
                "   OR (nation_id = ?2 AND target_province_id IN (SELECT id FROM provinces WHERE controller_id = ?1));",
                -1, &s_halt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_halt, 1, actor_id);
            sqlite3_bind_int(s_halt, 2, target_id);
            sqlite3_step(s_halt);
            sqlite3_finalize(s_halt);
        }
    }

    if (strcmp(action, "IMPROVE") != 0) {
        char desc[160];
        if (strcmp(action, "WAR") == 0) {
            snprintf(desc, sizeof(desc), "%s declared war on %s!", nations[ai].name, nations[ti].name);
        } else if (strcmp(action, "ALLIANCE") == 0) {
            snprintf(desc, sizeof(desc), "%s formed an alliance with %s.", nations[ai].name, nations[ti].name);
        } else {
            snprintf(desc, sizeof(desc), "%s signed peace with %s.", nations[ai].name, nations[ti].name);
        }
        log_event(db, action, desc);
        int reg = db_province_region_id(nations[ti].capital_province_id);
        if (strcmp(action, "WAR") == 0) {
            int cur_day = 1;
            db_get_game_day(db, &cur_day);
            db_set_war_start_day(conn, actor_id, target_id, cur_day);
            add_region_escalation(db, reg, 16.0);
            add_nation_threat(db, actor_id, 14.0);
            
            if (!nations[ti].rally_bonus_applied) {
                sqlite3_stmt *sr = NULL;
                if (sqlite3_prepare_v2(conn,
                        "UPDATE nations SET resolve_base = MIN(100.0, resolve_base + 5.0), "
                        "morale = MIN(100.0, morale + 2.5), rally_bonus_applied = 1 WHERE id = ?1;",
                        -1, &sr, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(sr, 1, target_id);
                    sqlite3_step(sr);
                    sqlite3_finalize(sr);
                }
                char rdesc[160];
                snprintf(rdesc, sizeof(rdesc), "%s rallied in defense (+5.0 resolve)", nations[ti].tag);
                log_event(db, "MORALE", rdesc);
            }
            call_allies_to_war(db, actor_id, target_id);
        } else if (strcmp(action, "PEACE") == 0) {
            add_region_escalation(db, reg, -8.0);
            add_nation_threat(db, actor_id, -4.0);
        } else if (strcmp(action, "ALLIANCE") == 0) {
            add_region_escalation(db, reg, 4.0);
            add_nation_threat(db, actor_id, 2.0);
            sync_alliance_bloc(db, actor_id, target_id);
        }
    }

    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }

    if (out_msg && msg_sz > 0) {
        if (g_engine_ru) {
            const char *act_ru = strcmp(action, "WAR") == 0 ? "объявлена война"
                               : strcmp(action, "ALLIANCE") == 0 ? "заключён союз"
                               : strcmp(action, "PEACE") == 0 ? "подписан мир"
                               : "улучшены отношения";
            snprintf(out_msg, msg_sz, "%s: %s", nations[ti].tag, act_ru);
        } else {
            snprintf(out_msg, msg_sz, "%s -> %s: %s", nations[ai].tag, nations[ti].tag, action);
        }
    }
    return 0;
}

int engine_adjust_production(HoIDB *db,
                             int nation_id,
                             int line_id,
                             int delta,
                             char *out_msg,
                             size_t msg_sz) {
    if (!db || (delta != 1 && delta != -1)) return -1;

    DbNationEconomy econ = {0};
    if (db_get_nation_economy(db, nation_id, &econ) != 0) return -1;

    if (delta > 0 && econ.assigned_mil_factories >= econ.factories_mil) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz,
                     et("All %d MIL factories assigned", "Все военные заводы заняты (%d)"),
                     econ.factories_mil);
        }
        return -1;
    }

    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "UPDATE production_lines "
            "SET factories_assigned = MAX(0, factories_assigned + ?1) "
            "WHERE id = ?2 AND nation_id = ?3;",
            -1, &stmt, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, delta);
    sqlite3_bind_int(stmt, 2, line_id);
    sqlite3_bind_int(stmt, 3, nation_id);
    int ok = sqlite3_step(stmt) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(stmt);

    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, "%s",
                 delta > 0 ? et("Assigned +1 MIL factory", "Назначен +1 военный завод")
                           : et("Removed 1 MIL factory", "Снят 1 военный завод"));
    }
    return 0;
}

int engine_add_production_line(HoIDB *db,
                               int nation_id,
                               int template_id,
                               char *out_msg,
                               size_t msg_sz) {
    if (!db || nation_id <= 0 || template_id <= 0) return -1;

    DbNationEconomy econ = {0};
    if (db_get_nation_economy(db, nation_id, &econ) != 0) return -1;
    int assign = (econ.assigned_mil_factories < econ.factories_mil) ? 1 : 0;

    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "INSERT INTO production_lines (nation_id, template_id, factories_assigned, progress) "
            "VALUES (?1, ?2, ?3, 0.0);",
            -1, &stmt, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_int(stmt, 2, template_id);
    sqlite3_bind_int(stmt, 3, assign);
    int ok = sqlite3_step(stmt) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(stmt);

    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, "%s",
                 assign ? et("Added production line (+1 MIL)", "Линия добавлена (+1 ВЗ)")
                        : et("Added production line (0 MIL free)", "Линия добавлена (нет свободных ВЗ)"));
    }
    return 0;
}

int engine_remove_production_line(HoIDB *db,
                                  int nation_id,
                                  int line_id,
                                  char *out_msg,
                                  size_t msg_sz) {
    if (!db) return -1;
    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "DELETE FROM production_lines WHERE id = ?1 AND nation_id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, line_id);
    sqlite3_bind_int(stmt, 2, nation_id);
    int ok = sqlite3_step(stmt) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(stmt);
    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Removed production line", "Линия производства удалена"));
    return 0;
}

void engine_recalc_template_stats(DbUnitTemplate *tpl) {
    if (!tpl) return;
    double inf = (double)tpl->req_inf_kit / 100.0;
    double trk = (double)tpl->req_truck / 10.0;
    double tnk = (double)tpl->req_tank / 10.0;

    tpl->soft_attack  = 4.0 + inf * 1.8 + trk * 1.0 + tnk * 2.2;
    tpl->soft_defense = 6.0 + inf * 2.4 + trk * 0.9 + tnk * 1.4;
    tpl->hard_attack  = 1.0 + inf * 0.35 + trk * 0.4 + tnk * 4.5;
    tpl->hard_defense = 2.0 + inf * 0.55 + trk * 0.6 + tnk * 3.8;
    tpl->max_hp       = 60.0 + inf * 6.0 + trk * 3.0 + tnk * 5.0;

    double org = 42.0 + inf * 2.0 + trk * 1.2 - tnk * 1.8;
    if (org < 30.0) org = 30.0;
    if (org > 75.0) org = 75.0;
    tpl->max_org = org;

    tpl->supply_use = 0.4 + inf * 0.08 + trk * 0.14 + tnk * 0.25;
    tpl->attack     = tpl->soft_attack * 0.65 + tpl->hard_attack * 0.35;
    tpl->defense    = tpl->soft_defense * 0.65 + tpl->hard_defense * 0.35;
    tpl->prod_cost  = inf * 6.0 + trk * 8.0 + tnk * 18.0;
    tpl->speed      = template_speed_mult_from_req(tpl->req_inf_kit, tpl->req_truck, tpl->req_tank);
}

static double unit_hardness(int req_inf_kit, int req_tank) {
    if (req_tank <= 0) return 0.0;
    double h = (double)req_tank * 1.2 / ((double)req_tank * 1.2 + (double)req_inf_kit * 0.08 + 1.0);
    if (h < 0.0) h = 0.0;
    if (h > 0.85) h = 0.85;
    return h;
}

static void record_unit_losses(HoIDB *db, const DbUnit *u, double hp_lost, int div_lost) {
    if (hp_lost <= 0.0 && div_lost <= 0) return;
    int mp_lost = (int)(hp_lost * 100.0 + 0.5);
    int inf_lost = mp_lost; 
    double max_hp = u->max_hp > 1.0 ? u->max_hp : 100.0;
    double frac = hp_lost / max_hp;
    int trk_lost = u->req_truck > 0 ? (int)(frac * (double)u->req_truck + 0.5) : 0;
    int tnk_lost = u->req_tank > 0 ? (int)(frac * (double)u->req_tank + 0.5) : 0;

    if (mp_lost > 0 || div_lost > 0) {
        db_add_casualties(db, u->nation_id, mp_lost, div_lost);
    }
    if (mp_lost > 0) {
        sqlite3_stmt *sr = NULL;
        if (sqlite3_prepare_v2(db_raw_handle(db),
                "UPDATE nations SET recent_casualties = recent_casualties + ?1 WHERE id = ?2;",
                -1, &sr, NULL) == SQLITE_OK) {
            sqlite3_bind_double(sr, 1, (double)mp_lost);
            sqlite3_bind_int(sr, 2, u->nation_id);
            sqlite3_step(sr);
            sqlite3_finalize(sr);
        }
    }
    if (inf_lost > 0 || trk_lost > 0 || tnk_lost > 0) {
        db_add_equipment_casualties(db, u->nation_id, inf_lost, trk_lost, tnk_lost);
    }
}

int engine_adjust_equip_production(HoIDB *db,
                                   int nation_id,
                                   const char *equip_type,
                                   int delta,
                                   char *out_msg,
                                   size_t msg_sz) {
    if (!db || nation_id <= 0 || !equip_type || delta == 0) return -1;
    if (strcmp(equip_type, "INF_KIT") != 0 &&
        strcmp(equip_type, "TRUCK") != 0 &&
        strcmp(equip_type, "TANK") != 0 &&
        strcmp(equip_type, "FIGHTER") != 0 &&
        strcmp(equip_type, "CAS") != 0 &&
        strcmp(equip_type, "STRAT") != 0) {
        return -1;
    }

    DbNationEconomy econ = {0};
    if (db_get_nation_economy(db, nation_id, &econ) != 0) return -1;

    sqlite3 *conn = db_raw_handle(db);
    int cur = 0;
    sqlite3_stmt *s_get = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT factories_assigned FROM equipment_production WHERE nation_id = ?1 AND equip_type = ?2;",
            -1, &s_get, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(s_get, 1, nation_id);
    sqlite3_bind_text(s_get, 2, equip_type, -1, SQLITE_STATIC);
    if (sqlite3_step(s_get) == SQLITE_ROW) {
        cur = sqlite3_column_int(s_get, 0);
    }
    sqlite3_finalize(s_get);

    int next = cur + delta;
    if (next < 0) next = 0;
    int free_mil = econ.factories_mil - econ.assigned_mil_factories;
    if (next - cur > free_mil) {
        next = cur + (free_mil > 0 ? free_mil : 0);
    }
    if (next == cur) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     delta > 0 ? et("No free MIL factories", "Нет свободных военных заводов")
                               : et("Already 0 MIL assigned", "Уже назначено 0 ВЗ"));
        }
        return -1;
    }

    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *s_upd = NULL;
    if (sqlite3_prepare_v2(conn,
            "INSERT INTO equipment_production (nation_id, equip_type, factories_assigned) "
            "VALUES (?1, ?2, ?3) "
            "ON CONFLICT(nation_id, equip_type) DO UPDATE SET factories_assigned = excluded.factories_assigned;",
            -1, &s_upd, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(s_upd, 1, nation_id);
    sqlite3_bind_text(s_upd, 2, equip_type, -1, SQLITE_STATIC);
    sqlite3_bind_int(s_upd, 3, next);
    int ok = sqlite3_step(s_upd) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(s_upd);

    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        double rate = (double)next * db_equip_output_per_factory(equip_type);
        snprintf(out_msg, msg_sz,
                 et("Assigned %d MIL (%.1f/day)", "Назначено %d ВЗ (%.1f/день)"),
                 next, rate);
    }
    return 0;
}

int engine_adjust_template_equip(HoIDB *db,
                                 int template_id,
                                 const char *equip_type,
                                 int delta,
                                 char *out_msg,
                                 size_t msg_sz) {
    if (!db || template_id <= 0 || !equip_type || delta == 0) return -1;

    DbUnitTemplate tpls[16];
    int tcount = 0;
    if (db_load_unit_templates(db, tpls, 16, &tcount) != 0) return -1;
    int idx = -1;
    for (int i = 0; i < tcount; i++) {
        if (tpls[i].id == template_id) { idx = i; break; }
    }
    if (idx < 0) return -1;

    DbUnitTemplate t = tpls[idx];
    if (strcmp(equip_type, "INF_KIT") == 0) {
        int next = t.req_inf_kit + delta * 100;
        if (next < 200) next = 200;
        if (next > 2000) next = 2000;
        t.req_inf_kit = next;
    } else if (strcmp(equip_type, "TRUCK") == 0) {
        int next = t.req_truck + delta * 10;
        if (next < 0) next = 0;
        if (next > 200) next = 200;
        t.req_truck = next;
    } else if (strcmp(equip_type, "TANK") == 0) {
        int next = t.req_tank + delta * 10;
        if (next < 0) next = 0;
        if (next > 200) next = 200;
        t.req_tank = next;
    } else {
        return -1;
    }

    engine_recalc_template_stats(&t);
    if (db_begin(db) != 0) return -1;
    if (db_update_unit_template(db, &t) != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, "%s", et("Template updated", "Шаблон обновлён"));
    }
    return 0;
}

int engine_recruit_division(HoIDB *db,
                            int nation_id,
                            int template_id,
                            int province_id,
                            char *out_msg,
                            size_t msg_sz) {
    return engine_queue_training(db, nation_id, template_id, province_id, out_msg, msg_sz);
}

static int resolve_deploy_province(const DbNation *n, const DbProvince *provs, int pcount,
                                   int preferred_pid, int fallback_pid) {
    if (preferred_pid > 0) {
        int i = find_province_idx(provs, pcount, preferred_pid);
        if (i >= 0 && provs[i].controller_id == n->id) return provs[i].id;
    }
    if (fallback_pid > 0) {
        int i = find_province_idx(provs, pcount, fallback_pid);
        if (i >= 0 && provs[i].controller_id == n->id) return provs[i].id;
    }
    int cap_i = find_province_idx(provs, pcount, n->capital_province_id);
    if (cap_i >= 0 && provs[cap_i].controller_id == n->id) return provs[cap_i].id;
    for (int i = 0; i < pcount; i++) {
        if (provs[i].controller_id == n->id) return provs[i].id;
    }
    return 0;
}

static int queue_training_core(HoIDB *db,
                               int nation_id,
                               int template_id,
                               int deploy_province_id,
                               bool manage_tx,
                               char *out_msg,
                               size_t msg_sz) {
    if (!db || nation_id <= 0 || template_id <= 0) return -1;

    DbNation nations[64];
    int ncount = 0;
    DbProvince provs[256];
    int pcount = 0;
    DbUnitTemplate tpls[16];
    int tcount = 0;
    DbEquipmentStock stock = {0};

    if (db_load_nations(db, nations, 64, &ncount) != 0 ||
        db_load_provinces(db, provs, 256, &pcount) != 0 ||
        db_load_unit_templates_for_nation(db, nation_id, tpls, 16, &tcount) != 0 ||
        db_get_equipment_stock(db, nation_id, &stock) != 0) {
        return -1;
    }

    int ni = find_nation_idx(nations, ncount, nation_id);
    if (ni < 0) return -1;

    const DbUnitTemplate *tpl = NULL;
    for (int i = 0; i < tcount; i++) {
        if (tpls[i].id == template_id) { tpl = &tpls[i]; break; }
    }
    if (!tpl) return -1;

    int req_mp = tpl->req_manpower > 0 ? tpl->req_manpower : 10000;
    if (nations[ni].manpower < req_mp) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz,
                     et("Need %d manpower to train division", "Нужно %d резерва для обучения"),
                     req_mp);
        }
        return -1;
    }

    int deploy_pid = resolve_deploy_province(&nations[ni], provs, pcount, deploy_province_id, 0);
    if (deploy_pid == 0) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("No controlled province for deployment", "Нет контролируемой провинции"));
        }
        return -1;
    }

    int avail_inf = (int)stock.inf_kit;
    int avail_trk = (int)stock.trucks;
    int avail_tnk = (int)stock.tanks;
    if (avail_inf < 0) avail_inf = 0;
    if (avail_trk < 0) avail_trk = 0;
    if (avail_tnk < 0) avail_tnk = 0;

    int take_inf = avail_inf < tpl->req_inf_kit ? avail_inf : tpl->req_inf_kit;
    int take_trk = avail_trk < tpl->req_truck ? avail_trk : tpl->req_truck;
    int take_tnk = avail_tnk < tpl->req_tank ? avail_tnk : tpl->req_tank;

    bool fully_equipped = (take_inf >= tpl->req_inf_kit &&
                           take_trk >= tpl->req_truck &&
                           take_tnk >= tpl->req_tank);

    int day = 1;
    db_get_game_day(db, &day);

    if (manage_tx && db_begin(db) != 0) return -1;
    sqlite3 *conn = db_raw_handle(db);

    sqlite3_stmt *s_ins = NULL, *s_mp = NULL, *s_eq = NULL;
    if (sqlite3_prepare_v2(conn,
            "INSERT INTO training_queue "
            "(nation_id, template_id, deploy_province_id, alloc_inf_kit, alloc_truck, alloc_tank, "
            " req_inf_kit, req_truck, req_tank, training_progress, created_day) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, 0.0, ?10);",
            -1, &s_ins, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(conn,
            "UPDATE nations SET manpower = manpower - ?2 WHERE id = ?1;",
            -1, &s_mp, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(conn,
            "UPDATE equipment_stockpile "
            "SET inf_kit = MAX(0.0, inf_kit - ?1), "
            "    trucks  = MAX(0.0, trucks  - ?2), "
            "    tanks   = MAX(0.0, tanks   - ?3) "
            "WHERE nation_id = ?4;",
            -1, &s_eq, NULL) != SQLITE_OK) {
        sqlite3_finalize(s_ins);
        sqlite3_finalize(s_mp);
        sqlite3_finalize(s_eq);
        if (manage_tx) db_rollback(db);
        return -1;
    }

    sqlite3_bind_int(s_ins, 1, nation_id);
    sqlite3_bind_int(s_ins, 2, template_id);
    sqlite3_bind_int(s_ins, 3, deploy_pid);
    sqlite3_bind_int(s_ins, 4, take_inf);
    sqlite3_bind_int(s_ins, 5, take_trk);
    sqlite3_bind_int(s_ins, 6, take_tnk);
    sqlite3_bind_int(s_ins, 7, tpl->req_inf_kit);
    sqlite3_bind_int(s_ins, 8, tpl->req_truck);
    sqlite3_bind_int(s_ins, 9, tpl->req_tank);
    sqlite3_bind_int(s_ins, 10, day);

    sqlite3_bind_int(s_mp, 1, nation_id);
    sqlite3_bind_int(s_mp, 2, req_mp);

    sqlite3_bind_double(s_eq, 1, (double)take_inf);
    sqlite3_bind_double(s_eq, 2, (double)take_trk);
    sqlite3_bind_double(s_eq, 3, (double)take_tnk);
    sqlite3_bind_int(s_eq, 4, nation_id);

    int ok = (sqlite3_step(s_ins) == SQLITE_DONE &&
              sqlite3_step(s_mp) == SQLITE_DONE &&
              sqlite3_step(s_eq) == SQLITE_DONE) ? 0 : -1;
    sqlite3_finalize(s_ins);
    sqlite3_finalize(s_mp);
    sqlite3_finalize(s_eq);

    if (ok != 0 || (manage_tx && db_commit(db) != 0)) {
        if (manage_tx) db_rollback(db);
        return -1;
    }

    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, "%s",
                 fully_equipped
                     ? et("Training started (deploy at >= 20%)", "Обучение начато (выпуск с 20%)")
                     : et("Queued: waiting for equipment", "В очереди: ожидание снаряжения"));
    }
    return 0;
}

int engine_queue_training(HoIDB *db,
                          int nation_id,
                          int template_id,
                          int deploy_province_id,
                          char *out_msg,
                          size_t msg_sz) {
    return queue_training_core(db, nation_id, template_id, deploy_province_id, true, out_msg, msg_sz);
}

int engine_deploy_training(HoIDB *db,
                           int nation_id,
                           int queue_id,
                           int preferred_province_id,
                           int *out_province_id,
                           int *out_unit_id,
                           char *out_msg,
                           size_t msg_sz) {
    if (!db || nation_id <= 0 || queue_id <= 0) return -1;
    if (out_province_id) *out_province_id = 0;
    if (out_unit_id) *out_unit_id = 0;

    DbTrainingItem q[64];
    int qcount = 0;
    if (db_load_training_queue(db, nation_id, q, 64, &qcount) != 0) return -1;

    int qi = -1;
    for (int i = 0; i < qcount; i++) {
        if (q[i].id == queue_id) { qi = i; break; }
    }
    if (qi < 0) return -1;
    const DbTrainingItem *it = &q[qi];

    bool fully_equipped = (it->alloc_inf_kit >= it->req_inf_kit &&
                           it->alloc_truck >= it->req_truck &&
                           it->alloc_tank >= it->req_tank);
    if (!fully_equipped) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("Cannot deploy: waiting for equipment", "Нельзя развернуть: не хватает снаряжения"));
        }
        return -1;
    }
    if (it->training_progress < 20.0) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz,
                     et("Need 20%% basic training (now %.0f%%)", "Нужно 20%% КМБ (сейчас %.0f%%)"),
                     it->training_progress);
        }
        return -1;
    }

    DbNation nations[64];
    int ncount = 0;
    DbProvince provs[256];
    int pcount = 0;
    DbUnitTemplate tpls[16];
    int tcount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0 ||
        db_load_provinces(db, provs, 256, &pcount) != 0 ||
        db_load_unit_templates(db, tpls, 16, &tcount) != 0) {
        return -1;
    }

    int ni = find_nation_idx(nations, ncount, nation_id);
    if (ni < 0) return -1;

    const DbUnitTemplate *tpl = NULL;
    for (int i = 0; i < tcount; i++) {
        if (tpls[i].id == it->template_id) { tpl = &tpls[i]; break; }
    }
    if (!tpl) return -1;

    int deploy_pid = resolve_deploy_province(&nations[ni], provs, pcount,
                                             preferred_province_id, it->deploy_province_id);
    if (deploy_pid == 0) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("No controlled province for deployment", "Нет контролируемой провинции"));
        }
        return -1;
    }

    double tr = it->training_progress / 100.0;
    if (tr > 1.0) tr = 1.0;
    double start_org = tpl->max_org * (0.35 + 0.65 * tr);
    double start_hp  = tpl->max_hp  * (0.60 + 0.40 * tr);

    if (db_begin(db) != 0) return -1;
    sqlite3 *conn = db_raw_handle(db);

    sqlite3_stmt *s_ins = NULL, *s_del = NULL;
    if (sqlite3_prepare_v2(conn,
            "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) "
            "VALUES (?1, ?2, ?3, NULL, 0.0, ?4, ?5, 1.0, 0);",
            -1, &s_ins, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(conn,
            "DELETE FROM training_queue WHERE id = ?1 AND nation_id = ?2;",
            -1, &s_del, NULL) != SQLITE_OK) {
        sqlite3_finalize(s_ins);
        sqlite3_finalize(s_del);
        db_rollback(db);
        return -1;
    }

    sqlite3_bind_int(s_ins, 1, nation_id);
    sqlite3_bind_int(s_ins, 2, it->template_id);
    sqlite3_bind_int(s_ins, 3, deploy_pid);
    sqlite3_bind_double(s_ins, 4, start_org);
    sqlite3_bind_double(s_ins, 5, start_hp);

    sqlite3_bind_int(s_del, 1, queue_id);
    sqlite3_bind_int(s_del, 2, nation_id);

    int ok = (sqlite3_step(s_ins) == SQLITE_DONE) ? 0 : -1;
    int new_uid = (int)sqlite3_last_insert_rowid(conn);
    if (ok == 0 && sqlite3_step(s_del) != SQLITE_DONE) ok = -1;
    sqlite3_finalize(s_ins);
    sqlite3_finalize(s_del);

    if (ok != 0 || db_update_supply(db, NULL) != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }

    if (out_province_id) *out_province_id = deploy_pid;
    if (out_unit_id) *out_unit_id = new_uid;

    int dp_idx = find_province_idx(provs, pcount, deploy_pid);
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz,
                 et("Deployed division #%d to %s", "Дивизия #%d развёрнута в %s"),
                 new_uid, dp_idx >= 0 ? provs[dp_idx].name : "capital");
    }
    return 0;
}

int engine_cancel_training(HoIDB *db,
                           int nation_id,
                           int queue_id,
                           char *out_msg,
                           size_t msg_sz) {
    if (!db || nation_id <= 0 || queue_id <= 0) return -1;

    DbTrainingItem q[64];
    int qcount = 0;
    if (db_load_training_queue(db, nation_id, q, 64, &qcount) != 0) return -1;
    int qi = -1;
    for (int i = 0; i < qcount; i++) {
        if (q[i].id == queue_id) { qi = i; break; }
    }
    if (qi < 0) return -1;
    const DbTrainingItem *it = &q[qi];

    if (db_begin(db) != 0) return -1;
    sqlite3 *conn = db_raw_handle(db);

    sqlite3_stmt *s_del = NULL, *s_mp = NULL, *s_eq = NULL;
    if (sqlite3_prepare_v2(conn, "DELETE FROM training_queue WHERE id = ?1 AND nation_id = ?2;", -1, &s_del, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(conn, "UPDATE nations SET manpower = manpower + 10000 WHERE id = ?1;", -1, &s_mp, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(conn,
            "UPDATE equipment_stockpile SET inf_kit = inf_kit + ?1, trucks = trucks + ?2, tanks = tanks + ?3 WHERE nation_id = ?4;",
            -1, &s_eq, NULL) != SQLITE_OK) {
        sqlite3_finalize(s_del);
        sqlite3_finalize(s_mp);
        sqlite3_finalize(s_eq);
        db_rollback(db);
        return -1;
    }

    sqlite3_bind_int(s_del, 1, queue_id);
    sqlite3_bind_int(s_del, 2, nation_id);
    sqlite3_bind_int(s_mp, 1, nation_id);
    sqlite3_bind_double(s_eq, 1, (double)it->alloc_inf_kit);
    sqlite3_bind_double(s_eq, 2, (double)it->alloc_truck);
    sqlite3_bind_double(s_eq, 3, (double)it->alloc_tank);
    sqlite3_bind_int(s_eq, 4, nation_id);

    int ok = (sqlite3_step(s_del) == SQLITE_DONE &&
              sqlite3_step(s_mp) == SQLITE_DONE &&
              sqlite3_step(s_eq) == SQLITE_DONE) ? 0 : -1;
    sqlite3_finalize(s_del);
    sqlite3_finalize(s_mp);
    sqlite3_finalize(s_eq);

    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, "%s",
                 et("Training canceled (manpower & gear refunded)", "Обучение отменено (ресурсы возвращены)"));
    }
    return 0;
}

int engine_province_slot_limit(sqlite3 *db, int nation_id, const char *terrain) {
    int base = 9;
    if (terrain) {
        if (strcmp(terrain, "URBAN") == 0) base = 12;
        else if (strcmp(terrain, "PLAINS") == 0) base = 10;
        else if (strcmp(terrain, "FOREST") == 0) base = 9;
        else if (strcmp(terrain, "MARSH") == 0) base = 7;
        else if (strcmp(terrain, "MOUNTAIN") == 0) base = 7;
    }
    int lvl = db ? db_get_nation_tech_level(db, nation_id, "INDUSTRY_SLOTS") : 0;
    if (lvl < 0) lvl = 0;
    return base + 2 * lvl;
}

static int tech_max_level(const char *tech_code) {
    if (tech_code && (strcmp(tech_code, "NAV_DD") == 0 ||
                      strcmp(tech_code, "NAV_BB") == 0 ||
                      strcmp(tech_code, "AIR_FIGHTER") == 0 ||
                      strcmp(tech_code, "AIR_CAS") == 0 ||
                      strcmp(tech_code, "AIR_STRAT") == 0)) {
        return 3;
    }
    return 5;
}

static double tech_daily_progress(const char *tech_code) {
    if (!tech_code) return 100.0 / 230.0;
    if (strcmp(tech_code, "MIL_INF_KIT") == 0) return 100.0 / 200.0;
    if (strcmp(tech_code, "MIL_TRUCK") == 0) return 100.0 / 230.0;
    if (strcmp(tech_code, "MIL_TANK") == 0) return 100.0 / 250.0;
    if (strcmp(tech_code, "INDUSTRY_SLOTS") == 0) return 100.0 / 270.0;
    if (strcmp(tech_code, "INDUSTRY_EFF") == 0) return 100.0 / 230.0;
    if (strcmp(tech_code, "NAV_DD") == 0) return 100.0 / 200.0;
    if (strcmp(tech_code, "NAV_BB") == 0) return 100.0 / 230.0;
    if (strcmp(tech_code, "AIR_FIGHTER") == 0) return 100.0 / 180.0;
    if (strcmp(tech_code, "AIR_CAS") == 0) return 100.0 / 200.0;
    if (strcmp(tech_code, "AIR_STRAT") == 0) return 100.0 / 220.0;
    return 100.0 / 230.0;
}

static bool is_valid_tech_code(const char *tech_code) {
    if (!tech_code) return false;
    return strcmp(tech_code, "MIL_INF_KIT") == 0 ||
           strcmp(tech_code, "MIL_TRUCK") == 0 ||
           strcmp(tech_code, "MIL_TANK") == 0 ||
           strcmp(tech_code, "INDUSTRY_SLOTS") == 0 ||
           strcmp(tech_code, "INDUSTRY_EFF") == 0 ||
           strcmp(tech_code, "NAV_DD") == 0 ||
           strcmp(tech_code, "NAV_BB") == 0 ||
           strcmp(tech_code, "AIR_FIGHTER") == 0 ||
           strcmp(tech_code, "AIR_CAS") == 0 ||
           strcmp(tech_code, "AIR_STRAT") == 0;
}

int engine_start_research(sqlite3 *db, int nation_id, const char *tech_code, char *msg, int msg_len) {
    if (!db || nation_id <= 0 || !is_valid_tech_code(tech_code)) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s",
                     et("Invalid technology code", "Неверный код технологии"));
        }
        return -1;
    }
    sqlite3_stmt *s_cap = NULL;
    if (sqlite3_prepare_v2(db, "SELECT is_capitulated FROM nations WHERE id = ?1;", -1, &s_cap, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_cap, 1, nation_id);
        int is_cap = 0;
        if (sqlite3_step(s_cap) == SQLITE_ROW) {
            is_cap = sqlite3_column_int(s_cap, 0);
        }
        sqlite3_finalize(s_cap);
        if (is_cap) {
            if (msg && msg_len > 0) {
                snprintf(msg, (size_t)msg_len, "%s",
                         et("Nation has capitulated", "Страна капитулировала"));
            }
            return -1;
        }
    }
    int level = 0;
    double progress = 0.0;
    if (db_get_nation_tech_entry(db, nation_id, tech_code, &level, &progress) != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s",
                     et("Failed to read technology state", "Ошибка чтения технологии"));
        }
        return -1;
    }
    int max_lvl = tech_max_level(tech_code);
    if (level >= max_lvl) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len,
                     et("Technology already at max level (%d)",
                        "Технология уже на макс. уровне (%d)"),
                     max_lvl);
        }
        return -1;
    }
    if (progress > 0.0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s",
                     et("Research already in progress", "Исследование уже идёт"));
        }
        return -1;
    }
    DbNationTech existing[16];
    int existing_cnt = 0;
    int active_cnt = 0;
    if (db_load_nation_techs(db, nation_id, existing, 16, &existing_cnt) == 0) {
        for (int i = 0; i < existing_cnt; i++) {
            if (existing[i].progress > 0.0) {
                active_cnt++;
            }
        }
    }
    if (active_cnt >= 5) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s",
                     et("All 5 research slots are occupied", "Все 5 ячеек исследования заняты"));
        }
        return -1;
    }
    if (db_set_nation_tech(db, nation_id, tech_code, level, 0.5) != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s",
                     et("Failed to start research", "Не удалось начать исследование"));
        }
        return -1;
    }
    if (msg && msg_len > 0) {
        if (g_engine_ru) {
            snprintf(msg, (size_t)msg_len, "Начато исследование: %s (ур. %d→%d)",
                     tech_code, level, level + 1);
        } else {
            snprintf(msg, (size_t)msg_len, "Started research: %s (Lv %d->%d)",
                     tech_code, level, level + 1);
        }
    }
    return 0;
}

int engine_build_factory(HoIDB *db,
                         int nation_id,
                         int province_id,
                         bool is_mil,
                         char *out_msg,
                         size_t msg_sz) {
    return engine_queue_construction(db, nation_id, province_id, is_mil ? "MIL" : "CIV", out_msg, msg_sz);
}

static int queue_construction_core(HoIDB *db,
                                   int nation_id,
                                   int province_id,
                                   const char *building_type,
                                   bool manage_tx,
                                   char *out_msg,
                                   size_t msg_sz) {
    if (!db || nation_id <= 0 || province_id <= 0 || !building_type) return -1;
    if (strcmp(building_type, "CIV") != 0 &&
        strcmp(building_type, "MIL") != 0 &&
        strcmp(building_type, "DOCKYARD") != 0 &&
        strcmp(building_type, "PORT") != 0 &&
        strcmp(building_type, "AIRFIELD") != 0 &&
        strcmp(building_type, "INFRA") != 0 &&
        strcmp(building_type, "HUB") != 0) {
        return -1;
    }

    DbProvince provs[256];
    int pcount = 0;
    if (db_load_provinces(db, provs, 256, &pcount) != 0) return -1;
    int pi = find_province_idx(provs, pcount, province_id);
    if (pi < 0 || provs[pi].controller_id != nation_id) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("Must control province to build", "Нужно контролировать провинцию"));
        }
        return -1;
    }

    bool is_infra = (strcmp(building_type, "INFRA") == 0);
    bool is_hub   = (strcmp(building_type, "HUB") == 0);
    bool is_mil   = (strcmp(building_type, "MIL") == 0);
    bool is_civ   = (strcmp(building_type, "CIV") == 0);
    bool is_dock  = (strcmp(building_type, "DOCKYARD") == 0);
    bool is_port  = (strcmp(building_type, "PORT") == 0);
    bool is_airf  = (strcmp(building_type, "AIRFIELD") == 0);

    if ((is_dock || is_port) && !provs[pi].is_coastal) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("Can only be built in coastal provinces",
                        "Можно строить только в прибрежной провинции"));
        }
        return -1;
    }
    if (is_port && provs[pi].has_port) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("Port already built in province",
                        "Порт уже построен в провинции"));
        }
        return -1;
    }

    if (is_civ || is_mil || is_dock) {
        int limit = engine_province_slot_limit(db_raw_handle(db), nation_id, provs[pi].terrain);
        int queued_fac = 0;
        sqlite3_stmt *s_q = NULL;
        if (sqlite3_prepare_v2(db_raw_handle(db),
                "SELECT COUNT(*) FROM construction_queue "
                "WHERE province_id = ?1 AND building_type IN ('CIV', 'MIL', 'DOCKYARD');",
                -1, &s_q, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_q, 1, province_id);
            if (sqlite3_step(s_q) == SQLITE_ROW) {
                queued_fac = sqlite3_column_int(s_q, 0);
            }
            sqlite3_finalize(s_q);
        }
        if (provs[pi].factories_civ + provs[pi].factories_mil + provs[pi].dockyards + queued_fac >= limit) {
            if (out_msg && msg_sz > 0) {
                snprintf(out_msg, msg_sz, "%s",
                         et("No free building slots in province",
                            "Нет свободных слотов строительства в провинции"));
            }
            return -1;
        }
    }

    if (is_hub) {
        int queued_hub = 0;
        sqlite3_stmt *s_cnt = NULL;
        if (sqlite3_prepare_v2(db_raw_handle(db),
                "SELECT COUNT(*) FROM construction_queue "
                "WHERE province_id = ?1 AND building_type = 'HUB';",
                -1, &s_cnt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_cnt, 1, province_id);
            if (sqlite3_step(s_cnt) == SQLITE_ROW) queued_hub = sqlite3_column_int(s_cnt, 0);
            sqlite3_finalize(s_cnt);
        }
        if (provs[pi].has_supply_hub || queued_hub > 0) {
            if (out_msg && msg_sz > 0) {
                snprintf(out_msg, msg_sz, "%s",
                         et("Supply hub already built or queued",
                            "Центр снабжения уже есть или в очереди"));
            }
            return -1;
        }
    }

    
    if (is_infra) {
        int queued_infra = 0;
        sqlite3_stmt *s_cnt = NULL;
        if (sqlite3_prepare_v2(db_raw_handle(db),
                "SELECT COUNT(*) FROM construction_queue "
                "WHERE province_id = ?1 AND building_type = 'INFRA';",
                -1, &s_cnt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_cnt, 1, province_id);
            if (sqlite3_step(s_cnt) == SQLITE_ROW) queued_infra = sqlite3_column_int(s_cnt, 0);
            sqlite3_finalize(s_cnt);
        }
        if (provs[pi].infrastructure + queued_infra >= 5) {
            if (out_msg && msg_sz > 0) {
                snprintf(out_msg, msg_sz, "%s",
                         et("Infrastructure is already at max level (5)",
                            "Инфраструктура уже максимальна (ур. 5)"));
            }
            return -1;
        }
    }

    if (is_airf) {
        int queued_airf = 0;
        sqlite3_stmt *s_cnt = NULL;
        if (sqlite3_prepare_v2(db_raw_handle(db),
                "SELECT COUNT(*) FROM construction_queue "
                "WHERE province_id = ?1 AND building_type = 'AIRFIELD';",
                -1, &s_cnt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_cnt, 1, province_id);
            if (sqlite3_step(s_cnt) == SQLITE_ROW) queued_airf = sqlite3_column_int(s_cnt, 0);
            sqlite3_finalize(s_cnt);
        }
        if (provs[pi].airfield_level + queued_airf >= 3) {
            if (out_msg && msg_sz > 0) {
                snprintf(out_msg, msg_sz, "%s",
                         et("Airfield is already at max level (3)",
                            "Аэродром уже максимального уровня (3)"));
            }
            return -1;
        }
    }

    double cost = is_hub ? 2340.0 : (is_port ? 2000.0 : (is_airf ? 1000.0 : (is_infra ? 910.0 : ((is_mil || is_dock) ? 1300.0 : 1560.0))));

    if (manage_tx && db_begin(db) != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "INSERT INTO construction_queue (nation_id, province_id, target_province_id, building_type, progress, cost) "
            "VALUES (?1, ?2, NULL, ?3, 0.0, ?4);",
            -1, &stmt, NULL) != SQLITE_OK) {
        if (manage_tx) db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_int(stmt, 2, province_id);
    sqlite3_bind_text(stmt, 3, building_type, -1, SQLITE_STATIC);
    sqlite3_bind_double(stmt, 4, cost);
    int ok = sqlite3_step(stmt) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(stmt);

    if (ok != 0 || (manage_tx && db_commit(db) != 0)) {
        if (manage_tx) db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        if (g_engine_ru) {
            snprintf(out_msg, msg_sz, "В очереди стройки: %s (0 ПВ)",
                     is_hub ? "центр снабжения" : (is_port ? "порт" : (is_infra ? "инфраструктура" : (is_dock ? "верфь" : (is_mil ? "военный завод" : "гражданская фабрика")))));
        } else {
            snprintf(out_msg, msg_sz, "Queued %s in %s (0 PP)", building_type, provs[pi].name);
        }
    }
    return 0;
}

int engine_queue_construction(HoIDB *db,
                              int nation_id,
                              int province_id,
                              const char *building_type,
                              char *out_msg,
                              size_t msg_sz) {
    return queue_construction_core(db, nation_id, province_id, building_type, true, out_msg, msg_sz);
}

int engine_queue_rail_construction(HoIDB *db,
                                   int nation_id,
                                   int province_a_id,
                                   int province_b_id,
                                   char *out_msg,
                                   size_t msg_sz) {
    if (!db || nation_id <= 0 || province_a_id <= 0) return -1;

    DbProvince provs[256];
    int pcount = 0;
    DbNeighbor nbrs[1024];
    int ncount = 0;
    if (db_load_provinces(db, provs, 256, &pcount) != 0 ||
        db_load_neighbors(db, nbrs, 1024, &ncount) != 0) {
        return -1;
    }

    int pa_idx = find_province_idx(provs, pcount, province_a_id);
    if (pa_idx < 0 || provs[pa_idx].controller_id != nation_id) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("Must control province to build railway", "Нужно контролировать провинцию"));
        }
        return -1;
    }

    
    int target_b = province_b_id;
    int chosen_rail = 99;
    if (target_b <= 0) {
        for (int e = 0; e < ncount; e++) {
            int other = 0;
            if (nbrs[e].province_a_id == province_a_id) other = nbrs[e].province_b_id;
            else if (nbrs[e].province_b_id == province_a_id) other = nbrs[e].province_a_id;
            if (other == 0) continue;

            int ob_idx = find_province_idx(provs, pcount, other);
            if (ob_idx < 0 || provs[ob_idx].controller_id != nation_id) continue;

            int queued = 0;
            sqlite3_stmt *sc = NULL;
            if (sqlite3_prepare_v2(db_raw_handle(db),
                    "SELECT COUNT(*) FROM construction_queue "
                    "WHERE building_type = 'RAIL' "
                    "  AND ((province_id = ?1 AND target_province_id = ?2) "
                    "    OR (province_id = ?2 AND target_province_id = ?1));",
                    -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, province_a_id);
                sqlite3_bind_int(sc, 2, other);
                if (sqlite3_step(sc) == SQLITE_ROW) queued = sqlite3_column_int(sc, 0);
                sqlite3_finalize(sc);
            }
            if (nbrs[e].rail_level + queued < 5 && nbrs[e].rail_level < chosen_rail) {
                chosen_rail = nbrs[e].rail_level;
                target_b = other;
            }
        }
    }

    if (target_b <= 0) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("All adjacent railways are already max (5)",
                        "Все соседние ж/д уже максимальны (ур. 5)"));
        }
        return -1;
    }

    int pb_idx = find_province_idx(provs, pcount, target_b);
    if (pb_idx < 0 || provs[pb_idx].controller_id != nation_id) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("Must control both provinces for railway",
                        "Нужно контролировать обе провинции для ж/д"));
        }
        return -1;
    }

    int edge_rail = -1;
    for (int e = 0; e < ncount; e++) {
        if ((nbrs[e].province_a_id == province_a_id && nbrs[e].province_b_id == target_b) ||
            (nbrs[e].province_a_id == target_b && nbrs[e].province_b_id == province_a_id)) {
            edge_rail = nbrs[e].rail_level;
            break;
        }
    }
    if (edge_rail < 0) return -1;

    int queued = 0;
    sqlite3_stmt *sc = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "SELECT COUNT(*) FROM construction_queue "
            "WHERE building_type = 'RAIL' "
            "  AND ((province_id = ?1 AND target_province_id = ?2) "
            "    OR (province_id = ?2 AND target_province_id = ?1));",
            -1, &sc, NULL) == SQLITE_OK) {
        sqlite3_bind_int(sc, 1, province_a_id);
        sqlite3_bind_int(sc, 2, target_b);
        if (sqlite3_step(sc) == SQLITE_ROW) queued = sqlite3_column_int(sc, 0);
        sqlite3_finalize(sc);
    }
    if (edge_rail + queued >= 5) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("Railway is already at max level (5)",
                        "Железная дорога уже максимальна (ур. 5)"));
        }
        return -1;
    }

    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "INSERT INTO construction_queue (nation_id, province_id, target_province_id, building_type, progress, cost) "
            "VALUES (?1, ?2, ?3, 'RAIL', 0.0, 130.0);",
            -1, &stmt, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, nation_id);
    sqlite3_bind_int(stmt, 2, province_a_id);
    sqlite3_bind_int(stmt, 3, target_b);
    int ok = sqlite3_step(stmt) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(stmt);

    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        if (!g_engine_ru) {
            snprintf(out_msg, msg_sz, "Queued railway %s <-> %s (lvl %d->%d)",
                     provs[pa_idx].name, provs[pb_idx].name, edge_rail, edge_rail + 1);
        } else {
            snprintf(out_msg, msg_sz, "В очереди ж/д: ур. %d→%d (0 ПВ)", edge_rail, edge_rail + 1);
        }
    }
    return 0;
}

int engine_cancel_construction(HoIDB *db,
                               int nation_id,
                               int queue_id,
                               char *out_msg,
                               size_t msg_sz) {
    if (!db || nation_id <= 0 || queue_id <= 0) return -1;
    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_raw_handle(db),
            "DELETE FROM construction_queue WHERE id = ?1 AND nation_id = ?2;",
            -1, &stmt, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(stmt, 1, queue_id);
    sqlite3_bind_int(stmt, 2, nation_id);
    int ok = sqlite3_step(stmt) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(stmt);
    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, "%s", et("Construction canceled", "Стройка отменена"));
    }
    return 0;
}

static int step_economy_and_production(HoIDB *db,
                                       DbNation *nations,
                                       int nation_count,
                                       const DbProvince *provs,
                                       int prov_count) {
    sqlite3 *conn = db_raw_handle(db);
    char *err = NULL;

    
    const char *sql_res =
        "UPDATE nation_resources "
        "SET budget_treasury = MAX(0.0, budget_treasury + ("
        "    SELECT (e.budget_income - e.army_upkeep) * 0.25 "
        "    FROM v_nation_economy e WHERE e.nation_id = nation_resources.nation_id"
        ")) "
        "WHERE EXISTS (SELECT 1 FROM provinces p WHERE p.controller_id = nation_resources.nation_id);";
    if (sqlite3_exec(conn, sql_res, NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
        return -1;
    }

    
    for (int ni = 0; ni < nation_count; ni++) {
        DbNation *n = &nations[ni];
        DbNationEconomy econ = {0};
        if (db_get_nation_economy(db, n->id, &econ) != 0 || econ.provinces_controlled <= 0) {
            continue;
        }

        int unit_count_n = 0;
        sqlite3_stmt *suc = NULL;
        if (sqlite3_prepare_v2(conn,
                "SELECT COUNT(*) FROM units WHERE nation_id = ?1;",
                -1, &suc, NULL) == SQLITE_OK) {
            sqlite3_bind_int(suc, 1, n->id);
            if (sqlite3_step(suc) == SQLITE_ROW) unit_count_n = sqlite3_column_int(suc, 0);
            sqlite3_finalize(suc);
        }
        double army_food_use = (double)unit_count_n * 1.0;
        double food_base_mp = n->initial_manpower > 0 ? (double)n->initial_manpower : (double)(n->manpower > 0 ? n->manpower : 0);
        double civ_food_use = food_base_mp / 100000.0;
        if (db_get_nation_decision_active(conn, n->id, "CIVILIAN_RATION") == 1) {
            civ_food_use *= 0.65;
        }
        double food_net = (double)econ.food - (civ_food_use + army_food_use);
        double new_food_stock = econ.food_stock + food_net * 0.25;
        if (new_food_stock < 0.0) new_food_stock = 0.0;
        if (new_food_stock > 999.0) new_food_stock = 999.0;
        sqlite3_stmt *sfs = NULL;
        if (sqlite3_prepare_v2(conn,
                "UPDATE nation_resources SET food_stock = ?1 WHERE nation_id = ?2;",
                -1, &sfs, NULL) == SQLITE_OK) {
            sqlite3_bind_double(sfs, 1, new_food_stock);
            sqlite3_bind_int(sfs, 2, n->id);
            sqlite3_step(sfs);
            sqlite3_finalize(sfs);
        }
        econ.food_stock = new_food_stock;

        
        if (!n->rally_bonus_applied) {
            int high_threat_nbr = 0;
            sqlite3_stmt *st = NULL;
            if (sqlite3_prepare_v2(conn,
                    "SELECT COUNT(*) FROM province_neighbors pn "
                    "JOIN provinces p1 ON p1.id = pn.province_a_id "
                    "JOIN provinces p2 ON p2.id = pn.province_b_id "
                    "JOIN nation_threat nt ON nt.nation_id = p2.controller_id "
                    "WHERE p1.controller_id = ?1 AND p2.controller_id <> ?1 AND nt.threat_level >= 50.0;",
                    -1, &st, NULL) == SQLITE_OK) {
                sqlite3_bind_int(st, 1, n->id);
                if (sqlite3_step(st) == SQLITE_ROW) high_threat_nbr = sqlite3_column_int(st, 0);
                sqlite3_finalize(st);
            }
            if (high_threat_nbr > 0) {
                n->resolve_base += 5.0;
                if (n->resolve_base > 100.0) n->resolve_base = 100.0;
                n->rally_bonus_applied = 1;
                char rdesc[160];
                snprintf(rdesc, sizeof(rdesc), "%s rallied against threat (+5.0 resolve)", n->tag);
                log_event(db, "MORALE", rdesc);
            }
        }

        
        bool food_recovering = false;
        if (econ.food_stock <= 0.001) {
            n->food_deficit_days += 1;
            int capped_days = n->food_deficit_days < 20 ? n->food_deficit_days : 20;
            n->morale -= (0.20 + 0.05 * (double)capped_days);
        } else if (food_net >= 0.0) {
            if (econ.food_stock >= 900.0) {
                n->food_deficit_days = 0;
            } else if (n->food_deficit_days > 0) {
                n->food_deficit_days -= 1;
                food_recovering = true;
            }
            if (n->morale < n->resolve_base) {
                n->morale += 0.5;
                if (n->morale > n->resolve_base) n->morale = n->resolve_base;
            }
        }
        

        
        n->recent_casualties *= 0.92;
        if (n->recent_casualties < 1.0) n->recent_casualties = 0.0;
        double base_mp = n->initial_manpower > 1 ? (double)n->initial_manpower : (double)(n->manpower > 10000 ? n->manpower : 10000);
        double cas_pen = 4.0 * (n->recent_casualties / base_mp);
        if (cas_pen > 0.60) cas_pen = 0.60;
        n->morale -= cas_pen;

        if (n->morale < 0.0) n->morale = 0.0;
        if (n->morale > 100.0) n->morale = 100.0;

        
        int at_war = 0;
        sqlite3_stmt *sw = NULL;
        if (sqlite3_prepare_v2(conn,
                "SELECT COUNT(*) FROM diplomacy WHERE (nation_a_id = ?1 OR nation_b_id = ?1) AND relation_type = 'WAR';",
                -1, &sw, NULL) == SQLITE_OK) {
            sqlite3_bind_int(sw, 1, n->id);
            if (sqlite3_step(sw) == SQLITE_ROW) at_war = sqlite3_column_int(sw, 0);
            sqlite3_finalize(sw);
        }
        double food_stab = (n->food_deficit_days > 0)
                               ? -(double)(n->food_deficit_days < 16 ? n->food_deficit_days : 16) * 1.5
                               : 5.0;
        double target_stab = 50.0 + (n->morale - 50.0) * 0.45 + food_stab
                           + (at_war > 0 ? -3.0 : 4.0)
                           + (n->political_power > 50.0 ? 3.0 : 0.0);
        if (target_stab < 0.0) target_stab = 0.0;
        if (target_stab > 100.0) target_stab = 100.0;
        double s_delta = (target_stab - n->stability) * 0.02;
        if (s_delta > 0.20) s_delta = 0.20;
        if (s_delta < -0.35) s_delta = -0.35;
        if (food_recovering && s_delta < 0.0) {
            s_delta = 0.0;
        }
        n->stability += s_delta;
        if (food_recovering && n->stability < 100.0) {
            n->stability += 0.5;
            if (n->stability > 100.0) n->stability = 100.0;
        } else if (econ.food_stock > 0.001 && food_net >= 0.0 && n->stability < 65.0) {
            n->stability += 0.5;
            if (n->stability > 65.0) n->stability = 65.0;
        }
        if (n->stability < 0.0) n->stability = 0.0;
        if (n->stability > 100.0) n->stability = 100.0;

        
        double law_mp_base = 250.0;
        if (strcmp(n->conscription_law, "VOLUNTEER") == 0) law_mp_base = 150.0;
        else if (strcmp(n->conscription_law, "EXTENDED") == 0) law_mp_base = 450.0;
        else if (strcmp(n->conscription_law, "ALL_ADULTS") == 0) law_mp_base = 800.0;
        if (strcmp(n->economy_law, "TOTAL_MOB") == 0) law_mp_base *= 0.75;
        int mp_gain = (int)(law_mp_base * morale_manpower_mult(n->morale) + 0.5);
        n->political_power += 1.0;
        n->manpower += mp_gain;

        sqlite3_stmt *sn = NULL;
        if (sqlite3_prepare_v2(conn,
                "UPDATE nations SET political_power = ?1, manpower = ?2, "
                "stability = ?3, morale = ?4, resolve_base = ?5, "
                "recent_casualties = ?6, food_deficit_days = ?7, rally_bonus_applied = ?8 "
                "WHERE id = ?9;",
                -1, &sn, NULL) == SQLITE_OK) {
            sqlite3_bind_double(sn, 1, n->political_power);
            sqlite3_bind_int(sn, 2, n->manpower);
            sqlite3_bind_double(sn, 3, n->stability);
            sqlite3_bind_double(sn, 4, n->morale);
            sqlite3_bind_double(sn, 5, n->resolve_base);
            sqlite3_bind_double(sn, 6, n->recent_casualties);
            sqlite3_bind_int(sn, 7, n->food_deficit_days);
            sqlite3_bind_int(sn, 8, n->rally_bonus_applied);
            sqlite3_bind_int(sn, 9, n->id);
            sqlite3_step(sn);
            sqlite3_finalize(sn);
        }
    }

    
    for (int ni = 0; ni < nation_count; ni++) {
        int nid = nations[ni].id;
        DbNationEconomy econ = {0};
        if (db_get_nation_economy(db, nid, &econ) != 0) continue;
        int excess = econ.assigned_mil_factories - econ.factories_mil;
        if (excess > 0) {
            const char *order[3] = {"TANK", "TRUCK", "INF_KIT"};
            for (int k = 0; k < 3 && excess > 0; k++) {
                int cur = 0;
                sqlite3_stmt *sg = NULL;
                if (sqlite3_prepare_v2(conn,
                        "SELECT factories_assigned FROM equipment_production WHERE nation_id = ?1 AND equip_type = ?2;",
                        -1, &sg, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(sg, 1, nid);
                    sqlite3_bind_text(sg, 2, order[k], -1, SQLITE_STATIC);
                    if (sqlite3_step(sg) == SQLITE_ROW) cur = sqlite3_column_int(sg, 0);
                    sqlite3_finalize(sg);
                }
                int cut = cur < excess ? cur : excess;
                if (cut > 0) {
                    sqlite3_stmt *su = NULL;
                    if (sqlite3_prepare_v2(conn,
                            "UPDATE equipment_production SET factories_assigned = factories_assigned - ?1 "
                            "WHERE nation_id = ?2 AND equip_type = ?3;",
                            -1, &su, NULL) == SQLITE_OK) {
                        sqlite3_bind_int(su, 1, cut);
                        sqlite3_bind_int(su, 2, nid);
                        sqlite3_bind_text(su, 3, order[k], -1, SQLITE_STATIC);
                        sqlite3_step(su);
                        sqlite3_finalize(su);
                    }
                    excess -= cut;
                }
            }
        }
    }

    
    const char *sql_equip =
        "UPDATE equipment_stockpile "
        "SET inf_kit = inf_kit + COALESCE(("
        "      SELECT ep.factories_assigned * 7.0 FROM equipment_production ep "
        "      WHERE ep.nation_id = equipment_stockpile.nation_id AND ep.equip_type = 'INF_KIT'"
        "    ), 0.0) * (SELECT (CASE WHEN n.morale >= 75.0 THEN 1.10 WHEN n.morale >= 45.0 THEN 1.0 WHEN n.morale >= 20.0 THEN 0.90 ELSE 0.75 END) * (CASE n.economy_law WHEN 'CIVILIAN' THEN 0.90 WHEN 'WAR_ECON' THEN 1.15 WHEN 'TOTAL_MOB' THEN 1.25 ELSE 1.00 END) FROM nations n WHERE n.id = equipment_stockpile.nation_id), "
        "    trucks = trucks + COALESCE(("
        "      SELECT ep.factories_assigned * 2.5 FROM equipment_production ep "
        "      WHERE ep.nation_id = equipment_stockpile.nation_id AND ep.equip_type = 'TRUCK'"
        "    ), 0.0) * (SELECT (CASE WHEN n.morale >= 75.0 THEN 1.10 WHEN n.morale >= 45.0 THEN 1.0 WHEN n.morale >= 20.0 THEN 0.90 ELSE 0.75 END) * (CASE n.economy_law WHEN 'CIVILIAN' THEN 0.90 WHEN 'WAR_ECON' THEN 1.15 WHEN 'TOTAL_MOB' THEN 1.25 ELSE 1.00 END) FROM nations n WHERE n.id = equipment_stockpile.nation_id), "
        "    tanks = tanks + COALESCE(("
        "      SELECT ep.factories_assigned * 0.8 FROM equipment_production ep "
        "      WHERE ep.nation_id = equipment_stockpile.nation_id AND ep.equip_type = 'TANK'"
        "    ), 0.0) * (SELECT (CASE WHEN n.morale >= 75.0 THEN 1.10 WHEN n.morale >= 45.0 THEN 1.0 WHEN n.morale >= 20.0 THEN 0.90 ELSE 0.75 END) * (CASE n.economy_law WHEN 'CIVILIAN' THEN 0.90 WHEN 'WAR_ECON' THEN 1.15 WHEN 'TOTAL_MOB' THEN 1.25 ELSE 1.00 END) FROM nations n WHERE n.id = equipment_stockpile.nation_id), "
        "    fighters = fighters + COALESCE(("
        "      SELECT ep.factories_assigned * 0.6 FROM equipment_production ep "
        "      WHERE ep.nation_id = equipment_stockpile.nation_id AND ep.equip_type = 'FIGHTER'"
        "    ), 0.0) * (SELECT (CASE WHEN n.morale >= 75.0 THEN 1.10 WHEN n.morale >= 45.0 THEN 1.0 WHEN n.morale >= 20.0 THEN 0.90 ELSE 0.75 END) * (CASE n.economy_law WHEN 'CIVILIAN' THEN 0.90 WHEN 'WAR_ECON' THEN 1.15 WHEN 'TOTAL_MOB' THEN 1.25 ELSE 1.00 END) FROM nations n WHERE n.id = equipment_stockpile.nation_id), "
        "    cas = cas + COALESCE(("
        "      SELECT ep.factories_assigned * 0.4 FROM equipment_production ep "
        "      WHERE ep.nation_id = equipment_stockpile.nation_id AND ep.equip_type = 'CAS'"
        "    ), 0.0) * (SELECT (CASE WHEN n.morale >= 75.0 THEN 1.10 WHEN n.morale >= 45.0 THEN 1.0 WHEN n.morale >= 20.0 THEN 0.90 ELSE 0.75 END) * (CASE n.economy_law WHEN 'CIVILIAN' THEN 0.90 WHEN 'WAR_ECON' THEN 1.15 WHEN 'TOTAL_MOB' THEN 1.25 ELSE 1.00 END) FROM nations n WHERE n.id = equipment_stockpile.nation_id), "
        "    strat = strat + COALESCE(("
        "      SELECT ep.factories_assigned * 0.2 FROM equipment_production ep "
        "      WHERE ep.nation_id = equipment_stockpile.nation_id AND ep.equip_type = 'STRAT'"
        "    ), 0.0) * (SELECT (CASE WHEN n.morale >= 75.0 THEN 1.10 WHEN n.morale >= 45.0 THEN 1.0 WHEN n.morale >= 20.0 THEN 0.90 ELSE 0.75 END) * (CASE n.economy_law WHEN 'CIVILIAN' THEN 0.90 WHEN 'WAR_ECON' THEN 1.15 WHEN 'TOTAL_MOB' THEN 1.25 ELSE 1.00 END) FROM nations n WHERE n.id = equipment_stockpile.nation_id) "
        "WHERE EXISTS (SELECT 1 FROM provinces p WHERE p.controller_id = equipment_stockpile.nation_id);";
    if (sqlite3_exec(conn, sql_equip, NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
        return -1;
    }

    
    sqlite3_stmt *s_q = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT id, nation_id, alloc_inf_kit, alloc_truck, alloc_tank, "
            "       req_inf_kit, req_truck, req_tank, training_progress "
            "FROM training_queue ORDER BY nation_id, id;",
            -1, &s_q, NULL) != SQLITE_OK) {
        return -1;
    }
    while (sqlite3_step(s_q) == SQLITE_ROW) {
        int qid = sqlite3_column_int(s_q, 0);
        int nid = sqlite3_column_int(s_q, 1);
        int a_inf = sqlite3_column_int(s_q, 2);
        int a_trk = sqlite3_column_int(s_q, 3);
        int a_tnk = sqlite3_column_int(s_q, 4);
        int r_inf = sqlite3_column_int(s_q, 5);
        int r_trk = sqlite3_column_int(s_q, 6);
        int r_tnk = sqlite3_column_int(s_q, 7);
        double prog = sqlite3_column_double(s_q, 8);

        int need_inf = r_inf - a_inf; if (need_inf < 0) need_inf = 0;
        int need_trk = r_trk - a_trk; if (need_trk < 0) need_trk = 0;
        int need_tnk = r_tnk - a_tnk; if (need_tnk < 0) need_tnk = 0;

        if (need_inf > 0 || need_trk > 0 || need_tnk > 0) {
            DbEquipmentStock st = {0};
            db_get_equipment_stock(db, nid, &st);
            int give_inf = ((int)st.inf_kit < need_inf) ? (int)st.inf_kit : need_inf;
            int give_trk = ((int)st.trucks  < need_trk) ? (int)st.trucks  : need_trk;
            int give_tnk = ((int)st.tanks   < need_tnk) ? (int)st.tanks   : need_tnk;
            if (give_inf < 0) give_inf = 0;
            if (give_trk < 0) give_trk = 0;
            if (give_tnk < 0) give_tnk = 0;

            if (give_inf > 0 || give_trk > 0 || give_tnk > 0) {
                sqlite3_stmt *s_eq = NULL;
                if (sqlite3_prepare_v2(conn,
                        "UPDATE equipment_stockpile "
                        "SET inf_kit = MAX(0.0, inf_kit - ?1), "
                        "    trucks  = MAX(0.0, trucks  - ?2), "
                        "    tanks   = MAX(0.0, tanks   - ?3) "
                        "WHERE nation_id = ?4;",
                        -1, &s_eq, NULL) == SQLITE_OK) {
                    sqlite3_bind_double(s_eq, 1, (double)give_inf);
                    sqlite3_bind_double(s_eq, 2, (double)give_trk);
                    sqlite3_bind_double(s_eq, 3, (double)give_tnk);
                    sqlite3_bind_int(s_eq, 4, nid);
                    sqlite3_step(s_eq);
                    sqlite3_finalize(s_eq);
                }
                a_inf += give_inf;
                a_trk += give_trk;
                a_tnk += give_tnk;
            }
        }

        bool full = (a_inf >= r_inf && a_trk >= r_trk && a_tnk >= r_tnk);
        if (full && prog < 100.0) {
            double train_rate = 0.5;
            int t_ni = find_nation_idx(nations, nation_count, nid);
            if (t_ni >= 0) {
                if (strcmp(nations[t_ni].conscription_law, "EXTENDED") == 0) train_rate *= 1.10;
                else if (strcmp(nations[t_ni].conscription_law, "ALL_ADULTS") == 0) train_rate *= 1.20;
            }
            if (db_get_nation_decision_active(conn, nid, "AGIT_ALL_FOR_FRONT") == 1) {
                train_rate *= 1.65;
            }
            prog += train_rate;
            if (prog > 100.0) prog = 100.0;
        }

        sqlite3_stmt *s_upq = NULL;
        if (sqlite3_prepare_v2(conn,
                "UPDATE training_queue "
                "SET alloc_inf_kit=?1, alloc_truck=?2, alloc_tank=?3, training_progress=?4 "
                "WHERE id=?5;",
                -1, &s_upq, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_upq, 1, a_inf);
            sqlite3_bind_int(s_upq, 2, a_trk);
            sqlite3_bind_int(s_upq, 3, a_tnk);
            sqlite3_bind_double(s_upq, 4, prog);
            sqlite3_bind_int(s_upq, 5, qid);
            sqlite3_step(s_upq);
            sqlite3_finalize(s_upq);
        }
    }
    sqlite3_finalize(s_q);

    
    for (int ni = 0; ni < nation_count; ni++) {
        int nid = nations[ni].id;
        DbNationEconomy econ = {0};
        if (db_get_nation_economy(db, nid, &econ) != 0 || econ.factories_civ <= 0) {
            continue;
        }
        int civ_left = econ.factories_civ;

        sqlite3_stmt *s_cq = NULL;
        if (sqlite3_prepare_v2(conn,
                "SELECT id, province_id, COALESCE(target_province_id, 0), building_type, progress, cost "
                "FROM construction_queue WHERE nation_id = ?1 ORDER BY id;",
                -1, &s_cq, NULL) != SQLITE_OK) {
            continue;
        }
        sqlite3_bind_int(s_cq, 1, nid);
        while (civ_left > 0 && sqlite3_step(s_cq) == SQLITE_ROW) {
            int cqid = sqlite3_column_int(s_cq, 0);
            int pid = sqlite3_column_int(s_cq, 1);
            int tid = sqlite3_column_int(s_cq, 2);
            const unsigned char *bt = sqlite3_column_text(s_cq, 3);
            double prog = sqlite3_column_double(s_cq, 4);
            double cost = sqlite3_column_double(s_cq, 5);
            bool is_mil   = (bt && strcmp((const char *)bt, "MIL") == 0);
            bool is_dock  = (bt && strcmp((const char *)bt, "DOCKYARD") == 0);
            bool is_port  = (bt && strcmp((const char *)bt, "PORT") == 0);
            bool is_airf  = (bt && strcmp((const char *)bt, "AIRFIELD") == 0);
            bool is_infra = (bt && strcmp((const char *)bt, "INFRA") == 0);
            bool is_hub   = (bt && strcmp((const char *)bt, "HUB") == 0);
            bool is_rail  = (bt && strcmp((const char *)bt, "RAIL") == 0);

            int pidx = find_province_idx(provs, prov_count, pid);
            int tidx = is_rail ? find_province_idx(provs, prov_count, tid) : pidx;
            if (pidx < 0 || provs[pidx].controller_id != nid ||
                (is_rail && (tidx < 0 || provs[tidx].controller_id != nid))) {
                sqlite3_stmt *s_del = NULL;
                if (sqlite3_prepare_v2(conn, "DELETE FROM construction_queue WHERE id = ?1;", -1, &s_del, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(s_del, 1, cqid);
                    sqlite3_step(s_del);
                    sqlite3_finalize(s_del);
                }
                continue;
            }

            int use_civ = civ_left >= 10 ? 10 : civ_left;
            civ_left -= use_civ;
            int infra = provs[pidx].infrastructure;
            if (infra < 0) infra = 0;
            if (infra > 5) infra = 5;
            
            int ind_eff_lvl = db_get_nation_tech_level(conn, nid, "INDUSTRY_EFF");
            if (ind_eff_lvl < 0) ind_eff_lvl = 0;
            double eff_mult = 1.0 + 0.10 * (double)ind_eff_lvl;
            if (db_get_nation_decision_active(conn, nid, "AGIT_ALL_FOR_FRONT") == 1) {
                eff_mult *= 1.15;
            }
            if (strcmp(nations[ni].conscription_law, "VOLUNTEER") == 0) eff_mult *= 1.05;
            else if (strcmp(nations[ni].conscription_law, "EXTENDED") == 0) eff_mult *= 0.95;
            else if (strcmp(nations[ni].conscription_law, "ALL_ADULTS") == 0) eff_mult *= 0.85;
            if (strcmp(nations[ni].economy_law, "CIVILIAN") == 0 && !is_mil && !is_rail && !is_hub && !is_infra && !is_dock && !is_port && !is_airf) eff_mult *= 1.10;
            else if (strcmp(nations[ni].economy_law, "EARLY_MOB") == 0 && !is_mil && !is_rail && !is_hub && !is_infra && !is_dock && !is_port && !is_airf) eff_mult *= 1.05;
            else if (strcmp(nations[ni].economy_law, "WAR_ECON") == 0 && is_mil) eff_mult *= 1.15;
            else if (strcmp(nations[ni].economy_law, "TOTAL_MOB") == 0 && is_mil) eff_mult *= 1.25;
            prog += (double)use_civ * 1.0 * (1.0 + (double)infra * 0.1) * morale_civ_mult(nations[ni].morale) * eff_mult;

            if (prog >= cost) {
                if (is_rail) {
                    sqlite3_stmt *s_fin = NULL;
                    if (sqlite3_prepare_v2(conn,
                            "UPDATE province_neighbors SET rail_level = MIN(5, rail_level + 1) "
                            "WHERE (province_a_id = ?1 AND province_b_id = ?2) "
                            "   OR (province_a_id = ?2 AND province_b_id = ?1);",
                            -1, &s_fin, NULL) == SQLITE_OK) {
                        sqlite3_bind_int(s_fin, 1, pid);
                        sqlite3_bind_int(s_fin, 2, tid);
                        sqlite3_step(s_fin);
                        sqlite3_finalize(s_fin);
                    }
                } else {
                    const char *sql_fin = is_hub
                        ? "UPDATE provinces SET has_supply_hub = 1 WHERE id = ?1;"
                        : (is_port
                            ? "UPDATE provinces SET has_port = 1 WHERE id = ?1;"
                            : (is_airf
                                ? "UPDATE provinces SET airfield_level = MIN(3, airfield_level + 1) WHERE id = ?1;"
                                : (is_infra
                                    ? "UPDATE provinces SET infrastructure = MIN(5, infrastructure + 1) WHERE id = ?1;"
                                    : (is_dock
                                        ? "UPDATE provinces SET dockyards = dockyards + 1 WHERE id = ?1;"
                                        : (is_mil
                                            ? "UPDATE provinces SET factories_mil = factories_mil + 1 WHERE id = ?1;"
                                            : "UPDATE provinces SET factories_civ = factories_civ + 1 WHERE id = ?1;")))));
                    sqlite3_stmt *s_fin = NULL;
                    if (sqlite3_prepare_v2(conn, sql_fin, -1, &s_fin, NULL) == SQLITE_OK) {
                        sqlite3_bind_int(s_fin, 1, pid);
                        sqlite3_step(s_fin);
                        sqlite3_finalize(s_fin);
                    }
                }
                sqlite3_stmt *s_del = NULL;
                if (sqlite3_prepare_v2(conn, "DELETE FROM construction_queue WHERE id = ?1;", -1, &s_del, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(s_del, 1, cqid);
                    sqlite3_step(s_del);
                    sqlite3_finalize(s_del);
                }
                char ev[180];
                if (is_rail) {
                    snprintf(ev, sizeof(ev), "%s upgraded railway %s - %s",
                             nations[ni].tag, provs[pidx].name, provs[tidx].name);
                } else {
                    snprintf(ev, sizeof(ev), "%s finished +1 %s in %s",
                             nations[ni].tag,
                             is_hub ? "HUB" : (is_infra ? "INFRA" : (is_dock ? "DOCKYARD" : (is_mil ? "MIL" : "CIV"))),
                             provs[pidx].name);
                }
                log_event(db, "BUILD", ev);
            } else {
                sqlite3_stmt *s_upd = NULL;
                if (sqlite3_prepare_v2(conn, "UPDATE construction_queue SET progress = ?1 WHERE id = ?2;", -1, &s_upd, NULL) == SQLITE_OK) {
                    sqlite3_bind_double(s_upd, 1, prog);
                    sqlite3_bind_int(s_upd, 2, cqid);
                    sqlite3_step(s_upd);
                    sqlite3_finalize(s_upd);
                }
            }
        }
        sqlite3_finalize(s_cq);
    }
    return 0;
}

static int are_neighbors_mem(const DbNeighbor *neighbors, int neighbor_count, int a, int b) {
    for (int i = 0; i < neighbor_count; i++) {
        if ((neighbors[i].province_a_id == a && neighbors[i].province_b_id == b) ||
            (neighbors[i].province_a_id == b && neighbors[i].province_b_id == a)) {
            return 1;
        }
    }
    return 0;
}

static double unit_effective_power(const DbUnit *u, bool is_attack) {
    double max_org = u->max_org > 0.0 ? u->max_org : 1.0;
    double max_hp = u->max_hp > 0.0 ? u->max_hp : 100.0;
    double org_f = u->org / max_org;
    if (org_f < 0.0) org_f = 0.0;
    if (org_f > 1.0) org_f = 1.0;
    double hp_f = u->hp / max_hp;
    if (hp_f < 0.0) hp_f = 0.0;
    if (hp_f > 1.0) hp_f = 1.0;
    double stat = is_attack ? u->attack : u->defense;
    return stat * u->equip_ratio * org_f * (0.5 + 0.5 * hp_f);
}

static int step_ai_orders(HoIDB *db,
                          const DbNation *nations,
                          int nation_count,
                          const DbProvince *provs,
                          int prov_count,
                          const DbNeighbor *neighbors,
                          int neighbor_count,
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

        DbFrontlineEdge edges[256];
        int edge_count = 0;
        if (db_load_frontline(db, nations[ni].id, edges, 256, &edge_count) != 0 || edge_count == 0) {
            int shared_front_prov = 0;
            int shared_enemy_prov = 0;
            bool passable_ally[256];
            build_passable_mask(db, nations[ni].id, provs, prov_count, passable_ally);
            for (int nb = 0; nb < neighbor_count && shared_front_prov == 0; nb++) {
                int ia = find_province_idx(provs, prov_count, neighbors[nb].province_a_id);
                int ib = find_province_idx(provs, prov_count, neighbors[nb].province_b_id);
                if (ia < 0 || ib < 0) continue;
                int pa = provs[ia].controller_id;
                int pb = provs[ib].controller_id;
                if (pa == pb) continue;
                char ra[16] = {0}, rb[16] = {0};
                db_get_diplomacy_relation(db, nations[ni].id, pa, ra, sizeof(ra));
                db_get_diplomacy_relation(db, nations[ni].id, pb, rb, sizeof(rb));
                if (strcmp(ra, "ALLIANCE") == 0 && strcmp(rb, "WAR") == 0) {
                    shared_front_prov = neighbors[nb].province_a_id;
                    shared_enemy_prov = neighbors[nb].province_b_id;
                } else if (strcmp(rb, "ALLIANCE") == 0 && strcmp(ra, "WAR") == 0) {
                    shared_front_prov = neighbors[nb].province_b_id;
                    shared_enemy_prov = neighbors[nb].province_a_id;
                }
            }
            if (shared_front_prov > 0 && shared_enemy_prov > 0) {
                for (int u = 0; u < unit_count; u++) {
                    if (units[u].nation_id != nations[ni].id ||
                        units[u].target_province_id > 0 ||
                        units[u].is_encircled) {
                        continue;
                    }
                    double max_org = units[u].max_org > 0.0 ? units[u].max_org : 1.0;
                    if ((units[u].org / max_org) < 0.30) continue;
                    int next_step = 0;
                    if (units[u].province_id == shared_front_prov) {
                        next_step = shared_enemy_prov;
                    } else {
                        int path[256];
                        int plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                                                 nations[ni].id, passable_ally,
                                                 units[u].province_id, shared_front_prov,
                                                 false, path, 256);
                        if (plen > 0) {
                            next_step = path[0];
                        }
                    }
                    if (next_step > 0) {
                        sqlite3_reset(stmt_set);
                        sqlite3_bind_int(stmt_set, 1, next_step);
                        sqlite3_bind_int(stmt_set, 2, units[u].id);
                        sqlite3_step(stmt_set);
                        units[u].target_province_id = next_step;
                        units[u].move_progress = 0.0;
                    }
                }
            }
            continue;
        }

        int leaving_from[256];
        memset(leaving_from, 0, sizeof(leaving_from));
        int friendly_in_prov[256];
        memset(friendly_in_prov, 0, sizeof(friendly_in_prov));
        int enemy_adj_prov[256];
        memset(enemy_adj_prov, 0, sizeof(enemy_adj_prov));
        double sup_ratio[256];
        double sup_cap[256];
        double sup_used[256];
        for (int pi = 0; pi < 256; pi++) {
            sup_ratio[pi] = 1.0;
            sup_cap[pi] = 10.0;
            sup_used[pi] = 0.0;
        }
        DbProvinceSupply ai_ps[256];
        int ai_psc = 0;
        if (db_compute_nation_supply(db, nations[ni].id, ai_ps, 256, &ai_psc) == 0) {
            for (int k = 0; k < ai_psc; k++) {
                int pi = find_province_idx(provs, prov_count, ai_ps[k].province_id);
                if (pi >= 0 && pi < 256) {
                    sup_ratio[pi] = ai_ps[k].ratio;
                    sup_cap[pi] = ai_ps[k].capacity;
                    sup_used[pi] = ai_ps[k].demand;
                }
            }
        }

        for (int u = 0; u < unit_count; u++) {
            if (units[u].nation_id != nations[ni].id || units[u].is_encircled) continue;
            int pi = find_province_idx(provs, prov_count, units[u].province_id);
            if (pi >= 0 && pi < 256) {
                friendly_in_prov[pi]++;
                if (units[u].target_province_id > 0) {
                    leaving_from[pi]++;
                }
            }
        }
        for (int e = 0; e < edge_count; e++) {
            int pi = find_province_idx(provs, prov_count, edges[e].province_id);
            if (pi >= 0 && pi < 256 && edges[e].enemy_units > 0) {
                if (edges[e].enemy_units > enemy_adj_prov[pi]) {
                    enemy_adj_prov[pi] = edges[e].enemy_units;
                }
            }
        }

        int cap_id = nations[ni].capital_province_id;
        int cap_idx = find_province_idx(provs, prov_count, cap_id);
        int cap_threatened = 0;
        int cap_enemy = 0;
        if (cap_idx >= 0 && provs[cap_idx].controller_id == nations[ni].id) {
            for (int e = 0; e < edge_count; e++) {
                if (edges[e].province_id == cap_id && edges[e].enemy_units > 0) {
                    cap_threatened = 1;
                    if (edges[e].enemy_units > cap_enemy) cap_enemy = edges[e].enemy_units;
                }
            }
        }

        for (int u = 0; u < unit_count; u++) {
            if (units[u].nation_id != nations[ni].id ||
                units[u].target_province_id > 0 ||
                units[u].is_encircled) {
                continue;
            }
            double max_org = units[u].max_org > 0.0 ? units[u].max_org : 1.0;
            if ((units[u].org / max_org) < 0.30) {
                continue;
            }

            int u_pidx = find_province_idx(provs, prov_count, units[u].province_id);
            int staying_here = (u_pidx >= 0 && u_pidx < 256)
                ? (friendly_in_prov[u_pidx] - leaving_from[u_pidx])
                : 0;

            if (cap_threatened && units[u].province_id == cap_id && staying_here <= cap_enemy + 1) {
                continue;
            }

            bool on_frontline = false;
            for (int e = 0; e < edge_count; e++) {
                if (edges[e].province_id == units[u].province_id) {
                    on_frontline = true;
                    break;
                }
            }

            int best_target = 0;
            int best_score = 9999;
            if (cap_threatened && units[u].province_id != cap_id &&
                are_neighbors_mem(neighbors, neighbor_count, units[u].province_id, cap_id)) {
                if (!(on_frontline && u_pidx >= 0 && enemy_adj_prov[u_pidx] > 0 && staying_here <= 1)) {
                    best_target = cap_id;
                } else {
                    int cap_staying = (cap_idx >= 0 && cap_idx < 256)
                        ? (friendly_in_prov[cap_idx] - leaving_from[cap_idx])
                        : 0;
                    if (cap_staying == 0) {
                        best_target = cap_id;
                    }
                }
            } else if (on_frontline) {
                int min_hold = (u_pidx >= 0 && u_pidx < 256 && enemy_adj_prov[u_pidx] > 0 && friendly_in_prov[u_pidx] >= 4) ? 2 : 1;
                bool must_hold_border = (u_pidx >= 0 && u_pidx < 256 &&
                                         enemy_adj_prov[u_pidx] > 0 &&
                                         staying_here <= min_hold);
                if (must_hold_border) {
                    continue;
                }

                double cur_sup = (u_pidx >= 0 && u_pidx < 256) ? sup_ratio[u_pidx] : 1.0;
                bool over_supply = (u_pidx >= 0 && u_pidx < 256) &&
                                   (cur_sup < 0.80 || sup_used[u_pidx] > sup_cap[u_pidx] * 0.95);
                if (over_supply || staying_here >= 5) {
                    int side_target = 0;
                    int side_score = 999999;
                    for (int e = 0; e < edge_count; e++) {
                        int epi = find_province_idx(provs, prov_count, edges[e].province_id);
                        if (epi < 0 || epi >= 256 || provs[epi].controller_id != nations[ni].id) continue;
                        if (edges[e].province_id == units[u].province_id) continue;
                        if (!are_neighbors_mem(neighbors, neighbor_count, units[u].province_id, edges[e].province_id)) continue;
                        int fp = friendly_in_prov[epi];
                        if (fp >= 10) continue;
                        if (sup_used[epi] + 1.1 > sup_cap[epi] && sup_ratio[epi] < 0.85) continue;
                        bool helps_supply = (over_supply && sup_ratio[epi] > cur_sup + 0.08);
                        bool helps_balance = (fp + 2 <= staying_here && sup_ratio[epi] >= 0.70);
                        if (helps_supply || helps_balance) {
                            int sc = fp * 10 - (int)(sup_ratio[epi] * 25.0);
                            if (sc < side_score) {
                                side_score = sc;
                                side_target = edges[e].province_id;
                            }
                        }
                    }
                    if (side_target > 0) {
                        best_target = side_target;
                    }
                }

                double atk_power = 0.0;
                for (int k = 0; k < unit_count; k++) {
                    if (units[k].nation_id != nations[ni].id ||
                        units[k].province_id != units[u].province_id ||
                        units[k].is_encircled) {
                        continue;
                    }
                    double k_max_org = units[k].max_org > 0.0 ? units[k].max_org : 1.0;
                    if ((units[k].org / k_max_org) < 0.30) {
                        continue;
                    }
                    atk_power += unit_effective_power(&units[k], true);
                }

                for (int e = 0; e < edge_count; e++) {
                    if (edges[e].province_id != units[u].province_id) continue;
                    int def_count = 0;
                    double def_power = 0.0;
                    for (int k = 0; k < unit_count; k++) {
                        if (units[k].province_id != edges[e].enemy_province_id ||
                            units[k].nation_id == nations[ni].id) {
                            continue;
                        }
                        char urel[16] = {0};
                        if (db_get_diplomacy_relation(db, nations[ni].id, units[k].nation_id, urel, sizeof(urel)) == 0 &&
                            strcmp(urel, "WAR") == 0) {
                            def_power += unit_effective_power(&units[k], false);
                            def_count++;
                        }
                    }

                    bool can_attack = (def_count == 0) || (def_power <= 0.0001) || (atk_power >= def_power * 1.15);
                    if (!can_attack) continue;

                    int terrain_pen = 0;
                    int epi = find_province_idx(provs, prov_count, edges[e].enemy_province_id);
                    if (epi >= 0) {
                        if (strcmp(provs[epi].terrain, "MOUNTAIN") == 0) terrain_pen = 12;
                        else if (strcmp(provs[epi].terrain, "URBAN") == 0) terrain_pen = 8;
                        else if (strcmp(provs[epi].terrain, "MARSH") == 0) terrain_pen = 6;
                    }
                    int score = (int)(def_power * 10.0) + (edges[e].has_river ? 3 : 0) + terrain_pen;
                    if (score < best_score) {
                        best_score = score;
                        best_target = edges[e].enemy_province_id;
                    }
                }
            }

            if (best_target == 0 && !on_frontline) {
                int best_fill_target = 0;
                int best_fill_score = 999999;
                for (int e = 0; e < edge_count; e++) {
                    if (are_neighbors_mem(neighbors, neighbor_count, units[u].province_id, edges[e].province_id)) {
                        int pi = find_province_idx(provs, prov_count, edges[e].province_id);
                        if (pi >= 0 && provs[pi].controller_id == nations[ni].id) {
                            int fp = (pi < 256) ? friendly_in_prov[pi] : edges[e].friendly_units;
                            int sup_pen = 0;
                            if (pi < 256) {
                                if (sup_ratio[pi] < 0.65) sup_pen += 80;
                                else if (sup_ratio[pi] < 0.85) sup_pen += 30;
                                if (sup_used[pi] + 1.1 > sup_cap[pi]) sup_pen += 50;
                            }
                            int sc = fp * 10 + sup_pen - (edges[e].enemy_units > 0 ? 5 : 0);
                            if (sc < best_fill_score) {
                                best_fill_score = sc;
                                best_fill_target = edges[e].province_id;
                            }
                        }
                    }
                }
                if (best_fill_target > 0) {
                    best_target = best_fill_target;
                }
            }

            if (best_target > 0) {
                units[u].target_province_id = best_target;
                units[u].move_progress = 0.0;
                if (u_pidx >= 0 && u_pidx < 256) {
                    leaving_from[u_pidx]++;
                    if (sup_used[u_pidx] > 1.2) sup_used[u_pidx] -= 1.2;
                    else sup_used[u_pidx] = 0.0;
                }
                int dst_idx = find_province_idx(provs, prov_count, best_target);
                if (dst_idx >= 0 && dst_idx < 256 && provs[dst_idx].controller_id == nations[ni].id) {
                    friendly_in_prov[dst_idx]++;
                    sup_used[dst_idx] += 1.2;
                    if (sup_cap[dst_idx] > 0.1 && sup_used[dst_idx] > sup_cap[dst_idx]) {
                        double nr = sup_cap[dst_idx] / sup_used[dst_idx];
                        if (nr < sup_ratio[dst_idx]) sup_ratio[dst_idx] = nr;
                    }
                }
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

static int front_path_len(const DbProvince *provs,
                          int prov_count,
                          const DbNeighbor *neighbors,
                          int neighbor_count,
                          int nation_id,
                          const bool *passable,
                          int src_prov_id,
                          int dst_prov_id) {
    if (src_prov_id == dst_prov_id) return 0;
    if (are_neighbors_mem(neighbors, neighbor_count, src_prov_id, dst_prov_id)) return 1;
    int path[256];
    int plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                             nation_id, passable, src_prov_id, dst_prov_id, true, path, 256);
    if (plen > 0) return plen;
    plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                         nation_id, passable, src_prov_id, dst_prov_id, false, path, 256);
    if (plen > 0) return plen + 1000;
    return -1;
}

static int distribute_army_to_frontline_core(HoIDB *db,
                                             int nation_id,
                                             int army_id,
                                             int target_nation_id,
                                             char *msg,
                                             int msg_len,
                                             bool use_tx) {
    if (!db || nation_id <= 0 || army_id <= 0 || target_nation_id <= 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Invalid frontline parameters", "Неверные параметры линии фронта"));
        }
        return -1;
    }

    DbProvince provs[256];
    int prov_count = 0;
    DbNeighbor neighbors[1024];
    int neighbor_count = 0;
    DbUnit units[1024];
    int unit_count = 0;
    if (db_load_provinces(db, provs, 256, &prov_count) != 0 ||
        db_load_neighbors(db, neighbors, 1024, &neighbor_count) != 0 ||
        db_load_units(db, units, 1024, &unit_count) != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Failed to load map data", "Ошибка загрузки данных карты"));
        }
        return -1;
    }

    int front_provs[256];
    int front_count = 0;
    for (int i = 0; i < neighbor_count; i++) {
        int pa = find_province_idx(provs, prov_count, neighbors[i].province_a_id);
        int pb = find_province_idx(provs, prov_count, neighbors[i].province_b_id);
        if (pa < 0 || pb < 0) continue;

        int cand = 0;
        if (provs[pa].controller_id == nation_id && provs[pb].controller_id == target_nation_id) {
            cand = provs[pa].id;
        } else if (provs[pb].controller_id == nation_id && provs[pa].controller_id == target_nation_id) {
            cand = provs[pb].id;
        }
        if (cand <= 0) continue;

        bool dup = false;
        for (int k = 0; k < front_count; k++) {
            if (front_provs[k] == cand) {
                dup = true;
                break;
            }
        }
        if (!dup && front_count < 256) {
            front_provs[front_count++] = cand;
        }
    }

    if (front_count == 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("No shared border with target nation", "Нет общей границы с выбранной страной"));
        }
        return -1;
    }

    int army_unit_ids[1024];
    int army_unit_provs[1024];
    int army_unit_targets[1024];
    int army_unit_count = 0;
    for (int i = 0; i < unit_count; i++) {
        if (units[i].nation_id == nation_id && units[i].army_id == army_id && army_unit_count < 1024) {
            army_unit_ids[army_unit_count] = units[i].id;
            army_unit_provs[army_unit_count] = units[i].province_id;
            army_unit_targets[army_unit_count] = units[i].target_province_id;
            army_unit_count++;
        }
    }

    if (army_unit_count == 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("No divisions in this army", "В этой армии нет дивизий"));
        }
        return 0;
    }

    bool passable[256];
    build_passable_mask(db, nation_id, provs, prov_count, passable);

    int prov_assigned[256];
    memset(prov_assigned, 0, sizeof(prov_assigned));
    int unit_assigned_f[1024];
    for (int i = 0; i < army_unit_count; i++) {
        unit_assigned_f[i] = -1;
    }

    for (int i = 0; i < army_unit_count; i++) {
        for (int f = 0; f < front_count; f++) {
            if (army_unit_provs[i] == front_provs[f] && prov_assigned[f] == 0) {
                unit_assigned_f[i] = f;
                prov_assigned[f] = 1;
                break;
            }
        }
    }

    for (int f = 0; f < front_count; f++) {
        if (prov_assigned[f] > 0) continue;
        int best_u = -1;
        int best_len = 999999;
        for (int i = 0; i < army_unit_count; i++) {
            if (unit_assigned_f[i] >= 0) continue;
            int plen = front_path_len(provs, prov_count, neighbors, neighbor_count,
                                      nation_id, passable, army_unit_provs[i], front_provs[f]);
            if (plen >= 0 && plen < best_len) {
                best_len = plen;
                best_u = i;
            }
        }
        if (best_u >= 0) {
            unit_assigned_f[best_u] = f;
            prov_assigned[f] = 1;
        }
    }

    for (int i = 0; i < army_unit_count; i++) {
        if (unit_assigned_f[i] >= 0) continue;
        int best_f = -1;
        int best_cnt = 999999;
        int best_len = 999999;
        for (int f = 0; f < front_count; f++) {
            int plen = front_path_len(provs, prov_count, neighbors, neighbor_count,
                                      nation_id, passable, army_unit_provs[i], front_provs[f]);
            if (plen < 0) continue;
            if (prov_assigned[f] < best_cnt || (prov_assigned[f] == best_cnt && plen < best_len)) {
                best_cnt = prov_assigned[f];
                best_len = plen;
                best_f = f;
            }
        }
        if (best_f >= 0) {
            unit_assigned_f[i] = best_f;
            prov_assigned[best_f]++;
        }
    }

    int ordered = 0;
    int holding = 0;
    for (int i = 0; i < army_unit_count; i++) {
        if (unit_assigned_f[i] < 0) continue;
        int uid = army_unit_ids[i];
        int src_prov = army_unit_provs[i];
        int dst_prov = front_provs[unit_assigned_f[i]];

        if (src_prov == dst_prov) {
            if (army_unit_targets[i] > 0) {
                issue_move_order_core(db, nation_id, &uid, 1, dst_prov, NULL, 0, use_tx);
            }
            holding++;
            continue;
        }

        if (issue_move_order_core(db, nation_id, &uid, 1, dst_prov, NULL, 0, use_tx) == 0) {
            ordered++;
        }
    }

    if (msg && msg_len > 0) {
        if (ordered > 0 && holding > 0) {
            snprintf(msg, (size_t)msg_len,
                     et("Frontline: %d moving, %d holding (%d prov)", "Фронт: %d выдвиг., %d на месте (%d пров.)"),
                     ordered, holding, front_count);
        } else if (ordered > 0) {
            snprintf(msg, (size_t)msg_len,
                     et("Frontline: %d div moving (%d prov)", "Фронт: %d див. выдвигаются (%d пров.)"),
                     ordered, front_count);
        } else if (holding > 0) {
            snprintf(msg, (size_t)msg_len,
                     et("Frontline: %d div on border (%d prov)", "Фронт: %d див. на границе (%d пров.)"),
                     holding, front_count);
        } else {
            snprintf(msg, (size_t)msg_len, "%s", et("Frontline: no valid path", "Фронт: нет пути для выдвижения"));
        }
    }
    return 0;
}

int engine_distribute_army_to_frontline(HoIDB *db,
                                        int nation_id,
                                        int army_id,
                                        int target_nation_id,
                                        char *msg,
                                        int msg_len) {
    return distribute_army_to_frontline_core(db, nation_id, army_id, target_nation_id, msg, msg_len, true);
}

int engine_advance_army_frontline(HoIDB *db,
                                  int nation_id,
                                  int army_id,
                                  int target_nation_id,
                                  char *msg,
                                  int msg_len) {
    if (!db || nation_id <= 0 || army_id <= 0 || target_nation_id <= 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Invalid advance parameters", "Неверные параметры наступления"));
        }
        return -1;
    }

    char rel[16] = {0};
    if (db_get_diplomacy_relation(db, nation_id, target_nation_id, rel, sizeof(rel)) != 0 ||
        strcmp(rel, "WAR") != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Not at war with target nation", "Нет войны с выбранной страной"));
        }
        return -1;
    }

    DbProvince provs[256];
    int prov_count = 0;
    DbNeighbor neighbors[1024];
    int neighbor_count = 0;
    DbUnit units[1024];
    int unit_count = 0;
    if (db_load_provinces(db, provs, 256, &prov_count) != 0 ||
        db_load_neighbors(db, neighbors, 1024, &neighbor_count) != 0 ||
        db_load_units(db, units, 1024, &unit_count) != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Failed to load map data", "Ошибка загрузки данных карты"));
        }
        return -1;
    }

    int front_provs[256];
    int front_count = 0;
    for (int i = 0; i < neighbor_count; i++) {
        int pa = find_province_idx(provs, prov_count, neighbors[i].province_a_id);
        int pb = find_province_idx(provs, prov_count, neighbors[i].province_b_id);
        if (pa < 0 || pb < 0) continue;

        int cand = 0;
        if (provs[pa].controller_id == nation_id && provs[pb].controller_id == target_nation_id) {
            cand = provs[pa].id;
        } else if (provs[pb].controller_id == nation_id && provs[pa].controller_id == target_nation_id) {
            cand = provs[pb].id;
        }
        if (cand <= 0) continue;

        bool dup = false;
        for (int k = 0; k < front_count; k++) {
            if (front_provs[k] == cand) {
                dup = true;
                break;
            }
        }
        if (!dup && front_count < 256) {
            front_provs[front_count++] = cand;
        }
    }

    if (front_count == 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("No shared border with target nation", "Нет общей границы с выбранной страной"));
        }
        return 0;
    }

    bool passable[256];
    build_passable_mask(db, nation_id, provs, prov_count, passable);

    int ordered = 0;
    int attacking = 0;
    int advancing = 0;
    int eligible = 0;

    for (int i = 0; i < unit_count; i++) {
        if (units[i].nation_id != nation_id || units[i].army_id != army_id) {
            continue;
        }
        if (units[i].target_province_id != 0 || units[i].is_encircled) {
            continue;
        }
        if (units[i].max_org <= 0.0 || (units[i].org / units[i].max_org) < 0.25) {
            continue;
        }
        eligible++;

        int uid = units[i].id;
        int src_prov = units[i].province_id;

        int best_target = 0;
        int best_defs = 0;
        double best_def_str = 0.0;

        for (int n = 0; n < neighbor_count; n++) {
            int cand_id = 0;
            if (neighbors[n].province_a_id == src_prov) cand_id = neighbors[n].province_b_id;
            else if (neighbors[n].province_b_id == src_prov) cand_id = neighbors[n].province_a_id;
            if (cand_id <= 0) continue;

            int ci = find_province_idx(provs, prov_count, cand_id);
            if (ci < 0 || provs[ci].controller_id != target_nation_id) {
                continue;
            }

            int def_cnt = 0;
            double def_str = 0.0;
            for (int k = 0; k < unit_count; k++) {
                if (units[k].province_id != cand_id || units[k].nation_id == nation_id) {
                    continue;
                }
                char urel[16] = {0};
                if (db_get_diplomacy_relation(db, nation_id, units[k].nation_id, urel, sizeof(urel)) == 0 &&
                    strcmp(urel, "WAR") == 0) {
                    double k_max_hp = units[k].max_hp > 1.0 ? units[k].max_hp : 100.0;
                    double k_eff = (units[k].soft_defense + units[k].hard_defense) * 0.5;
                    def_str += k_eff * (units[k].hp / k_max_hp) * (0.35 + 0.65 * units[k].equip_ratio);
                    def_cnt++;
                }
            }

            if (best_target == 0) {
                best_target = cand_id;
                best_defs = def_cnt;
                best_def_str = def_str;
            } else if (def_cnt == 0 && best_defs > 0) {
                best_target = cand_id;
                best_defs = 0;
                best_def_str = 0.0;
            } else if (def_cnt > 0 && best_defs > 0) {
                if (def_str < best_def_str - 0.001 ||
                    (fabs(def_str - best_def_str) <= 0.001 && def_cnt < best_defs)) {
                    best_target = cand_id;
                    best_defs = def_cnt;
                    best_def_str = def_str;
                }
            }
        }

        if (best_target > 0) {
            if (engine_issue_move_order(db, nation_id, &uid, 1, best_target, NULL, 0) == 0) {
                ordered++;
                attacking++;
            }
            continue;
        }

        int best_dest = 0;
        int best_len = 9999;
        int path[256];
        for (int f = 0; f < front_count; f++) {
            if (front_provs[f] == src_prov) continue;
            int plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                                     nation_id, passable, src_prov, front_provs[f],
                                     true, path, 256);
            if (plen <= 0) {
                plen = find_path_bfs(provs, prov_count, neighbors, neighbor_count,
                                     nation_id, passable, src_prov, front_provs[f],
                                     false, path, 256);
            }
            if (plen > 0 && plen < best_len) {
                best_len = plen;
                best_dest = front_provs[f];
            }
        }

        if (best_dest > 0 && engine_issue_move_order(db, nation_id, &uid, 1, best_dest, NULL, 0) == 0) {
            ordered++;
            advancing++;
        }
    }

    if (msg && msg_len > 0) {
        if (ordered > 0) {
            if (attacking > 0 && advancing > 0) {
                snprintf(msg, (size_t)msg_len,
                         et("Advance: %d attacking, %d moving to front", "Наступление: %d в атаку, %d к фронту"),
                         attacking, advancing);
            } else if (attacking > 0) {
                snprintf(msg, (size_t)msg_len,
                         et("Advance: %d div attacking", "Наступление: %d див. в атаку"),
                         attacking);
            } else {
                snprintf(msg, (size_t)msg_len,
                         et("Advance: %d div moving to front", "Наступление: %d див. к фронту"),
                         advancing);
            }
        } else if (eligible == 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Advance: no ready idle divisions", "Наступление: нет готовых свободных дивизий"));
        } else {
            snprintf(msg, (size_t)msg_len, "%s", et("Advance: no valid target", "Наступление: нет доступных целей"));
        }
    }
    return ordered;
}

static double trade_resource_price(const char *resource_type) {
    if (!resource_type) return 0.0;
    if (strcmp(resource_type, "RAW") == 0) return 1.0;
    if (strcmp(resource_type, "FUEL") == 0) return 1.5;
    if (strcmp(resource_type, "FOOD") == 0) return 0.8;
    return 0.0;
}

static int get_existing_trade_amount(sqlite3 *conn, int buyer_id, int seller_id, const char *resource_type) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT amount FROM trade_contracts "
            "WHERE buyer_id = ?1 AND seller_id = ?2 AND resource_type = ?3;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_int(stmt, 1, buyer_id);
    sqlite3_bind_int(stmt, 2, seller_id);
    sqlite3_bind_text(stmt, 3, resource_type, -1, SQLITE_STATIC);
    int amt = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        amt = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return amt;
}

int engine_set_trade_contract(HoIDB *db,
                              int buyer_id,
                              int seller_id,
                              const char *resource_type,
                              int amount,
                              char *msg,
                              int msg_len) {
    if (!db || !resource_type || buyer_id <= 0 || seller_id <= 0 || buyer_id == seller_id) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Invalid trade parameters", "Неверные параметры торговли"));
        }
        return -1;
    }

    double price = trade_resource_price(resource_type);
    if (price <= 0.0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Invalid resource type", "Неверный тип ресурса"));
        }
        return -1;
    }

    sqlite3 *conn = db_raw_handle(db);
    if (amount <= 0) {
        if (db_delete_trade_contract(conn, buyer_id, seller_id, resource_type) != 0) {
            if (msg && msg_len > 0) {
                snprintf(msg, (size_t)msg_len, "%s", et("Failed to cancel contract", "Не удалось отменить контракт"));
            }
            return -1;
        }
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Trade contract canceled", "Торговый контракт отменён"));
        }
        return 0;
    }

    char rel[16] = {0};
    if (db_get_diplomacy_relation(db, buyer_id, seller_id, rel, sizeof(rel)) != 0) {
        return -1;
    }
    if (strcmp(rel, "WAR") == 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Cannot trade while at war", "Нельзя торговать в состоянии войны"));
        }
        return -1;
    }

    if (db_is_embargoed(conn, buyer_id, seller_id) == 1) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Trade blocked by embargo", "Торговля заблокирована эмбарго"));
        }
        return -1;
    }

    int avail = 0;
    if (db_get_nation_trade_surplus(conn, seller_id, resource_type, &avail) != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Failed to check seller surplus", "Не удалось проверить профицит"));
        }
        return -1;
    }
    int existing = get_existing_trade_amount(conn, buyer_id, seller_id, resource_type);
    int max_allowed = avail + existing;
    if (max_allowed <= 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Seller has no surplus", "У продавца нет профицита"));
        }
        return -1;
    }
    if (amount > max_allowed) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len,
                     et("Exceeds available surplus (max %d)", "Превышает доступный профицит (макс. %d)"),
                     max_allowed);
        }
        return -1;
    }

    if (db_upsert_trade_contract(conn, buyer_id, seller_id, resource_type, amount, price) != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Failed to save trade contract", "Не удалось сохранить контракт"));
        }
        return -1;
    }

    if (msg && msg_len > 0) {
        snprintf(msg, (size_t)msg_len,
                 et("Trade contract: %s x%d", "Контракт: %s x%d"),
                 resource_type, amount);
    }
    return 0;
}

static bool is_nation_at_war(sqlite3 *conn, int nation_id);

int engine_set_conscription_law(HoIDB *db,
                                int nation_id,
                                const char *law_code,
                                char *msg,
                                int msg_len) {
    if (!db || nation_id <= 0 || !law_code) return -1;
    bool is_vol = (strcmp(law_code, "VOLUNTEER") == 0);
    bool is_lim = (strcmp(law_code, "LIMITED") == 0);
    bool is_ext = (strcmp(law_code, "EXTENDED") == 0);
    bool is_all = (strcmp(law_code, "ALL_ADULTS") == 0);
    if (!is_vol && !is_lim && !is_ext && !is_all) return -1;

    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) return -1;
    int ni = find_nation_idx(nations, ncount, nation_id);
    if (ni < 0) return -1;
    DbNation *n = &nations[ni];
    if (strcmp(n->conscription_law, law_code) == 0) return 0;

    sqlite3 *conn = db_raw_handle(db);
    bool at_war = is_nation_at_war(conn, nation_id);
    bool auth = (strcmp(n->ideology, "FASCISM") == 0 || strcmp(n->ideology, "COMMUNISM") == 0);
    if (is_ext && !at_war && !auth) {
        if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Requires war or Fascism/Communism", "Нужна война или фашизм/коммунизм"));
        return -1;
    }
    if (is_all && (!at_war || n->morale < 35.0)) {
        if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Requires war and morale >= 35%", "Нужна война и дух >= 35%"));
        return -1;
    }
    const double cost = 75.0;
    if (n->political_power < cost) {
        if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Need 75 PP to change law", "Нужно 75 ПВ для смены закона"));
        return -1;
    }
    if (db_begin(db) != 0) return -1;
    double new_stab = is_all ? (n->stability - 5.0) : n->stability;
    if (new_stab < 0.0) new_stab = 0.0;
    sqlite3_stmt *s = NULL;
    int ok = -1;
    if (sqlite3_prepare_v2(conn,
            "UPDATE nations SET political_power = MAX(0.0, political_power - ?1), stability = ?2, conscription_law = ?3 WHERE id = ?4;",
            -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_double(s, 1, cost);
        sqlite3_bind_double(s, 2, new_stab);
        sqlite3_bind_text(s, 3, law_code, -1, SQLITE_STATIC);
        sqlite3_bind_int(s, 4, nation_id);
        if (sqlite3_step(s) == SQLITE_DONE) ok = 0;
        sqlite3_finalize(s);
    }
    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Conscription law updated (-75 PP)", "Закон о призыве изменён (-75 ПВ)"));
    return 0;
}

int engine_set_economy_law(HoIDB *db,
                           int nation_id,
                           const char *law_code,
                           char *msg,
                           int msg_len) {
    if (!db || nation_id <= 0 || !law_code) return -1;
    bool is_civ = (strcmp(law_code, "CIVILIAN") == 0);
    bool is_emob = (strcmp(law_code, "EARLY_MOB") == 0);
    bool is_war = (strcmp(law_code, "WAR_ECON") == 0);
    bool is_tot = (strcmp(law_code, "TOTAL_MOB") == 0);
    if (!is_civ && !is_emob && !is_war && !is_tot) return -1;

    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) return -1;
    int ni = find_nation_idx(nations, ncount, nation_id);
    if (ni < 0) return -1;
    DbNation *n = &nations[ni];
    if (strcmp(n->economy_law, law_code) == 0) return 0;

    sqlite3 *conn = db_raw_handle(db);
    bool at_war = is_nation_at_war(conn, nation_id);
    bool auth = (strcmp(n->ideology, "FASCISM") == 0 || strcmp(n->ideology, "COMMUNISM") == 0);
    double esc = 0.0;
    db_get_global_escalation(db, &esc);
    if (is_emob && !at_war && esc < 15.0) {
        if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Requires war or Escalation >= 15%", "Нужна война или эскалация >= 15%"));
        return -1;
    }
    if (is_war && !at_war && !auth) {
        if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Requires war or Fascism/Communism", "Нужна война или фашизм/коммунизм"));
        return -1;
    }
    if (is_tot && !at_war) {
        if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Requires active war", "Нужна активная война"));
        return -1;
    }
    const double cost = 75.0;
    if (n->political_power < cost) {
        if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Need 75 PP to change law", "Нужно 75 ПВ для смены закона"));
        return -1;
    }
    if (db_begin(db) != 0) return -1;
    double new_stab = is_tot ? (n->stability - 10.0) : n->stability;
    if (new_stab < 0.0) new_stab = 0.0;
    sqlite3_stmt *s = NULL;
    int ok = -1;
    if (sqlite3_prepare_v2(conn,
            "UPDATE nations SET political_power = MAX(0.0, political_power - ?1), stability = ?2, economy_law = ?3 WHERE id = ?4;",
            -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_double(s, 1, cost);
        sqlite3_bind_double(s, 2, new_stab);
        sqlite3_bind_text(s, 3, law_code, -1, SQLITE_STATIC);
        sqlite3_bind_int(s, 4, nation_id);
        if (sqlite3_step(s) == SQLITE_DONE) ok = 0;
        sqlite3_finalize(s);
    }
    if (ok != 0 || db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (msg && msg_len > 0) snprintf(msg, (size_t)msg_len, "%s", et("Economy law updated (-75 PP)", "Закон экономики изменён (-75 ПВ)"));
    return 0;
}

int engine_enact_decision(HoIDB *db,
                          int nation_id,
                          const char *decision_code,
                          char *msg,
                          int msg_len) {
    if (!db || nation_id <= 0 || !decision_code) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Invalid decision parameters", "Неверные параметры решения"));
        }
        return -1;
    }

    bool is_ration = (strcmp(decision_code, "CIVILIAN_RATION") == 0);
    bool is_mother = (strcmp(decision_code, "AGIT_MOTHERLAND") == 0);
    bool is_nstep  = (strcmp(decision_code, "AGIT_NOT_A_STEP") == 0);
    bool is_front  = (strcmp(decision_code, "AGIT_ALL_FOR_FRONT") == 0);
    bool is_stakh  = (strcmp(decision_code, "AGIT_STAKHANOV") == 0);
    if (!is_ration && !is_mother && !is_nstep && !is_front && !is_stakh) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Unknown decision", "Неизвестное решение"));
        }
        return -1;
    }

    sqlite3 *conn = db_raw_handle(db);
    if (db_get_nation_decision_active(conn, nation_id, decision_code) == 1) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Decision already active", "Решение уже активно"));
        }
        return -1;
    }

    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) {
        return -1;
    }
    int ni = find_nation_idx(nations, ncount, nation_id);
    if (ni < 0) {
        return -1;
    }
    if ((is_mother || is_nstep || is_front || is_stakh) &&
        strcmp(nations[ni].tag, "SOV") != 0) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Available only for USSR", "Доступно только для СССР"));
        }
        return -1;
    }

    double pp_cost = is_ration ? 50.0
                   : is_mother ? 40.0
                   : is_nstep  ? 50.0
                   : is_front  ? 45.0 : 35.0;
    int dur_days = is_nstep ? 90 : 120;

    if (db_begin(db) != 0) {
        return -1;
    }

    if (spend_political_power(db, nation_id, pp_cost, msg, msg_len > 0 ? (size_t)msg_len : 0) != 0) {
        db_rollback(db);
        return -1;
    }

    if (!is_ration) {
        double dm = is_mother ? 20.0 : (is_stakh ? 5.0 : 0.0);
        double ds = is_mother ? 10.0 : (is_stakh ? 10.0 : 0.0);
        if (dm != 0.0 || ds != 0.0) {
            sqlite3_stmt *s_ms = NULL;
            if (sqlite3_prepare_v2(conn,
                    "UPDATE nations SET morale = MAX(0.0, MIN(100.0, morale + ?1)), "
                    "stability = MAX(0.0, MIN(100.0, stability + ?2)) WHERE id = ?3;",
                    -1, &s_ms, NULL) == SQLITE_OK) {
                sqlite3_bind_double(s_ms, 1, dm);
                sqlite3_bind_double(s_ms, 2, ds);
                sqlite3_bind_int(s_ms, 3, nation_id);
                sqlite3_step(s_ms);
                sqlite3_finalize(s_ms);
            }
        }
        db_set_nation_decision_days(conn, nation_id, decision_code, 1, dur_days);
        char desc[180];
        snprintf(desc, sizeof(desc), "%s enacted %s (%dd).", nations[ni].name, decision_code, dur_days);
        log_event(db, "DECISION", desc);
        if (db_commit(db) != 0) {
            db_rollback(db);
            return -1;
        }
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Agitprop decision enacted", "Решение агитпропа принято"));
        }
        return 0;
    }

    sqlite3_stmt *s_stab = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE nations SET stability = MAX(0.0, stability - 10.0) WHERE id = ?1;",
            -1, &s_stab, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(s_stab, 1, nation_id);
    int rc = sqlite3_step(s_stab);
    sqlite3_finalize(s_stab);
    if (rc != SQLITE_DONE) {
        db_rollback(db);
        return -1;
    }

    if (db_set_nation_decision_days(conn, nation_id, decision_code, 1, 120) != 0) {
        db_rollback(db);
        return -1;
    }

    char desc[192];
    snprintf(desc, sizeof(desc), "%s enacted Civilian Rationing (-10 stability, -35%% civilian food use).",
             nations[ni].name);
    log_event(db, "DECISION", desc);

    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }

    if (msg && msg_len > 0) {
        snprintf(msg, (size_t)msg_len, "%s",
                 et("Civilian Rationing enacted (-50 PP, -10 stab)", "Голодомор гражданских принят (-50 ПВ, -10 стаб.)"));
    }
    return 0;
}

int engine_set_embargo(HoIDB *db,
                       int issuer_id,
                       int target_id,
                       int active,
                       char *msg,
                       int msg_len) {
    if (!db || issuer_id <= 0 || target_id <= 0 || issuer_id == target_id) {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len, "%s", et("Invalid embargo parameters", "Неверные параметры эмбарго"));
        }
        return -1;
    }

    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) {
        return -1;
    }
    int ii = find_nation_idx(nations, ncount, issuer_id);
    int ti = find_nation_idx(nations, ncount, target_id);
    if (ii < 0 || ti < 0) {
        return -1;
    }

    sqlite3 *conn = db_raw_handle(db);
    if (active) {
        char rel[16] = {0};
        if (db_get_diplomacy_relation(db, issuer_id, target_id, rel, sizeof(rel)) == 0 &&
            strcmp(rel, "ALLIANCE") == 0) {
            if (msg && msg_len > 0) {
                snprintf(msg, (size_t)msg_len, "%s",
                         et("Cannot embargo an ally", "Нельзя ввести эмбарго против союзника"));
            }
            return -1;
        }
    }
    int exists = 0;
    sqlite3_stmt *s_chk = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT 1 FROM trade_embargoes WHERE issuer_id = ?1 AND target_id = ?2 LIMIT 1;",
            -1, &s_chk, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(s_chk, 1, issuer_id);
    sqlite3_bind_int(s_chk, 2, target_id);
    if (sqlite3_step(s_chk) == SQLITE_ROW) {
        exists = 1;
    }
    sqlite3_finalize(s_chk);

    int want = active ? 1 : 0;
    if (exists == want) {
        return 0;
    }

    if (db_set_embargo(conn, issuer_id, target_id, want) != 0) {
        return -1;
    }

    if (active) {
        db_delete_trade_between(conn, issuer_id, target_id);
        char desc[192];
        snprintf(desc, sizeof(desc), "%s imposed a trade embargo on %s.",
                 nations[ii].name, nations[ti].name);
        log_event(db, "EMBARGO", desc);
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len,
                     et("Embargo imposed on %s", "Эмбарго против %s"),
                     nations[ti].tag);
        }
    } else {
        if (msg && msg_len > 0) {
            snprintf(msg, (size_t)msg_len,
                     et("Embargo lifted on %s", "Эмбарго снято с %s"),
                     nations[ti].tag);
        }
    }
    return 0;
}

static void step_trade_contracts(HoIDB *db) {
    sqlite3 *conn = db_raw_handle(db);
    DbTradeContract contracts[128];
    int count = 0;
    if (db_load_trade_contracts(conn, contracts, 128, &count) != 0 || count <= 0) {
        return;
    }

    sqlite3_stmt *s_get = NULL;
    sqlite3_stmt *s_upd = NULL;
    sqlite3_stmt *s_food = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT budget_treasury FROM nation_resources WHERE nation_id = ?1;",
            -1, &s_get, NULL) != SQLITE_OK) {
        return;
    }
    if (sqlite3_prepare_v2(conn,
            "UPDATE nation_resources SET budget_treasury = MAX(0.0, budget_treasury + ?1) WHERE nation_id = ?2;",
            -1, &s_upd, NULL) != SQLITE_OK) {
        sqlite3_finalize(s_get);
        return;
    }
    if (sqlite3_prepare_v2(conn,
            "UPDATE nation_resources SET food_stock = MAX(0.0, MIN(999.0, food_stock + ?1)) WHERE nation_id = ?2;",
            -1, &s_food, NULL) != SQLITE_OK) {
        sqlite3_finalize(s_get);
        sqlite3_finalize(s_upd);
        return;
    }

    for (int i = 0; i < count; i++) {
        const DbTradeContract *c = &contracts[i];
        DbNationEconomy buyer_econ = {0}, seller_econ = {0};
        bool buyer_alive = (db_get_nation_economy(db, c->buyer_id, &buyer_econ) == 0 && buyer_econ.provinces_controlled > 0);
        bool seller_alive = (db_get_nation_economy(db, c->seller_id, &seller_econ) == 0 && seller_econ.provinces_controlled > 0);
        if (!buyer_alive || !seller_alive) {
            db_delete_trade_contract(conn, c->buyer_id, c->seller_id, c->resource_type);
            continue;
        }
        char rel[16] = {0};
        db_get_diplomacy_relation(db, c->buyer_id, c->seller_id, rel, sizeof(rel));
        if (strcmp(rel, "WAR") == 0 || db_is_embargoed(conn, c->buyer_id, c->seller_id) == 1) {
            db_delete_trade_contract(conn, c->buyer_id, c->seller_id, c->resource_type);
            continue;
        }

        double cost = (double)c->amount * c->price_per_unit;
        double buyer_treasury = 0.0;
        sqlite3_reset(s_get);
        sqlite3_bind_int(s_get, 1, c->buyer_id);
        if (sqlite3_step(s_get) == SQLITE_ROW) {
            buyer_treasury = sqlite3_column_double(s_get, 0);
        }

        if (buyer_treasury < cost) {
            db_delete_trade_contract(conn, c->buyer_id, c->seller_id, c->resource_type);
            continue;
        }

        sqlite3_reset(s_upd);
        sqlite3_bind_double(s_upd, 1, -cost);
        sqlite3_bind_int(s_upd, 2, c->buyer_id);
        sqlite3_step(s_upd);

        sqlite3_reset(s_upd);
        sqlite3_bind_double(s_upd, 1, cost);
        sqlite3_bind_int(s_upd, 2, c->seller_id);
        sqlite3_step(s_upd);

        if (strcmp(c->resource_type, "FOOD") == 0) {
            double food_delta = (double)c->amount * 0.25;
            sqlite3_reset(s_food);
            sqlite3_bind_double(s_food, 1, food_delta);
            sqlite3_bind_int(s_food, 2, c->buyer_id);
            sqlite3_step(s_food);

            sqlite3_reset(s_food);
            sqlite3_bind_double(s_food, 1, -food_delta);
            sqlite3_bind_int(s_food, 2, c->seller_id);
            sqlite3_step(s_food);
        }
    }

    sqlite3_finalize(s_get);
    sqlite3_finalize(s_upd);
    sqlite3_finalize(s_food);
}

static bool is_nation_at_war(sqlite3 *conn, int nation_id) {
    bool at_war = false;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT 1 FROM diplomacy WHERE (nation_a_id = ?1 OR nation_b_id = ?1) AND relation_type = 'WAR' LIMIT 1;",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, nation_id);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            at_war = true;
        }
        sqlite3_finalize(stmt);
    }
    return at_war;
}

static bool are_nations_neighbors(const DbProvince *provs,
                                  int prov_count,
                                  const DbNeighbor *neighbors,
                                  int neighbor_count,
                                  int nation_a,
                                  int nation_b) {
    for (int i = 0; i < neighbor_count; i++) {
        int ia = find_province_idx(provs, prov_count, neighbors[i].province_a_id);
        int ib = find_province_idx(provs, prov_count, neighbors[i].province_b_id);
        if (ia < 0 || ib < 0) continue;
        int ca = provs[ia].controller_id;
        int cb = provs[ib].controller_id;
        if ((ca == nation_a && cb == nation_b) || (ca == nation_b && cb == nation_a)) {
            return true;
        }
    }
    return false;
}

static void step_ai_diplomacy(HoIDB *db,
                              int game_day,
                              const DbNation *nations,
                              int nation_count,
                              const DbProvince *provs,
                              int prov_count,
                              const DbNeighbor *neighbors,
                              int neighbor_count) {
    if (!db || !nations || nation_count <= 0 || game_day % 15 != 0) {
        return;
    }

    sqlite3 *conn = db_raw_handle(db);
    int limit = nation_count < 64 ? nation_count : 64;
    bool alive[64];
    double threat[64];
    bool has_high_threat = false;

    for (int i = 0; i < limit; i++) {
        alive[i] = false;
        threat[i] = 0.0;

        sqlite3_stmt *sp = NULL;
        if (sqlite3_prepare_v2(conn,
                "SELECT COUNT(*) FROM provinces WHERE controller_id = ?1;",
                -1, &sp, NULL) == SQLITE_OK) {
            sqlite3_bind_int(sp, 1, nations[i].id);
            if (sqlite3_step(sp) == SQLITE_ROW && sqlite3_column_int(sp, 0) > 0) {
                alive[i] = true;
            }
            sqlite3_finalize(sp);
        }

        sqlite3_stmt *st = NULL;
        if (sqlite3_prepare_v2(conn,
                "SELECT threat_level FROM nation_threat WHERE nation_id = ?1;",
                -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int(st, 1, nations[i].id);
            if (sqlite3_step(st) == SQLITE_ROW) {
                threat[i] = sqlite3_column_double(st, 0);
            }
            sqlite3_finalize(st);
        }

        if (threat[i] >= 45.0) {
            has_high_threat = true;
        }
    }

    if (!has_high_threat) {
        sqlite3_stmt *sm = NULL;
        if (sqlite3_prepare_v2(conn,
                "SELECT COALESCE(MAX(threat_level), 0.0) FROM nation_threat;",
                -1, &sm, NULL) == SQLITE_OK) {
            if (sqlite3_step(sm) == SQLITE_ROW && sqlite3_column_double(sm, 0) >= 45.0) {
                has_high_threat = true;
            }
            sqlite3_finalize(sm);
        }
    }

    if (has_high_threat) {
        bool has_alliance[64];
        for (int i = 0; i < limit; i++) {
            has_alliance[i] = false;
            if (!alive[i]) continue;
            sqlite3_stmt *sa = NULL;
            if (sqlite3_prepare_v2(conn,
                    "SELECT COUNT(*) FROM diplomacy "
                    "WHERE relation_type = 'ALLIANCE' AND (nation_a_id = ?1 OR nation_b_id = ?1);",
                    -1, &sa, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sa, 1, nations[i].id);
                if (sqlite3_step(sa) == SQLITE_ROW && sqlite3_column_int(sa, 0) > 0) {
                    has_alliance[i] = true;
                }
                sqlite3_finalize(sa);
            }
        }

        bool allied_one = false;
        for (int pass = 0; pass < 2 && !allied_one; pass++) {
            for (int i = 0; i < limit && !allied_one; i++) {
                if (nations[i].is_player || !alive[i] || threat[i] >= 45.0) continue;
                for (int j = i + 1; j < limit && !allied_one; j++) {
                    if (nations[j].is_player || !alive[j] || threat[j] >= 45.0) continue;
                    if (pass == 0 && (has_alliance[i] == has_alliance[j])) continue;

                    int a = nations[i].id < nations[j].id ? nations[i].id : nations[j].id;
                    int b = nations[i].id < nations[j].id ? nations[j].id : nations[i].id;
                    char rel[16] = {0};
                    int opinion = 0;

                    sqlite3_stmt *sd = NULL;
                    if (sqlite3_prepare_v2(conn,
                            "SELECT relation_type, opinion FROM diplomacy "
                            "WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
                            -1, &sd, NULL) == SQLITE_OK) {
                        sqlite3_bind_int(sd, 1, a);
                        sqlite3_bind_int(sd, 2, b);
                        if (sqlite3_step(sd) == SQLITE_ROW) {
                            const unsigned char *rt = sqlite3_column_text(sd, 0);
                            if (rt) snprintf(rel, sizeof(rel), "%s", (const char *)rt);
                            opinion = sqlite3_column_int(sd, 1);
                        }
                        sqlite3_finalize(sd);
                    }

                    if (strcmp(rel, "WAR") == 0 || strcmp(rel, "ALLIANCE") == 0 || opinion < 20) {
                        continue;
                    }

                    sqlite3_stmt *su = NULL;
                    if (sqlite3_prepare_v2(conn,
                            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) "
                            "VALUES (?1, ?2, 'ALLIANCE', 75) "
                            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET "
                            "relation_type = 'ALLIANCE', opinion = MAX(diplomacy.opinion, 75);",
                            -1, &su, NULL) == SQLITE_OK) {
                        sqlite3_bind_int(su, 1, a);
                        sqlite3_bind_int(su, 2, b);
                        if (sqlite3_step(su) == SQLITE_DONE) {
                            allied_one = true;
                            char desc[192];
                            snprintf(desc, sizeof(desc), "%s formed a defensive alliance with %s.",
                                     nations[i].name, nations[j].name);
                            log_event(db, "ALLIANCE", desc);
                        }
                        sqlite3_finalize(su);
                        if (allied_one) {
                            sync_alliance_bloc(db, nations[i].id, nations[j].id);
                        }
                    }
                }
            }
        }
    }

    bool peace_one = false;
    for (int i = 0; i < limit && !peace_one; i++) {
        if (nations[i].is_player || !alive[i]) continue;
        for (int j = i + 1; j < limit && !peace_one; j++) {
            if (nations[j].is_player || !alive[j]) continue;
            if (nations[i].morale >= 22.0 && nations[j].morale >= 22.0) continue;

            int a = nations[i].id < nations[j].id ? nations[i].id : nations[j].id;
            int b = nations[i].id < nations[j].id ? nations[j].id : nations[i].id;
            char rel[16] = {0};
            int wstart = 0;

            sqlite3_stmt *sd = NULL;
            if (sqlite3_prepare_v2(conn,
                    "SELECT relation_type, COALESCE(war_start_day, 0) FROM diplomacy "
                    "WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
                    -1, &sd, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sd, 1, a);
                sqlite3_bind_int(sd, 2, b);
                if (sqlite3_step(sd) == SQLITE_ROW) {
                    const unsigned char *rt = sqlite3_column_text(sd, 0);
                    if (rt) snprintf(rel, sizeof(rel), "%s", (const char *)rt);
                    wstart = sqlite3_column_int(sd, 1);
                }
                sqlite3_finalize(sd);
            }

            if (strcmp(rel, "WAR") != 0) continue;
            if (wstart <= 0 || (game_day - wstart) < 365) continue;

            sqlite3_stmt *su = NULL;
            if (sqlite3_prepare_v2(conn,
                    "UPDATE diplomacy SET relation_type = 'NEUTRAL', opinion = -10, "
                    "war_start_day = 0, war_score_a = 0.0, war_score_b = 0.0 "
                    "WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
                    -1, &su, NULL) == SQLITE_OK) {
                sqlite3_bind_int(su, 1, a);
                sqlite3_bind_int(su, 2, b);
                if (sqlite3_step(su) == SQLITE_DONE) {
                    peace_one = true;
                    sqlite3_stmt *sh = NULL;
                    if (sqlite3_prepare_v2(conn,
                            "UPDATE units SET target_province_id = NULL, move_progress = 0.0 "
                            "WHERE (nation_id = ?1 AND target_province_id IN (SELECT id FROM provinces WHERE controller_id = ?2)) "
                            "   OR (nation_id = ?2 AND target_province_id IN (SELECT id FROM provinces WHERE controller_id = ?1));",
                            -1, &sh, NULL) == SQLITE_OK) {
                        sqlite3_bind_int(sh, 1, nations[i].id);
                        sqlite3_bind_int(sh, 2, nations[j].id);
                        sqlite3_step(sh);
                        sqlite3_finalize(sh);
                    }
                    char desc[192];
                    snprintf(desc, sizeof(desc), "%s signed white peace with %s.",
                             nations[i].name, nations[j].name);
                    log_event(db, "PEACE", desc);
                }
                sqlite3_finalize(su);
            }
        }
    }

    if (has_high_threat) {
        bool embargoed_one = false;
        for (int i = 0; i < limit && !embargoed_one; i++) {
            if (nations[i].is_player || !alive[i] || threat[i] >= 40.0) continue;
            if (is_nation_at_war(conn, nations[i].id)) continue;
            for (int j = 0; j < limit && !embargoed_one; j++) {
                if (i == j || !alive[j] || threat[j] < 45.0) continue;
                bool is_nbr = are_nations_neighbors(provs, prov_count, neighbors, neighbor_count,
                                                    nations[i].id, nations[j].id);
                if (!is_nbr && threat[j] < 60.0) continue;
                int ea = nations[i].id < nations[j].id ? nations[i].id : nations[j].id;
                int eb = nations[i].id < nations[j].id ? nations[j].id : nations[i].id;
                char erel[16] = "NEUTRAL";
                int eop = 0;
                sqlite3_stmt *sed = NULL;
                if (sqlite3_prepare_v2(conn,
                        "SELECT relation_type, opinion FROM diplomacy "
                        "WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
                        -1, &sed, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(sed, 1, ea);
                    sqlite3_bind_int(sed, 2, eb);
                    if (sqlite3_step(sed) == SQLITE_ROW) {
                        const unsigned char *rt = sqlite3_column_text(sed, 0);
                        if (rt) snprintf(erel, sizeof(erel), "%s", (const char *)rt);
                        eop = sqlite3_column_int(sed, 1);
                    }
                    sqlite3_finalize(sed);
                }
                if (strcmp(erel, "ALLIANCE") == 0 || eop >= 20) continue;
                if (db_is_embargoed(conn, nations[i].id, nations[j].id) == 1) continue;
                if (engine_set_embargo(db, nations[i].id, nations[j].id, 1, NULL, 0) == 0) {
                    embargoed_one = true;
                }
            }
        }
    }

    DbTradeContract ai_contracts[128];
    int ai_contract_count = 0;
    db_load_trade_contracts(conn, ai_contracts, 128, &ai_contract_count);

    double food_price = trade_resource_price("FOOD");
    for (int i = 0; i < limit; i++) {
        if (nations[i].is_player || !alive[i]) continue;
        DbNationEconomy econ = {0};
        if (db_get_nation_economy(db, nations[i].id, &econ) != 0 || econ.provinces_controlled <= 0) {
            continue;
        }
        if (econ.food_stock >= 100.0) {
            for (int ci = 0; ci < ai_contract_count; ci++) {
                if (ai_contracts[ci].buyer_id == nations[i].id &&
                    strcmp(ai_contracts[ci].resource_type, "FOOD") == 0) {
                    int new_amt = ai_contracts[ci].amount <= 2 ? 0 : ai_contracts[ci].amount - 2;
                    engine_set_trade_contract(db, nations[i].id, ai_contracts[ci].seller_id, "FOOD", new_amt, NULL, 0);
                }
            }
            continue;
        }
        bool need_food = (econ.food_stock < 60.0) || (econ.food < econ.food_demand);
        if (!need_food || econ.budget_treasury < 25.0) continue;

        int best_seller = 0;
        int best_surp = 0;
        for (int j = 0; j < limit; j++) {
            if (i == j || !alive[j]) continue;
            char rel[16] = {0};
            if (db_get_diplomacy_relation(db, nations[i].id, nations[j].id, rel, sizeof(rel)) != 0 ||
                strcmp(rel, "WAR") == 0) {
                continue;
            }
            if (db_is_embargoed(conn, nations[i].id, nations[j].id) == 1) continue;
            int surp = 0;
            if (db_get_nation_trade_surplus(conn, nations[j].id, "FOOD", &surp) != 0 || surp <= 0) {
                continue;
            }
            if (surp > best_surp) {
                best_surp = surp;
                best_seller = nations[j].id;
            }
        }
        if (best_seller > 0 && best_surp > 0) {
            int max_amt = best_surp < 6 ? best_surp : 6;
            int cap_by_treasury = (int)((econ.budget_treasury * 0.10) / food_price);
            if (cap_by_treasury < 1) cap_by_treasury = 1;
            int amt = max_amt < cap_by_treasury ? max_amt : cap_by_treasury;
            if (amt < 1) amt = 1;
            int existing = get_existing_trade_amount(conn, nations[i].id, best_seller, "FOOD");
            if (existing < amt) {
                engine_set_trade_contract(db, nations[i].id, best_seller, "FOOD", amt, NULL, 0);
            }
        }
    }
}

static void step_ai_training(HoIDB *db,
                             const DbNation *nation,
                             const DbNationEconomy *econ) {
    if (!db || !nation || !econ || nation->is_player || econ->provinces_controlled <= 0) {
        return;
    }

    sqlite3 *conn = db_raw_handle(db);
    int cur_mp = nation->manpower;
    int init_mp = nation->initial_manpower;
    sqlite3_stmt *s_mp = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT manpower, initial_manpower FROM nations WHERE id = ?1;",
            -1, &s_mp, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_mp, 1, nation->id);
        if (sqlite3_step(s_mp) == SQLITE_ROW) {
            cur_mp = sqlite3_column_int(s_mp, 0);
            init_mp = sqlite3_column_int(s_mp, 1);
        }
        sqlite3_finalize(s_mp);
    }

    if (cur_mp < 10000 || (double)cur_mp < (double)init_mp * 0.30) {
        return;
    }

    DbEquipmentStock stock = {0};
    if (db_get_equipment_stock(db, nation->id, &stock) != 0) {
        return;
    }
    if (stock.inf_kit < 3000.0 && stock.trucks > 2500.0 && stock.tanks > 600.0 && econ->factories_mil >= 6) {
        int tot_m = econ->factories_mil;
        int f_inf = (tot_m * 3) / 4;
        int f_trk = tot_m / 8;
        if (f_trk < 1) f_trk = 1;
        int f_tnk = tot_m - f_inf - f_trk;
        if (f_tnk < 1) { f_tnk = 1; f_inf = tot_m - f_trk - f_tnk; }
        sqlite3_stmt *sr = NULL;
        const char *r_types[3] = {"INF_KIT", "TRUCK", "TANK"};
        int r_vals[3] = {f_inf, f_trk, f_tnk};
        for (int k = 0; k < 3; k++) {
            if (sqlite3_prepare_v2(conn,
                    "INSERT INTO equipment_production (nation_id, equip_type, factories_assigned) "
                    "VALUES (?1, ?2, ?3) "
                    "ON CONFLICT(nation_id, equip_type) DO UPDATE SET factories_assigned = excluded.factories_assigned;",
                    -1, &sr, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sr, 1, nation->id);
                sqlite3_bind_text(sr, 2, r_types[k], -1, SQLITE_STATIC);
                sqlite3_bind_int(sr, 3, r_vals[k]);
                sqlite3_step(sr);
                sqlite3_finalize(sr);
            }
        }
    }
    if (stock.inf_kit < 1200.0) {
        return;
    }

    int food_yield = 0;
    int prov_count = 0;
    sqlite3_stmt *s_food = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT "
            "  COALESCE(SUM(CASE terrain "
            "    WHEN 'PLAINS' THEN 7 "
            "    WHEN 'HILLS' THEN 5 "
            "    WHEN 'FOREST' THEN 4 "
            "    WHEN 'URBAN' THEN 3 "
            "    WHEN 'MARSH' THEN 3 "
            "    ELSE 3 END), 0), "
            "  COUNT(*) "
            "FROM provinces WHERE controller_id = ?1;",
            -1, &s_food, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_food, 1, nation->id);
        if (sqlite3_step(s_food) == SQLITE_ROW) {
            food_yield = sqlite3_column_int(s_food, 0);
            prov_count = sqlite3_column_int(s_food, 1);
        }
        sqlite3_finalize(s_food);
    }

    if (econ->food_stock <= 0.0) {
        return;
    }

    double food_prod = (double)food_yield;
    double food_base_mp = init_mp > 0 ? (double)init_mp : (double)(cur_mp > 0 ? cur_mp : 0);
    double civ_food_use = food_base_mp / 100000.0;
    if (db_get_nation_decision_active(conn, nation->id, "CIVILIAN_RATION") == 1) {
        civ_food_use *= 0.65;
    }
    int food_cap = (int)(food_prod - civ_food_use);
    if (food_cap < 0) food_cap = 0;

    int budget_cap = econ->budget_income / 3;
    if (budget_cap < 0) budget_cap = 0;

    (void)prov_count;
    int target_cap = econ->factories_mil + econ->factories_civ / 2 + 2;
    if (target_cap < 2) target_cap = 2;
    if (target_cap > food_cap) target_cap = food_cap;
    if (target_cap > budget_cap) target_cap = budget_cap;

    int cur_units = 0;
    int cur_training = 0;
    sqlite3_stmt *s_cnt = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT COUNT(*) FROM units WHERE nation_id = ?1;",
            -1, &s_cnt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_cnt, 1, nation->id);
        if (sqlite3_step(s_cnt) == SQLITE_ROW) {
            cur_units = sqlite3_column_int(s_cnt, 0);
        }
        sqlite3_finalize(s_cnt);
    }
    if (sqlite3_prepare_v2(conn,
            "SELECT COUNT(*) FROM training_queue WHERE nation_id = ?1;",
            -1, &s_cnt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_cnt, 1, nation->id);
        if (sqlite3_step(s_cnt) == SQLITE_ROW) {
            cur_training = sqlite3_column_int(s_cnt, 0);
        }
        sqlite3_finalize(s_cnt);
    }
    bool in_war = is_nation_at_war(conn, nation->id);
    int max_parallel = in_war ? (econ->factories_mil / 5) : (econ->factories_mil / 6);
    int par_cap = in_war ? 6 : 4;
    if (strcmp(nation->tag, "GER") == 0) {
        par_cap = 4;
    } else if (strcmp(nation->tag, "SOV") == 0 && in_war) {
        max_parallel = econ->factories_mil / 4;
        par_cap = 8;
    }
    if (max_parallel < 1) max_parallel = 1;
    if (max_parallel > par_cap) max_parallel = par_cap;

    int to_queue = max_parallel - cur_training;
    if (to_queue <= 0) {
        return;
    }

    DbUnitTemplate tpls[16];
    int tcount = 0;
    if (db_load_unit_templates(db, tpls, 16, &tcount) != 0 || tcount <= 0) {
        return;
    }

    while (to_queue > 0) {
        int total_after = cur_units + cur_training + 1;
        double projected_food_net = food_prod - civ_food_use - (double)total_after * 1.0;
        double projected_upkeep = (double)total_after * 3.0;
        if (cur_units + cur_training >= target_cap ||
            projected_food_net < 0.0 ||
            (double)econ->budget_income - projected_upkeep < 0.0) {
            break;
        }

        if (sqlite3_prepare_v2(conn,
                "SELECT manpower, initial_manpower FROM nations WHERE id = ?1;",
                -1, &s_mp, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_mp, 1, nation->id);
            if (sqlite3_step(s_mp) == SQLITE_ROW) {
                cur_mp = sqlite3_column_int(s_mp, 0);
                init_mp = sqlite3_column_int(s_mp, 1);
            }
            sqlite3_finalize(s_mp);
        }
        if (cur_mp < 10000 || (double)cur_mp < (double)init_mp * 0.30) {
            break;
        }

        if (db_get_equipment_stock(db, nation->id, &stock) != 0 || stock.inf_kit < 1200.0) {
            break;
        }

        int chosen_id = 0;
        for (int i = 0; i < tcount; i++) {
            if (tpls[i].req_tank > 0 &&
                stock.tanks >= (double)tpls[i].req_tank * 2.0 &&
                stock.trucks >= (double)tpls[i].req_truck * 1.5 &&
                stock.inf_kit >= 1200.0 + (double)tpls[i].req_inf_kit) {
                chosen_id = tpls[i].id;
                break;
            }
        }
        if (chosen_id == 0) {
            for (int i = 0; i < tcount; i++) {
                if (tpls[i].req_tank == 0 && tpls[i].req_truck > 0 &&
                    stock.trucks >= (double)tpls[i].req_truck * 2.0 &&
                    stock.inf_kit >= 1200.0 + (double)tpls[i].req_inf_kit) {
                    chosen_id = tpls[i].id;
                    break;
                }
            }
        }
        if (chosen_id == 0) {
            for (int i = 0; i < tcount; i++) {
                if (tpls[i].req_tank == 0 && tpls[i].req_truck == 0) {
                    chosen_id = tpls[i].id;
                    break;
                }
            }
        }
        if (chosen_id == 0) {
            chosen_id = tpls[0].id;
        }

        if (queue_training_core(db, nation->id, chosen_id, nation->capital_province_id, false, NULL, 0) != 0) {
            break;
        }
        cur_training++;
        to_queue--;
    }
}

static void step_ai_deploy_ready(HoIDB *db,
                                 const DbNation *nations,
                                 int nation_count,
                                 const DbProvince *provs,
                                 int prov_count,
                                 bool *out_deployed) {
    if (out_deployed) *out_deployed = false;
    sqlite3 *conn = db_raw_handle(db);
    DbUnitTemplate tpls[16];
    int tcount = 0;
    if (db_load_unit_templates(db, tpls, 16, &tcount) != 0 || tcount <= 0) {
        return;
    }

    for (int ni = 0; ni < nation_count; ni++) {
        if (nations[ni].is_player) continue;
        DbTrainingItem q[64];
        int qcount = 0;
        if (db_load_training_queue(db, nations[ni].id, q, 64, &qcount) != 0 || qcount <= 0) {
            continue;
        }
        for (int qi = 0; qi < qcount; qi++) {
            const DbTrainingItem *it = &q[qi];
            if (it->training_progress < 100.0) continue;
            if (it->alloc_inf_kit < it->req_inf_kit ||
                it->alloc_truck < it->req_truck ||
                it->alloc_tank < it->req_tank) {
                continue;
            }
            const DbUnitTemplate *tpl = NULL;
            for (int ti = 0; ti < tcount; ti++) {
                if (tpls[ti].id == it->template_id) {
                    tpl = &tpls[ti];
                    break;
                }
            }
            if (!tpl) continue;
            int deploy_pid = resolve_deploy_province(&nations[ni], provs, prov_count,
                                                     nations[ni].capital_province_id, it->deploy_province_id);
            if (deploy_pid <= 0) continue;

            sqlite3_stmt *s_ins = NULL;
            sqlite3_stmt *s_del = NULL;
            if (sqlite3_prepare_v2(conn,
                    "INSERT INTO units (nation_id, template_id, province_id, target_province_id, move_progress, org, hp, equip_ratio, is_encircled) "
                    "VALUES (?1, ?2, ?3, NULL, 0.0, ?4, ?5, 1.0, 0);",
                    -1, &s_ins, NULL) == SQLITE_OK &&
                sqlite3_prepare_v2(conn,
                    "DELETE FROM training_queue WHERE id = ?1 AND nation_id = ?2;",
                    -1, &s_del, NULL) == SQLITE_OK) {
                sqlite3_bind_int(s_ins, 1, nations[ni].id);
                sqlite3_bind_int(s_ins, 2, it->template_id);
                sqlite3_bind_int(s_ins, 3, deploy_pid);
                sqlite3_bind_double(s_ins, 4, tpl->max_org);
                sqlite3_bind_double(s_ins, 5, tpl->max_hp);
                sqlite3_bind_int(s_del, 1, it->id);
                sqlite3_bind_int(s_del, 2, nations[ni].id);
                if (sqlite3_step(s_ins) == SQLITE_DONE && sqlite3_step(s_del) == SQLITE_DONE) {
                    if (out_deployed) *out_deployed = true;
                }
            }
            sqlite3_finalize(s_ins);
            sqlite3_finalize(s_del);
        }
    }
}

typedef struct {
    int target_nid;
    int border_provs;
    int enemy_units_near;
    int touches_capital;
    double score;
    int is_war;
} AiFrontTarget;

static int count_shared_border_provs(const DbProvince *provs,
                                     int prov_count,
                                     const DbNeighbor *neighbors,
                                     int neighbor_count,
                                     int nation_id,
                                     int target_nid,
                                     int capital_prov_id,
                                     int *out_front_provs,
                                     int max_front_provs,
                                     int *out_touches_capital) {
    int cnt = 0;
    int touches_cap = 0;
    for (int i = 0; i < neighbor_count; i++) {
        int pa = find_province_idx(provs, prov_count, neighbors[i].province_a_id);
        int pb = find_province_idx(provs, prov_count, neighbors[i].province_b_id);
        if (pa < 0 || pb < 0) continue;

        int cand = 0;
        if (provs[pa].controller_id == nation_id && provs[pb].controller_id == target_nid) {
            cand = provs[pa].id;
        } else if (provs[pb].controller_id == nation_id && provs[pa].controller_id == target_nid) {
            cand = provs[pb].id;
        }
        if (cand <= 0) continue;
        if (cand == capital_prov_id) touches_cap = 1;

        bool dup = false;
        for (int k = 0; k < cnt; k++) {
            if (out_front_provs[k] == cand) {
                dup = true;
                break;
            }
        }
        if (!dup && cnt < max_front_provs) {
            out_front_provs[cnt++] = cand;
        }
    }
    if (out_touches_capital) *out_touches_capital = touches_cap;
    return cnt;
}

static void step_ai_capital_defense(HoIDB *db,
                                    const DbNation *nations,
                                    int nation_count,
                                    const DbProvince *provs,
                                    int prov_count,
                                    const DbNeighbor *neighbors,
                                    int neighbor_count,
                                    DbUnit *units,
                                    int unit_count) {
    sqlite3 *conn = db_raw_handle(db);
    for (int ni = 0; ni < nation_count; ni++) {
        if (nations[ni].is_player) continue;
        int nid = nations[ni].id;
        if (!is_nation_at_war(conn, nid)) continue;

        int cap_id = nations[ni].capital_province_id;
        int cap_idx = find_province_idx(provs, prov_count, cap_id);
        if (cap_idx < 0 || provs[cap_idx].controller_id != nid) continue;

        int cap_defenders = 0;
        for (int u = 0; u < unit_count; u++) {
            if (units[u].nation_id != nid || units[u].is_encircled) continue;
            if (units[u].province_id == cap_id || units[u].target_province_id == cap_id) {
                cap_defenders++;
            }
        }
        if (cap_defenders > 0) continue;

        bool enemy_near = false;
        for (int i = 0; i < neighbor_count && !enemy_near; i++) {
            int adj = 0;
            if (neighbors[i].province_a_id == cap_id) adj = neighbors[i].province_b_id;
            else if (neighbors[i].province_b_id == cap_id) adj = neighbors[i].province_a_id;
            if (adj <= 0) continue;
            int adj_idx = find_province_idx(provs, prov_count, adj);
            if (adj_idx < 0) continue;

            char rel[16] = {0};
            if (provs[adj_idx].controller_id != nid &&
                db_get_diplomacy_relation(db, nid, provs[adj_idx].controller_id, rel, sizeof(rel)) == 0 &&
                strcmp(rel, "WAR") == 0) {
                enemy_near = true;
                break;
            }
            for (int u = 0; u < unit_count; u++) {
                if (units[u].province_id == adj && units[u].nation_id != nid) {
                    if (db_get_diplomacy_relation(db, nid, units[u].nation_id, rel, sizeof(rel)) == 0 &&
                        strcmp(rel, "WAR") == 0) {
                        enemy_near = true;
                        break;
                    }
                }
            }
            if (!enemy_near && provs[adj_idx].controller_id == nid) {
                for (int j = 0; j < neighbor_count && !enemy_near; j++) {
                    int adj2 = 0;
                    if (neighbors[j].province_a_id == adj) adj2 = neighbors[j].province_b_id;
                    else if (neighbors[j].province_b_id == adj) adj2 = neighbors[j].province_a_id;
                    if (adj2 <= 0 || adj2 == cap_id) continue;
                    for (int u = 0; u < unit_count; u++) {
                        if (units[u].province_id == adj2 && units[u].nation_id != nid) {
                            if (db_get_diplomacy_relation(db, nid, units[u].nation_id, rel, sizeof(rel)) == 0 &&
                                strcmp(rel, "WAR") == 0) {
                                enemy_near = true;
                                break;
                            }
                        }
                    }
                }
            }
        }
        if (!enemy_near) continue;

        bool passable[256];
        build_passable_mask(db, nid, provs, prov_count, passable);

        int best_u = -1;
        int best_dist = 999999;
        for (int u = 0; u < unit_count; u++) {
            if (units[u].nation_id != nid || units[u].is_encircled || units[u].province_id == cap_id) {
                continue;
            }
            int d = front_path_len(provs, prov_count, neighbors, neighbor_count,
                                   nid, passable, units[u].province_id, cap_id);
            if (d < 0) continue;
            if (units[u].target_province_id > 0) d += 1;
            if (d < best_dist) {
                best_dist = d;
                best_u = u;
            }
        }
        if (best_u >= 0) {
            int uid = units[best_u].id;
            if (issue_move_order_core(db, nid, &uid, 1, cap_id, NULL, 0, false) == 0) {
                units[best_u].target_province_id = cap_id;
                units[best_u].move_progress = 0.0;
            }
        }
    }
}

static void step_ai_armies(HoIDB *db,
                           int game_day,
                           const DbNation *nations,
                           int nation_count,
                           const DbProvince *provs,
                           int prov_count,
                           const DbNeighbor *neighbors,
                           int neighbor_count,
                           DbUnit *units,
                           int unit_count) {
    sqlite3 *conn = db_raw_handle(db);
    int limit = nation_count < 64 ? nation_count : 64;
    double threat[64];
    bool alive[64];
    for (int i = 0; i < limit; i++) {
        threat[i] = 0.0;
        alive[i] = false;
        for (int p = 0; p < prov_count; p++) {
            if (provs[p].controller_id == nations[i].id) {
                alive[i] = true;
                break;
            }
        }
        sqlite3_stmt *st = NULL;
        if (sqlite3_prepare_v2(conn,
                "SELECT threat_level FROM nation_threat WHERE nation_id = ?1;",
                -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int(st, 1, nations[i].id);
            if (sqlite3_step(st) == SQLITE_ROW) {
                threat[i] = sqlite3_column_double(st, 0);
            }
            sqlite3_finalize(st);
        }
    }

    for (int ni = 0; ni < limit; ni++) {
        if (nations[ni].is_player || !alive[ni]) continue;
        int nid = nations[ni].id;

        int usable_idx[256];
        int usable_cnt = 0;
        int free_cnt = 0;
        for (int u = 0; u < unit_count && usable_cnt < 256; u++) {
            if (units[u].nation_id == nid) {
                if (units[u].army_id == 0) free_cnt++;
                if (!units[u].is_encircled) {
                    usable_idx[usable_cnt++] = u;
                }
            }
        }
        if (usable_cnt == 0 && free_cnt == 0) continue;

        AiFrontTarget war_targets[16];
        int war_cnt = 0;
        AiFrontTarget threat_targets[16];
        int threat_cnt = 0;
        bool is_ger_prep = (strcmp(nations[ni].tag, "GER") == 0 && game_day < 244);

        for (int j = 0; j < limit; j++) {
            if (j == ni || !alive[j]) continue;
            int tmp_fp[64];
            int touches_cap = 0;
            int bprovs = count_shared_border_provs(provs, prov_count, neighbors, neighbor_count,
                                                   nid, nations[j].id, nations[ni].capital_province_id,
                                                   tmp_fp, 64, &touches_cap);
            if (bprovs == 0) continue;

            int a = nid < nations[j].id ? nid : nations[j].id;
            int b = nid < nations[j].id ? nations[j].id : nid;
            char rel[16] = "NEUTRAL";
            int op = 0;
            sqlite3_stmt *sd = NULL;
            if (sqlite3_prepare_v2(conn,
                    "SELECT relation_type, opinion FROM diplomacy "
                    "WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
                    -1, &sd, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sd, 1, a);
                sqlite3_bind_int(sd, 2, b);
                if (sqlite3_step(sd) == SQLITE_ROW) {
                    const unsigned char *rt = sqlite3_column_text(sd, 0);
                    if (rt) snprintf(rel, sizeof(rel), "%s", (const char *)rt);
                    op = sqlite3_column_int(sd, 1);
                }
                sqlite3_finalize(sd);
            }

            int enemy_near = 0;
            for (int u = 0; u < unit_count; u++) {
                if (units[u].nation_id != nations[j].id) continue;
                for (int k = 0; k < bprovs; k++) {
                    if (are_neighbors_mem(neighbors, neighbor_count, tmp_fp[k], units[u].province_id)) {
                        enemy_near++;
                        break;
                    }
                }
            }

            if (strcmp(rel, "WAR") == 0 && war_cnt < 16) {
                war_targets[war_cnt].target_nid = nations[j].id;
                war_targets[war_cnt].border_provs = bprovs;
                war_targets[war_cnt].enemy_units_near = enemy_near;
                war_targets[war_cnt].touches_capital = touches_cap;
                war_targets[war_cnt].is_war = 1;
                war_targets[war_cnt].score = (double)(touches_cap * 1000 + enemy_near * 20 + bprovs * 5);
                war_cnt++;
            } else if (strcmp(rel, "ALLIANCE") != 0 && threat_cnt < 16) {
                double sc = threat[j] + (op < 0 ? (double)(-op) * 0.5 : 0.0) + (double)enemy_near * 2.0;
                if (is_ger_prep && strcmp(nations[j].tag, "POL") == 0) {
                    sc += 500.0;
                } else if (is_ger_prep &&
                           (strcmp(nations[j].tag, "FRA") == 0 ||
                            strcmp(nations[j].tag, "BEL") == 0 ||
                            strcmp(nations[j].tag, "HOL") == 0)) {
                    sc += 120.0;
                }
                if (sc > 0.0 && (op < 20 || sc >= 100.0)) {
                    threat_targets[threat_cnt].target_nid = nations[j].id;
                    threat_targets[threat_cnt].border_provs = bprovs;
                    threat_targets[threat_cnt].enemy_units_near = enemy_near;
                    threat_targets[threat_cnt].touches_capital = touches_cap;
                    threat_targets[threat_cnt].is_war = 0;
                    threat_targets[threat_cnt].score = sc;
                    threat_cnt++;
                }
            }
        }

        AiFrontTarget fronts[4];
        int f_cnt = 0;
        if (war_cnt > 0) {
            for (int i = 0; i < war_cnt; i++) {
                for (int j = i + 1; j < war_cnt; j++) {
                    if (war_targets[j].score > war_targets[i].score) {
                        AiFrontTarget tmp = war_targets[i];
                        war_targets[i] = war_targets[j];
                        war_targets[j] = tmp;
                    }
                }
            }
            int max_f = usable_cnt < 4 ? usable_cnt : 4;
            if (max_f < 1) max_f = 1;
            f_cnt = war_cnt < max_f ? war_cnt : max_f;
            for (int i = 0; i < f_cnt; i++) {
                fronts[i] = war_targets[i];
            }
        } else if (threat_cnt > 0) {
            for (int i = 0; i < threat_cnt; i++) {
                for (int j = i + 1; j < threat_cnt; j++) {
                    if (threat_targets[j].score > threat_targets[i].score) {
                        AiFrontTarget tmp = threat_targets[i];
                        threat_targets[i] = threat_targets[j];
                        threat_targets[j] = tmp;
                    }
                }
            }
            int max_f = 1;
            if (usable_cnt >= 10) max_f = 3;
            else if (usable_cnt >= 5) max_f = 2;
            f_cnt = threat_cnt < max_f ? threat_cnt : max_f;
            for (int i = 0; i < f_cnt; i++) {
                fronts[i] = threat_targets[i];
            }
        }

        if (f_cnt == 0) continue;

        DbArmy armies[32];
        int acnt = 0;
        db_load_armies(conn, nid, armies, 32, &acnt);
        DbArmyFrontline fls[32];
        int fl_cnt = 0;
        db_load_army_frontlines(conn, nid, fls, 32, &fl_cnt);

        int front_army_id[4];
        bool army_claimed[32];
        memset(army_claimed, 0, sizeof(army_claimed));
        for (int f = 0; f < f_cnt; f++) {
            front_army_id[f] = 0;
            for (int fi = 0; fi < fl_cnt; fi++) {
                if (fls[fi].target_nation_id == fronts[f].target_nid) {
                    int aidx = find_army_idx(armies, acnt, fls[fi].army_id);
                    if (aidx >= 0 && !army_claimed[aidx]) {
                        front_army_id[f] = armies[aidx].id;
                        army_claimed[aidx] = true;
                        break;
                    }
                }
            }
        }

        for (int f = 0; f < f_cnt; f++) {
            if (front_army_id[f] > 0) continue;
            for (int ai = 0; ai < acnt; ai++) {
                if (!army_claimed[ai]) {
                    front_army_id[f] = armies[ai].id;
                    army_claimed[ai] = true;
                    break;
                }
            }
        }

        bool created_or_changed = (free_cnt > 0);
        for (int f = 0; f < f_cnt; f++) {
            if (front_army_id[f] > 0) continue;
            char aname[64];
            if (f == 0 && acnt == 0) {
                snprintf(aname, sizeof(aname), "%s Army", nations[ni].tag);
            } else {
                snprintf(aname, sizeof(aname), "%s Front %d", nations[ni].tag, f + 1);
            }
            const char *acolor = nations[ni].color_hex[0] ? nations[ni].color_hex : "#C94A38";
            int new_aid = 0;
            if (db_create_army(conn, nid, aname, acolor, &new_aid) == 0 && new_aid > 0) {
                front_army_id[f] = new_aid;
                db_load_armies(conn, nid, armies, 32, &acnt);
                int aidx = find_army_idx(armies, acnt, new_aid);
                if (aidx >= 0) army_claimed[aidx] = true;
                created_or_changed = true;
            }
        }

        DbCommander cmds[16];
        int ccnt = 0;
        if (db_load_commanders(conn, nid, cmds, 16, &ccnt) == 0 && ccnt > 0) {
            for (int f = 0; f < f_cnt; f++) {
                int aid = front_army_id[f];
                if (aid <= 0) continue;
                int aidx = find_army_idx(armies, acnt, aid);
                if (aidx >= 0 && armies[aidx].commander_id <= 0) {
                    for (int ci = 0; ci < ccnt; ci++) {
                        bool used = false;
                        for (int aj = 0; aj < acnt; aj++) {
                            if (armies[aj].commander_id == cmds[ci].id) {
                                used = true;
                                break;
                            }
                        }
                        if (!used) {
                            db_assign_army_commander(conn, nid, aid, cmds[ci].id);
                            armies[aidx].commander_id = cmds[ci].id;
                            break;
                        }
                    }
                }
            }
        }

        int cur_in_front[4] = {0, 0, 0, 0};
        bool stray_unit = false;
        for (int k = 0; k < usable_cnt; k++) {
            int aid = units[usable_idx[k]].army_id;
            int found_f = -1;
            for (int f = 0; f < f_cnt; f++) {
                if (front_army_id[f] == aid && aid > 0) {
                    found_f = f;
                    break;
                }
            }
            if (found_f >= 0) {
                cur_in_front[found_f]++;
            } else {
                stray_unit = true;
            }
        }
        if (stray_unit) created_or_changed = true;

        bool front_fl_missing = false;
        for (int f = 0; f < f_cnt; f++) {
            if (front_army_id[f] <= 0) continue;
            bool has_match = false;
            for (int fi = 0; fi < fl_cnt; fi++) {
                if (fls[fi].army_id == front_army_id[f] &&
                    fls[fi].target_nation_id == fronts[f].target_nid) {
                    has_match = true;
                    break;
                }
            }
            if (!has_match) {
                front_fl_missing = true;
                break;
            }
        }

        int quota[4] = {0, 0, 0, 0};
        int remaining = usable_cnt;
        for (int f = 0; f < f_cnt && remaining > 0; f++) {
            quota[f] = 1;
            remaining--;
        }
        for (int f = 0; f < f_cnt && remaining > 0; f++) {
            int need = fronts[f].border_provs - quota[f];
            if (need <= 0) continue;
            int give = need < remaining ? need : remaining;
            quota[f] += give;
            remaining -= give;
        }
        if (remaining > 0) {
            int total_w = 0;
            int w[4] = {0, 0, 0, 0};
            for (int f = 0; f < f_cnt; f++) {
                w[f] = fronts[f].border_provs * 2 + fronts[f].enemy_units_near * 3 + (fronts[f].touches_capital ? 4 : 0) + (fronts[f].is_war ? 4 : 1);
                total_w += w[f];
            }
            int added = 0;
            for (int f = 0; f < f_cnt; f++) {
                int extra = total_w > 0 ? (remaining * w[f]) / total_w : 0;
                quota[f] += extra;
                added += extra;
            }
            int left = remaining - added;
            for (int f = 0; f < f_cnt && left > 0; f++) {
                quota[f]++;
                left--;
            }
        }

        bool needs_rebalance = created_or_changed || front_fl_missing;
        if (!needs_rebalance) {
            for (int f = 0; f < f_cnt; f++) {
                if (cur_in_front[f] == 0 && quota[f] > 0) {
                    needs_rebalance = true;
                    break;
                }
                if (fronts[f].is_war && cur_in_front[f] < fronts[f].border_provs && cur_in_front[f] < quota[f]) {
                    needs_rebalance = true;
                    break;
                }
            }
        }

        if (needs_rebalance) {
            bool passable[256];
            build_passable_mask(db, nid, provs, prov_count, passable);

            int f_provs[4][64];
            int f_pcnt[4];
            for (int f = 0; f < f_cnt; f++) {
                f_pcnt[f] = count_shared_border_provs(provs, prov_count, neighbors, neighbor_count,
                                                      nid, fronts[f].target_nid, nations[ni].capital_province_id,
                                                      f_provs[f], 64, NULL);
            }

            bool unit_assigned[256];
            memset(unit_assigned, 0, sizeof(unit_assigned));
            int assigned_uids[4][256];
            int assigned_cnt[4] = {0, 0, 0, 0};

            for (int f = 0; f < f_cnt; f++) {
                for (int q = 0; q < quota[f]; q++) {
                    int best_k = -1;
                    int best_dist = 999999;
                    for (int k = 0; k < usable_cnt; k++) {
                        if (unit_assigned[k]) continue;
                        int upid = units[usable_idx[k]].province_id;
                        int min_d = 999999;
                        for (int p = 0; p < f_pcnt[f]; p++) {
                            if (upid == f_provs[f][p]) {
                                min_d = 0;
                                break;
                            }
                            int d = front_path_len(provs, prov_count, neighbors, neighbor_count,
                                                   nid, passable, upid, f_provs[f][p]);
                            if (d >= 0 && d < min_d) min_d = d;
                        }
                        if (min_d < best_dist) {
                            best_dist = min_d;
                            best_k = k;
                        }
                    }
                    if (best_k < 0) break;
                    unit_assigned[best_k] = true;
                    assigned_uids[f][assigned_cnt[f]++] = units[usable_idx[best_k]].id;
                    units[usable_idx[best_k]].army_id = front_army_id[f];
                }
            }

            for (int f = 0; f < f_cnt; f++) {
                if (front_army_id[f] <= 0) continue;
                if (assigned_cnt[f] > 0) {
                    db_assign_units_to_army(conn, nid, assigned_uids[f], assigned_cnt[f], front_army_id[f]);
                }
                db_upsert_army_frontline(conn, nid, front_army_id[f], fronts[f].target_nid, 0);
            }
        }

        for (int f = 0; f < f_cnt; f++) {
            int aid = front_army_id[f];
            if (aid <= 0) continue;
            bool has_ready_idle = false;
            int f_provs[64];
            int f_pcnt = count_shared_border_provs(provs, prov_count, neighbors, neighbor_count,
                                                   nid, fronts[f].target_nid, nations[ni].capital_province_id,
                                                   f_provs, 64, NULL);
            for (int u = 0; u < unit_count; u++) {
                if (units[u].nation_id == nid &&
                    units[u].army_id == aid &&
                    units[u].target_province_id == 0 &&
                    !units[u].is_encircled) {
                    double max_org = units[u].max_org > 0.0 ? units[u].max_org : 1.0;
                    if ((units[u].org / max_org) >= 0.30) {
                        bool on_this_front = false;
                        for (int p = 0; p < f_pcnt; p++) {
                            if (units[u].province_id == f_provs[p]) {
                                on_this_front = true;
                                break;
                            }
                        }
                        if (!on_this_front || needs_rebalance) {
                            has_ready_idle = true;
                            break;
                        }
                    }
                }
            }
            if (has_ready_idle) {
                distribute_army_to_frontline_core(db, nid, aid, fronts[f].target_nid, NULL, 0, false);
            }
        }
    }
}

static bool nation_controls_any_province(const DbProvince *provs, int prov_count, int nation_id) {
    for (int i = 0; i < prov_count; i++) {
        if (provs[i].controller_id == nation_id) {
            return true;
        }
    }
    return false;
}

static int find_nation_idx_by_tag(const DbNation *nations, int n, const char *tag) {
    for (int i = 0; i < n; i++) {
        if (strcmp(nations[i].tag, tag) == 0) {
            return i;
        }
    }
    return -1;
}

static void force_war_relation(sqlite3 *conn, int nation_a, int nation_b) {
    int a = nation_a < nation_b ? nation_a : nation_b;
    int b = nation_a < nation_b ? nation_b : nation_a;
    if (!is_nation_at_war(conn, nation_a)) {
        sqlite3_stmt *s_rc = NULL;
        if (sqlite3_prepare_v2(conn, "DELETE FROM war_casualties WHERE nation_id = ?1;", -1, &s_rc, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_rc, 1, nation_a);
            sqlite3_step(s_rc);
            sqlite3_finalize(s_rc);
        }
    }
    if (!is_nation_at_war(conn, nation_b)) {
        sqlite3_stmt *s_rc = NULL;
        if (sqlite3_prepare_v2(conn, "DELETE FROM war_casualties WHERE nation_id = ?1;", -1, &s_rc, NULL) == SQLITE_OK) {
            sqlite3_bind_int(s_rc, 1, nation_b);
            sqlite3_step(s_rc);
            sqlite3_finalize(s_rc);
        }
    }
    int cur_day = 1;
    sqlite3_stmt *s_day = NULL;
    if (sqlite3_prepare_v2(conn, "SELECT current_day FROM game_state WHERE id = 1;", -1, &s_day, NULL) == SQLITE_OK) {
        if (sqlite3_step(s_day) == SQLITE_ROW) cur_day = sqlite3_column_int(s_day, 0);
        sqlite3_finalize(s_day);
    }
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion, war_start_day) "
            "VALUES (?1, ?2, 'WAR', -100, ?3) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET "
            "relation_type = 'WAR', opinion = -100, "
            "war_start_day = CASE WHEN diplomacy.relation_type = 'WAR' AND diplomacy.war_start_day > 0 "
            "THEN diplomacy.war_start_day ELSE excluded.war_start_day END;",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, a);
        sqlite3_bind_int(stmt, 2, b);
        sqlite3_bind_int(stmt, 3, cur_day);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
}

static void step_historical_axis_join(HoIDB *db,
                                      int new_day,
                                      const DbNation *nations,
                                      int nation_count,
                                      const DbProvince *provs,
                                      int prov_count) {
    if (new_day != 142) {
        return;
    }
    int ger_i = find_nation_idx_by_tag(nations, nation_count, "GER");
    int ita_i = find_nation_idx_by_tag(nations, nation_count, "ITA");
    if (ger_i < 0 || ita_i < 0) {
        return;
    }
    int ger_id = nations[ger_i].id;
    int ita_id = nations[ita_i].id;
    if (!nation_controls_any_province(provs, prov_count, ger_id) ||
        !nation_controls_any_province(provs, prov_count, ita_id)) {
        return;
    }
    char rel[16] = {0};
    if (db_get_diplomacy_relation(db, ger_id, ita_id, rel, sizeof(rel)) != 0 ||
        strcmp(rel, "NEUTRAL") != 0) {
        return;
    }
    int lo = ger_id < ita_id ? ger_id : ita_id;
    int hi = ger_id < ita_id ? ita_id : ger_id;
    sqlite3 *conn = db_raw_handle(db);
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) "
            "VALUES (?1, ?2, 'ALLIANCE', 85) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET "
            "relation_type = 'ALLIANCE', opinion = 85;",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, lo);
        sqlite3_bind_int(stmt, 2, hi);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    sync_alliance_bloc(db, ger_id, ita_id);
    log_event(db, "ALLIANCE", "22.05.39: Pact of Steel — Italy joins Germany in the Axis alliance.");
}

static void step_war_reparations_and_puppets(HoIDB *db, const DbNation *nations, int nation_count) {
    sqlite3 *conn = db_raw_handle(db);
    DbWarReparation reps[64];
    int rep_cnt = 0;
    if (db_load_war_reparations(conn, reps, 64, &rep_cnt) == 0) {
        for (int i = 0; i < rep_cnt; i++) {
            sqlite3_stmt *s_sub = NULL;
            if (sqlite3_prepare_v2(conn,
                    "UPDATE nation_resources SET budget_treasury = MAX(0.0, budget_treasury - ?1) WHERE nation_id = ?2;",
                    -1, &s_sub, NULL) == SQLITE_OK) {
                sqlite3_bind_double(s_sub, 1, reps[i].daily_amount);
                sqlite3_bind_int(s_sub, 2, reps[i].payer_id);
                sqlite3_step(s_sub);
                sqlite3_finalize(s_sub);
            }
            sqlite3_stmt *s_add = NULL;
            if (sqlite3_prepare_v2(conn,
                    "UPDATE nation_resources SET budget_treasury = budget_treasury + ?1 WHERE nation_id = ?2;",
                    -1, &s_add, NULL) == SQLITE_OK) {
                sqlite3_bind_double(s_add, 1, reps[i].daily_amount);
                sqlite3_bind_int(s_add, 2, reps[i].receiver_id);
                sqlite3_step(s_add);
                sqlite3_finalize(s_add);
            }
            if (reps[i].days_left <= 1) {
                db_delete_war_reparation(conn, reps[i].payer_id, reps[i].receiver_id);
            } else {
                db_decrement_war_reparation(conn, reps[i].payer_id, reps[i].receiver_id, reps[i].days_left - 1);
            }
        }
    }
    for (int i = 0; i < nation_count; i++) {
        if (nations[i].puppet_master_id <= 0 || nations[i].is_capitulated) {
            continue;
        }
        DbNationEconomy econ = {0};
        if (db_get_nation_economy(db, nations[i].id, &econ) != 0 || econ.provinces_controlled <= 0) {
            continue;
        }
        double tribute = (double)econ.budget_income * 0.25;
        if (tribute <= 0.0) {
            continue;
        }
        sqlite3_stmt *s_sub = NULL;
        if (sqlite3_prepare_v2(conn,
                "UPDATE nation_resources SET budget_treasury = MAX(0.0, budget_treasury - ?1) WHERE nation_id = ?2;",
                -1, &s_sub, NULL) == SQLITE_OK) {
            sqlite3_bind_double(s_sub, 1, tribute);
            sqlite3_bind_int(s_sub, 2, nations[i].id);
            sqlite3_step(s_sub);
            sqlite3_finalize(s_sub);
        }
        sqlite3_stmt *s_add = NULL;
        if (sqlite3_prepare_v2(conn,
                "UPDATE nation_resources SET budget_treasury = budget_treasury + ?1 WHERE nation_id = ?2;",
                -1, &s_add, NULL) == SQLITE_OK) {
            sqlite3_bind_double(s_add, 1, tribute);
            sqlite3_bind_int(s_add, 2, nations[i].puppet_master_id);
            sqlite3_step(s_add);
            sqlite3_finalize(s_add);
        }
    }
}

static int step_navy_daily(HoIDB *db,
                            const DbNation *nations,
                            int nation_count,
                            int new_day);

static void step_air_daily(HoIDB *db,
                           const DbNation *nations,
                           int nation_count,
                           int new_day);
static bool is_strait_blocked_for_nation(HoIDB *db, int nation_id, int from_prov, int to_prov);
static void adjust_morale_stab(sqlite3 *conn, int nation_id, double dm, double ds);
static void step_historical_events(HoIDB *db,
                                   int new_day,
                                   const DbNation *nations,
                                   int nation_count,
                                   const DbProvince *provs,
                                   int prov_count);

static void step_historical_war_start(HoIDB *db,
                                      int new_day,
                                      const DbNation *nations,
                                      int nation_count,
                                      const DbProvince *provs,
                                      int prov_count) {
    if (new_day != 244) {
        return;
    }
    int ger_i = find_nation_idx_by_tag(nations, nation_count, "GER");
    int pol_i = find_nation_idx_by_tag(nations, nation_count, "POL");
    if (ger_i < 0 || pol_i < 0) {
        return;
    }
    int ger_id = nations[ger_i].id;
    int pol_id = nations[pol_i].id;
    if (!nation_controls_any_province(provs, prov_count, ger_id) ||
        !nation_controls_any_province(provs, prov_count, pol_id)) {
        return;
    }
    char rel[16] = {0};
    if (db_get_diplomacy_relation(db, ger_id, pol_id, rel, sizeof(rel)) != 0 ||
        strcmp(rel, "NEUTRAL") != 0) {
        return;
    }

    sqlite3 *conn = db_raw_handle(db);
    force_war_relation(conn, ger_id, pol_id);

    int eng_i = find_nation_idx_by_tag(nations, nation_count, "ENG");
    if (eng_i >= 0 && nation_controls_any_province(provs, prov_count, nations[eng_i].id)) {
        char erel[16] = {0};
        if (db_get_diplomacy_relation(db, ger_id, nations[eng_i].id, erel, sizeof(erel)) == 0 &&
            strcmp(erel, "NEUTRAL") == 0) {
            force_war_relation(conn, ger_id, nations[eng_i].id);
        }
    }

    int fra_i = find_nation_idx_by_tag(nations, nation_count, "FRA");
    if (fra_i >= 0 && nation_controls_any_province(provs, prov_count, nations[fra_i].id)) {
        char frel[16] = {0};
        if (db_get_diplomacy_relation(db, ger_id, nations[fra_i].id, frel, sizeof(frel)) == 0 &&
            strcmp(frel, "NEUTRAL") == 0) {
            force_war_relation(conn, ger_id, nations[fra_i].id);
        }
    }

    log_event(db, "WAR", "01.09.39: Germany invades Poland. Britain and France declare war on Germany.");
    call_allies_to_war(db, ger_id, pol_id);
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

    DbNation nations[64];
    int nation_count = 0;
    DbProvince provs[256];
    int prov_count = 0;
    DbNeighbor neighbors[1024];
    int neighbor_count = 0;
    DbUnit units[1024];
    int unit_count = 0;

    if (db_load_nations(db, nations, 64, &nation_count) != 0 ||
        db_load_provinces(db, provs, 256, &prov_count) != 0 ||
        db_load_neighbors(db, neighbors, 1024, &neighbor_count) != 0 ||
        db_load_units(db, units, 1024, &unit_count) != 0) {
        db_rollback(db);
        return -1;
    }

    if (step_economy_and_production(db, nations, nation_count, provs, prov_count) != 0) {
        db_rollback(db);
        return -1;
    }

    step_trade_contracts(db);

    sqlite3 *conn = db_raw_handle(db);
    static const char *const timed_decs[6] = {
        "CIVILIAN_RATION", "AGIT_MOTHERLAND", "AGIT_NOT_A_STEP", "AGIT_ALL_FOR_FRONT", "AGIT_STAKHANOV", "BARB_BLITZ"
    };
    for (int ni = 0; ni < nation_count; ni++) {
        if (nations[ni].is_capitulated) continue;
        for (int di = 0; di < 6; di++) {
            const char *dc = timed_decs[di];
            if (db_get_nation_decision_active(conn, nations[ni].id, dc) == 1) {
                int days_left = db_get_nation_decision_days_left(conn, nations[ni].id, dc);
                int next_days = days_left - 1;
                if (next_days <= 0) {
                    db_set_nation_decision_days(conn, nations[ni].id, dc, 0, 0);
                    char dmsg[180];
                    snprintf(dmsg, sizeof(dmsg), "%s: %s ended.", nations[ni].tag, dc);
                    log_event(db, "DECISION", dmsg);
                } else {
                    db_set_nation_decision_days(conn, nations[ni].id, dc, 1, next_days);
                }
            }
        }
    }

    int barb_ger_i = find_nation_idx_by_tag(nations, nation_count, "GER");
    int barb_sov_i = find_nation_idx_by_tag(nations, nation_count, "SOV");
    if (barb_ger_i >= 0 && barb_sov_i >= 0) {
        int bgid = nations[barb_ger_i].id;
        int bsid = nations[barb_sov_i].id;
        char brel[16] = {0};
        if (db_get_diplomacy_relation(db, bgid, bsid, brel, sizeof(brel)) == 0 &&
            strcmp(brel, "WAR") == 0) {
            int stall = db_get_nation_decision_days_left(conn, bgid, "BARB_STALL_DAYS");
            stall += 1;
            db_set_nation_decision_days(conn, bgid, "BARB_STALL_DAYS", 1, stall);
            if (stall >= 30 && db_get_nation_decision_active(conn, bgid, "BARB_BLITZ") == 1) {
                db_set_nation_decision_days(conn, bgid, "BARB_BLITZ", 0, 0);
                log_event(db, "MORALE", "Operation Barbarossa stalled — Germany lost its blitz bonus!");
            }
        }
        if (!nations[barb_sov_i].is_player &&
            !nations[barb_sov_i].is_capitulated &&
            ((strcmp(brel, "WAR") == 0) || nations[barb_sov_i].morale < 50.0)) {
            static const char *const sov_auto[4] = {
                "AGIT_MOTHERLAND", "AGIT_NOT_A_STEP", "AGIT_ALL_FOR_FRONT", "AGIT_STAKHANOV"
            };
            static const double sov_costs[4] = {40.0, 50.0, 45.0, 35.0};
            for (int si = 0; si < 4; si++) {
                if (db_get_nation_decision_active(conn, bsid, sov_auto[si]) != 1 &&
                    nations[barb_sov_i].political_power >= sov_costs[si]) {
                    db_set_nation_decision_days(conn, bsid, sov_auto[si], 1,
                                                si == 1 ? 180 : 120);
                    nations[barb_sov_i].political_power -= sov_costs[si];
                    sqlite3_stmt *s_pp = NULL;
                    if (sqlite3_prepare_v2(conn,
                            "UPDATE nations SET political_power = MAX(0.0, political_power - ?1) WHERE id = ?2;",
                            -1, &s_pp, NULL) == SQLITE_OK) {
                        sqlite3_bind_double(s_pp, 1, sov_costs[si]);
                        sqlite3_bind_int(s_pp, 2, bsid);
                        sqlite3_step(s_pp);
                        sqlite3_finalize(s_pp);
                    }
                    if (si == 0) adjust_morale_stab(conn, bsid, 20.0, 10.0);
                    if (si == 3) adjust_morale_stab(conn, bsid, 5.0, 10.0);
                }
            }
        }
    }

    step_historical_axis_join(db, day + 1, nations, nation_count, provs, prov_count);
    step_historical_war_start(db, day + 1, nations, nation_count, provs, prov_count);
    step_historical_events(db, day + 1, nations, nation_count, provs, prov_count);
    step_war_reparations_and_puppets(db, nations, nation_count);
    if (step_navy_daily(db, nations, nation_count, day + 1) != 0) {
        db_rollback(db);
        return -1;
    }
    step_air_daily(db, nations, nation_count, day + 1);

    for (int ni = 0; ni < nation_count; ni++) {
        if (nations[ni].is_capitulated) continue;
        DbNationTech techs[16];
        int tech_cnt = 0;
        if (db_load_nation_techs(conn, nations[ni].id, techs, 16, &tech_cnt) == 0) {
            for (int ti = 0; ti < tech_cnt; ti++) {
                if (techs[ti].progress > 0.0 && techs[ti].level < tech_max_level(techs[ti].tech_code)) {
                    double new_prog = techs[ti].progress + tech_daily_progress(techs[ti].tech_code);
                    int new_level = techs[ti].level;
                    if (new_prog >= 100.0) {
                        new_level += 1;
                        new_prog = 0.0;
                        char rmsg[180];
                        snprintf(rmsg, sizeof(rmsg), "%s researched %s (Lv %d)",
                                 nations[ni].tag, techs[ti].tech_code, new_level);
                        log_event(db, "RESEARCH", rmsg);
                    }
                    db_set_nation_tech(conn, nations[ni].id, techs[ti].tech_code, new_level, new_prog);
                }
            }
        }
    }

    static const char *const ai_tech_prio[5] = {
        "MIL_INF_KIT", "INDUSTRY_EFF", "INDUSTRY_SLOTS", "MIL_TANK", "MIL_TRUCK"
    };
    for (int ni = 0; ni < nation_count; ni++) {
        if (nations[ni].is_player || nations[ni].is_capitulated) continue;
        DbNationEconomy econ = {0};
        if (db_get_nation_economy(db, nations[ni].id, &econ) != 0) continue;
        if (econ.provinces_controlled <= 0) continue;
        if (day % 15 == 0 && nations[ni].political_power >= 75.0) {
            bool ai_war = is_nation_at_war(conn, nations[ni].id);
            bool ai_auth = (strcmp(nations[ni].ideology, "FASCISM") == 0 || strcmp(nations[ni].ideology, "COMMUNISM") == 0);
            if ((ai_war || ai_auth) && strcmp(nations[ni].economy_law, "WAR_ECON") != 0 && strcmp(nations[ni].economy_law, "TOTAL_MOB") != 0) {
                sqlite3_stmt *sl = NULL;
                if (sqlite3_prepare_v2(conn, "UPDATE nations SET economy_law = 'WAR_ECON', political_power = MAX(0.0, political_power - 75.0) WHERE id = ?1;", -1, &sl, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(sl, 1, nations[ni].id);
                    sqlite3_step(sl);
                    sqlite3_finalize(sl);
                    nations[ni].political_power -= 75.0;
                    snprintf(nations[ni].economy_law, sizeof(nations[ni].economy_law), "%s", "WAR_ECON");
                }
            } else if (ai_war && nations[ni].political_power >= 75.0 &&
                       (strcmp(nations[ni].conscription_law, "VOLUNTEER") == 0 || strcmp(nations[ni].conscription_law, "LIMITED") == 0)) {
                sqlite3_stmt *sl = NULL;
                if (sqlite3_prepare_v2(conn, "UPDATE nations SET conscription_law = 'EXTENDED', political_power = MAX(0.0, political_power - 75.0) WHERE id = ?1;", -1, &sl, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(sl, 1, nations[ni].id);
                    sqlite3_step(sl);
                    sqlite3_finalize(sl);
                    nations[ni].political_power -= 75.0;
                    snprintf(nations[ni].conscription_law, sizeof(nations[ni].conscription_law), "%s", "EXTENDED");
                }
            } else if (ai_war && nations[ni].morale >= 35.0 &&
                       nations[ni].initial_manpower > 0 &&
                       (double)nations[ni].manpower < (double)nations[ni].initial_manpower * 0.35 &&
                       strcmp(nations[ni].conscription_law, "ALL_ADULTS") != 0) {
                sqlite3_stmt *sl = NULL;
                if (sqlite3_prepare_v2(conn, "UPDATE nations SET conscription_law = 'ALL_ADULTS', stability = MAX(0.0, stability - 5.0), political_power = MAX(0.0, political_power - 75.0) WHERE id = ?1;", -1, &sl, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(sl, 1, nations[ni].id);
                    sqlite3_step(sl);
                    sqlite3_finalize(sl);
                    nations[ni].political_power -= 75.0;
                    snprintf(nations[ni].conscription_law, sizeof(nations[ni].conscription_law), "%s", "ALL_ADULTS");
                }
            }
        }
        if (econ.factories_mil > econ.assigned_mil_factories) {
            int spare = econ.factories_mil - econ.assigned_mil_factories;
            int add_air = (econ.factories_mil >= 8 && spare >= 3) ? (spare / 5) : 0;
            if (add_air == 0 && econ.factories_mil >= 10 && spare >= 2) add_air = 1;
            int ground_spare = spare - add_air;
            int add_tnk = (ground_spare >= 3) ? (ground_spare >= 5 ? ground_spare / 5 : 1) : 0;
            int add_trk = (ground_spare >= 2) ? (ground_spare >= 4 ? ground_spare / 3 : 1) : 0;
            int add_inf = ground_spare - add_trk - add_tnk;
            if (add_inf > 0) db_assign_ai_equipment_factory(conn, nations[ni].id, "INF_KIT", add_inf);
            if (add_trk > 0) db_assign_ai_equipment_factory(conn, nations[ni].id, "TRUCK", add_trk);
            if (add_tnk > 0) db_assign_ai_equipment_factory(conn, nations[ni].id, "TANK", add_tnk);
            if (add_air > 0) {
                int add_f = (add_air * 2 + 1) / 3;
                int add_c = add_air - add_f;
                int add_s = (add_c >= 2 && econ.factories_mil >= 20) ? 1 : 0;
                add_c -= add_s;
                if (add_f > 0) db_assign_ai_equipment_factory(conn, nations[ni].id, "FIGHTER", add_f);
                if (add_c > 0) db_assign_ai_equipment_factory(conn, nations[ni].id, "CAS", add_c);
                if (add_s > 0) db_assign_ai_equipment_factory(conn, nations[ni].id, "STRAT", add_s);
            }
        }

        DbNationTech ai_techs[16];
        int ai_tech_cnt = 0;
        bool has_active_research = false;
        if (db_load_nation_techs(conn, nations[ni].id, ai_techs, 16, &ai_tech_cnt) == 0) {
            for (int ti = 0; ti < ai_tech_cnt; ti++) {
                if (ai_techs[ti].progress > 0.0) {
                    has_active_research = true;
                    break;
                }
            }
        }
        if (!has_active_research) {
            for (int pk = 0; pk < 5; pk++) {
                int lvl = 0;
                double prog = 0.0;
                if (db_get_nation_tech_entry(conn, nations[ni].id, ai_tech_prio[pk], &lvl, &prog) == 0 &&
                    lvl < 5 && prog <= 0.0) {
                    engine_start_research(conn, nations[ni].id, ai_tech_prio[pk], NULL, 0);
                    break;
                }
            }
        }

        if (day % 15 == 1) {
            int cq_count = 0;
            sqlite3_stmt *s_cqc = NULL;
            if (sqlite3_prepare_v2(conn,
                    "SELECT COUNT(*) FROM construction_queue WHERE nation_id = ?1;",
                    -1, &s_cqc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(s_cqc, 1, nations[ni].id);
                if (sqlite3_step(s_cqc) == SQLITE_ROW) cq_count = sqlite3_column_int(s_cqc, 0);
                sqlite3_finalize(s_cqc);
            }
            int max_cq = (econ.factories_civ + 9) / 10;
            if (max_cq < 1) max_cq = 1;
            if (max_cq > 6) max_cq = 6;
            bool ai_at_war = is_nation_at_war(conn, nations[ni].id);
            while (cq_count < max_cq) {
                const char *try_types[3];
                if (!ai_at_war && day < 540) {
                    if (cq_count % 3 == 2) {
                        try_types[0] = "INFRA";
                        try_types[1] = "CIV";
                        try_types[2] = "MIL";
                    } else {
                        try_types[0] = "CIV";
                        try_types[1] = "INFRA";
                        try_types[2] = "MIL";
                    }
                } else if (econ.factories_civ < 6) {
                    try_types[0] = "CIV";
                    try_types[1] = "MIL";
                    try_types[2] = "INFRA";
                } else {
                    try_types[0] = "MIL";
                    try_types[1] = "INFRA";
                    try_types[2] = "CIV";
                }
                bool queued = false;
                for (int bt = 0; bt < 3 && !queued; bt++) {
                    int best_pi = -1;
                    int best_infra = -1;
                    for (int pi = 0; pi < prov_count; pi++) {
                        if (provs[pi].controller_id != nations[ni].id) continue;
                        if (strcmp(try_types[bt], "INFRA") == 0) {
                            if (provs[pi].infrastructure >= 4) continue;
                            if (best_pi < 0 || provs[pi].infrastructure < best_infra) {
                                best_infra = provs[pi].infrastructure;
                                best_pi = pi;
                            }
                        } else if (provs[pi].infrastructure > best_infra) {
                            if (queue_construction_core(db, nations[ni].id, provs[pi].id,
                                                        try_types[bt], false, NULL, 0) == 0) {
                                queued = true;
                                cq_count++;
                                break;
                            }
                        }
                    }
                    if (!queued && best_pi >= 0) {
                        if (queue_construction_core(db, nations[ni].id, provs[best_pi].id,
                                                    try_types[bt], false, NULL, 0) == 0) {
                            queued = true;
                            cq_count++;
                        }
                    }
                }
                if (!queued) break;
            }
            step_ai_training(db, &nations[ni], &econ);
        }
    }

    
    bool ai_deployed = false;
    step_ai_deploy_ready(db, nations, nation_count, provs, prov_count, &ai_deployed);
    if (ai_deployed) {
        db_load_units(db, units, 1024, &unit_count);
    }

    bool ai_needs_armies = (day == 1 || day % 15 == 1 || ai_deployed);
    if (!ai_needs_armies) {
        for (int ni = 0; ni < nation_count; ni++) {
            if (!nations[ni].is_player && is_nation_at_war(conn, nations[ni].id)) {
                ai_needs_armies = true;
                break;
            }
        }
    }
    if (ai_needs_armies) {
        step_ai_armies(db, day, nations, nation_count, provs, prov_count, neighbors, neighbor_count, units, unit_count);
        db_load_units(db, units, 1024, &unit_count);
    }

    if (step_ai_orders(db, nations, nation_count, provs, prov_count, neighbors, neighbor_count, units, unit_count) != 0) {
        db_rollback(db);
        return -1;
    }

    step_ai_capital_defense(db, nations, nation_count, provs, prov_count, neighbors, neighbor_count, units, unit_count);

    bool destroyed[1024];
    memset(destroyed, 0, sizeof(destroyed));

    DbArmy armies[256];
    int army_count = 0;
    for (int ni = 0; ni < nation_count && army_count < 256; ni++) {
        int loaded = 0;
        if (db_load_armies(conn, nations[ni].id, armies + army_count, 256 - army_count, &loaded) == 0 && loaded > 0) {
            army_count += loaded;
        }
    }

    
    double prov_sup_ratio[256];
    for (int p = 0; p < prov_count; p++) prov_sup_ratio[p] = 1.0;
    bool nation_starving[64];
    memset(nation_starving, 0, sizeof(nation_starving));
    for (int ni = 0; ni < nation_count; ni++) {
        DbNationEconomy f_econ = {0};
        if (db_get_nation_economy(db, nations[ni].id, &f_econ) == 0 && f_econ.food_stock <= 0.0) {
            nation_starving[ni] = true;
        }
        DbProvinceSupply ps[256];
        int psc = 0;
        if (db_compute_nation_supply(db, nations[ni].id, ps, 256, &psc) == 0) {
            for (int k = 0; k < psc; k++) {
                int pi = find_province_idx(provs, prov_count, ps[k].province_id);
                if (pi >= 0) prov_sup_ratio[pi] = ps[k].ratio;
            }
        }
    }

    
    for (int i = 0; i < unit_count; i++) {
        double max_hp = units[i].max_hp > 1.0 ? units[i].max_hp : 100.0;
        int up_idx = find_province_idx(provs, prov_count, units[i].province_id);
        double sup_r = (up_idx >= 0) ? prov_sup_ratio[up_idx] : 1.0;
        if (units[i].is_encircled) {
            double prev_hp = units[i].hp;
            units[i].hp -= 1.5;
            units[i].org -= 2.5;
            units[i].equip_ratio -= 0.02;
            if (units[i].equip_ratio < 0.05) units[i].equip_ratio = 0.05;
            if (units[i].org < 0.0) units[i].org = 0.0;

            if (units[i].hp <= 0.0) {
                record_unit_losses(db, &units[i], prev_hp > 0.0 ? prev_hp : 0.0, 1);
                units[i].hp = 0.0;
                destroyed[i] = true;
                int eni = find_nation_idx(nations, nation_count, units[i].nation_id);
                if (eni >= 0) {
                    double ehit = (strcmp(nations[eni].tag, "SOV") == 0) ? -1.0 : -2.0;
                    nations[eni].morale += ehit;
                    if (nations[eni].morale < 0.0) nations[eni].morale = 0.0;
                    char edesc[160];
                    snprintf(edesc, sizeof(edesc), "%s lost a division in an encirclement (%.1f morale)",
                             nations[eni].tag, ehit);
                    apply_morale_hit(db, nations[eni].id, ehit, edesc);
                }
            } else {
                record_unit_losses(db, &units[i], prev_hp - units[i].hp, 0);
            }
        } else if (units[i].target_province_id == 0) {
            int uni = find_nation_idx(nations, nation_count, units[i].nation_id);
            double m_org = (uni >= 0) ? morale_org_mult(nations[uni].morale) : 1.0;
            double org_cap = units[i].max_org * (0.40 + 0.60 * units[i].equip_ratio)
                                              * (0.35 + 0.65 * sup_r);
            if (uni >= 0 && strcmp(nations[uni].tag, "GER") == 0) {
                int stall_d = db_get_nation_decision_days_left(conn, units[i].nation_id, "BARB_STALL_DAYS");
                if (stall_d >= 30) {
                    int tiers = stall_d / 30;
                    if (tiers > 4) tiers = 4;
                    org_cap *= (1.0 - 0.05 * (double)tiers);
                }
            }
            if (units[i].org < org_cap) {
                units[i].org += 3.5 * (0.30 + 0.70 * sup_r) * m_org;
                if (units[i].org > org_cap) units[i].org = org_cap;
            } else if (units[i].org > org_cap) {
                units[i].org -= 1.0;
            }

            
            if (sup_r > 0.0 && sup_r < 0.50) {
                double prev_hp = units[i].hp;
                units[i].hp -= (0.50 - sup_r) * 2.0;
                units[i].equip_ratio -= 0.008;
                if (units[i].equip_ratio < 0.15) units[i].equip_ratio = 0.15;
                if (units[i].hp < 10.0) units[i].hp = 10.0;
                if (prev_hp - units[i].hp > 0.0 && is_nation_at_war(conn, units[i].nation_id)) {
                    record_unit_losses(db, &units[i], prev_hp - units[i].hp, 0);
                }
            }

            bool need_hp = (units[i].hp < max_hp - 0.05);
            bool need_eq = (units[i].equip_ratio < 0.999);
            if ((need_hp || need_eq) && sup_r >= 0.50) {
                int ni = find_nation_idx(nations, nation_count, units[i].nation_id);
                DbEquipmentStock st = {0};
                if (ni >= 0 && db_get_equipment_stock(db, units[i].nation_id, &st) == 0) {
                    double hp_want = need_hp ? (max_hp - units[i].hp < 1.5 ? max_hp - units[i].hp : 1.5) : 0.0;
                    double eq_step = need_eq ? (1.0 - units[i].equip_ratio < 0.06 ? 1.0 - units[i].equip_ratio : 0.06) : 0.0;
                    double eq_frac = (hp_want / max_hp) + eq_step * 0.5;

                    int mp_need  = (int)(hp_want * 100.0 + 0.5);
                    double inf_need = (double)mp_need + eq_step * (double)units[i].req_inf_kit * 0.25;
                    double trk_need = eq_frac * (double)units[i].req_truck;
                    double tnk_need = eq_frac * (double)units[i].req_tank;

                    
                    double f = 1.0;
                    if (mp_need > 0 && nations[ni].manpower < mp_need) {
                        double fm = (double)nations[ni].manpower / (double)mp_need;
                        if (fm < f) f = fm;
                    }
                    if (inf_need > 0.1 && st.inf_kit < inf_need) {
                        double fi = st.inf_kit / inf_need;
                        if (fi < f) f = fi;
                    }
                    if (trk_need > 0.1 && st.trucks < trk_need) {
                        double ft = st.trucks / trk_need;
                        if (ft < f) f = ft;
                    }
                    if (tnk_need > 0.1 && st.tanks < tnk_need) {
                        double fk = st.tanks / tnk_need;
                        if (fk < f) f = fk;
                    }
                    if (f < 0.0) f = 0.0;

                    if (f > 0.01) {
                        int mp_use = (int)((double)mp_need * f + 0.5);
                        double inf_use = inf_need * f;
                        double trk_use = trk_need * f;
                        double tnk_use = tnk_need * f;

                        if (mp_use > 0) {
                            sqlite3_stmt *s_mp = NULL;
                            if (sqlite3_prepare_v2(conn,
                                    "UPDATE nations SET manpower = MAX(0, manpower - ?1) WHERE id = ?2;",
                                    -1, &s_mp, NULL) == SQLITE_OK) {
                                sqlite3_bind_int(s_mp, 1, mp_use);
                                sqlite3_bind_int(s_mp, 2, units[i].nation_id);
                                sqlite3_step(s_mp);
                                sqlite3_finalize(s_mp);
                            }
                            nations[ni].manpower -= mp_use;
                            if (nations[ni].manpower < 0) nations[ni].manpower = 0;
                        }
                        if (inf_use > 0.0 || trk_use > 0.0 || tnk_use > 0.0) {
                            sqlite3_stmt *s_eq = NULL;
                            if (sqlite3_prepare_v2(conn,
                                    "UPDATE equipment_stockpile "
                                    "SET inf_kit = MAX(0.0, inf_kit - ?1), "
                                    "    trucks  = MAX(0.0, trucks  - ?2), "
                                    "    tanks   = MAX(0.0, tanks   - ?3) "
                                    "WHERE nation_id = ?4;",
                                    -1, &s_eq, NULL) == SQLITE_OK) {
                                sqlite3_bind_double(s_eq, 1, inf_use);
                                sqlite3_bind_double(s_eq, 2, trk_use);
                                sqlite3_bind_double(s_eq, 3, tnk_use);
                                sqlite3_bind_int(s_eq, 4, units[i].nation_id);
                                sqlite3_step(s_eq);
                                sqlite3_finalize(s_eq);
                            }
                        }

                        units[i].hp += hp_want * f;
                        if (units[i].hp > max_hp) units[i].hp = max_hp;
                        units[i].equip_ratio += eq_step * f;
                        if (units[i].equip_ratio > 1.0) units[i].equip_ratio = 1.0;
                    }
                }
            }
        }
    }

    
    bool is_attacking[1024];
    int atk_river[1024];
    double unit_move_speed[1024];
    bool battle_done_prov[256];
    memset(is_attacking, 0, sizeof(is_attacking));
    memset(atk_river, 0, sizeof(atk_river));
    memset(unit_move_speed, 0, sizeof(unit_move_speed));
    memset(battle_done_prov, 0, sizeof(battle_done_prov));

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
            db_clear_unit_waypoints(conn, units[i].id);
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
            db_clear_unit_waypoints(conn, units[i].id);
            continue;
        }

        double a_cmd_spd = 0.0;
        if (units[i].army_id > 0) {
            int aidx = find_army_idx(armies, army_count, units[i].army_id);
            if (aidx >= 0) {
                a_cmd_spd = armies[aidx].speed_bonus;
            }
        }

        double unit_speed = units[i].speed > 0.0
                                ? units[i].speed
                                : template_speed_mult_from_req(units[i].req_inf_kit, units[i].req_truck, units[i].req_tank);
        int a_trk_lvl = db_get_nation_tech_level(conn, units[i].nation_id, "MIL_TRUCK");
        if (a_trk_lvl < 0) a_trk_lvl = 0;
        double speed = 0.34 * terrain_move_factor(provs[tp_idx].terrain) * unit_speed * (1.0 + 0.03 * (double)a_trk_lvl) * (1.0 + a_cmd_spd);
        speed *= season_move_mult(day + 1, provs[tp_idx].center_y);
        if (has_river) speed *= 0.75;
        if (units[i].is_encircled) speed *= 0.50;
        unit_move_speed[i] = speed;
        atk_river[i] = has_river;

        for (int j = 0; j < unit_count; j++) {
            if (destroyed[j] || units[j].province_id != target_id) continue;
            char urel[16] = {0};
            db_get_diplomacy_relation(db, units[i].nation_id, units[j].nation_id, urel, sizeof(urel));
            if (strcmp(urel, "WAR") == 0) {
                is_attacking[i] = true;
                break;
            }
        }
    }

    for (int i = 0; i < unit_count; i++) {
        if (destroyed[i] || !is_attacking[i] || units[i].target_province_id <= 0) {
            continue;
        }
        int target_id = units[i].target_province_id;
        int tp_idx = find_province_idx(provs, prov_count, target_id);
        if (tp_idx < 0 || battle_done_prov[tp_idx]) {
            continue;
        }
        battle_done_prov[tp_idx] = true;

        int atk_indices[128];
        int atk_count = 0;
        int origin_ids[64];
        int dir_count = 0;
        for (int a = 0; a < unit_count && atk_count < 128; a++) {
            if (destroyed[a] || !is_attacking[a] || units[a].target_province_id != target_id) {
                continue;
            }
            atk_indices[atk_count++] = a;
            int op = units[a].province_id;
            bool seen_origin = false;
            for (int k = 0; k < dir_count; k++) {
                if (origin_ids[k] == op) {
                    seen_origin = true;
                    break;
                }
            }
            if (!seen_origin && dir_count < 64) {
                origin_ids[dir_count++] = op;
            }
        }

        int def_indices[64];
        int def_count = 0;
        for (int j = 0; j < unit_count && def_count < 64; j++) {
            if (destroyed[j] || units[j].province_id != target_id) continue;
            bool hostile = false;
            for (int a = 0; a < atk_count; a++) {
                char urel[16] = {0};
                db_get_diplomacy_relation(db, units[atk_indices[a]].nation_id, units[j].nation_id, urel, sizeof(urel));
                if (strcmp(urel, "WAR") == 0) {
                    hostile = true;
                    break;
                }
            }
            if (hostile) {
                def_indices[def_count++] = j;
            }
        }

        if (atk_count == 0 || def_count == 0) {
            continue;
        }

        double avg_atk_hard = 0.0;
        for (int a = 0; a < atk_count; a++) {
            int ai = atk_indices[a];
            avg_atk_hard += unit_hardness(units[ai].req_inf_kit, units[ai].req_tank);
        }
        avg_atk_hard /= (double)atk_count;

        double avg_def_hard = 0.0;
        double total_def_str = 0.0;
        double terr_bonus = terrain_defense_bonus(provs[tp_idx].terrain);
        for (int d = 0; d < def_count; d++) {
            int di = def_indices[d];
            double d_max_hp = units[di].max_hp > 1.0 ? units[di].max_hp : 100.0;
            double d_hard = unit_hardness(units[di].req_inf_kit, units[di].req_tank);
            double d_eq_mult = 0.35 + 0.65 * units[di].equip_ratio;
            int dp_idx = find_province_idx(provs, prov_count, units[di].province_id);
            double d_sup_r = (dp_idx >= 0) ? prov_sup_ratio[dp_idx] : 1.0;
            double d_sup_mult = units[di].is_encircled ? 0.50 : (0.65 + 0.35 * d_sup_r);
            int dni = find_nation_idx(nations, nation_count, units[di].nation_id);
            double d_mor_mult = (dni >= 0) ? morale_combat_mult(nations[dni].morale) : 1.0;
            double d_cmd_def = 0.0;
            if (units[di].army_id > 0) {
                int daidx = find_army_idx(armies, army_count, units[di].army_id);
                if (daidx >= 0) d_cmd_def = armies[daidx].defense_bonus;
            }
            int d_inf_lvl = db_get_nation_tech_level(conn, units[di].nation_id, "MIL_INF_KIT");
            int d_tnk_lvl = db_get_nation_tech_level(conn, units[di].nation_id, "MIL_TANK");
            if (d_inf_lvl < 0) d_inf_lvl = 0;
            if (d_tnk_lvl < 0) d_tnk_lvl = 0;
            double d_soft_def = units[di].soft_defense * (1.0 + 0.05 * (double)d_inf_lvl);
            double d_hard_def = units[di].hard_defense * (1.0 + 0.07 * (double)d_tnk_lvl);
            double eff_def = d_soft_def * (1.0 - avg_atk_hard)
                           + d_hard_def * avg_atk_hard;
            double d_air_sup = engine_air_superiority(db, units[di].nation_id, db_province_region_id(units[di].province_id));
            double d_str = eff_def * (units[di].hp / d_max_hp) * d_eq_mult
                         * d_sup_mult * d_mor_mult * (1.0 + d_cmd_def)
                         * terr_bonus
                         * (1.0 + (d_air_sup - 0.5) * 0.16)
                         * (db_get_nation_decision_active(conn, units[di].nation_id, "AGIT_NOT_A_STEP") == 1 ? 1.25 : 1.0)
                         * ((dni >= 0 && nation_starving[dni]) ? 0.75 : 1.0);
            total_def_str += d_str;
            avg_def_hard += d_hard;
        }
        avg_def_hard /= (double)def_count;
        double stack_mult = (def_count > 1) ? (1.0 / (1.0 + 0.14 * (double)(def_count - 1))) : 1.0;
        double eff_total_def = total_def_str * stack_mult;

        double total_atk_str = 0.0;
        for (int a = 0; a < atk_count; a++) {
            int ai = atk_indices[a];
            double atk_max_hp = units[ai].max_hp > 1.0 ? units[ai].max_hp : 100.0;
            double atk_eq_mult = 0.35 + 0.65 * units[ai].equip_ratio;
            double a_cmd_atk = 0.0;
            if (units[ai].army_id > 0) {
                int aidx = find_army_idx(armies, army_count, units[ai].army_id);
                if (aidx >= 0) a_cmd_atk = armies[aidx].attack_bonus;
            }
            int a_inf_lvl = db_get_nation_tech_level(conn, units[ai].nation_id, "MIL_INF_KIT");
            int a_tnk_lvl = db_get_nation_tech_level(conn, units[ai].nation_id, "MIL_TANK");
            if (a_inf_lvl < 0) a_inf_lvl = 0;
            if (a_tnk_lvl < 0) a_tnk_lvl = 0;
            double a_soft_atk = units[ai].soft_attack * (1.0 + 0.05 * (double)a_inf_lvl);
            double a_hard_atk = units[ai].hard_attack * (1.0 + 0.07 * (double)a_tnk_lvl);
            double eff_atk = a_soft_atk * (1.0 - avg_def_hard)
                           + a_hard_atk * avg_def_hard;
            int ap_idx = find_province_idx(provs, prov_count, units[ai].province_id);
            double a_sup_r = (ap_idx >= 0) ? prov_sup_ratio[ap_idx] : 1.0;
            double a_sup_mult = units[ai].is_encircled ? 0.50 : (0.65 + 0.35 * a_sup_r);
            int ani = find_nation_idx(nations, nation_count, units[ai].nation_id);
            double a_mor_mult = (ani >= 0) ? morale_combat_mult(nations[ani].morale) : 1.0;
            double atk_str = eff_atk * (units[ai].hp / atk_max_hp) * atk_eq_mult
                           * a_sup_mult * a_mor_mult * (1.0 + a_cmd_atk)
                           * season_attack_mult(day + 1, provs[tp_idx].center_y)
                           * (db_get_nation_decision_active(conn, units[ai].nation_id, "BARB_BLITZ") == 1 ? 1.10 : 1.0)
                           * (atk_river[ai] ? 0.75 : 1.0)
                           * ((ani >= 0 && nation_starving[ani]) ? 0.75 : 1.0);
            total_atk_str += atk_str;
        }

        double flank_mult = 1.0 + 0.10 * (double)(dir_count > 1 ? dir_count - 1 : 0);
        if (flank_mult > 1.40) flank_mult = 1.40;
        total_atk_str *= flank_mult;

        double total_org_to_def = (total_atk_str / (eff_total_def + 8.0)) * 9.5;
        double total_org_to_atk = (eff_total_def / (total_atk_str + 8.0)) * 7.5;

        double d_share = 1.0 / (double)def_count;
        for (int d = 0; d < def_count; d++) {
            int di = def_indices[d];
            double d_max_hp = units[di].max_hp > 1.0 ? units[di].max_hp : 100.0;
            double prev_d_hp = units[di].hp;
            double d_org_dmg = total_org_to_def * d_share * (def_count > 1 ? 1.35 : 1.0);
            double d_hp_dmg  = d_org_dmg * 0.25;

            units[di].org -= d_org_dmg;
            units[di].hp  -= d_hp_dmg;
            double d_lost = prev_d_hp - (units[di].hp > 0.0 ? units[di].hp : 0.0);
            if (d_lost > 0.0) {
                record_unit_losses(db, &units[di], d_lost, 0);
                units[di].equip_ratio -= (d_lost / d_max_hp) * 0.55;
                if (units[di].equip_ratio < 0.05) units[di].equip_ratio = 0.05;
            }

            if (units[di].org <= 0.0 || units[di].hp <= 0.0) {
                int retreat_p = find_retreat_province(db, units[di].nation_id, target_id,
                                                      neighbors, neighbor_count, provs, prov_count);
                if (retreat_p > 0 && units[di].hp > 0.0) {
                    units[di].province_id = retreat_p;
                    units[di].target_province_id = 0;
                    units[di].move_progress = 0.0;
                    units[di].org = 18.0;
                    if (units[di].hp < 12.0) units[di].hp = 12.0;
                } else {
                    double rem_hp = units[di].hp > 0.0 ? units[di].hp : 0.0;
                    record_unit_losses(db, &units[di], rem_hp, 1);
                    destroyed[di] = true;
                }
            }
        }

        double a_share = 1.0 / (double)atk_count;
        double org_to_atk = total_org_to_atk * a_share;
        double hp_to_atk = org_to_atk * 0.20;
        for (int a = 0; a < atk_count; a++) {
            int ai = atk_indices[a];
            double atk_max_hp = units[ai].max_hp > 1.0 ? units[ai].max_hp : 100.0;
            double prev_atk_hp = units[ai].hp;
            units[ai].org -= org_to_atk;
            units[ai].hp  -= hp_to_atk;
            double atk_lost = prev_atk_hp - (units[ai].hp > 0.0 ? units[ai].hp : 0.0);
            if (atk_lost > 0.0) {
                record_unit_losses(db, &units[ai], atk_lost, 0);
                units[ai].equip_ratio -= (atk_lost / atk_max_hp) * 0.50;
                if (units[ai].equip_ratio < 0.05) units[ai].equip_ratio = 0.05;
            }

            if (units[ai].hp <= 0.0) {
                destroyed[ai] = true;
                record_unit_losses(db, &units[ai], 0.0, 1);
            } else if (units[ai].org <= 0.0) {
                units[ai].org = 8.0;
                units[ai].target_province_id = 0;
                units[ai].move_progress = 0.0;
            } else {
                units[ai].move_progress += unit_move_speed[ai] * 0.25;
                if (units[ai].move_progress > 0.85) units[ai].move_progress = 0.85;
            }
        }
    }

    for (int i = 0; i < unit_count; i++) {
        if (destroyed[i] || is_attacking[i] || units[i].target_province_id <= 0) {
            continue;
        }
        int target_id = units[i].target_province_id;
        int tp_idx = find_province_idx(provs, prov_count, target_id);
        if (tp_idx < 0) {
            continue;
        }
        if (is_strait_blocked_for_nation(db, units[i].nation_id, units[i].province_id, target_id)) {
            continue;
        }
        char rel[16] = {0};
        db_get_diplomacy_relation(db, units[i].nation_id, provs[tp_idx].controller_id, rel, sizeof(rel));
        units[i].move_progress += unit_move_speed[i];
        if (units[i].move_progress >= 1.0) {
            units[i].province_id = target_id;
            units[i].move_progress = 0.0;
            int next_wp = 0;
            if (db_pop_unit_waypoint(conn, units[i].id, &next_wp) == 1 && next_wp > 0) {
                units[i].target_province_id = next_wp;
            } else {
                units[i].target_province_id = 0;
            }

            if (strcmp(rel, "WAR") == 0 && provs[tp_idx].controller_id != units[i].nation_id) {
                int old_ctrl = provs[tp_idx].controller_id;
                apply_capture_morale_hit(db, nations, nation_count, &provs[tp_idx], old_ctrl);
                record_capture_war_score(db, nations, nation_count, &provs[tp_idx], units[i].nation_id, old_ctrl);
                if (db_set_province_controller(db, target_id, units[i].nation_id) != 0) {
                    db_rollback(db);
                    return -1;
                }
                int reg = db_province_region_id(target_id);
                add_region_escalation(db, reg, 3.5);
                add_nation_threat(db, units[i].nation_id, 2.0);
                if (db_load_provinces(db, provs, 256, &prov_count) != 0) {
                    db_rollback(db);
                    return -1;
                }

                int remaining = 0;
                for (int p = 0; p < prov_count; p++) {
                    if (provs[p].controller_id == old_ctrl) {
                        remaining++;
                    }
                }
                if (remaining == 0) {
                    add_region_escalation(db, reg, 10.0);
                    add_nation_threat(db, units[i].nation_id, 10.0);
                    for (int k = 0; k < unit_count; k++) {
                        if (units[k].nation_id == old_ctrl) {
                            destroyed[k] = true;
                        }
                    }
                }
            }
        }
    }

    
    for (int p = 0; p < prov_count; p++) {
        int pid = provs[p].id;
        int ctrl_id = provs[p].controller_id;
        int def_indices[64];
        int def_count = 0;
        int host_indices[64];
        int host_count = 0;

        for (int u = 0; u < unit_count; u++) {
            if (destroyed[u] || units[u].province_id != pid) continue;
            if (units[u].nation_id == ctrl_id) {
                if (def_count < 64) def_indices[def_count++] = u;
                continue;
            }
            char urel[16] = {0};
            if (db_get_diplomacy_relation(db, units[u].nation_id, ctrl_id, urel, sizeof(urel)) != 0) {
                continue;
            }
            if (strcmp(urel, "WAR") == 0) {
                if (host_count < 64) host_indices[host_count++] = u;
            } else if (strcmp(urel, "ALLIANCE") == 0) {
                if (def_count < 64) def_indices[def_count++] = u;
            }
        }

        if (host_count == 0) continue;

        if (def_count > 0) {
            double avg_atk_hard = 0.0;
            for (int a = 0; a < host_count; a++) {
                int ai = host_indices[a];
                avg_atk_hard += unit_hardness(units[ai].req_inf_kit, units[ai].req_tank);
            }
            avg_atk_hard /= (double)host_count;

            double avg_def_hard = 0.0;
            double total_def_str = 0.0;
            double terr_bonus = terrain_defense_bonus(provs[p].terrain);
            for (int d = 0; d < def_count; d++) {
                int di = def_indices[d];
                double d_max_hp = units[di].max_hp > 1.0 ? units[di].max_hp : 100.0;
                double d_hard = unit_hardness(units[di].req_inf_kit, units[di].req_tank);
                double d_eq_mult = 0.35 + 0.65 * units[di].equip_ratio;
                double d_sup_r = prov_sup_ratio[p];
                double d_sup_mult = units[di].is_encircled ? 0.50 : (0.65 + 0.35 * d_sup_r);
                int dni = find_nation_idx(nations, nation_count, units[di].nation_id);
                double d_mor_mult = (dni >= 0) ? morale_combat_mult(nations[dni].morale) : 1.0;
                double d_cmd_def = 0.0;
                if (units[di].army_id > 0) {
                    int daidx = find_army_idx(armies, army_count, units[di].army_id);
                    if (daidx >= 0) d_cmd_def = armies[daidx].defense_bonus;
                }
                int d_inf_lvl = db_get_nation_tech_level(conn, units[di].nation_id, "MIL_INF_KIT");
                int d_tnk_lvl = db_get_nation_tech_level(conn, units[di].nation_id, "MIL_TANK");
                if (d_inf_lvl < 0) d_inf_lvl = 0;
                if (d_tnk_lvl < 0) d_tnk_lvl = 0;
                double d_soft_def = units[di].soft_defense * (1.0 + 0.05 * (double)d_inf_lvl);
                double d_hard_def = units[di].hard_defense * (1.0 + 0.07 * (double)d_tnk_lvl);
                double eff_def = d_soft_def * (1.0 - avg_atk_hard) + d_hard_def * avg_atk_hard;
                double d_air_sup = engine_air_superiority(db, units[di].nation_id, db_province_region_id(units[di].province_id));
                double d_str = eff_def * (units[di].hp / d_max_hp) * d_eq_mult
                             * d_sup_mult * d_mor_mult * (1.0 + d_cmd_def)
                             * terr_bonus
                             * (1.0 + (d_air_sup - 0.5) * 0.16)
                             * (db_get_nation_decision_active(conn, units[di].nation_id, "AGIT_NOT_A_STEP") == 1 ? 1.25 : 1.0)
                             * ((dni >= 0 && nation_starving[dni]) ? 0.75 : 1.0);
                total_def_str += d_str;
                avg_def_hard += d_hard;
            }
            avg_def_hard /= (double)def_count;
            double stack_mult = (def_count > 1) ? (1.0 / (1.0 + 0.14 * (double)(def_count - 1))) : 1.0;
            double eff_total_def = total_def_str * stack_mult;

            double total_atk_str = 0.0;
            for (int a = 0; a < host_count; a++) {
                int ai = host_indices[a];
                double atk_max_hp = units[ai].max_hp > 1.0 ? units[ai].max_hp : 100.0;
                double atk_eq_mult = 0.35 + 0.65 * units[ai].equip_ratio;
                double a_cmd_atk = 0.0;
                if (units[ai].army_id > 0) {
                    int aidx = find_army_idx(armies, army_count, units[ai].army_id);
                    if (aidx >= 0) a_cmd_atk = armies[aidx].attack_bonus;
                }
                int a_inf_lvl = db_get_nation_tech_level(conn, units[ai].nation_id, "MIL_INF_KIT");
                int a_tnk_lvl = db_get_nation_tech_level(conn, units[ai].nation_id, "MIL_TANK");
                if (a_inf_lvl < 0) a_inf_lvl = 0;
                if (a_tnk_lvl < 0) a_tnk_lvl = 0;
                double a_soft_atk = units[ai].soft_attack * (1.0 + 0.05 * (double)a_inf_lvl);
                double a_hard_atk = units[ai].hard_attack * (1.0 + 0.07 * (double)a_tnk_lvl);
                double eff_atk = a_soft_atk * (1.0 - avg_def_hard) + a_hard_atk * avg_def_hard;
                double a_sup_mult = units[ai].is_encircled ? 0.50 : 0.70;
                int ani = find_nation_idx(nations, nation_count, units[ai].nation_id);
                double a_mor_mult = (ani >= 0) ? morale_combat_mult(nations[ani].morale) : 1.0;
                double atk_str = eff_atk * (units[ai].hp / atk_max_hp) * atk_eq_mult
                               * a_sup_mult * a_mor_mult * (1.0 + a_cmd_atk)
                               * season_attack_mult(day + 1, provs[p].center_y)
                               * (db_get_nation_decision_active(conn, units[ai].nation_id, "BARB_BLITZ") == 1 ? 1.10 : 1.0)
                               * ((ani >= 0 && nation_starving[ani]) ? 0.75 : 1.0);
                total_atk_str += atk_str;
            }

            double total_org_to_def = (total_atk_str / (eff_total_def + 8.0)) * 9.5;
            double total_org_to_atk = (eff_total_def / (total_atk_str + 8.0)) * 9.5;

            double d_share = 1.0 / (double)def_count;
            for (int d = 0; d < def_count; d++) {
                int di = def_indices[d];
                double d_max_hp = units[di].max_hp > 1.0 ? units[di].max_hp : 100.0;
                double prev_d_hp = units[di].hp;
                double d_org_dmg = total_org_to_def * d_share;
                double d_hp_dmg = d_org_dmg * 0.25;
                units[di].org -= d_org_dmg;
                units[di].hp -= d_hp_dmg;
                double d_lost = prev_d_hp - (units[di].hp > 0.0 ? units[di].hp : 0.0);
                if (d_lost > 0.0) {
                    record_unit_losses(db, &units[di], d_lost, 0);
                    db_add_war_score(conn, units[host_indices[0]].nation_id, units[di].nation_id, d_lost * 0.08);
                    units[di].equip_ratio -= (d_lost / d_max_hp) * 0.55;
                    if (units[di].equip_ratio < 0.05) units[di].equip_ratio = 0.05;
                }
                if (units[di].org <= 0.0 || units[di].hp <= 0.0) {
                    int retreat_p = find_retreat_province(db, units[di].nation_id, pid,
                                                          neighbors, neighbor_count, provs, prov_count);
                    if (retreat_p > 0 && units[di].hp > 0.0) {
                        units[di].province_id = retreat_p;
                        units[di].target_province_id = 0;
                        units[di].move_progress = 0.0;
                        units[di].org = 10.0;
                        if (units[di].hp < 12.0) units[di].hp = 12.0;
                    } else {
                        double rem_hp = units[di].hp > 0.0 ? units[di].hp : 0.0;
                        record_unit_losses(db, &units[di], rem_hp, 1);
                        destroyed[di] = true;
                    }
                }
            }

            double a_share = 1.0 / (double)host_count;
            for (int a = 0; a < host_count; a++) {
                int ai = host_indices[a];
                double atk_max_hp = units[ai].max_hp > 1.0 ? units[ai].max_hp : 100.0;
                double prev_atk_hp = units[ai].hp;
                double a_org_dmg = total_org_to_atk * a_share;
                double a_hp_dmg = a_org_dmg * 0.25;
                units[ai].org -= a_org_dmg;
                units[ai].hp -= a_hp_dmg;
                double atk_lost = prev_atk_hp - (units[ai].hp > 0.0 ? units[ai].hp : 0.0);
                if (atk_lost > 0.0) {
                    record_unit_losses(db, &units[ai], atk_lost, 0);
                    db_add_war_score(conn, units[def_indices[0]].nation_id, units[ai].nation_id, atk_lost * 0.08);
                    units[ai].equip_ratio -= (atk_lost / atk_max_hp) * 0.50;
                    if (units[ai].equip_ratio < 0.05) units[ai].equip_ratio = 0.05;
                }
                if (units[ai].org <= 0.0 || units[ai].hp <= 0.0) {
                    int retreat_p = find_retreat_province(db, units[ai].nation_id, pid,
                                                          neighbors, neighbor_count, provs, prov_count);
                    if (retreat_p > 0 && units[ai].hp > 0.0) {
                        units[ai].province_id = retreat_p;
                        units[ai].target_province_id = 0;
                        units[ai].move_progress = 0.0;
                        units[ai].org = 10.0;
                        if (units[ai].hp < 12.0) units[ai].hp = 12.0;
                    } else {
                        double rem_hp = units[ai].hp > 0.0 ? units[ai].hp : 0.0;
                        record_unit_losses(db, &units[ai], rem_hp, 1);
                        destroyed[ai] = true;
                    }
                }
            }
        }

        int defs_alive = 0;
        for (int d = 0; d < def_count; d++) {
            int di = def_indices[d];
            if (!destroyed[di] && units[di].province_id == pid) defs_alive++;
        }
        int first_host_alive = -1;
        for (int a = 0; a < host_count; a++) {
            int ai = host_indices[a];
            if (!destroyed[ai] && units[ai].province_id == pid) {
                first_host_alive = ai;
                break;
            }
        }
        if (defs_alive == 0 && first_host_alive >= 0) {
            int old_ctrl = provs[p].controller_id;
            int new_ctrl = units[first_host_alive].nation_id;
            apply_capture_morale_hit(db, nations, nation_count, &provs[p], old_ctrl);
            record_capture_war_score(db, nations, nation_count, &provs[p], new_ctrl, old_ctrl);
            if (db_set_province_controller(db, pid, new_ctrl) != 0) {
                db_rollback(db);
                return -1;
            }
            int reg = db_province_region_id(pid);
            add_region_escalation(db, reg, 3.5);
            add_nation_threat(db, new_ctrl, 2.0);
            if (db_load_provinces(db, provs, 256, &prov_count) != 0) {
                db_rollback(db);
                return -1;
            }
            int remaining = 0;
            for (int rp = 0; rp < prov_count; rp++) {
                if (provs[rp].controller_id == old_ctrl) remaining++;
            }
            if (remaining == 0) {
                add_region_escalation(db, reg, 10.0);
                add_nation_threat(db, new_ctrl, 10.0);
                for (int k = 0; k < unit_count; k++) {
                    if (units[k].nation_id == old_ctrl) {
                        destroyed[k] = true;
                    }
                }
            }
        }
    }

    sqlite3_stmt *s_upd = NULL;
    sqlite3_stmt *s_del = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE units SET province_id = ?1, target_province_id = NULLIF(?2, 0), "
            "move_progress = ?3, org = ?4, hp = ?5, equip_ratio = ?6 WHERE id = ?7;",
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
            sqlite3_bind_double(s_upd, 6, units[i].equip_ratio);
            sqlite3_bind_int(s_upd, 7, units[i].id);
            sqlite3_step(s_upd);
        }
    }
    sqlite3_finalize(s_upd);
    sqlite3_finalize(s_del);

    if (db_update_supply(db, NULL) != 0) {
        db_rollback(db);
        return -1;
    }

    
    db_load_nations(db, nations, 64, &nation_count);

    
    for (int ni = 0; ni < nation_count; ni++) {
        DbNation *n = &nations[ni];
        if (n->is_capitulated) continue;

        int owned = 0, held_own = 0, cap_held = 0;
        for (int p = 0; p < prov_count; p++) {
            if (provs[p].owner_id == n->id) {
                owned++;
                if (provs[p].controller_id == n->id) held_own++;
            }
            if (provs[p].id == n->capital_province_id && provs[p].controller_id == n->id) {
                cap_held = 1;
            }
        }
        if (owned <= 0) continue;
        int morale_collapse = (strcmp(n->tag, "SOV") == 0)
            ? ((n->morale <= 15.0) && !cap_held && (held_own * 4 <= owned))
            : ((n->morale <= 25.0) && (!cap_held || (held_own * 3 <= owned)));
        int terr_collapse = (strcmp(n->tag, "SOV") == 0)
            ? (!cap_held && owned >= 4 && held_own * 5 <= owned)
            : ((!cap_held) && (
                (owned >= 3 && held_own * 5 <= owned * 2) ||
                (owned == 2 && held_own <= 1 && n->morale < 58.0)));
        int near_total_loss = (strcmp(n->tag, "SOV") == 0)
            ? (!cap_held && owned >= 4 && held_own * 5 <= owned)
            : (owned >= 4 && held_own * 3 < owned);
        if (held_own == 0 || morale_collapse || terr_collapse || near_total_loss) {
            int victor_id = 0;
            double best_ws = -1.0;
            int best_occ = -1;
            sqlite3_stmt *sv = NULL;
            if (sqlite3_prepare_v2(conn,
                    "SELECT CASE WHEN d.nation_a_id = ?1 THEN d.nation_b_id ELSE d.nation_a_id END AS opp_id, "
                    "       CASE WHEN d.nation_a_id = ?1 THEN COALESCE(d.war_score_b, 0.0) ELSE COALESCE(d.war_score_a, 0.0) END AS ws, "
                    "       (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = ?1 AND p.controller_id = CASE WHEN d.nation_a_id = ?1 THEN d.nation_b_id ELSE d.nation_a_id END) AS occ "
                    "FROM diplomacy d "
                    "WHERE (d.nation_a_id = ?1 OR d.nation_b_id = ?1) AND d.relation_type = 'WAR' "
                    "ORDER BY ws DESC, occ DESC, opp_id ASC;",
                    -1, &sv, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sv, 1, n->id);
                if (sqlite3_step(sv) == SQLITE_ROW) {
                    victor_id = sqlite3_column_int(sv, 0);
                    best_ws = sqlite3_column_double(sv, 1);
                    best_occ = sqlite3_column_int(sv, 2);
                }
                sqlite3_finalize(sv);
            }
            (void)best_ws;
            (void)best_occ;
            if (victor_id <= 0) continue;

            sqlite3_stmt *sc = NULL;
            if (sqlite3_prepare_v2(conn, "DELETE FROM units WHERE nation_id = ?1;", -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, n->id); sqlite3_step(sc); sqlite3_finalize(sc);
            }
            if (sqlite3_prepare_v2(conn, "DELETE FROM production_lines WHERE nation_id = ?1;", -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, n->id); sqlite3_step(sc); sqlite3_finalize(sc);
            }
            if (sqlite3_prepare_v2(conn, "DELETE FROM training_queue WHERE nation_id = ?1;", -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, n->id); sqlite3_step(sc); sqlite3_finalize(sc);
            }
            if (sqlite3_prepare_v2(conn, "DELETE FROM construction_queue WHERE nation_id = ?1;", -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, n->id); sqlite3_step(sc); sqlite3_finalize(sc);
            }
            if (sqlite3_prepare_v2(conn, "DELETE FROM trade_contracts WHERE buyer_id = ?1 OR seller_id = ?1;", -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, n->id); sqlite3_step(sc); sqlite3_finalize(sc);
            }
            if (sqlite3_prepare_v2(conn, "DELETE FROM equipment_production WHERE nation_id = ?1;", -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, n->id); sqlite3_step(sc); sqlite3_finalize(sc);
            }
            if (sqlite3_prepare_v2(conn, "UPDATE nation_techs SET progress = 0.0 WHERE nation_id = ?1;", -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, n->id); sqlite3_step(sc); sqlite3_finalize(sc);
            }
            if (sqlite3_prepare_v2(conn,
                    "UPDATE provinces SET controller_id = ?2 WHERE controller_id = ?1;",
                    -1, &sc, NULL) == SQLITE_OK) {
                sqlite3_bind_int(sc, 1, n->id);
                sqlite3_bind_int(sc, 2, victor_id);
                sqlite3_step(sc);
                sqlite3_finalize(sc);
            }
            db_set_nation_capitulated(conn, n->id, 1);
            n->is_capitulated = 1;

            int v_idx = find_nation_idx(nations, nation_count, victor_id);
            bool v_is_player = (v_idx >= 0 && nations[v_idx].is_player != 0);
            int ws_start_day = 0;
            double ws_v = 0.0, ws_l = 0.0;
            db_load_diplomacy_war_entry(conn, victor_id, n->id, &ws_start_day, &ws_v, &ws_l);
            double conf_score = ws_v + 40.0;
            if (conf_score < 60.0) conf_score = 60.0;

            if (v_is_player) {
                if (!alliance_has_active_major(db, nations, nation_count, provs, prov_count, n->id)) {
                    db_upsert_peace_conference(conn, victor_id, n->id, conf_score);
                    for (int li = 0; li < nation_count; li++) {
                        if (nations[li].id == n->id || nations[li].id == victor_id) continue;
                        if (!nations[li].is_capitulated) continue;
                        char lrel[16] = {0};
                        if (db_get_diplomacy_relation(db, victor_id, nations[li].id, lrel, sizeof(lrel)) == 0 &&
                            strcmp(lrel, "WAR") == 0) {
                            double lws_v = 0.0, lws_l = 0.0;
                            db_load_diplomacy_war_entry(conn, victor_id, nations[li].id, NULL, &lws_v, &lws_l);
                            double lscore = lws_v + 40.0;
                            if (lscore < 60.0) lscore = 60.0;
                            db_upsert_peace_conference(conn, victor_id, nations[li].id, lscore);
                        }
                    }
                }
            } else if (!alliance_has_active_major(db, nations, nation_count, provs, prov_count, n->id)) {
                if (sqlite3_prepare_v2(conn,
                        "UPDATE diplomacy SET relation_type = 'NEUTRAL', opinion = 0, war_start_day = 0, "
                        "war_score_a = 0.0, war_score_b = 0.0 "
                        "WHERE (nation_a_id = ?1 OR nation_b_id = ?1) AND relation_type = 'WAR';",
                        -1, &sc, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(sc, 1, n->id); sqlite3_step(sc); sqlite3_finalize(sc);
                }
                if (sqlite3_prepare_v2(conn,
                        "UPDATE provinces SET owner_id = controller_id WHERE owner_id = ?1;",
                        -1, &sc, NULL) == SQLITE_OK) {
                    sqlite3_bind_int(sc, 1, n->id);
                    sqlite3_step(sc);
                    sqlite3_finalize(sc);
                }
                db_set_nation_capitulated(conn, n->id, 0);
            }
            char cdesc[160];
            snprintf(cdesc, sizeof(cdesc), "%s (%s) collapsed and capitulated!", n->name, n->tag);
            log_event(db, "CAPITULATION", cdesc);
            db_load_provinces(db, provs, 256, &prov_count);
        }
    }

    bool cap_relocated = false;
    for (int ni = 0; ni < nation_count; ni++) {
        int nid = nations[ni].id;
        int cap_id = nations[ni].capital_province_id;
        int cap_idx = find_province_idx(provs, prov_count, cap_id);
        if (cap_idx >= 0 && provs[cap_idx].controller_id == nid) continue;
        int ctrl_cnt = 0;
        int best_pi = -1;
        int best_score = -1;
        for (int pi = 0; pi < prov_count; pi++) {
            if (provs[pi].controller_id != nid) continue;
            ctrl_cnt++;
            int sc = (strcmp(provs[pi].terrain, "URBAN") == 0 ? 1000 : 0)
                   + (provs[pi].has_supply_hub ? 500 : 0)
                   + (provs[pi].factories_civ + provs[pi].factories_mil) * 10
                   + provs[pi].infrastructure;
            if (sc > best_score) {
                best_score = sc;
                best_pi = pi;
            }
        }
        if (ctrl_cnt >= 2 && best_pi >= 0) {
            int new_cap = provs[best_pi].id;
            sqlite3_stmt *scap = NULL;
            if (sqlite3_prepare_v2(conn,
                    "UPDATE nations SET capital_province_id = ?1 WHERE id = ?2;",
                    -1, &scap, NULL) == SQLITE_OK) {
                sqlite3_bind_int(scap, 1, new_cap);
                sqlite3_bind_int(scap, 2, nid);
                sqlite3_step(scap);
                sqlite3_finalize(scap);
            }
            nations[ni].capital_province_id = new_cap;
            cap_relocated = true;
            char mdesc[160];
            snprintf(mdesc, sizeof(mdesc), "%s relocated capital to %s.",
                     nations[ni].tag, provs[best_pi].name);
            log_event(db, "INFO", mdesc);
        }
    }
    if (cap_relocated) {
        db_update_supply(db, NULL);
    }

    step_ai_diplomacy(db, day + 1, nations, nation_count, provs, prov_count, neighbors, neighbor_count);

    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    return 0;
}

static int nation_total_factories_db(HoIDB *db, int nation_id) {
    DbNationEconomy econ = {0};
    if (db_get_nation_economy(db, nation_id, &econ) != 0) {
        return 0;
    }
    return econ.factories_civ + econ.factories_mil;
}

static bool is_major_in_bloc(HoIDB *db,
                             const DbNation *nations,
                             int nation_count,
                             int nation_id) {
    int my_fac = nation_total_factories_db(db, nation_id);
    if (my_fac >= 18) {
        return true;
    }
    int max_fac = my_fac;
    int ally_cnt = 0;
    for (int i = 0; i < nation_count; i++) {
        if (nations[i].id == nation_id) continue;
        char rel[16] = {0};
        if (db_get_diplomacy_relation(db, nation_id, nations[i].id, rel, sizeof(rel)) == 0 &&
            strcmp(rel, "ALLIANCE") == 0) {
            ally_cnt++;
            int f = nation_total_factories_db(db, nations[i].id);
            if (f > max_fac) max_fac = f;
        }
    }
    return ally_cnt > 0 && my_fac > 0 && my_fac >= max_fac;
}

bool engine_is_major_nation(HoIDB *db, int nation_id) {
    if (!db || nation_id <= 0) return false;
    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) return false;
    return is_major_in_bloc(db, nations, ncount, nation_id);
}

static bool alliance_has_active_major(HoIDB *db,
                                      const DbNation *nations,
                                      int nation_count,
                                      const DbProvince *provs,
                                      int prov_count,
                                      int nation_id) {
    for (int i = 0; i < nation_count; i++) {
        if (nations[i].id == nation_id) continue;
        char rel[16] = {0};
        if (db_get_diplomacy_relation(db, nation_id, nations[i].id, rel, sizeof(rel)) != 0 ||
            strcmp(rel, "ALLIANCE") != 0) {
            continue;
        }
        if (nations[i].is_capitulated) continue;
        if (!nation_controls_any_province(provs, prov_count, nations[i].id)) continue;
        if (is_major_in_bloc(db, nations, nation_count, nations[i].id)) {
            return true;
        }
    }
    return false;
}

static double compute_nation_war_power(HoIDB *db, int nation_id) {
    DbUnit units[1024];
    int ucount = 0;
    if (db_load_units(db, units, 1024, &ucount) != 0) return 0.0;
    double power = 0.0;
    for (int i = 0; i < ucount; i++) {
        if (units[i].nation_id != nation_id) continue;
        double max_hp = units[i].max_hp > 1.0 ? units[i].max_hp : 100.0;
        double max_org = units[i].max_org > 1.0 ? units[i].max_org : 60.0;
        power += (units[i].soft_attack + units[i].soft_defense) * 0.5
               * (units[i].hp / max_hp) * (0.4 + 0.6 * (units[i].org / max_org))
               * (0.35 + 0.65 * units[i].equip_ratio);
    }
    return power;
}

int engine_request_white_peace(HoIDB *db,
                               int actor_id,
                               int target_id,
                               char *out_msg,
                               size_t msg_sz) {
    if (!db || actor_id <= 0 || target_id <= 0 || actor_id == target_id) {
        return -1;
    }
    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) return -1;
    int ai = find_nation_idx(nations, ncount, actor_id);
    int ti = find_nation_idx(nations, ncount, target_id);
    if (ai < 0 || ti < 0) return -1;

    char cur_rel[16] = {0};
    if (db_get_diplomacy_relation(db, actor_id, target_id, cur_rel, sizeof(cur_rel)) != 0 ||
        strcmp(cur_rel, "WAR") != 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, et("Not at war with %s", "Нет войны с %s"), nations[ti].tag);
        return -1;
    }

    int cur_day = 1;
    db_get_game_day(db, &cur_day);
    int war_start = 0;
    double ws_a = 0.0, ws_b = 0.0;
    sqlite3 *conn = db_raw_handle(db);
    db_load_diplomacy_war_entry(conn, actor_id, target_id, &war_start, &ws_a, &ws_b);
    int war_days = (war_start > 0 && cur_day >= war_start) ? (cur_day - war_start) : 0;

    if (war_days < 365) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz,
                     et("White peace requires 365d war (%d/365d)",
                        "Белый мир: нужно 365 дн. войны (%d/365)"),
                     war_days);
        }
        return -1;
    }

    bool target_is_player = (nations[ti].is_player != 0);
    if (!target_is_player) {
        bool low_stab_mor = (nations[ti].stability < 45.0 || nations[ti].morale < 40.0);
        double actor_pow = compute_nation_war_power(db, actor_id);
        double target_pow = compute_nation_war_power(db, target_id);
        bool actor_stronger = (actor_pow >= target_pow * 1.15);
        bool long_war = (war_days >= 540);
        bool accept = false;
        if (actor_stronger && (low_stab_mor || long_war)) {
            accept = true;
        } else if (!actor_stronger) {
            accept = (low_stab_mor && long_war);
        } else {
            accept = true;
        }
        if (!accept) {
            if (out_msg && msg_sz > 0) {
                snprintf(out_msg, msg_sz,
                         et("%s rejected white peace offer",
                            "%s отклоняет предложение белого мира"),
                         nations[ti].tag);
            }
            return -1;
        }
    }

    if (db_begin(db) != 0) return -1;
    if (spend_political_power(db, actor_id, 40.0, out_msg, msg_sz) != 0) {
        db_rollback(db);
        return -1;
    }

    int lo = actor_id < target_id ? actor_id : target_id;
    int hi = actor_id < target_id ? target_id : actor_id;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE diplomacy SET relation_type = 'NEUTRAL', opinion = -10, war_start_day = 0, "
            "war_score_a = 0.0, war_score_b = 0.0 WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, lo);
        sqlite3_bind_int(stmt, 2, hi);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }

    sqlite3_stmt *s_halt = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE units SET target_province_id = NULL, move_progress = 0.0 "
            "WHERE (nation_id = ?1 AND target_province_id IN (SELECT id FROM provinces WHERE controller_id = ?2)) "
            "   OR (nation_id = ?2 AND target_province_id IN (SELECT id FROM provinces WHERE controller_id = ?1));",
            -1, &s_halt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_halt, 1, actor_id);
        sqlite3_bind_int(s_halt, 2, target_id);
        sqlite3_step(s_halt);
        sqlite3_finalize(s_halt);
    }

    int reg = db_province_region_id(nations[ti].capital_province_id);
    add_region_escalation(db, reg, -8.0);
    add_nation_threat(db, actor_id, -4.0);

    char desc[160];
    snprintf(desc, sizeof(desc), "%s signed white peace with %s.", nations[ai].name, nations[ti].name);
    log_event(db, "PEACE", desc);

    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, et("White peace signed with %s", "Подписан белый мир с %s"), nations[ti].tag);
    }
    return 0;
}

static int load_conf_by_id(sqlite3 *conn, int conf_id, DbPeaceConference *out) {
    if (!conn || conf_id <= 0 || !out) return -1;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(conn,
            "SELECT id, victor_id, loser_id, war_score_left, COALESCE(round, 1), active "
            "FROM peace_conferences WHERE id = ?1 AND active = 1;",
            -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, conf_id);
    int rc = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        out->id = sqlite3_column_int(stmt, 0);
        out->victor_id = sqlite3_column_int(stmt, 1);
        out->loser_id = sqlite3_column_int(stmt, 2);
        out->war_score_left = sqlite3_column_double(stmt, 3);
        out->round = sqlite3_column_int(stmt, 4);
        out->active = sqlite3_column_int(stmt, 5);
        rc = 0;
    }
    sqlite3_finalize(stmt);
    return rc;
}

static void clear_loser_wars(sqlite3 *conn, int loser_id) {
    sqlite3_stmt *sc = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE diplomacy SET relation_type = 'NEUTRAL', opinion = 0, war_start_day = 0, "
            "war_score_a = 0.0, war_score_b = 0.0 "
            "WHERE (nation_a_id = ?1 OR nation_b_id = ?1) AND relation_type = 'WAR';",
            -1, &sc, NULL) == SQLITE_OK) {
        sqlite3_bind_int(sc, 1, loser_id);
        sqlite3_step(sc);
        sqlite3_finalize(sc);
    }
}

int engine_peace_annex_province(HoIDB *db,
                                int conf_id,
                                int province_id,
                                char *out_msg,
                                size_t msg_sz) {
    if (!db || conf_id <= 0 || province_id <= 0) return -1;
    sqlite3 *conn = db_raw_handle(db);
    DbPeaceConference conf = {0};
    if (load_conf_by_id(conn, conf_id, &conf) != 0) return -1;
    const double cost = 15.0;
    if (conf.war_score_left < cost) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Not enough war score", "Недостаточно очков войны"));
        return -1;
    }
    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *s_p = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE provinces SET owner_id = ?1, controller_id = ?1 WHERE id = ?2 AND owner_id = ?3;",
            -1, &s_p, NULL) != SQLITE_OK) {
        db_rollback(db);
        return -1;
    }
    sqlite3_bind_int(s_p, 1, conf.victor_id);
    sqlite3_bind_int(s_p, 2, province_id);
    sqlite3_bind_int(s_p, 3, conf.loser_id);
    int rc = sqlite3_step(s_p);
    int changed = sqlite3_changes(conn);
    sqlite3_finalize(s_p);
    if (rc != SQLITE_DONE || changed <= 0) {
        db_rollback(db);
        return -1;
    }
    db_spend_peace_conference_score(conn, conf_id, cost, 0);
    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Province annexed", "Провинция аннексирована"));
    return 0;
}

int engine_peace_puppet(HoIDB *db,
                        int conf_id,
                        char *out_msg,
                        size_t msg_sz) {
    if (!db || conf_id <= 0) return -1;
    sqlite3 *conn = db_raw_handle(db);
    DbPeaceConference conf = {0};
    if (load_conf_by_id(conn, conf_id, &conf) != 0) return -1;
    const double cost = 35.0;
    if (conf.war_score_left < cost) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Not enough war score (35)", "Недостаточно очков войны (35)"));
        return -1;
    }
    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) return -1;
    int vi = find_nation_idx(nations, ncount, conf.victor_id);
    int li = find_nation_idx(nations, ncount, conf.loser_id);
    if (vi < 0 || li < 0) return -1;

    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *s_ret = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE provinces SET controller_id = ?1 WHERE owner_id = ?1;",
            -1, &s_ret, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_ret, 1, conf.loser_id);
        sqlite3_step(s_ret);
        sqlite3_finalize(s_ret);
    }
    db_set_nation_puppet(conn, conf.loser_id, conf.victor_id);
    db_set_nation_ideology(conn, conf.loser_id, nations[vi].ideology);
    db_set_nation_capitulated(conn, conf.loser_id, 0);
    clear_loser_wars(conn, conf.loser_id);

    int lo = conf.victor_id < conf.loser_id ? conf.victor_id : conf.loser_id;
    int hi = conf.victor_id < conf.loser_id ? conf.loser_id : conf.victor_id;
    sqlite3_stmt *s_a = NULL;
    if (sqlite3_prepare_v2(conn,
            "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) "
            "VALUES (?1, ?2, 'ALLIANCE', 80) "
            "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'ALLIANCE', opinion = 80;",
            -1, &s_a, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_a, 1, lo);
        sqlite3_bind_int(s_a, 2, hi);
        sqlite3_step(s_a);
        sqlite3_finalize(s_a);
    }
    sync_alliance_bloc(db, conf.victor_id, conf.loser_id);
    db_spend_peace_conference_score(conn, conf_id, cost, 0);
    db_close_peace_conference(conn, conf_id);

    char desc[160];
    snprintf(desc, sizeof(desc), "%s became a puppet of %s.", nations[li].name, nations[vi].name);
    log_event(db, "PEACE", desc);
    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, et("%s puppeted", "%s стала марионеткой"), nations[li].tag);
    return 0;
}

int engine_peace_change_gov(HoIDB *db,
                            int conf_id,
                            char *out_msg,
                            size_t msg_sz) {
    if (!db || conf_id <= 0) return -1;
    sqlite3 *conn = db_raw_handle(db);
    DbPeaceConference conf = {0};
    if (load_conf_by_id(conn, conf_id, &conf) != 0) return -1;
    const double cost = 20.0;
    if (conf.war_score_left < cost) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Not enough war score (20)", "Недостаточно очков войны (20)"));
        return -1;
    }
    DbNation nations[64];
    int ncount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0) return -1;
    int vi = find_nation_idx(nations, ncount, conf.victor_id);
    int li = find_nation_idx(nations, ncount, conf.loser_id);
    if (vi < 0 || li < 0) return -1;

    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *s_ret = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE provinces SET controller_id = ?1 WHERE owner_id = ?1;",
            -1, &s_ret, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_ret, 1, conf.loser_id);
        sqlite3_step(s_ret);
        sqlite3_finalize(s_ret);
    }
    db_set_nation_ideology(conn, conf.loser_id, nations[vi].ideology);
    db_set_nation_capitulated(conn, conf.loser_id, 0);
    clear_loser_wars(conn, conf.loser_id);
    int lo = conf.victor_id < conf.loser_id ? conf.victor_id : conf.loser_id;
    int hi = conf.victor_id < conf.loser_id ? conf.loser_id : conf.victor_id;
    sqlite3_stmt *s_op = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE diplomacy SET opinion = 50 WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
            -1, &s_op, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_op, 1, lo);
        sqlite3_bind_int(s_op, 2, hi);
        sqlite3_step(s_op);
        sqlite3_finalize(s_op);
    }
    db_spend_peace_conference_score(conn, conf_id, cost, 0);

    char desc[160];
    snprintf(desc, sizeof(desc), "%s changed government of %s.", nations[vi].name, nations[li].name);
    log_event(db, "PEACE", desc);
    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, et("%s government changed", "Правительство %s сменено"), nations[li].tag);
    return 0;
}

int engine_peace_reparations(HoIDB *db,
                             int conf_id,
                             char *out_msg,
                             size_t msg_sz) {
    if (!db || conf_id <= 0) return -1;
    sqlite3 *conn = db_raw_handle(db);
    DbPeaceConference conf = {0};
    if (load_conf_by_id(conn, conf_id, &conf) != 0) return -1;
    const double cost = 20.0;
    if (conf.war_score_left < cost) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Not enough war score (20)", "Недостаточно очков войны (20)"));
        return -1;
    }
    DbNationEconomy econ = {0};
    db_get_nation_economy(db, conf.loser_id, &econ);
    double daily = (double)econ.budget_income * 0.25;
    if (daily < 1.0) daily = 1.0;

    if (db_begin(db) != 0) return -1;
    db_add_war_reparations(conn, conf.loser_id, conf.victor_id, daily, 365);
    db_spend_peace_conference_score(conn, conf_id, cost, 0);
    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Reparations imposed (365d)", "Наложены репарации (365 дн.)"));
    return 0;
}

int engine_peace_next_round(HoIDB *db,
                            int conf_id,
                            char *out_msg,
                            size_t msg_sz) {
    if (!db || conf_id <= 0) return -1;
    sqlite3 *conn = db_raw_handle(db);
    DbPeaceConference conf = {0};
    if (load_conf_by_id(conn, conf_id, &conf) != 0) return -1;
    if (conf.round > 5) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz, "%s",
                     et("AI yielded all remaining provinces", "Боты уступили все оставшиеся территории"));
        }
        return 0;
    }

    DbNation nations[64];
    int ncount = 0;
    DbProvince provs[256];
    int pcount = 0;
    DbNeighbor nbrs[1024];
    int nbcount = 0;
    if (db_load_nations(db, nations, 64, &ncount) != 0 ||
        db_load_provinces(db, provs, 256, &pcount) != 0 ||
        db_load_neighbors(db, nbrs, 1024, &nbcount) != 0) {
        return -1;
    }

    int claimed = 0;
    if (db_begin(db) != 0) return -1;
    for (int ni = 0; ni < ncount; ni++) {
        int aid = nations[ni].id;
        if (aid == conf.victor_id || aid == conf.loser_id || nations[ni].is_player) continue;
        char rel[16] = {0};
        if (db_get_diplomacy_relation(db, conf.victor_id, aid, rel, sizeof(rel)) != 0 ||
            strcmp(rel, "ALLIANCE") != 0) {
            continue;
        }
        if (nations[ni].is_capitulated) continue;

        int best_pid = 0;
        int best_adj = -1;
        double best_dist = 1e18;
        for (int p = 0; p < pcount; p++) {
            if (provs[p].owner_id != conf.loser_id) continue;
            int adj = 0;
            double min_d = 1e18;
            for (int q = 0; q < pcount; q++) {
                if (provs[q].owner_id != aid) continue;
                if (are_neighbors_mem(nbrs, nbcount, provs[p].id, provs[q].id)) {
                    adj = 1;
                }
                double dx = provs[p].center_x - provs[q].center_x;
                double dy = provs[p].center_y - provs[q].center_y;
                double d = dx * dx + dy * dy;
                if (d < min_d) min_d = d;
            }
            if (adj > best_adj || (adj == best_adj && min_d < best_dist)) {
                best_adj = adj;
                best_dist = min_d;
                best_pid = provs[p].id;
            }
        }
        if (best_pid > 0) {
            sqlite3_stmt *s_cl = NULL;
            if (sqlite3_prepare_v2(conn,
                    "UPDATE provinces SET owner_id = ?1, controller_id = ?1 WHERE id = ?2 AND owner_id = ?3;",
                    -1, &s_cl, NULL) == SQLITE_OK) {
                sqlite3_bind_int(s_cl, 1, aid);
                sqlite3_bind_int(s_cl, 2, best_pid);
                sqlite3_bind_int(s_cl, 3, conf.loser_id);
                if (sqlite3_step(s_cl) == SQLITE_DONE && sqlite3_changes(conn) > 0) {
                    claimed++;
                    int pi = find_province_idx(provs, pcount, best_pid);
                    if (pi >= 0) {
                        provs[pi].owner_id = aid;
                        provs[pi].controller_id = aid;
                    }
                }
                sqlite3_finalize(s_cl);
            }
        }
    }

    int next_round = conf.round + 1;
    db_set_peace_conference_round(conn, conf_id, next_round);
    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }

    if (out_msg && msg_sz > 0) {
        if (next_round > 5) {
            snprintf(out_msg, msg_sz, "%s",
                     et("Round 5 done — AI yielded remaining provinces",
                        "5 раундов завершено — боты уступили остаток"));
        } else {
            snprintf(out_msg, msg_sz,
                     et("Round %d/5 (AI claimed %d prov.)",
                        "Раунд %d/5 (ИИ забрал пров.: %d)"),
                     next_round, claimed);
        }
    }
    return 0;
}

int engine_peace_finish(HoIDB *db,
                        int conf_id,
                        char *out_msg,
                        size_t msg_sz) {
    if (!db || conf_id <= 0) return -1;
    sqlite3 *conn = db_raw_handle(db);
    DbPeaceConference conf = {0};
    if (load_conf_by_id(conn, conf_id, &conf) != 0) return -1;
    if (db_begin(db) != 0) return -1;
    sqlite3_stmt *s_anx = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE provinces SET owner_id = ?2, controller_id = ?2 WHERE owner_id = ?1;",
            -1, &s_anx, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s_anx, 1, conf.loser_id);
        sqlite3_bind_int(s_anx, 2, conf.victor_id);
        sqlite3_step(s_anx);
        sqlite3_finalize(s_anx);
    }
    clear_loser_wars(conn, conf.loser_id);
    db_set_nation_capitulated(conn, conf.loser_id, 0);
    db_close_peace_conference(conn, conf_id);
    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Peace conference concluded", "Мирная конференция завершена"));
    return 0;
}

typedef struct {
    const char *code;
    int ai_choice;
    int has_opt_b;
    const char *title_en;
    const char *title_ru;
    const char *body_en;
    const char *body_ru;
    const char *opt_a_en;
    const char *opt_a_ru;
    const char *opt_b_en;
    const char *opt_b_ru;
    const char *tip_a_en;
    const char *tip_a_ru;
    const char *tip_b_en;
    const char *tip_b_ru;
} HistEventDef;

static const HistEventDef g_hist_events[] = {
    {"ALB_OCCUPY", 0, 0,
     "Occupation of Albania", "Оккупация Албании",
     "Italian forces demand the Albanian throne to secure the Adriatic.",
     "Итальянские войска требуют албанский престол для контроля над Адриатикой.",
     "Claim the Albanian Throne", "Занять албанский престол",
     "", "",
     "Sends an ultimatum to Albania.", "Отправляет ультиматум Албании.",
     "", ""},
    {"ALB_THREAT", 0, 1,
     "Italian Threat", "Итальянская угроза",
     "Rome demands that Albania submit to Italian rule immediately.",
     "Рим требует немедленного подчинения Албании итальянской короне.",
     "Submit to our neighbor", "Примкнуть к соседу",
     "Not a chance, macaroni!", "Не дождёшься, макаронник",
     "Full annexation by Italy (game over for ALB).", "Полная оккупация Албании Италией (конец игры для ALB).",
     "Immediate war with Italy.", "Немедленное начало войны с Италией."},
    {"MRP_GER", 0, 1,
     "Molotov-Ribbentrop Pact", "Пакт Молотова — Риббентропа",
     "Berlin may propose a secret partition of Eastern Europe with Moscow.",
     "Берлин может предложить Москве секретный раздел Восточной Европы.",
     "Sign the Pact", "Заключить пакт",
     "Take everything ourselves", "Забрать все территории себе",
     "After Poland capitulates, Galicia transfers to USSR if USSR agrees.", "После капитуляции Польши Галиция отойдёт СССР при его согласии.",
     "Germany keeps all of Poland; USSR is not notified.", "Все территории Польши остаются за Рейхом; СССР не узнает."},
    {"MRP_SOV", 0, 1,
     "Molotov-Ribbentrop Pact", "Пакт Молотова — Риббентропа",
     "Germany offers a secret protocol granting eastern Poland to the USSR.",
     "Германия предлагает секретный протокол о передаче востока Польши СССР.",
     "Agree to partition", "Согласиться на раздел",
     "Reject colonialism", "Отвергнуть колониализм",
     "Galicia transfers to USSR after Poland capitulates.", "После капитуляции Польши Галиция перейдёт к СССР.",
     "Germany imposes an embargo on USSR and keeps Poland.", "Германия объявляет эмбарго СССР и оставляет Польшу себе."},
    {"FIN_WINTER", 1, 1,
     "Old Friend", "Старый друг",
     "The Soviet Union demands territory near Leningrad to secure its border.",
     "СССР требует освободить территории близ Ленинграда для защиты границы.",
     "Cede Karelia", "Уступить территории",
     "Avenge 1720!", "Отомстить за 1720",
     "Karelia transfers to USSR; morale -10%.", "Карелия переходит к СССР; боевой дух -10%.",
     "Immediate war with the Soviet Union.", "Мгновенное начало войны с СССР."},
    {"FIN_PEACE", 0, 1,
     "Finland Begs for Mercy", "Финны просят пощады",
     "After rapid Soviet advances, Helsinki offers to cede Karelia for peace.",
     "После быстрого продвижения СССР Финляндия предлагает Карелию за мир.",
     "Show mercy", "Сжалиться",
     "We want all of Finland!", "Нам нужна вся Финляндия",
     "White peace; USSR takes Karelia.", "Белый мир; СССР получает Карелию, Финляндия независима.",
     "Continue the war until capitulation.", "Продолжить войну до капитуляции Финляндии."},
    {"BAL_ULT", 0, 1,
     "Soviet Ultimatum", "Советский ультиматум",
     "Moscow demands the immediate annexation of the Baltic States.",
     "Москва требует немедленного присоединения Прибалтики к СССР.",
     "Yes, better with them", "Да, с ними нам будет лучше",
     "Paint the streets red", "Покрыть улицы кровью",
     "Instant annexation by USSR (game over for BAL).", "Мгновенная аннексия СССР без войны (конец игры для BAL).",
     "Immediate war with the Soviet Union.", "Мгновенное объявление войны СССР."},
    {"ROM_BESS", 0, 1,
     "Bessarabian Ultimatum", "Ультиматум о Бессарабии",
     "The Soviet Union demands the immediate cession of Bessarabia (Moldavia).",
     "СССР требует немедленной передачи Бессарабии (Молдавии).",
     "We must yield", "Придётся уступить",
     "War!", "Война",
     "Moldavia transfers to USSR without war.", "Молдавия переходит к СССР без войны.",
     "Immediate war with the Soviet Union.", "Мгновенное объявление войны СССР."},
    {"ITA_BYZ", 0, 0,
     "Revive Byzantium", "Возродить Византию",
     "Rome prepares an ultimatum against Athens to dominate the Balkans.",
     "Рим готовит ультиматум Афинам для господства на Балканах.",
     "Subjugate Athens", "Подчинить Афины",
     "", "",
     "Sends an ultimatum to Greece.", "Отправляет ультиматум Греции.",
     "", ""},
    {"GRE_THREAT", 1, 1,
     "Italian Threat", "Итальянская угроза",
     "Italy demands Greek capitulation to the Duce.",
     "Италия требует безоговорочного подчинения Греции дуче.",
     "Submit to the Duce", "Подчиниться дуче",
     "Our capital is Athens!", "Наша столица — Афины",
     "Full annexation by Italy (game over for GRE).", "Полная оккупация Греции Италией (конец игры для GRE).",
     "Immediate war with Italy.", "Немедленное начало войны с Италией."},
    {"GER_BALKAN", 0, 0,
     "Balkan Knot", "Балканский узел",
     "Germany moves to secure the Balkan flank against Allied influence.",
     "Германия готовится зачистить балканский фланг.",
     "Secure the flank", "Зачистить фланг",
     "", "",
     "Sends an Axis ultimatum to Yugoslavia.", "Отправляет ультиматум Югославии.",
     "", ""},
    {"YUG_PRESS", 1, 1,
     "Axis Pressure", "Давление Оси",
     "Berlin demands Yugoslavia align with the Axis immediately.",
     "Берлин требует немедленного присоединения Югославии к Оси.",
     "Sign the Pact", "Подписаться под Пактом",
     "Better war than the pact!", "Лучше война, чем пакт",
     "Yugoslavia joins the Axis alliance.", "Югославия вступает в альянс Оси без войны.",
     "Germany declares war on Yugoslavia and Greece.", "Германия объявляет войну Югославии и Греции."},
    {"GER_BARB", 0, 1,
     "Operation Barbarossa", "План Барбаросса",
     "All preparations are complete for the invasion of the Soviet Union.",
     "Все приготовления к вторжению в Советский Союз завершены.",
     "Forward at dawn!", "На рассвете — вперёд!",
     "Postpone offensive", "Отложить наступление",
     "Declares war on USSR; Germany morale +10%.", "Объявляет войну СССР; боевой дух Германии +10%.",
     "No war; Germany morale -5%.", "Война не начинается; боевой дух Германии -5%."},
    {"SOV_BARB", 0, 0,
     "Treacherous Invasion", "Вероломное нападение",
     "German armies have crossed the Soviet border without warning.",
     "Немецкие армии вероломно пересекли границу СССР.",
     "Everything for the front!", "Всё для фронта, всё для победы!",
     "", "",
     "USSR morale +10%, stability +5%.", "Боевой дух СССР +10%, стабильность +5%.",
     "", ""}
};

static const HistEventDef *find_hist_event_def(const char *code) {
    if (!code) return NULL;
    size_t n = sizeof(g_hist_events) / sizeof(g_hist_events[0]);
    for (size_t i = 0; i < n; i++) {
        if (strcmp(g_hist_events[i].code, code) == 0) {
            return &g_hist_events[i];
        }
    }
    return NULL;
}

static void transfer_province_full(sqlite3 *conn, int prov_id, int new_owner_id) {
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE provinces SET owner_id = ?1, controller_id = ?1 WHERE id = ?2;",
            -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s, 1, new_owner_id);
        sqlite3_bind_int(s, 2, prov_id);
        sqlite3_step(s);
        sqlite3_finalize(s);
    }
}

static void annex_nation_full(sqlite3 *conn, int loser_id, int victor_id) {
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(conn, "DELETE FROM units WHERE nation_id = ?1;", -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s, 1, loser_id); sqlite3_step(s); sqlite3_finalize(s);
    }
    if (sqlite3_prepare_v2(conn, "DELETE FROM production_lines WHERE nation_id = ?1;", -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s, 1, loser_id); sqlite3_step(s); sqlite3_finalize(s);
    }
    if (sqlite3_prepare_v2(conn, "DELETE FROM training_queue WHERE nation_id = ?1;", -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s, 1, loser_id); sqlite3_step(s); sqlite3_finalize(s);
    }
    if (sqlite3_prepare_v2(conn, "DELETE FROM construction_queue WHERE nation_id = ?1;", -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s, 1, loser_id); sqlite3_step(s); sqlite3_finalize(s);
    }
    if (sqlite3_prepare_v2(conn, "DELETE FROM trade_contracts WHERE buyer_id = ?1 OR seller_id = ?1;", -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s, 1, loser_id); sqlite3_step(s); sqlite3_finalize(s);
    }
    if (sqlite3_prepare_v2(conn,
            "UPDATE provinces SET owner_id = ?2, controller_id = ?2 WHERE owner_id = ?1 OR controller_id = ?1;",
            -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s, 1, loser_id);
        sqlite3_bind_int(s, 2, victor_id);
        sqlite3_step(s);
        sqlite3_finalize(s);
    }
    db_set_nation_capitulated(conn, loser_id, 0);
}

static void adjust_morale_stab(sqlite3 *conn, int nation_id, double dm, double ds) {
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE nations SET morale = MAX(0.0, MIN(100.0, morale + ?1)), "
            "stability = MAX(0.0, MIN(100.0, stability + ?2)) WHERE id = ?3;",
            -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_double(s, 1, dm);
        sqlite3_bind_double(s, 2, ds);
        sqlite3_bind_int(s, 3, nation_id);
        sqlite3_step(s);
        sqlite3_finalize(s);
    }
}

static void queue_or_run_event(HoIDB *db,
                               const DbNation *nations,
                               int nation_count,
                               int nation_id,
                               const char *code);

static void apply_hist_event_choice(HoIDB *db,
                                    int nation_id,
                                    const char *code,
                                    int choice) {
    sqlite3 *conn = db_raw_handle(db);
    DbNation nations[64];
    int ncount = 0;
    db_load_nations(db, nations, 64, &ncount);

    int ger_i = find_nation_idx_by_tag(nations, ncount, "GER");
    int sov_i = find_nation_idx_by_tag(nations, ncount, "SOV");
    int ita_i = find_nation_idx_by_tag(nations, ncount, "ITA");
    int alb_i = find_nation_idx_by_tag(nations, ncount, "ALB");
    int fin_i = find_nation_idx_by_tag(nations, ncount, "FIN");
    int bal_i = find_nation_idx_by_tag(nations, ncount, "BAL");
    int rom_i = find_nation_idx_by_tag(nations, ncount, "ROM");
    int gre_i = find_nation_idx_by_tag(nations, ncount, "GRE");
    int yug_i = find_nation_idx_by_tag(nations, ncount, "YUG");

    int ger_id = ger_i >= 0 ? nations[ger_i].id : 0;
    int sov_id = sov_i >= 0 ? nations[sov_i].id : 0;
    int ita_id = ita_i >= 0 ? nations[ita_i].id : 0;
    int alb_id = alb_i >= 0 ? nations[alb_i].id : 0;
    int fin_id = fin_i >= 0 ? nations[fin_i].id : 0;
    int bal_id = bal_i >= 0 ? nations[bal_i].id : 0;
    int rom_id = rom_i >= 0 ? nations[rom_i].id : 0;
    int gre_id = gre_i >= 0 ? nations[gre_i].id : 0;
    int yug_id = yug_i >= 0 ? nations[yug_i].id : 0;

    if (strcmp(code, "ALB_OCCUPY") == 0) {
        if (alb_id > 0) queue_or_run_event(db, nations, ncount, alb_id, "ALB_THREAT");
    } else if (strcmp(code, "ALB_THREAT") == 0) {
        if (choice == 0 && ita_id > 0 && alb_id > 0) {
            annex_nation_full(conn, alb_id, ita_id);
            log_event(db, "CAPITULATION", "Albania submitted to Italy and was annexed.");
        } else if (ita_id > 0 && alb_id > 0) {
            force_war_relation(conn, ita_id, alb_id);
            call_allies_to_war(db, ita_id, alb_id);
            log_event(db, "WAR", "Albania defied Italy! War erupts in the Adriatic.");
        }
    } else if (strcmp(code, "MRP_GER") == 0) {
        if (choice == 0) {
            db_set_nation_decision(conn, ger_id, "MRP_GER_YES", 1);
            log_event(db, "INFO", "Germany proposed the Molotov-Ribbentrop Pact.");
        } else {
            log_event(db, "INFO", "Germany chose to keep all Polish territory.");
        }
    } else if (strcmp(code, "MRP_SOV") == 0) {
        if (choice == 0) {
            db_set_nation_decision(conn, sov_id, "MRP_SOV_YES", 1);
            log_event(db, "INFO", "Molotov-Ribbentrop Pact signed! Germany notified.");
        } else if (ger_id > 0 && sov_id > 0) {
            db_set_embargo(conn, ger_id, sov_id, 1);
            log_event(db, "EMBARGO", "USSR rejected the pact; Germany imposes an embargo.");
        }
    } else if (strcmp(code, "FIN_WINTER") == 0) {
        if (choice == 0 && sov_id > 0 && fin_id > 0) {
            transfer_province_full(conn, 28, sov_id);
            adjust_morale_stab(conn, fin_id, -10.0, 0.0);
            log_event(db, "INFO", "Finland ceded Southern Finland (Karelia) to the Soviet Union.");
        } else if (sov_id > 0 && fin_id > 0) {
            force_war_relation(conn, sov_id, fin_id);
            call_allies_to_war(db, sov_id, fin_id);
            log_event(db, "WAR", "Winter War begins: USSR vs Finland!");
        }
    } else if (strcmp(code, "FIN_PEACE") == 0) {
        if (choice == 0 && sov_id > 0 && fin_id > 0) {
            int lo = sov_id < fin_id ? sov_id : fin_id;
            int hi = sov_id < fin_id ? fin_id : sov_id;
            sqlite3_stmt *s = NULL;
            if (sqlite3_prepare_v2(conn,
                    "UPDATE diplomacy SET relation_type = 'NEUTRAL', opinion = -10, war_start_day = 0, "
                    "war_score_a = 0.0, war_score_b = 0.0 WHERE nation_a_id = ?1 AND nation_b_id = ?2;",
                    -1, &s, NULL) == SQLITE_OK) {
                sqlite3_bind_int(s, 1, lo);
                sqlite3_bind_int(s, 2, hi);
                sqlite3_step(s);
                sqlite3_finalize(s);
            }
            if (sqlite3_prepare_v2(conn,
                    "UPDATE units SET target_province_id = NULL, move_progress = 0.0 "
                    "WHERE (nation_id = ?1 AND target_province_id IN (SELECT id FROM provinces WHERE owner_id = ?2)) "
                    "   OR (nation_id = ?2 AND target_province_id IN (SELECT id FROM provinces WHERE owner_id = ?1));",
                    -1, &s, NULL) == SQLITE_OK) {
                sqlite3_bind_int(s, 1, sov_id);
                sqlite3_bind_int(s, 2, fin_id);
                sqlite3_step(s);
                sqlite3_finalize(s);
            }
            if (sqlite3_prepare_v2(conn,
                    "UPDATE provinces SET controller_id = ?1 WHERE owner_id = ?1;",
                    -1, &s, NULL) == SQLITE_OK) {
                sqlite3_bind_int(s, 1, fin_id);
                sqlite3_step(s);
                sqlite3_finalize(s);
            }
            transfer_province_full(conn, 28, sov_id);
            db_set_nation_capitulated(conn, fin_id, 0);
            log_event(db, "PEACE", "Moscow Peace: Finland ceded Southern Finland (Karelia) and kept independence.");
        } else {
            log_event(db, "WAR", "USSR rejected Finnish peace offer; the war continues.");
        }
    } else if (strcmp(code, "BAL_ULT") == 0) {
        if (choice == 0 && sov_id > 0 && bal_id > 0) {
            annex_nation_full(conn, bal_id, sov_id);
            log_event(db, "CAPITULATION", "Baltic States joined the Soviet Union.");
        } else if (sov_id > 0 && bal_id > 0) {
            force_war_relation(conn, sov_id, bal_id);
            call_allies_to_war(db, sov_id, bal_id);
            log_event(db, "WAR", "Baltic States refused Soviet ultimatum! War begins.");
        }
    } else if (strcmp(code, "ROM_BESS") == 0) {
        if (choice == 0 && sov_id > 0 && rom_id > 0) {
            transfer_province_full(conn, 62, sov_id);
            log_event(db, "INFO", "Romania ceded Bessarabia (Moldavia) to the USSR.");
        } else if (sov_id > 0 && rom_id > 0) {
            force_war_relation(conn, sov_id, rom_id);
            call_allies_to_war(db, sov_id, rom_id);
            log_event(db, "WAR", "Romania rejected Soviet ultimatum! War begins.");
        }
    } else if (strcmp(code, "ITA_BYZ") == 0) {
        if (gre_id > 0) queue_or_run_event(db, nations, ncount, gre_id, "GRE_THREAT");
    } else if (strcmp(code, "GRE_THREAT") == 0) {
        if (choice == 0 && ita_id > 0 && gre_id > 0) {
            annex_nation_full(conn, gre_id, ita_id);
            log_event(db, "CAPITULATION", "Greece submitted to Italy.");
        } else if (ita_id > 0 && gre_id > 0) {
            force_war_relation(conn, ita_id, gre_id);
            call_allies_to_war(db, ita_id, gre_id);
            log_event(db, "WAR", "Greco-Italian War begins!");
        }
    } else if (strcmp(code, "GER_BALKAN") == 0) {
        if (yug_id > 0) queue_or_run_event(db, nations, ncount, yug_id, "YUG_PRESS");
    } else if (strcmp(code, "YUG_PRESS") == 0) {
        if (choice == 0 && ger_id > 0 && yug_id > 0) {
            int lo = ger_id < yug_id ? ger_id : yug_id;
            int hi = ger_id < yug_id ? yug_id : ger_id;
            sqlite3_stmt *s = NULL;
            if (sqlite3_prepare_v2(conn,
                    "INSERT INTO diplomacy (nation_a_id, nation_b_id, relation_type, opinion) "
                    "VALUES (?1, ?2, 'ALLIANCE', 75) "
                    "ON CONFLICT(nation_a_id, nation_b_id) DO UPDATE SET relation_type = 'ALLIANCE', opinion = 75;",
                    -1, &s, NULL) == SQLITE_OK) {
                sqlite3_bind_int(s, 1, lo);
                sqlite3_bind_int(s, 2, hi);
                sqlite3_step(s);
                sqlite3_finalize(s);
            }
            sync_alliance_bloc(db, ger_id, yug_id);
            log_event(db, "ALLIANCE", "Yugoslavia signed the Tripartite Pact and joined the Axis.");
        } else if (ger_id > 0 && yug_id > 0) {
            force_war_relation(conn, ger_id, yug_id);
            call_allies_to_war(db, ger_id, yug_id);
            if (gre_id > 0) {
                force_war_relation(conn, ger_id, gre_id);
                call_allies_to_war(db, ger_id, gre_id);
            }
            log_event(db, "WAR", "Balkan Campaign: Germany invades Yugoslavia and Greece!");
        }
    } else if (strcmp(code, "GER_BARB") == 0) {
        if (choice == 0 && ger_id > 0 && sov_id > 0) {
            force_war_relation(conn, ger_id, sov_id);
            call_allies_to_war(db, ger_id, sov_id);
            adjust_morale_stab(conn, ger_id, 10.0, 0.0);
            db_set_nation_decision_days(conn, ger_id, "BARB_BLITZ", 1, 60);
            db_set_nation_decision_days(conn, ger_id, "BARB_STALL_DAYS", 1, 0);
            log_event(db, "WAR", "22.06.41: Operation Barbarossa begins!");
            queue_or_run_event(db, nations, ncount, sov_id, "SOV_BARB");
        } else if (ger_id > 0) {
            adjust_morale_stab(conn, ger_id, -5.0, 0.0);
            log_event(db, "INFO", "Germany postponed Operation Barbarossa.");
        }
    } else if (strcmp(code, "SOV_BARB") == 0) {
        adjust_morale_stab(conn, nation_id, 20.0, 10.0);
        db_set_nation_decision_days(conn, nation_id, "AGIT_MOTHERLAND", 1, 180);
        log_event(db, "MORALE", "USSR rallies for the Great Patriotic War (+20 morale, +10 stability).");
    }
}

static void queue_or_run_event(HoIDB *db,
                               const DbNation *nations,
                               int nation_count,
                               int nation_id,
                               const char *code) {
    const HistEventDef *def = find_hist_event_def(code);
    if (!def || nation_id <= 0) return;
    sqlite3 *conn = db_raw_handle(db);
    char fired_key[48];
    snprintf(fired_key, sizeof(fired_key), "EVD_%s", code);
    if (db_get_nation_decision_active(conn, nation_id, fired_key) == 1) {
        return;
    }
    db_set_nation_decision_days(conn, nation_id, fired_key, 1, 0);

    int ni = find_nation_idx(nations, nation_count, nation_id);
    if (ni >= 0 && nations[ni].is_player) {
        char pend_key[48];
        snprintf(pend_key, sizeof(pend_key), "EVT_%s", code);
        db_set_nation_decision_days(conn, nation_id, pend_key, 1, 7);
    } else {
        apply_hist_event_choice(db, nation_id, code, def->ai_choice);
    }
}

static int step_navy_daily(HoIDB *db,
                            const DbNation *nations,
                            int nation_count,
                            int new_day);

static void step_air_daily(HoIDB *db,
                           const DbNation *nations,
                           int nation_count,
                           int new_day);
static bool is_strait_blocked_for_nation(HoIDB *db, int nation_id, int from_prov, int to_prov);
static void adjust_morale_stab(sqlite3 *conn, int nation_id, double dm, double ds);
static void step_historical_events(HoIDB *db,
                                   int new_day,
                                   const DbNation *nations,
                                   int nation_count,
                                   const DbProvince *provs,
                                   int prov_count) {
    sqlite3 *conn = db_raw_handle(db);
    size_t ev_n = sizeof(g_hist_events) / sizeof(g_hist_events[0]);

    for (int ni = 0; ni < nation_count; ni++) {
        if (!nations[ni].is_player) continue;
        for (size_t e = 0; e < ev_n; e++) {
            char pend_key[48];
            snprintf(pend_key, sizeof(pend_key), "EVT_%s", g_hist_events[e].code);
            if (db_get_nation_decision_active(conn, nations[ni].id, pend_key) == 1) {
                int dl = db_get_nation_decision_days_left(conn, nations[ni].id, pend_key);
                if (dl <= 1) {
                    db_set_nation_decision_days(conn, nations[ni].id, pend_key, 0, 0);
                    apply_hist_event_choice(db, nations[ni].id, g_hist_events[e].code, g_hist_events[e].ai_choice);
                } else {
                    db_set_nation_decision_days(conn, nations[ni].id, pend_key, 1, dl - 1);
                }
            }
        }
    }

    int ger_i = find_nation_idx_by_tag(nations, nation_count, "GER");
    int sov_i = find_nation_idx_by_tag(nations, nation_count, "SOV");
    int ita_i = find_nation_idx_by_tag(nations, nation_count, "ITA");
    int alb_i = find_nation_idx_by_tag(nations, nation_count, "ALB");
    int pol_i = find_nation_idx_by_tag(nations, nation_count, "POL");
    int fin_i = find_nation_idx_by_tag(nations, nation_count, "FIN");
    int den_i = find_nation_idx_by_tag(nations, nation_count, "DEN");
    int nor_i = find_nation_idx_by_tag(nations, nation_count, "NOR");
    int bal_i = find_nation_idx_by_tag(nations, nation_count, "BAL");
    int rom_i = find_nation_idx_by_tag(nations, nation_count, "ROM");
    int gre_i = find_nation_idx_by_tag(nations, nation_count, "GRE");
    int yug_i = find_nation_idx_by_tag(nations, nation_count, "YUG");

    int ger_id = ger_i >= 0 ? nations[ger_i].id : 0;
    int sov_id = sov_i >= 0 ? nations[sov_i].id : 0;
    int ita_id = ita_i >= 0 ? nations[ita_i].id : 0;
    int alb_id = alb_i >= 0 ? nations[alb_i].id : 0;
    int pol_id = pol_i >= 0 ? nations[pol_i].id : 0;
    int fin_id = fin_i >= 0 ? nations[fin_i].id : 0;
    int den_id = den_i >= 0 ? nations[den_i].id : 0;
    int nor_id = nor_i >= 0 ? nations[nor_i].id : 0;
    int bal_id = bal_i >= 0 ? nations[bal_i].id : 0;
    int rom_id = rom_i >= 0 ? nations[rom_i].id : 0;
    int gre_id = gre_i >= 0 ? nations[gre_i].id : 0;
    int yug_id = yug_i >= 0 ? nations[yug_i].id : 0;

    if (new_day == 97 && ita_id > 0 && alb_id > 0 &&
        nation_controls_any_province(provs, prov_count, ita_id) &&
        nation_controls_any_province(provs, prov_count, alb_id)) {
        queue_or_run_event(db, nations, nation_count, ita_id, "ALB_OCCUPY");
    }
    if (new_day == 213 && ger_id > 0 && sov_id > 0 && pol_id > 0 &&
        nation_controls_any_province(provs, prov_count, ger_id) &&
        nation_controls_any_province(provs, prov_count, sov_id)) {
        queue_or_run_event(db, nations, nation_count, ger_id, "MRP_GER");
    }
    if (new_day == 219 && ger_id > 0 && sov_id > 0 &&
        db_get_nation_decision_active(conn, ger_id, "MRP_GER_YES") == 1 &&
        nation_controls_any_province(provs, prov_count, sov_id)) {
        queue_or_run_event(db, nations, nation_count, sov_id, "MRP_SOV");
    }
    if (ger_id > 0 && sov_id > 0 && pol_id > 0 &&
        db_get_nation_decision_active(conn, ger_id, "MRP_GER_YES") == 1 &&
        db_get_nation_decision_active(conn, sov_id, "MRP_SOV_YES") == 1 &&
        db_get_nation_decision_active(conn, sov_id, "MRP_DONE") != 1 &&
        !nation_controls_any_province(provs, prov_count, pol_id)) {
        transfer_province_full(conn, 81, sov_id);
        db_set_nation_decision_days(conn, sov_id, "MRP_DONE", 1, 0);
        log_event(db, "INFO", "Molotov-Ribbentrop Pact fulfilled: Galicia transferred to USSR.");
    }
    if (new_day == 364 && sov_id > 0 && fin_id > 0 &&
        nation_controls_any_province(provs, prov_count, sov_id) &&
        nation_controls_any_province(provs, prov_count, fin_id)) {
        queue_or_run_event(db, nations, nation_count, fin_id, "FIN_WINTER");
    }
    if (sov_id > 0 && fin_id > 0 &&
        db_get_nation_decision_active(conn, sov_id, "EVD_FIN_PEACE") != 1) {
        char frel[16] = {0};
        if (db_get_diplomacy_relation(db, sov_id, fin_id, frel, sizeof(frel)) == 0 &&
            strcmp(frel, "WAR") == 0) {
            int wstart = 0;
            db_load_diplomacy_war_entry(conn, sov_id, fin_id, &wstart, NULL, NULL);
            if (wstart > 0 && (new_day - wstart) <= 30) {
                int cap_cnt = 0;
                for (int p = 0; p < prov_count; p++) {
                    if (provs[p].owner_id == fin_id && provs[p].controller_id == sov_id) {
                        cap_cnt++;
                    }
                }
                if (cap_cnt >= 2) {
                    queue_or_run_event(db, nations, nation_count, sov_id, "FIN_PEACE");
                }
            }
        }
    }
    if (new_day == 465 && ger_id > 0 && nation_controls_any_province(provs, prov_count, ger_id)) {
        if (den_id > 0 && nation_controls_any_province(provs, prov_count, den_id)) {
            force_war_relation(conn, ger_id, den_id);
            call_allies_to_war(db, ger_id, den_id);
        }
        if (nor_id > 0 && nation_controls_any_province(provs, prov_count, nor_id)) {
            force_war_relation(conn, ger_id, nor_id);
            call_allies_to_war(db, ger_id, nor_id);
        }
        log_event(db, "WAR", "09.04.40: Operation Weserubung — Germany invades Denmark and Norway!");
    }
    if (new_day == 532 && sov_id > 0 && bal_id > 0 &&
        nation_controls_any_province(provs, prov_count, sov_id) &&
        nation_controls_any_province(provs, prov_count, bal_id)) {
        queue_or_run_event(db, nations, nation_count, bal_id, "BAL_ULT");
    }
    if (new_day == 543 && sov_id > 0 && rom_id > 0 &&
        nation_controls_any_province(provs, prov_count, sov_id) &&
        nation_controls_any_province(provs, prov_count, rom_id)) {
        queue_or_run_event(db, nations, nation_count, rom_id, "ROM_BESS");
    }
    if (new_day == 664 && ita_id > 0 && gre_id > 0 &&
        nation_controls_any_province(provs, prov_count, ita_id) &&
        nation_controls_any_province(provs, prov_count, gre_id)) {
        queue_or_run_event(db, nations, nation_count, ita_id, "ITA_BYZ");
    }
    if (new_day == 827 && ger_id > 0 && yug_id > 0 &&
        nation_controls_any_province(provs, prov_count, ger_id) &&
        nation_controls_any_province(provs, prov_count, yug_id)) {
        queue_or_run_event(db, nations, nation_count, ger_id, "GER_BALKAN");
    }
    if (new_day == 904 && ger_id > 0 && sov_id > 0 &&
        nation_controls_any_province(provs, prov_count, ger_id) &&
        nation_controls_any_province(provs, prov_count, sov_id)) {
        char brel[16] = {0};
        if (db_get_diplomacy_relation(db, ger_id, sov_id, brel, sizeof(brel)) == 0 &&
            strcmp(brel, "WAR") != 0) {
            queue_or_run_event(db, nations, nation_count, ger_id, "GER_BARB");
        }
    }
}

int engine_load_pending_event(HoIDB *db, int nation_id, EnginePendingEvent *out_ev) {
    if (!db || nation_id <= 0 || !out_ev) return -1;
    sqlite3 *conn = db_raw_handle(db);
    size_t ev_n = sizeof(g_hist_events) / sizeof(g_hist_events[0]);
    for (size_t e = 0; e < ev_n; e++) {
        char pend_key[48];
        snprintf(pend_key, sizeof(pend_key), "EVT_%s", g_hist_events[e].code);
        if (db_get_nation_decision_active(conn, nation_id, pend_key) == 1) {
            const HistEventDef *d = &g_hist_events[e];
            memset(out_ev, 0, sizeof(*out_ev));
            snprintf(out_ev->code, sizeof(out_ev->code), "%s", d->code);
            out_ev->nation_id = nation_id;
            out_ev->days_left = db_get_nation_decision_days_left(conn, nation_id, pend_key);
            out_ev->ai_choice = d->ai_choice;
            out_ev->has_opt_b = d->has_opt_b;
            snprintf(out_ev->title, sizeof(out_ev->title), "%s", et(d->title_en, d->title_ru));
            snprintf(out_ev->body, sizeof(out_ev->body), "%s", et(d->body_en, d->body_ru));
            snprintf(out_ev->opt_a, sizeof(out_ev->opt_a), "%s", et(d->opt_a_en, d->opt_a_ru));
            snprintf(out_ev->opt_b, sizeof(out_ev->opt_b), "%s", et(d->opt_b_en, d->opt_b_ru));
            snprintf(out_ev->tip_a, sizeof(out_ev->tip_a), "%s", et(d->tip_a_en, d->tip_a_ru));
            snprintf(out_ev->tip_b, sizeof(out_ev->tip_b), "%s", et(d->tip_b_en, d->tip_b_ru));
            return 1;
        }
    }
    return 0;
}

int engine_resolve_event(HoIDB *db, int nation_id, const char *event_code, int choice, char *out_msg, size_t msg_sz) {
    if (!db || nation_id <= 0 || !event_code) return -1;
    sqlite3 *conn = db_raw_handle(db);
    char pend_key[48];
    snprintf(pend_key, sizeof(pend_key), "EVT_%s", event_code);
    if (db_get_nation_decision_active(conn, nation_id, pend_key) != 1) {
        return -1;
    }
    if (db_begin(db) != 0) return -1;
    db_set_nation_decision_days(conn, nation_id, pend_key, 0, 0);
    apply_hist_event_choice(db, nation_id, event_code, choice ? 1 : 0);
    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, "%s", et("Decision taken", "Решение принято"));
    }
    return 0;
}

static const char *const g_sea_zones[4] = {"CHANNEL", "NORTH_SEA", "BALTIC", "MED"};

static bool is_valid_sea_zone(const char *z) {
    if (!z) return false;
    return strcmp(z, "CHANNEL") == 0 ||
           strcmp(z, "NORTH_SEA") == 0 ||
           strcmp(z, "BALTIC") == 0 ||
           strcmp(z, "MED") == 0;
}

static double dd_ctrl_mult(int lvl) {
    if (lvl >= 1) return 1.05;
    return 1.00;
}

static double dd_spd_mult(int lvl) {
    if (lvl >= 3) return 1.10;
    if (lvl >= 2) return 1.05;
    return 1.00;
}

static double dd_dmg_mult(int lvl) {
    if (lvl >= 3) return 1.05;
    return 1.00;
}

static double bb_dmg_mult(int lvl) {
    if (lvl >= 1) return 1.05;
    return 1.00;
}

static double bb_arm_mult(int lvl) {
    if (lvl >= 2) return 1.05;
    return 1.00;
}

static double bb_spd_mult(int lvl) {
    if (lvl >= 3) return 1.05;
    return 1.00;
}

double engine_naval_superiority(HoIDB *db, int nation_id, const char *sea_zone) {
    if (!db || nation_id <= 0 || !is_valid_sea_zone(sea_zone)) return 1.0;
    sqlite3 *conn = db_raw_handle(db);
    DbFleet fleets[128];
    int fcnt = 0;
    if (db_load_active_fleets(conn, 0, fleets, 128, &fcnt) != 0) return 1.0;

    double my_ctrl = 0.0;
    double enemy_ctrl = 0.0;
    for (int i = 0; i < fcnt; i++) {
        if (strcmp(fleets[i].sea_zone, sea_zone) != 0) continue;
        int fid = fleets[i].nation_id;
        int dd_lvl = db_get_nation_tech_level(conn, fid, "NAV_DD");
        if (dd_lvl < 0) dd_lvl = 0;
        double ctrl = (double)fleets[i].destroyers * 5.0 * dd_ctrl_mult(dd_lvl)
                    + (double)fleets[i].battleships * 1.0;
        if (ctrl <= 0.0) continue;
        if (fid == nation_id) {
            my_ctrl += ctrl;
            continue;
        }
        char rel[16] = {0};
        if (db_get_diplomacy_relation(db, nation_id, fid, rel, sizeof(rel)) == 0) {
            if (strcmp(rel, "ALLIANCE") == 0) my_ctrl += ctrl;
            else if (strcmp(rel, "WAR") == 0) enemy_ctrl += ctrl;
        }
    }
    if (enemy_ctrl <= 0.0) return 1.0;
    if (my_ctrl <= 0.0) return 0.0;
    return my_ctrl / (my_ctrl + enemy_ctrl);
}

static bool is_strait_blocked_for_nation(HoIDB *db, int nation_id, int from_prov, int to_prov) {
    int a = from_prov < to_prov ? from_prov : to_prov;
    int b = from_prov < to_prov ? to_prov : from_prov;
    const char *zone = NULL;
    if ((a == 2 && b == 8) || (a == 2 && b == 3)) zone = "CHANNEL";
    else if (a == 64 && b == 132) zone = "MED";
    if (!zone) return false;
    double sup = engine_naval_superiority(db, nation_id, zone);
    return sup <= 0.40;
}

int engine_queue_ship(HoIDB *db, int nation_id, const char *ship_type, const char *sea_zone, int dockyards, char *out_msg, size_t msg_sz) {
    if (!db || nation_id <= 0 || !ship_type || !is_valid_sea_zone(sea_zone)) return -1;
    bool is_dd = (strcmp(ship_type, "DESTROYER") == 0);
    bool is_bb = (strcmp(ship_type, "BATTLESHIP") == 0);
    if (!is_dd && !is_bb) return -1;
    int delivery_port=db_find_naval_port(db_raw_handle(db),nation_id,sea_zone);
    if (delivery_port<=0) {
        if (out_msg && msg_sz) snprintf(out_msg,msg_sz,"%s",et("Build an owned port in this sea region first", "Сначала постройте свой порт в этом морском регионе"));
        return -1;
    }
    int max_d = is_dd ? 20 : 8;
    double cost = is_dd ? 2000.0 : 1800.0;
    double budget_cost = is_dd ? 50.0 : 120.0;
    int raw_req = is_dd ? 2 : 4;
    sqlite3 *conn = db_raw_handle(db);
    DbNationEconomy econ = {0};
    if (db_get_nation_economy(db, nation_id, &econ) != 0) return -1;
    if (econ.budget_treasury < budget_cost) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz,
                     et("Not enough budget (need %.0f)", "Недостаточно бюджета (нужно %.0f)"),
                     budget_cost);
        }
        return -1;
    }
    if (econ.raw_materials < raw_req) {
        if (out_msg && msg_sz > 0) {
            snprintf(out_msg, msg_sz,
                     et("Not enough raw materials (need %d)", "Недостаточно сырья (нужно %d)"),
                     raw_req);
        }
        return -1;
    }
    int tot = 0, asg = 0;
    db_get_nation_dockyards(conn, nation_id, &tot, &asg);
    int free_d = tot - asg;
    if (free_d <= 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("No free dockyards", "Нет свободных верфей"));
        return -1;
    }
    int use_d = dockyards > 0 ? dockyards : free_d;
    if (use_d > max_d) use_d = max_d;
    if (use_d > free_d) use_d = free_d;
    sqlite3_stmt *s_b = NULL;
    if (sqlite3_prepare_v2(conn,
            "UPDATE nation_resources SET budget_treasury = MAX(0.0, budget_treasury - ?1) WHERE nation_id = ?2;",
            -1, &s_b, NULL) == SQLITE_OK) {
        sqlite3_bind_double(s_b, 1, budget_cost);
        sqlite3_bind_int(s_b, 2, nation_id);
        sqlite3_step(s_b);
        sqlite3_finalize(s_b);
    }
    if (db_add_ship_production(conn, nation_id, ship_type, sea_zone, use_d, cost) != 0) return -1;
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz, et("Ship queued (%d dockyards)", "Корабль в очереди (%d верф.)"), use_d);
    }
    return 0;
}

int engine_adjust_ship_dockyards(HoIDB *db, int nation_id, int prod_id, int delta, char *out_msg, size_t msg_sz) {
    if (!db || nation_id <= 0 || prod_id <= 0 || delta == 0) return -1;
    sqlite3 *conn = db_raw_handle(db);
    DbShipProduction items[64];
    int cnt = 0;
    if (db_load_ship_production(conn, nation_id, items, 64, &cnt) != 0) return -1;
    for (int i = 0; i < cnt; i++) {
        if (items[i].id != prod_id) continue;
        int max_d = (strcmp(items[i].ship_type, "DESTROYER") == 0) ? 20 : 8;
        int tot = 0, asg = 0;
        db_get_nation_dockyards(conn, nation_id, &tot, &asg);
        int free_d = tot - asg;
        int nd = items[i].dockyards_assigned + delta;
        if (delta > 0 && nd - items[i].dockyards_assigned > free_d) nd = items[i].dockyards_assigned + free_d;
        if (nd < 0) nd = 0;
        if (nd > max_d) nd = max_d;
        if (db_update_ship_production(conn, prod_id, nd, items[i].progress) != 0) return -1;
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, et("Dockyards: %d", "Верфей: %d"), nd);
        return 0;
    }
    return -1;
}

int engine_cancel_ship_production(HoIDB *db, int nation_id, int prod_id, char *out_msg, size_t msg_sz) {
    (void)nation_id;
    if (!db || prod_id <= 0) return -1;
    if (db_delete_ship_production(db_raw_handle(db), prod_id) != 0) return -1;
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Ship production cancelled", "Постройка корабля отменена"));
    return 0;
}

static int order_fleet_move_impl(HoIDB *db, int nation_id, const char *from_zone, const char *to_zone,
                            int dd, int bb, const int *ship_ids, int ship_count, int destination_port, int pending_force, int *out_movement_id, char *out_msg, size_t msg_sz) {
    if (out_movement_id) *out_movement_id = 0;
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Fleet transfer unavailable", "Не удалось перебросить флот"));
    if (!db || nation_id <= 0 || !is_valid_sea_zone(from_zone) || !is_valid_sea_zone(to_zone)) return -1;
    if (dd < 0 || bb < 0 || (dd == 0 && bb == 0)) return -1;
    sqlite3 *conn = db_raw_handle(db);
    if (db_sync_naval_ships(conn) != 0) return -1;
    int source_port=0;
    if (ship_ids) {
        char verified[16]; int selected_dd=0,selected_bb=0;
        if (db_validate_naval_selection(conn,nation_id,ship_ids,ship_count,verified,&source_port,&selected_dd,&selected_bb)!=0 ||
            strcmp(verified,from_zone)!=0 || selected_dd!=dd || selected_bb!=bb) return -1;
    }
    DbNavalPort destination;
    if (destination_port>0 && (db_get_naval_port(conn,nation_id,destination_port,&destination)!=0 || strcmp(destination.sea_zone,to_zone)!=0)) return -1;
    if (strcmp(from_zone,to_zone)==0 && source_port==destination_port) return -1;
    DbFleet fl[16];
    int cnt = 0;
    if ((ship_ids ? db_load_fleets(conn,nation_id,fl,16,&cnt) : db_load_active_fleets(conn,nation_id,fl,16,&cnt)) != 0) return -1;
    for (int i = 0; i < cnt; i++) {
        if (strcmp(fl[i].sea_zone, from_zone) != 0) continue;
        int m_dd = dd > fl[i].destroyers ? fl[i].destroyers : dd;
        int m_bb = bb > fl[i].battleships ? fl[i].battleships : bb;
        if (m_dd <= 0 && m_bb <= 0) return -1;
        DbFleetMovement movement = {.nation_id = nation_id, .destroyers = m_dd, .battleships = m_bb,
                                     .travel_days = naval_route_days(from_zone, to_zone)+(source_port>0)+(destination_port>0),
                                     .from_port_id=source_port,.destination_port_id=destination_port};
        snprintf(movement.from_zone, sizeof(movement.from_zone), "%s", from_zone);
        snprintf(movement.to_zone, sizeof(movement.to_zone), "%s", to_zone);
        int movement_id = 0;
        if (db_begin(db) != 0) return -1;
        if (db_add_fleet_movement(conn, &movement, &movement_id) != 0 ||
            db_attach_ships_to_movement(conn,nation_id,from_zone,movement_id,m_dd,m_bb,ship_ids,ship_count) != 0 ||
            db_upsert_fleet(conn, nation_id, from_zone, -m_dd, -m_bb) != 0) {
            db_rollback(db);
            return -1;
        }
        if (pending_force>0) {
            sqlite3_stmt *join=NULL;
            if (sqlite3_prepare_v2(conn,"UPDATE naval_ships SET pending_task_force_id=?1 WHERE nation_id=?2 AND movement_id=?3;",-1,&join,NULL)!=SQLITE_OK) {
                db_rollback(db); return -1;
            }
            sqlite3_bind_int(join,1,pending_force); sqlite3_bind_int(join,2,nation_id); sqlite3_bind_int(join,3,movement_id);
            int rc=sqlite3_step(join); sqlite3_finalize(join);
            if (rc!=SQLITE_DONE) { db_rollback(db); return -1; }
        }
        if (db_commit(db)!=0) { db_rollback(db); return -1; }
        if (out_movement_id) *out_movement_id = movement_id;
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz,
            et("Fleet underway: %d day(s)", "Флот в пути: %d дн."), movement.travel_days);
        return 0;
    }
    return -1;
}

int engine_order_fleet_move(HoIDB *db, int nation_id, const char *from_zone, const char *to_zone,
                            int dd, int bb, int *out_movement_id, char *out_msg, size_t msg_sz) {
    return order_fleet_move_impl(db,nation_id,from_zone,to_zone,dd,bb,NULL,0,0,0,out_movement_id,out_msg,msg_sz);
}

int engine_order_ships_move(HoIDB *db, int nation_id, const int *ship_ids, int count,
                            const char *to_zone, int *out_movement_id, char *out_msg, size_t msg_sz) {
    if (out_movement_id) *out_movement_id=0;
    if (out_msg && msg_sz>0) snprintf(out_msg,msg_sz,"%s",et("Select ships in one region", "Выберите корабли в одной области"));
    if (!db || db_sync_naval_ships(db_raw_handle(db)) != 0) return -1;
    char from[16]; int dd=0,bb=0;
    if (db_validate_naval_selection(db_raw_handle(db),nation_id,ship_ids,count,from,NULL,&dd,&bb) != 0) return -1;
    return order_fleet_move_impl(db,nation_id,from,to_zone,dd,bb,ship_ids,count,0,0,out_movement_id,out_msg,msg_sz);
}

int engine_order_ships_to_port(HoIDB *db,int nation,const int *ids,int count,int port_id,
                               int *out_id,char *msg,size_t size) {
    if (out_id) *out_id=0;
    if (msg && size) snprintf(msg,size,"%s",et("Choose an owned port in a simulated sea region", "Выберите свой порт в доступном морском регионе"));
    if (!db || db_sync_naval_ships(db_raw_handle(db))!=0) return -1;
    DbNavalPort port; char from[16]; int dd=0,bb=0;
    if (db_get_naval_port(db_raw_handle(db),nation,port_id,&port)!=0 ||
        db_validate_naval_selection(db_raw_handle(db),nation,ids,count,from,NULL,&dd,&bb)!=0) return -1;
    return order_fleet_move_impl(db,nation,from,port.sea_zone,dd,bb,ids,count,port_id,0,out_id,msg,size);
}

int engine_join_naval_task_force(HoIDB *db,int nation,int force,const int *ids,int count,
                                 int *out_id,char *msg,size_t size) {
    if (out_id) *out_id=0;
    if (msg && size) snprintf(msg,size,"%s",et("Formation unavailable or underway", "Соединение недоступно или находится в пути"));
    if (!db || db_sync_naval_ships(db_raw_handle(db))!=0) return -1;
    sqlite3 *raw=db_raw_handle(db); sqlite3_stmt *stmt=NULL;
    if (sqlite3_prepare_v2(raw,"SELECT s.sea_zone,COALESCE(s.port_id,0),COALESCE(s.movement_id,0) FROM naval_task_forces f "
        "LEFT JOIN naval_ships s ON s.task_force_id=f.id WHERE f.id=?1 AND f.nation_id=?2 ORDER BY s.id LIMIT 1;",-1,&stmt,NULL)!=SQLITE_OK) return -1;
    sqlite3_bind_int(stmt,1,force); sqlite3_bind_int(stmt,2,nation);
    int rc=sqlite3_step(stmt); char target[16]={0}; int port=0,moving=0;
    if (rc==SQLITE_ROW) {
        const unsigned char *zone=sqlite3_column_text(stmt,0);
        if (zone) snprintf(target,sizeof(target),"%s",zone);
        port=sqlite3_column_int(stmt,1); moving=sqlite3_column_int(stmt,2);
    }
    sqlite3_finalize(stmt);
    if (rc!=SQLITE_ROW || moving) return -1;
    char from[16]; int source_port=0,dd=0,bb=0;
    if (db_validate_naval_selection(raw,nation,ids,count,from,&source_port,&dd,&bb)!=0) return -1;
    if (!target[0] || (strcmp(from,target)==0 && source_port==port)) {
        rc=db_assign_naval_task_force(raw,nation,force,ids,count);
        if (rc==0 && msg && size) snprintf(msg,size,"%s",et("Ships joined the formation", "Корабли добавлены в соединение"));
        return rc;
    }
    return order_fleet_move_impl(db,nation,from,target,dd,bb,ids,count,port,force,out_id,msg,size);
}

int engine_transfer_fleet(HoIDB *db, int nation_id, const char *from_zone, const char *to_zone,
                          int dd, int bb, char *out_msg, size_t msg_sz) {
    return engine_order_fleet_move(db, nation_id, from_zone, to_zone, dd, bb, NULL, out_msg, msg_sz);
}

static int step_navy_daily(HoIDB *db,
                            const DbNation *nations,
                            int nation_count,
                            int new_day) {
    sqlite3 *conn = db_raw_handle(db);
    DbShipProduction prods[128];
    int pcnt = 0;
    if (db_load_ship_production(conn, 0, prods, 128, &pcnt) == 0) {
        for (int i = 0; i < pcnt; i++) {
            bool is_dd = (strcmp(prods[i].ship_type, "DESTROYER") == 0);
            int tlvl = db_get_nation_tech_level(conn, prods[i].nation_id, is_dd ? "NAV_DD" : "NAV_BB");
            if (tlvl < 0) tlvl = 0;
            double spm = is_dd ? dd_spd_mult(tlvl) : bb_spd_mult(tlvl);
            double nprog = prods[i].progress + (double)prods[i].dockyards_assigned * spm;
            if (nprog >= prods[i].cost) {
                DbNavalPort chosen;
                int port=prods[i].port_id;
                if (port<=0 || db_get_naval_port(conn,prods[i].nation_id,port,&chosen)!=0 || strcmp(chosen.sea_zone,prods[i].sea_zone)!=0)
                    port=db_find_naval_port(conn,prods[i].nation_id,prods[i].sea_zone);
                if (port>0) {
                    if (db_spawn_port_ship(conn,prods[i].nation_id,prods[i].sea_zone,prods[i].ship_type,port)!=0 ||
                        db_delete_ship_production(conn,prods[i].id)!=0) return -1;
                } else if (db_update_ship_production(conn,prods[i].id,prods[i].dockyards_assigned,prods[i].cost)!=0) return -1;
            } else {
                db_update_ship_production(conn, prods[i].id, prods[i].dockyards_assigned, nprog);
            }
        }
    }

    if (db_step_fleet_movements(conn) != 0 || db_service_naval_ports(conn)!=0) return -1;

    if (new_day % 3 != 0) {
        return 0;
    }

    DbFleet fleets[128];
    int fcnt = 0;
    if (db_load_active_fleets(conn, 0, fleets, 128, &fcnt) != 0) return -1;
    if (fcnt == 0) return 0;

    for (int z = 0; z < 4; z++) {
        const char *zone = g_sea_zones[z];
        int idxs[32];
        int zcnt = 0;
        for (int i = 0; i < fcnt && zcnt < 32; i++) {
            if (strcmp(fleets[i].sea_zone, zone) == 0 &&
                (fleets[i].destroyers > 0 || fleets[i].battleships > 0)) {
                idxs[zcnt++] = i;
            }
        }
        for (int a = 0; a < zcnt; a++) {
            for (int b = a + 1; b < zcnt; b++) {
                DbFleet *fa = &fleets[idxs[a]];
                DbFleet *fb = &fleets[idxs[b]];
                if (fa->destroyers + fa->battleships <= 0 ||
                    fb->destroyers + fb->battleships <= 0) continue;
                char rel[16] = {0};
                if (db_get_diplomacy_relation(db, fa->nation_id, fb->nation_id, rel, sizeof(rel)) != 0 ||
                    strcmp(rel, "WAR") != 0) {
                    continue;
                }
                int a_dd_l = db_get_nation_tech_level(conn, fa->nation_id, "NAV_DD");
                int a_bb_l = db_get_nation_tech_level(conn, fa->nation_id, "NAV_BB");
                int b_dd_l = db_get_nation_tech_level(conn, fb->nation_id, "NAV_DD");
                int b_bb_l = db_get_nation_tech_level(conn, fb->nation_id, "NAV_BB");
                if (a_dd_l < 0) a_dd_l = 0;
                if (a_bb_l < 0) a_bb_l = 0;
                if (b_dd_l < 0) b_dd_l = 0;
                if (b_bb_l < 0) b_bb_l = 0;

                DbNationEconomy ea = {0}, eb = {0};
                db_get_nation_economy(db, fa->nation_id, &ea);
                db_get_nation_economy(db, fb->nation_id, &eb);
                double fa_fuel = (ea.fuel > 0) ? 1.0 : 0.50;
                double fb_fuel = (eb.fuel > 0) ? 1.0 : 0.50;

                double dmg_a = ((double)fa->destroyers * 10.0 * dd_dmg_mult(a_dd_l) +
                                (double)fa->battleships * 70.0 * bb_dmg_mult(a_bb_l)) * 0.08 * fa_fuel;
                double dmg_b = ((double)fb->destroyers * 10.0 * dd_dmg_mult(b_dd_l) +
                                (double)fb->battleships * 70.0 * bb_dmg_mult(b_bb_l)) * 0.08 * fb_fuel;

                dmg_a *= 1.0 + db_naval_command_bonus(conn,fa->nation_id,zone);
                dmg_b *= 1.0 + db_naval_command_bonus(conn,fb->nation_id,zone);

                double b_dd_arm = 10.0 * 1.0;
                double b_bb_arm = 100.0 * bb_arm_mult(b_bb_l);
                double a_dd_arm = 10.0 * 1.0;
                double a_bb_arm = 100.0 * bb_arm_mult(a_bb_l);

                int b_dd_lost=0,b_bb_lost=0,a_dd_lost=0,a_bb_lost=0;
                if (db_apply_naval_damage(conn,fb->nation_id,zone,dmg_a,b_dd_arm,b_bb_arm,&b_dd_lost,&b_bb_lost)!=0 ||
                    db_apply_naval_damage(conn,fa->nation_id,zone,dmg_b,a_dd_arm,a_bb_arm,&a_dd_lost,&a_bb_lost)!=0) return -1;

                DbNavalBattle battle = {
                    .game_day = new_day, .nation_a = fa->nation_id, .nation_b = fb->nation_id,
                    .a_dd = fa->destroyers, .a_bb = fa->battleships,
                    .b_dd = fb->destroyers, .b_bb = fb->battleships,
                    .a_dd_lost = a_dd_lost, .a_bb_lost = a_bb_lost,
                    .b_dd_lost = b_dd_lost, .b_bb_lost = b_bb_lost
                };
                snprintf(battle.sea_zone, sizeof(battle.sea_zone), "%s", zone);
                if (db_record_naval_battle(conn, &battle) != 0) return -1;

                if (a_dd_lost > 0 || a_bb_lost > 0) {
                    fa->destroyers -= a_dd_lost;
                    fa->battleships -= a_bb_lost;

                }
                if (b_bb_lost > 0 || b_dd_lost > 0) {
                    fb->destroyers -= b_dd_lost;
                    fb->battleships -= b_bb_lost;

                }
                if ((a_dd_lost+a_bb_lost+b_dd_lost+b_bb_lost)>0 && db_sync_naval_ships(conn)!=0) return -1;
            }
        }
    }
    (void)nations;
    (void)nation_count;
    return db_sync_naval_ships(conn);
}

static double air_fighter_mult(int lvl) {
    return 1.0 + 0.10 * (double)(lvl > 0 ? lvl : 0);
}

static double air_cas_mult(int lvl) {
    return 1.0 + 0.10 * (double)(lvl > 0 ? lvl : 0);
}

static double air_strat_mult(int lvl) {
    return 1.0 + 0.10 * (double)(lvl > 0 ? lvl : 0);
}

double engine_air_superiority(HoIDB *db, int nation_id, int region_id) {
    if (!db || nation_id <= 0 || region_id < 1 || region_id > 4) return 0.5;
    sqlite3 *conn = db_raw_handle(db);
    DbAirWing wings[128];
    int wcnt = 0;
    if (db_load_air_wings(conn, 0, wings, 128, &wcnt) != 0 || wcnt == 0) return 0.5;

    double my_pow = 0.0;
    double en_pow = 0.0;
    for (int i = 0; i < wcnt; i++) {
        if (wings[i].region_id != region_id) continue;
        int f = wings[i].fighters;
        int c = wings[i].cas;
        if (f <= 0 && c <= 0) continue;
        int flvl = db_get_nation_tech_level(conn, wings[i].nation_id, "AIR_FIGHTER");
        int clvl = db_get_nation_tech_level(conn, wings[i].nation_id, "AIR_CAS");
        if (flvl < 0) flvl = 0;
        if (clvl < 0) clvl = 0;
        DbNationEconomy econ = {0};
        db_get_nation_economy(db, wings[i].nation_id, &econ);
        double fuel_m = (econ.fuel > 0) ? 1.0 : 0.50;
        double pw = ((double)f * air_fighter_mult(flvl) + (double)c * 0.25 * air_cas_mult(clvl)) * fuel_m;
        if (wings[i].nation_id == nation_id) {
            my_pow += pw;
        } else {
            char rel[16] = {0};
            if (db_get_diplomacy_relation(db, nation_id, wings[i].nation_id, rel, sizeof(rel)) == 0) {
                if (strcmp(rel, "WAR") == 0) en_pow += pw;
                else if (strcmp(rel, "ALLIANCE") == 0) my_pow += pw;
            }
        }
    }
    if (my_pow + en_pow <= 0.0001) return 0.5;
    return my_pow / (my_pow + en_pow);
}

int engine_deploy_aircraft(HoIDB *db, int nation_id, int region_id, const char *air_type, int amount, char *out_msg, size_t msg_sz) {
    if (!db || nation_id <= 0 || region_id < 1 || region_id > 4 || !air_type || amount <= 0) return -1;
    bool is_f = (strcmp(air_type, "FIGHTER") == 0);
    bool is_c = (strcmp(air_type, "CAS") == 0);
    bool is_s = (strcmp(air_type, "STRAT") == 0);
    if (!is_f && !is_c && !is_s) return -1;

    sqlite3 *conn = db_raw_handle(db);
    DbEquipmentStock st = {0};
    if (db_get_equipment_stock(db, nation_id, &st) != 0) return -1;
    double avail = is_f ? st.fighters : (is_c ? st.cas : st.strat);
    int take = amount;
    if ((double)take > avail) take = (int)avail;
    if (take <= 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("No aircraft in stockpile", "Нет самолётов на складе"));
        return -1;
    }

    int cap = db_get_nation_airfield_capacity(conn, nation_id, region_id);
    DbAirWing wings[8];
    int wcnt = 0;
    db_load_air_wings(conn, nation_id, wings, 8, &wcnt);
    int used = 0;
    for (int i = 0; i < wcnt; i++) {
        if (wings[i].region_id == region_id) {
            used = wings[i].fighters + wings[i].cas + wings[i].strat;
        }
    }
    int free_cap = cap - used;
    if (free_cap <= 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("No free airfield capacity in region", "Нет места на аэродромах в регионе"));
        return -1;
    }
    if (take > free_cap) take = free_cap;

    const char *col = is_f ? "fighters" : (is_c ? "cas" : "strat");
    char sql[128];
    snprintf(sql, sizeof(sql), "UPDATE equipment_stockpile SET %s = MAX(0.0, %s - ?1) WHERE nation_id = ?2;", col, col);
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(conn, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_double(stmt, 1, (double)take);
        sqlite3_bind_int(stmt, 2, nation_id);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    db_upsert_air_wing(conn, nation_id, region_id, is_f ? take : 0, is_c ? take : 0, is_s ? take : 0);
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Aircraft deployed", "Самолёты развёрнуты"));
    return 0;
}

int engine_transfer_air_wing(HoIDB *db, int nation_id, int from_region, int to_region, int fighters, int cas, int strat, char *out_msg, size_t msg_sz) {
    if (!db || nation_id <= 0 || from_region < 1 || from_region > 4 || to_region < 1 || to_region > 4) return -1;
    if (from_region == to_region || (fighters <= 0 && cas <= 0 && strat <= 0)) return -1;

    sqlite3 *conn = db_raw_handle(db);
    DbAirWing wings[8];
    int wcnt = 0;
    if (db_load_air_wings(conn, nation_id, wings, 8, &wcnt) != 0) return -1;
    int sf = 0, sc = 0, ss = 0, dst_used = 0;
    for (int i = 0; i < wcnt; i++) {
        if (wings[i].region_id == from_region) {
            sf = wings[i].fighters;
            sc = wings[i].cas;
            ss = wings[i].strat;
        } else if (wings[i].region_id == to_region) {
            dst_used = wings[i].fighters + wings[i].cas + wings[i].strat;
        }
    }
    int mf = fighters > sf ? sf : (fighters > 0 ? fighters : 0);
    int mc = cas > sc ? sc : (cas > 0 ? cas : 0);
    int ms = strat > ss ? ss : (strat > 0 ? strat : 0);
    int tot_m = mf + mc + ms;
    if (tot_m <= 0) return -1;

    int dst_cap = db_get_nation_airfield_capacity(conn, nation_id, to_region);
    int free_cap = dst_cap - dst_used;
    if (free_cap <= 0) {
        if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("No free airfield capacity in target region", "Нет места на аэродромах в целевом регионе"));
        return -1;
    }
    while (mf + mc + ms > free_cap) {
        if (mf > 0) mf--;
        else if (mc > 0) mc--;
        else if (ms > 0) ms--;
    }
    if (mf + mc + ms <= 0) return -1;

    if (db_begin(db) != 0) return -1;
    db_upsert_air_wing(conn, nation_id, from_region, -mf, -mc, -ms);
    db_upsert_air_wing(conn, nation_id, to_region, mf, mc, ms);
    if (db_commit(db) != 0) {
        db_rollback(db);
        return -1;
    }
    if (out_msg && msg_sz > 0) snprintf(out_msg, msg_sz, "%s", et("Air wing transferred", "Авиагруппа переброшена"));
    return 0;
}

static void step_air_daily(HoIDB *db,
                           const DbNation *nations,
                           int nation_count,
                           int new_day) {
    sqlite3 *conn = db_raw_handle(db);
    if (!conn) return;

    for (int ni = 0; ni < nation_count; ni++) {
        if (nations[ni].is_player || nations[ni].is_capitulated) continue;
        DbEquipmentStock st = {0};
        if (db_get_equipment_stock(db, nations[ni].id, &st) != 0) continue;
        if (st.fighters < 10.0 && st.cas < 10.0 && st.strat < 5.0) continue;
        int home_reg = db_province_region_id(nations[ni].capital_province_id);
        if (home_reg < 1 || home_reg > 4) home_reg = 1;
        if (st.fighters >= 10.0) engine_deploy_aircraft(db, nations[ni].id, home_reg, "FIGHTER", (int)st.fighters, NULL, 0);
        if (st.cas >= 10.0) engine_deploy_aircraft(db, nations[ni].id, home_reg, "CAS", (int)st.cas, NULL, 0);
        if (st.strat >= 5.0) engine_deploy_aircraft(db, nations[ni].id, home_reg, "STRAT", (int)st.strat, NULL, 0);
    }

    if (new_day % 3 != 0) return;

    DbAirWing wings[128];
    int wcnt = 0;
    if (db_load_air_wings(conn, 0, wings, 128, &wcnt) != 0 || wcnt == 0) return;

    for (int r = 1; r <= 4; r++) {
        int idxs[32];
        int rcnt = 0;
        for (int i = 0; i < wcnt && rcnt < 32; i++) {
            if (wings[i].region_id == r && (wings[i].fighters > 0 || wings[i].cas > 0 || wings[i].strat > 0)) {
                idxs[rcnt++] = i;
            }
        }
        for (int a = 0; a < rcnt; a++) {
            for (int b = a + 1; b < rcnt; b++) {
                DbAirWing *wa = &wings[idxs[a]];
                DbAirWing *wb = &wings[idxs[b]];
                char rel[16] = {0};
                if (db_get_diplomacy_relation(db, wa->nation_id, wb->nation_id, rel, sizeof(rel)) != 0 ||
                    strcmp(rel, "WAR") != 0) {
                    continue;
                }
                int af = db_get_nation_tech_level(conn, wa->nation_id, "AIR_FIGHTER");
                int bf = db_get_nation_tech_level(conn, wb->nation_id, "AIR_FIGHTER");
                int as_t = db_get_nation_tech_level(conn, wa->nation_id, "AIR_STRAT");
                int bs_t = db_get_nation_tech_level(conn, wb->nation_id, "AIR_STRAT");
                int ac_t = db_get_nation_tech_level(conn, wa->nation_id, "AIR_CAS");
                int bc_t = db_get_nation_tech_level(conn, wb->nation_id, "AIR_CAS");
                (void)ac_t;
                (void)bc_t;
                if (af < 0) af = 0;
                if (bf < 0) bf = 0;
                if (as_t < 0) as_t = 0;
                if (bs_t < 0) bs_t = 0;

                DbNationEconomy ea = {0}, eb = {0};
                db_get_nation_economy(db, wa->nation_id, &ea);
                db_get_nation_economy(db, wb->nation_id, &eb);
                double fa_m = (ea.fuel > 0) ? 1.0 : 0.50;
                double fb_m = (eb.fuel > 0) ? 1.0 : 0.50;

                int b_f_lost = (int)((double)wa->fighters * 0.03 * air_fighter_mult(af) * fa_m);
                int a_f_lost = (int)((double)wb->fighters * 0.03 * air_fighter_mult(bf) * fb_m);
                if (b_f_lost > wb->fighters) b_f_lost = wb->fighters;
                if (a_f_lost > wa->fighters) a_f_lost = wa->fighters;

                int b_c_lost = (wa->fighters > wb->fighters) ? (int)((double)wa->fighters * 0.008 * fa_m) : 0;
                int a_c_lost = (wb->fighters > wa->fighters) ? (int)((double)wb->fighters * 0.008 * fb_m) : 0;
                if (b_c_lost > wb->cas) b_c_lost = wb->cas;
                if (a_c_lost > wa->cas) a_c_lost = wa->cas;

                int b_s_lost = (wa->fighters > wb->fighters) ? (int)((double)wa->fighters * 0.003 * fa_m) : 0;
                int a_s_lost = (wb->fighters > wa->fighters) ? (int)((double)wb->fighters * 0.003 * fb_m) : 0;
                if (b_s_lost > wb->strat) b_s_lost = wb->strat;
                if (a_s_lost > wa->strat) a_s_lost = wa->strat;

                if (a_f_lost > 0 || a_c_lost > 0 || a_s_lost > 0) {
                    wa->fighters -= a_f_lost;
                    wa->cas -= a_c_lost;
                    wa->strat -= a_s_lost;
                    db_set_air_wing_counts(conn, wa->nation_id, r, wa->fighters, wa->cas, wa->strat);
                }
                if (b_f_lost > 0 || b_c_lost > 0 || b_s_lost > 0) {
                    wb->fighters -= b_f_lost;
                    wb->cas -= b_c_lost;
                    wb->strat -= b_s_lost;
                    db_set_air_wing_counts(conn, wb->nation_id, r, wb->fighters, wb->cas, wb->strat);
                }

                if (new_day % 6 == 0 && wa->strat >= 20 && (double)wa->fighters >= (double)wb->fighters * 1.15) {
                    double mhit = -0.05 * ((double)wa->strat / 50.0) * air_strat_mult(as_t) * fa_m;
                    if (mhit < -0.15) mhit = -0.15;
                    apply_morale_hit(db, wb->nation_id, mhit, NULL);
                }
                if (new_day % 6 == 0 && wb->strat >= 20 && (double)wb->fighters >= (double)wa->fighters * 1.15) {
                    double mhit = -0.05 * ((double)wb->strat / 50.0) * air_strat_mult(bs_t) * fb_m;
                    if (mhit < -0.15) mhit = -0.15;
                    apply_morale_hit(db, wa->nation_id, mhit, NULL);
                }
            }
        }
    }
}
