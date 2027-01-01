#include "engine/naval_routes.h"
#include "ui/map_render.h"
#include "ui/i18n.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static float cross_2d(Vector2 a, Vector2 b, Vector2 c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

static float signed_area_screen(const Vector2 *pts, int n) {
    float area = 0.0f;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += pts[i].x * pts[j].y - pts[j].x * pts[i].y;
    }
    return area * 0.5f;
}

static bool same_point(Vector2 p, Vector2 q) {
    float dx = p.x - q.x;
    float dy = p.y - q.y;
    return (dx * dx + dy * dy) < 1e-6f;
}

static bool point_in_tri_ccw_screen(Vector2 p, Vector2 a, Vector2 b, Vector2 c) {
    if (same_point(p, a) || same_point(p, b) || same_point(p, c)) {
        return false;
    }
    float c1 = cross_2d(a, b, p);
    float c2 = cross_2d(b, c, p);
    float c3 = cross_2d(c, a, p);
    return c1 <= 1e-4f && c2 <= 1e-4f && c3 <= 1e-4f;
}

static int parse_polygon_json(const char *json, Vector2 *out_verts, int max_verts) {
    if (!json || !out_verts || max_verts < 3) {
        return 0;
    }
    const char *p = json;
    int count = 0;

    while (*p && count < max_verts) {
        while (*p && *p != '[') {
            p++;
        }
        if (*p != '[') {
            break;
        }
        p++;
        if (*p == '[') {
            continue;
        }
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
        if (*p == ']' || *p == '\0') {
            break;
        }

        char *endptr = NULL;
        float x = strtof(p, &endptr);
        if (endptr == p) {
            break;
        }
        p = endptr;
        while (*p && (*p == ',' || isspace((unsigned char)*p))) {
            p++;
        }
        float y = strtof(p, &endptr);
        if (endptr == p) {
            break;
        }
        p = endptr;

        out_verts[count++] = (Vector2){x, y};
        while (*p && *p != ']') {
            p++;
        }
        if (*p == ']') {
            p++;
        }
    }
    return count;
}

static void triangulate_ear_clipping(MapProvinceGeo *pg) {
    pg->tri_count = 0;
    int n = pg->vert_count;
    if (n < 3) {
        return;
    }

    Vector2 work[MAP_MAX_VERTS];
    memcpy(work, pg->verts, (size_t)n * sizeof(Vector2));

    if (signed_area_screen(work, n) > 0.0f) {
        for (int i = 0; i < n / 2; i++) {
            Vector2 tmp = work[i];
            work[i] = work[n - 1 - i];
            work[n - 1 - i] = tmp;
        }
    }

    int idx[MAP_MAX_VERTS];
    for (int i = 0; i < n; i++) {
        idx[i] = i;
    }

    int rem = n;
    int guard = 0;
    int max_guard = n * n * 2;
    int i = 0;

    while (rem > 3 && guard < max_guard) {
        guard++;
        int prev = (i + rem - 1) % rem;
        int curr = i % rem;
        int next = (i + 1) % rem;

        Vector2 a = work[idx[prev]];
        Vector2 b = work[idx[curr]];
        Vector2 c = work[idx[next]];

        if (cross_2d(a, b, c) < -1e-4f) {
            bool contains_other = false;
            for (int k = 0; k < rem; k++) {
                if (k == prev || k == curr || k == next) {
                    continue;
                }
                if (point_in_tri_ccw_screen(work[idx[k]], a, b, c)) {
                    contains_other = true;
                    break;
                }
            }
            if (!contains_other && pg->tri_count < MAP_MAX_TRIS) {
                int base = pg->tri_count * 3;
                pg->tris[base + 0] = a;
                pg->tris[base + 1] = b;
                pg->tris[base + 2] = c;
                pg->tri_count++;

                for (int k = curr; k < rem - 1; k++) {
                    idx[k] = idx[k + 1];
                }
                rem--;
                i = curr % rem;
                continue;
            }
        }
        i = (i + 1) % rem;
    }

    if (rem == 3 && pg->tri_count < MAP_MAX_TRIS) {
        Vector2 a = work[idx[0]];
        Vector2 b = work[idx[1]];
        Vector2 c = work[idx[2]];
        if (cross_2d(a, b, c) > 0.0f) {
            Vector2 tmp = b;
            b = c;
            c = tmp;
        }
        int base = pg->tri_count * 3;
        pg->tris[base + 0] = a;
        pg->tris[base + 1] = b;
        pg->tris[base + 2] = c;
        pg->tri_count++;
    }
}

static bool point_in_polygon(Vector2 pt, const Vector2 *verts, int n) {
    bool inside = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = verts[i].x, yi = verts[i].y;
        float xj = verts[j].x, yj = verts[j].y;
        bool intersect = ((yi > pt.y) != (yj > pt.y)) &&
                         (pt.x < (xj - xi) * (pt.y - yi) / ((yj - yi) + 1e-9f) + xi);
        if (intersect) {
            inside = !inside;
        }
    }
    return inside;
}

Color map_parse_hex_color(const char *hex) {
    if (!hex || hex[0] != '#' || strlen(hex) < 7) {
        return (Color){80, 86, 94, 255};
    }
    unsigned int r = 80, g = 86, b = 94;
    if (sscanf(hex + 1, "%02x%02x%02x", &r, &g, &b) == 3) {
        return (Color){(unsigned char)r, (unsigned char)g, (unsigned char)b, 255};
    }
    return (Color){80, 86, 94, 255};
}

const DbNation *world_find_nation(const WorldSnapshot *world, int nation_id) {
    for (int i = 0; i < world->nation_count; i++) {
        if (world->nations[i].id == nation_id) {
            return &world->nations[i];
        }
    }
    return NULL;
}

const DbProvince *world_find_province(const WorldSnapshot *world, int province_id) {
    for (int i = 0; i < world->province_count; i++) {
        if (world->provinces[i].id == province_id) {
            return &world->provinces[i];
        }
    }
    return NULL;
}

bool world_is_province_supplied(const WorldSnapshot *world, int province_id) {
    for (int i = 0; i < world->supplied_count; i++) {
        if (world->supplied_ids[i] == province_id) {
            return true;
        }
    }
    return false;
}

const DbProvinceSupply *world_find_supply(const WorldSnapshot *world, int province_id) {
    if (!world) return NULL;
    for (int i = 0; i < world->supply_count; i++) {
        if (world->supply[i].province_id == province_id) {
            return &world->supply[i];
        }
    }
    return NULL;
}

static bool world_is_friendly_nation(const WorldSnapshot *world, int nation_id) {
    if (nation_id <= 0 || world->player_nation.id <= 0) return false;
    if (nation_id == world->player_nation.id) return true;
    for (int i = 0; i < world->ally_count; i++) {
        if (world->ally_ids[i] == nation_id) return true;
    }
    return false;
}

static bool world_is_enemy_nation(const WorldSnapshot *world, int nation_id) {
    for (int i = 0; i < world->enemy_count; i++) {
        if (world->enemy_ids[i] == nation_id) return true;
    }
    return false;
}

int world_province_intel(const WorldSnapshot *world, int province_id) {
    if (!world || world->player_nation.id <= 0) {
        return 2;
    }
    const DbProvince *p = world_find_province(world, province_id);
    if (!p) return 0;

    if (world_is_friendly_nation(world, p->controller_id)) {
        return 2;
    }

    for (int i = 0; i < world->neighbor_count; i++) {
        const DbNeighbor *nb = &world->neighbors[i];
        int other_id = 0;
        if (nb->province_a_id == province_id) other_id = nb->province_b_id;
        else if (nb->province_b_id == province_id) other_id = nb->province_a_id;
        if (other_id == 0) continue;
        const DbProvince *op = world_find_province(world, other_id);
        if (op && world_is_friendly_nation(world, op->controller_id)) {
            return 1;
        }
    }

    for (int u = 0; u < world->unit_count; u++) {
        if (world->units[u].province_id == province_id &&
            world_is_friendly_nation(world, world->units[u].nation_id)) {
            return 2;
        }
    }
    return 0;
}

int map_geometry_build(MapGeometry *geo, const DbProvince *provinces, int province_count) {
    if (!geo || !provinces || province_count <= 0) {
        return -1;
    }
    memset(geo, 0, sizeof(*geo));
    float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;

    int count = province_count < MAP_MAX_PROVINCES ? province_count : MAP_MAX_PROVINCES;
    for (int i = 0; i < count; i++) {
        MapProvinceGeo *pg = &geo->geos[i];
        pg->province_id = provinces[i].id;
        pg->vert_count = parse_polygon_json(provinces[i].polygon_json, pg->verts, MAP_MAX_VERTS);

        float pmin_x = 1e9f, pmin_y = 1e9f, pmax_x = -1e9f, pmax_y = -1e9f;
        for (int v = 0; v < pg->vert_count; v++) {
            float vx = pg->verts[v].x;
            float vy = pg->verts[v].y;
            if (vx < pmin_x) pmin_x = vx;
            if (vy < pmin_y) pmin_y = vy;
            if (vx > pmax_x) pmax_x = vx;
            if (vy > pmax_y) pmax_y = vy;
            if (vx < min_x) min_x = vx;
            if (vy < min_y) min_y = vy;
            if (vx > max_x) max_x = vx;
            if (vy > max_y) max_y = vy;
        }
        pg->bounds = (Rectangle){pmin_x, pmin_y, pmax_x - pmin_x, pmax_y - pmin_y};
        triangulate_ear_clipping(pg);
    }

    geo->geo_count = count;
    geo->world_bounds = (Rectangle){min_x, min_y, max_x - min_x, max_y - min_y};
    return 0;
}

int map_pick_province(const MapGeometry *geo, Vector2 world_pos) {
    if (!geo) {
        return 0;
    }
    for (int i = 0; i < geo->geo_count; i++) {
        const MapProvinceGeo *pg = &geo->geos[i];
        if (pg->vert_count < 3) {
            continue;
        }
        if (!CheckCollisionPointRec(world_pos, pg->bounds)) {
            continue;
        }
        if (point_in_polygon(world_pos, pg->verts, pg->vert_count)) {
            return pg->province_id;
        }
    }
    return 0;
}

// Offshore boundaries use gradual bends instead of rectangular extents.
// Shared strait vertices are identical on both sides. Land defines the coastline.
static MapSeaRegion g_sea_regions[MAP_SEA_COUNT] = {
    {"CHANNEL", "English Channel", "Ла-Манш", {225, 750},
     {.verts = {{240, 700}, {300, 675}, {350, 650}, {395, 710},
                {365, 740}, {330, 775}, {285, 810}, {240, 825},
                {200, 820}, {165, 805}, {145, 780}, {145, 750},
                {165, 725}, {200, 710}}, .vert_count = 14}},
    {"NORTH_SEA", "North Sea", "Северное море", {380, 530},
     {.verts = {{230, 470}, {242, 445}, {270, 420}, {305, 400},
                {350, 382}, {400, 368}, {455, 358}, {510, 352},
                {565, 350}, {600, 350}, {600, 490}, {575, 520},
                {550, 560}, {520, 600}, {470, 635}, {430, 650},
                {395, 710}, {350, 650}, {300, 675}, {240, 700},
                {215, 655}, {210, 600}, {215, 535}}, .vert_count = 23}},
    {"BALTIC", "Baltic Sea", "Балтийское море", {735, 495},
     {.verts = {{520, 600}, {550, 560}, {575, 520}, {600, 490}, {600, 350}, {600, 160},
                {1000, 160}, {1080, 430}, {900, 620}, {680, 670},
                {600, 620}}, .vert_count = 11}},
    {"MED", "Mediterranean", "Средиземное море", {410, 1100},
     {.verts = {{260, 1040}, {320, 985}, {400, 930}, {450, 880},
                {540, 870}, {640, 890}, {670, 935}, {750, 985}, {840, 1040},
                {1020, 1060}, {1200, 1080}, {1340, 1170}, {1380, 1220},
                {1340, 1255}, {1270, 1275}, {1200, 1285}, {1100, 1290},
                {1000, 1295}, {900, 1295}, {800, 1290}, {720, 1280},
                {660, 1260}, {600, 1235}, {540, 1210}, {460, 1195},
                {380, 1195}, {300, 1210}, {220, 1220}, {165, 1220},
                {130, 1210}, {135, 1180}, {170, 1120}, {210, 1080}}, .vert_count = 33}}
};

const MapSeaRegion *map_sea_region(MapSeaZone zone) {
    if (zone < 0 || zone >= MAP_SEA_COUNT) return NULL;
    static bool initialized = false;
    if (!initialized) {
        for (int z = 0; z < MAP_SEA_COUNT; z++) {
            triangulate_ear_clipping(&g_sea_regions[z].geometry);
        }
        initialized = true;
    }
    return &g_sea_regions[zone];
}

MapSeaZone map_pick_sea_region(const MapGeometry *geo, Vector2 world_pos) {
    if (!geo || map_pick_province(geo, world_pos) > 0) return MAP_SEA_NONE;
    for (int z = 0; z < MAP_SEA_COUNT; z++) {
        const MapProvinceGeo *pg = &map_sea_region((MapSeaZone)z)->geometry;
        if (point_in_polygon(world_pos, pg->verts, pg->vert_count)) return (MapSeaZone)z;
    }
    return MAP_SEA_NONE;
}

#define MAP_MAX_ARMY_FRONTLINES 32

static MapMode g_last_map_mode = MAP_MODE_POLITICAL;
static bool g_seas_visible=false;
static char g_build_mode[16] = {0};
static int g_slot_tech_level = 0;
static double g_air_sup[4] = {0.5, 0.5, 0.5, 0.5};

void map_render_set_air_superiority(const double region_sup[4]) {
    if (!region_sup) return;
    for (int i = 0; i < 4; i++) {
        g_air_sup[i] = region_sup[i];
    }
}
static ArmyFrontline g_army_frontlines[MAP_MAX_ARMY_FRONTLINES];
static int g_army_frontline_count = 0;

void map_render_set_build_mode(const char *build_type) {
    if (!build_type || build_type[0] == '\0') {
        g_build_mode[0] = '\0';
        return;
    }
    snprintf(g_build_mode, sizeof(g_build_mode), "%s", build_type);
}

void map_render_set_army_frontlines(const ArmyFrontline *items, int count) {
    if (!items || count <= 0) {
        g_army_frontline_count = 0;
        return;
    }
    int n = count < MAP_MAX_ARMY_FRONTLINES ? count : MAP_MAX_ARMY_FRONTLINES;
    memcpy(g_army_frontlines, items, (size_t)n * sizeof(ArmyFrontline));
    g_army_frontline_count = n;
}

void map_render_set_slot_tech_level(int level) {
    g_slot_tech_level = level > 0 ? level : 0;
}

static int build_mode_slot_limit(const DbProvince *prov) {
    int base = 9;
    if (prov) {
        if (strcmp(prov->terrain, "URBAN") == 0) base = 12;
        else if (strcmp(prov->terrain, "PLAINS") == 0) base = 10;
        else if (strcmp(prov->terrain, "FOREST") == 0) base = 9;
        else if (strcmp(prov->terrain, "MARSH") == 0) base = 7;
        else if (strcmp(prov->terrain, "MOUNTAIN") == 0) base = 7;
    }
    return base + 2 * g_slot_tech_level;
}

static int queued_factory_count(const WorldSnapshot *world, int province_id) {
    int cnt = 0;
    for (int i = 0; i < world->construction_count; i++) {
        const DbConstructionItem *ci = &world->construction_queue[i];
        if (ci->province_id == province_id &&
            (strcmp(ci->building_type, "CIV") == 0 ||
             strcmp(ci->building_type, "MIL") == 0 ||
             strcmp(ci->building_type, "DOCKYARD") == 0)) {
            cnt++;
        }
    }
    return cnt;
}

static bool build_mode_can_build(const WorldSnapshot *world, const DbProvince *prov, const char *btype) {
    if (!world || !prov || !btype || btype[0] == '\0') return false;
    if (prov->controller_id != world->player_nation.id) return false;
    if (strcmp(btype, "CIV") == 0 || strcmp(btype, "MIL") == 0) {
        return (prov->factories_civ + prov->factories_mil + prov->dockyards + queued_factory_count(world, prov->id)) < build_mode_slot_limit(prov);
    }
    if (strcmp(btype, "DOCKYARD") == 0) {
        return prov->is_coastal == 1 && (prov->factories_civ + prov->factories_mil + prov->dockyards + queued_factory_count(world, prov->id)) < build_mode_slot_limit(prov);
    }
    if (strcmp(btype, "PORT") == 0) {
        return prov->is_coastal == 1 && !prov->has_port;
    }
    if (strcmp(btype, "AIRFIELD") == 0) {
        return prov->airfield_level < 3;
    }
    if (strcmp(btype, "INFRA") == 0) {
        return prov->infrastructure < 5;
    }
    if (strcmp(btype, "HUB") == 0) {
        return !prov->has_supply_hub;
    }
    if (strcmp(btype, "RAIL") == 0) {
        return true;
    }
    return false;
}

static Color adjust_color(Color c, int delta) {
    int r = (int)c.r + delta;
    int g = (int)c.g + delta;
    int b = (int)c.b + delta;
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (Color){(unsigned char)r, (unsigned char)g, (unsigned char)b, c.a};
}

static Color terrain_tint(Color base, const char *terrain) {
    if (strcmp(terrain, "MOUNTAIN") == 0) return adjust_color(base, -12);
    if (strcmp(terrain, "FOREST") == 0)   return (Color){base.r > 6 ? (unsigned char)(base.r - 6) : 0, base.g, base.b > 6 ? (unsigned char)(base.b - 6) : 0, 255};
    if (strcmp(terrain, "URBAN") == 0)    return adjust_color(base, 8);
    if (strcmp(terrain, "MARSH") == 0)    return adjust_color(base, -7);
    return base;
}

static Color resource_mode_color(const DbProvince *prov) {
    Color base = (Color){52, 58, 66, 255};
    if (strcmp(prov->terrain, "PLAINS") == 0) {
        base = (Color){62, 66, 56, 255};
    } else if (strcmp(prov->terrain, "FOREST") == 0) {
        base = (Color){46, 58, 52, 255};
    } else if (strcmp(prov->terrain, "MOUNTAIN") == 0) {
        base = (Color){58, 58, 64, 255};
    } else if (strcmp(prov->terrain, "URBAN") == 0) {
        base = (Color){66, 68, 76, 255};
    } else if (strcmp(prov->terrain, "MARSH") == 0) {
        base = (Color){48, 56, 58, 255};
    }

    if (prov->oil > 0 || prov->steel > 0 || prov->rubber > 0) {
        return adjust_color(base, 10);
    }
    return adjust_color(base, -6);
}

static const MapProvinceGeo *find_province_geo(const MapGeometry *geo, int province_id) {
    for (int i = 0; i < geo->geo_count; i++) {
        if (geo->geos[i].province_id == province_id) {
            return &geo->geos[i];
        }
    }
    return NULL;
}

static bool pair_seen(const int (*pairs)[2], int pair_count, int a, int b) {
    int lo = a < b ? a : b;
    int hi = a < b ? b : a;
    for (int i = 0; i < pair_count; i++) {
        if (pairs[i][0] == lo && pairs[i][1] == hi) {
            return true;
        }
    }
    return false;
}

static bool collinear_edge_overlap(Vector2 a0, Vector2 a1, Vector2 b0, Vector2 b1,
                                   float max_dist, float min_overlap,
                                   Vector2 *out_s0, Vector2 *out_s1) {
    Vector2 da = {a1.x - a0.x, a1.y - a0.y};
    float len_a = hypotf(da.x, da.y);
    if (len_a < 1.0f) {
        return false;
    }

    Vector2 db = {b1.x - b0.x, b1.y - b0.y};
    float len_b = hypotf(db.x, db.y);
    if (len_b < 1.0f) {
        return false;
    }

    Vector2 ua = {da.x / len_a, da.y / len_a};
    Vector2 ub = {db.x / len_b, db.y / len_b};
    float dot = fabsf(ua.x * ub.x + ua.y * ub.y);
    if (dot < 0.96f) {
        return false;
    }

    Vector2 na = {-ua.y, ua.x};
    float d0 = fabsf((b0.x - a0.x) * na.x + (b0.y - a0.y) * na.y);
    float d1 = fabsf((b1.x - a0.x) * na.x + (b1.y - a0.y) * na.y);
    if (d0 > max_dist || d1 > max_dist) {
        return false;
    }

    float tb0 = ((b0.x - a0.x) * ua.x + (b0.y - a0.y) * ua.y) / len_a;
    float tb1 = ((b1.x - a0.x) * ua.x + (b1.y - a0.y) * ua.y) / len_a;
    float tmin = tb0 < tb1 ? tb0 : tb1;
    float tmax = tb0 > tb1 ? tb0 : tb1;
    float t0 = tmin > 0.0f ? tmin : 0.0f;
    float t1 = tmax < 1.0f ? tmax : 1.0f;

    if ((t1 - t0) * len_a <= min_overlap) {
        return false;
    }

    *out_s0 = (Vector2){a0.x + da.x * t0, a0.y + da.y * t0};
    *out_s1 = (Vector2){a0.x + da.x * t1, a0.y + da.y * t1};
    return true;
}

static void draw_offset_front_seg(Vector2 a, Vector2 b, Vector2 player_center,
                                  float offset, float thick, float inv_zoom, Color col) {
    Vector2 d = {b.x - a.x, b.y - a.y};
    float len = hypotf(d.x, d.y);
    if (len < 0.5f) {
        return;
    }
    Vector2 n = {-d.y / len, d.x / len};
    Vector2 mid = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
    if ((player_center.x - mid.x) * n.x + (player_center.y - mid.y) * n.y < 0.0f) {
        n.x = -n.x;
        n.y = -n.y;
    }
    Vector2 sa = {a.x + n.x * offset, a.y + n.y * offset};
    Vector2 sb = {b.x + n.x * offset, b.y + n.y * offset};
    DrawLineEx(sa, sb, thick + 2.6f * inv_zoom, (Color){12, 16, 22, 235});
    DrawLineEx(sa, sb, thick, col);
}

static void draw_army_frontlines(const MapGeometry *geo,
                                 const WorldSnapshot *world,
                                 float inv_zoom) {
    if (g_army_frontline_count <= 0 || world->player_nation.id <= 0) {
        return;
    }

    float line_thick = 3.8f * inv_zoom;
    if (line_thick < 2.2f) line_thick = 2.2f;
    if (line_thick > 6.5f) line_thick = 6.5f;

    float base_offset = 2.2f * inv_zoom;
    if (base_offset < 1.2f) base_offset = 1.2f;
    if (base_offset > 4.0f) base_offset = 4.0f;

    float step_offset = 3.8f * inv_zoom;
    if (step_offset < 2.0f) step_offset = 2.0f;
    if (step_offset > 6.5f) step_offset = 6.5f;

    const float max_dist = 3.5f;
    const float min_overlap = 2.0f;

    for (int f = 0; f < g_army_frontline_count; f++) {
        const ArmyFrontline *fl = &g_army_frontlines[f];
        if (fl->target_nation_id <= 0 || fl->target_nation_id == world->player_nation.id) {
            continue;
        }

        int same_target_rank = 0;
        for (int prev = 0; prev < f; prev++) {
            if (g_army_frontlines[prev].target_nation_id == fl->target_nation_id) {
                same_target_rank++;
            }
        }
        float offset = base_offset + (float)same_target_rank * step_offset;
        Color col = map_parse_hex_color(fl->color_hex);

        int seen_pairs[MAP_MAX_NEIGHBORS][2];
        int seen_count = 0;

        for (int i = 0; i < world->neighbor_count; i++) {
            const DbNeighbor *nb = &world->neighbors[i];
            const DbProvince *pa = world_find_province(world, nb->province_a_id);
            const DbProvince *pb = world_find_province(world, nb->province_b_id);
            if (!pa || !pb) {
                continue;
            }

            const DbProvince *p_player = NULL;
            const DbProvince *p_target = NULL;
            if (pa->controller_id == world->player_nation.id &&
                pb->controller_id == fl->target_nation_id) {
                p_player = pa;
                p_target = pb;
            } else if (pb->controller_id == world->player_nation.id &&
                       pa->controller_id == fl->target_nation_id) {
                p_player = pb;
                p_target = pa;
            } else {
                continue;
            }

            if (pair_seen(seen_pairs, seen_count, p_player->id, p_target->id)) {
                continue;
            }
            if (seen_count < MAP_MAX_NEIGHBORS) {
                seen_pairs[seen_count][0] = p_player->id < p_target->id ? p_player->id : p_target->id;
                seen_pairs[seen_count][1] = p_player->id < p_target->id ? p_target->id : p_player->id;
                seen_count++;
            }

            const MapProvinceGeo *gp = find_province_geo(geo, p_player->id);
            const MapProvinceGeo *gt = find_province_geo(geo, p_target->id);
            if (!gp || !gt || gp->vert_count < 2 || gt->vert_count < 2) {
                continue;
            }

            Vector2 pc = {(float)p_player->center_x, (float)p_player->center_y};

            for (int ei = 0; ei < gp->vert_count; ei++) {
                Vector2 a0 = gp->verts[ei];
                Vector2 a1 = gp->verts[(ei + 1) % gp->vert_count];
                for (int ej = 0; ej < gt->vert_count; ej++) {
                    Vector2 b0 = gt->verts[ej];
                    Vector2 b1 = gt->verts[(ej + 1) % gt->vert_count];
                    Vector2 s0, s1;
                    if (collinear_edge_overlap(a0, a1, b0, b1, max_dist, min_overlap, &s0, &s1)) {
                        draw_offset_front_seg(s0, s1, pc, offset, line_thick, inv_zoom, col);
                    }
                }
            }
        }
    }
}

static void draw_grid_backdrop(Rectangle wb) {
    Rectangle sea = {wb.x - 220.0f, wb.y - 160.0f, wb.width + 440.0f, wb.height + 320.0f};
    DrawRectangleRec(sea, (Color){13, 18, 25, 255});

    Color grid_col = (Color){20, 27, 36, 255};
    for (int x = -100; x <= 1500; x += 115) {
        DrawLineEx((Vector2){(float)x, sea.y}, (Vector2){(float)x, sea.y + sea.height}, 1.0f, grid_col);
    }
    for (int y = -100; y <= 1400; y += 115) {
        DrawLineEx((Vector2){sea.x, (float)y}, (Vector2){sea.x + sea.width, (float)y}, 1.0f, grid_col);
    }
    DrawRectangleLinesEx(sea, 2.0f, (Color){34, 44, 56, 255});
}

static void draw_province_polygon_outline(const MapProvinceGeo *pg, float thick, Color col) {
    for (int v = 0; v < pg->vert_count; v++) {
        Vector2 a = pg->verts[v];
        Vector2 b = pg->verts[(v + 1) % pg->vert_count];
        DrawLineEx(a, b, thick, col);
    }
}

static void draw_sea_regions(const Camera2D *camera, MapSeaZone hovered, MapSeaZone selected) {
    const Color colors[MAP_SEA_COUNT] = {
        {27, 47, 63, 255}, {25, 43, 61, 255}, {29, 51, 65, 255}, {24, 45, 59, 255}
    };
    float thickness = 1.2f / fmaxf(camera->zoom, 0.1f);
    for (int z = 0; z < MAP_SEA_COUNT; z++) {
        const MapProvinceGeo *pg = &map_sea_region((MapSeaZone)z)->geometry;
        bool active = (MapSeaZone)z == selected;
        bool hover = (MapSeaZone)z == hovered;
        Color fill = active ? (Color){42, 78, 96, 255}
                   : hover ? (Color){34, 62, 80, 255} : colors[z];
        for (int t = 0; t < pg->tri_count; t++) {
            DrawTriangle(pg->tris[t * 3], pg->tris[t * 3 + 1], pg->tris[t * 3 + 2], fill);
        }
        Color border = active ? (Color){229, 192, 123, 255}
                     : hover ? (Color){133, 186, 208, 255} : (Color){64, 94, 115, 255};
        draw_province_polygon_outline(pg, thickness * (active ? 1.8f : 1.0f), border);
    }
}

void map_render_sea_labels(const MapGeometry *geo, const Camera2D *camera,
                           MapSeaZone hovered, MapSeaZone selected,
                           bool show_superiority, const double superiority[MAP_SEA_COUNT]) {
    if (!geo || !camera) return;
    for (int z = 0; z < MAP_SEA_COUNT; z++) {
        const MapSeaRegion *region = map_sea_region((MapSeaZone)z);
        if (map_pick_sea_region(geo, region->label_position) != (MapSeaZone)z) continue;
        Vector2 pos = GetWorldToScreen2D(region->label_position, *camera);
        const char *name = i18n_t(region->name_en, region->name_ru);
        char label[192];
        if (show_superiority && superiority) {
            int pct = (int)(fmax(0.0, fmin(1.0, superiority[z])) * 100.0 + 0.5);
            snprintf(label, sizeof(label), "%s  %d%%", name, pct);
            name = label;
        }
        int fs = 12;
        int width = ui_measure_text(name, fs);
        int x = (int)pos.x - width / 2, y = (int)pos.y - ui_s(fs) / 2;
        Color color = (MapSeaZone)z == selected ? (Color){239, 209, 147, 255}
                    : (MapSeaZone)z == hovered ? (Color){187, 219, 234, 255}
                                              : (Color){119, 158, 180, 240};
        ui_draw_text(name, x + 1, y + 1, fs, (Color){10, 19, 28, 255});
        ui_draw_text(name, x, y, fs, color);
    }
}

const DbFleet *map_player_fleet(const WorldSnapshot *world, MapSeaZone zone) {
    const MapSeaRegion *region = map_sea_region(zone);
    if (!world || !region || world->player_nation.id <= 0) return NULL;
    for (int i = 0; i < world->fleet_count; i++) {
        const DbFleet *fleet = &world->fleets[i];
        if (fleet->nation_id == world->player_nation.id && strcmp(fleet->sea_zone, region->code) == 0 &&
            fleet->destroyers + fleet->battleships > 0) return fleet;
    }
    return NULL;
}

const DbNavalPort *map_player_port(const WorldSnapshot *world,int port_id) {
    if (!world || port_id<=0) return NULL;
    for (int i=0;i<world->naval_port_count;i++) if (world->naval_ports[i].province_id==port_id &&
        world->naval_ports[i].nation_id==world->player_nation.id) return &world->naval_ports[i];
    return NULL;
}

const DbFleetMovement *map_player_fleet_movement(const WorldSnapshot *world, int movement_id) {
    if (!world || movement_id <= 0) return NULL;
    for (int i = 0; i < world->fleet_movement_count; i++) {
        const DbFleetMovement *m = &world->fleet_movements[i];
        if (m->id == movement_id && m->nation_id == world->player_nation.id) return m;
    }
    return NULL;
}

// Coastal waypoints follow navigable gaps in the current province geometry.
static const Vector2 fleet_leg_0[] = {{735,495},{585,570},{560,565},{510,490},{500,485},{380,530}};
static const Vector2 fleet_leg_1[] = {{380,530},{296,708},{225,750}};
static const Vector2 fleet_leg_2[] = {{225,750},{145,770},{145,785},{100,850},{40,1000},
                                    {40,1120},{60,1180},{145,1210},{372,1118},{410,1100}};

static const Vector2 *fleet_leg_points(int edge, int *count) {
    if (edge == 0) { *count = 6; return fleet_leg_0; }
    if (edge == 1) { *count = 3; return fleet_leg_1; }
    *count = 10; return fleet_leg_2;
}

static Vector2 fleet_leg_position(int edge, bool reverse, double progress) {
    int count;
    const Vector2 *points = fleet_leg_points(edge, &count);
    float length = 0;
    for (int i = 1; i < count; i++) length += hypotf(points[i].x-points[i-1].x, points[i].y-points[i-1].y);
    float remaining = length * (float)(reverse ? 1.0 - progress : progress);
    for (int i = 1; i < count; i++) {
        float distance = hypotf(points[i].x-points[i-1].x, points[i].y-points[i-1].y);
        if (remaining <= distance && distance > 0) {
            float t = remaining / distance;
            return (Vector2){points[i-1].x + (points[i].x-points[i-1].x)*t,
                             points[i-1].y + (points[i].y-points[i-1].y)*t};
        }
        remaining -= distance;
    }
    return points[count-1];
}

static Vector2 sea_anchor(const char *code) {
    for (int z=0;z<MAP_SEA_COUNT;z++) if (strcmp(map_sea_region((MapSeaZone)z)->code,code)==0)
        return map_sea_region((MapSeaZone)z)->label_position;
    return (Vector2){0};
}

static Vector2 sea_route_position(const char *source,const char *target,double days) {
    int from=naval_route_index(source),to=naval_route_index(target);
    if (from<0 || to<0) return (Vector2){0};
    if (from==to) return sea_anchor(target);
    int direction=to>from ? 1 : -1;
    for (int current=from;current!=to;current+=direction) {
        int edge=direction>0 ? current : current-1,leg_days=naval_route_leg_days(edge);
        if (days<=leg_days || current+direction==to)
            return fleet_leg_position(edge,direction<0,fmax(0,fmin(1,days/leg_days)));
        days-=leg_days;
    }
    return sea_anchor(target);
}

static Vector2 lerp_position(Vector2 a,Vector2 b,double t) {
    float f=(float)fmax(0,fmin(1,t));
    return (Vector2){a.x+(b.x-a.x)*f,a.y+(b.y-a.y)*f};
}

Vector2 map_fleet_movement_position(const DbFleetMovement *m) {
    if (!m || m->travel_days<=0) return (Vector2){0};
    int sea_days=naval_route_days(m->from_zone,m->to_zone);
    double days=fmax(0,fmin(1,(double)m->elapsed_days/m->travel_days))*
        (sea_days+(m->from_port_id>0)+(m->destination_port_id>0));
    if (m->from_port_id>0) {
        if (days<=1) return lerp_position((Vector2){(float)m->from_port_x,(float)m->from_port_y},sea_anchor(m->from_zone),days);
        days-=1;
    }
    if (days<sea_days || m->destination_port_id<=0) return sea_route_position(m->from_zone,m->to_zone,days);
    return lerp_position(sea_anchor(m->to_zone),(Vector2){(float)m->destination_port_x,(float)m->destination_port_y},days-sea_days);
}

static int counter_s(int px) {
    return (int)((float)px * 1.2f * ui_scale() + 0.5f);
}

static int fleet_counter_width(int dd, int bb) {
    int max_count = dd > bb ? dd : bb;
    return (int)(counter_s(max_count >= 1000 ? 48 : max_count >= 100 ? 42 : 36)*1.44f+0.5f);
}

int map_collect_naval_markers(const WorldSnapshot *world, const Camera2D *camera,
                              MapNavalMarker *out, int capacity) {
    if (!world || !camera || !out || capacity <= 0 || world->player_nation.id <= 0) return 0;
    int count = 0;
    for (int z = 0; z < MAP_SEA_COUNT; z++) {
        const MapSeaRegion *region = map_sea_region((MapSeaZone)z);
        const DbFleet *own_fleet = map_player_fleet(world, (MapSeaZone)z);
        bool fleet = own_fleet != NULL;
        int battle_id = 0;
        int battle_day = -1;
        for (int b = 0; b < world->naval_battle_count; b++) {
            const DbNavalBattle *item = &world->naval_battles[b];
            if ((item->nation_a == world->player_nation.id || item->nation_b == world->player_nation.id) &&
                strcmp(item->sea_zone, region->code) == 0 && item->game_day <= world->game_day &&
                item->game_day > world->game_day - MAP_NAVAL_REPORT_DAYS &&
                (item->game_day > battle_day || (item->game_day == battle_day && item->id > battle_id))) {
                battle_id = item->id;
                battle_day = item->game_day;
            }
        }
        if (!fleet && battle_id == 0) continue;
        Vector2 anchor = GetWorldToScreen2D(region->label_position, *camera);
        float fleet_width = fleet ? (float)fleet_counter_width(own_fleet->destroyers, own_fleet->battleships) : 0;
        float fleet_height = (float)counter_s(20) * 1.5f;
        float width = fleet_width + (battle_id ? ui_s(24) : 0) + (fleet && battle_id ? ui_s(4) : 0);
        float x = anchor.x - width * 0.5f, y = anchor.y + ui_s(12);
        if (fleet && count < capacity) {
            out[count++] = (MapNavalMarker){.zone = (MapSeaZone)z,
                .bounds = {x, y, fleet_width, fleet_height}};
            x += fleet_width + ui_s(4);
        }
        if (battle_id > 0 && count < capacity) {
            out[count++] = (MapNavalMarker){.zone = (MapSeaZone)z, .battle_id = battle_id,
                .bounds = {x, y + (fleet ? (fleet_height-ui_s(22))*0.5f : 0), (float)ui_s(24), (float)ui_s(22)}};
        }
    }
    for (int p=0;p<world->naval_port_count && count<capacity;p++) {
        const DbNavalPort *port=&world->naval_ports[p];
        if (port->nation_id!=world->player_nation.id) continue;
        int dd=0,bb=0;
        for (int n=0;n<world->naval_ship_count;n++) if (world->naval_ships[n].port_id==port->province_id) {
            if (strcmp(world->naval_ships[n].ship_type,"BATTLESHIP")==0) bb++; else dd++;
        }
        if (!dd && !bb) continue;
        MapSeaZone zone=MAP_SEA_NONE;
        for (int z=0;z<MAP_SEA_COUNT;z++) if (strcmp(map_sea_region((MapSeaZone)z)->code,port->sea_zone)==0) zone=(MapSeaZone)z;
        if (zone==MAP_SEA_NONE) continue;
        Vector2 anchor=GetWorldToScreen2D((Vector2){(float)port->x,(float)port->y},*camera);
        float width=(float)fleet_counter_width(dd,bb),height=counter_s(20)*1.5f;
        out[count++]=(MapNavalMarker){.zone=zone,.port_id=port->province_id,
            .bounds={anchor.x-width*0.5f,anchor.y-height-ui_s(8),width,height}};
    }
    for (int i = 0; i < world->fleet_movement_count && count < capacity; i++) {
        const DbFleetMovement *m = &world->fleet_movements[i];
        if (m->nation_id != world->player_nation.id || m->destroyers + m->battleships <= 0) continue;
        MapSeaZone destination = MAP_SEA_NONE;
        for (int z = 0; z < MAP_SEA_COUNT; z++) {
            if (strcmp(map_sea_region((MapSeaZone)z)->code, m->to_zone) == 0) destination = (MapSeaZone)z;
        }
        if (destination == MAP_SEA_NONE) continue;
        Vector2 anchor = GetWorldToScreen2D(map_fleet_movement_position(m), *camera);
        float width = (float)fleet_counter_width(m->destroyers, m->battleships);
        float height = counter_s(20)*1.5f;
        Rectangle bounds = {anchor.x - width*0.5f, anchor.y - height*0.5f, width, height};
        for (int n = 0; n < count; n++) {
            if (CheckCollisionRecs(bounds, out[n].bounds)) {
                bounds.y = out[n].bounds.y + out[n].bounds.height + ui_s(3);
                n = -1;
            }
        }
        out[count++] = (MapNavalMarker){.zone = destination, .movement_id = m->id, .bounds = bounds};
    }
    return count;
}

bool map_pick_naval_marker(const WorldSnapshot *world, const Camera2D *camera,
                           Vector2 screen_pos, MapNavalMarker *out) {
    if (!out) return false;
    MapNavalMarker markers[MAP_MAX_NAVAL_MARKERS];
    int count = map_collect_naval_markers(world, camera, markers, MAP_MAX_NAVAL_MARKERS);
    for (int i = count - 1; i >= 0; i--) {
        if (CheckCollisionPointRec(screen_pos, markers[i].bounds)) {
            *out = markers[i];
            return true;
        }
    }
    return false;
}

static void draw_fleet_ship(Rectangle area, bool battleship, Color foreground) {
    if (!battleship) {
        area.y+=area.height*0.36f;
        area.height*=0.64f;
    }
    float width=area.width*(battleship ? 1.0f : 0.76f);
    float x=area.x+(area.width-width)*0.5f;
    float deck=area.y+area.height*0.68f, hull=area.height*(battleship ? 0.23f : 0.18f);
    float line=fmaxf(1.0f,ui_scale());
    Color steel={foreground.r,foreground.g,foreground.b,230};
    Color shadow={18,29,37,255};
    Vector2 stern={x,deck}, keel_l={x+width*0.13f,deck+hull};
    Vector2 keel_r={x+width*0.87f,deck+hull}, bow={x+width,deck};
    DrawTriangle(stern,keel_l,keel_r,steel);
    DrawTriangle(stern,keel_r,bow,steel);
    DrawLineEx(stern,bow,line,foreground);
    DrawLineEx(keel_l,keel_r,line,shadow);
    // Stepped bridge, wheelhouse windows and funnels distinguish the silhouette.
    Rectangle bridge={x+width*0.33f,deck-area.height*0.22f,width*0.31f,area.height*0.22f};
    DrawRectangleRec(bridge,steel);
    DrawRectangleRec((Rectangle){bridge.x+width*0.05f,bridge.y-area.height*0.10f,width*0.18f,area.height*0.10f},foreground);
    for (int w=0;w<3;w++) {
        DrawRectangleRec((Rectangle){bridge.x+line+w*width*0.075f,bridge.y+line,
                                     fmaxf(line,width*0.04f),line},shadow);
    }
    int funnels=battleship ? 2 : 1;
    for (int f=0;f<funnels;f++) {
        float fx=x+width*(0.39f+f*0.14f);
        DrawRectangleRec((Rectangle){fx,bridge.y-area.height*0.16f,width*0.08f,area.height*0.17f},steel);
        DrawLineEx((Vector2){fx,bridge.y-area.height*0.16f},
                   (Vector2){fx+width*0.08f,bridge.y-area.height*0.16f},line,foreground);
    }
    float mast=x+width*0.61f, mast_top=area.y+area.height*0.08f;
    DrawLineEx((Vector2){mast,mast_top},(Vector2){mast,deck},line,foreground);
    DrawLineEx((Vector2){mast-width*0.10f,mast_top+area.height*0.12f},
               (Vector2){mast+width*0.10f,mast_top+area.height*0.12f},line,foreground);
    DrawTriangle((Vector2){mast,mast_top},(Vector2){mast,mast_top+area.height*0.10f},
                 (Vector2){mast+width*0.14f,mast_top+area.height*0.04f},foreground);
    int turrets=battleship ? 2 : 1;
    for (int t=0;t<turrets;t++) {
        float tx=x+width*(t==0 ? 0.76f : 0.13f);
        DrawRectangleRec((Rectangle){tx,deck-area.height*0.12f,width*0.12f,area.height*0.12f},foreground);
        int barrels=battleship ? 2 : 1;
        for (int gun=0;gun<barrels;gun++) {
            float gy=deck-area.height*0.10f+gun*line*1.5f;
            DrawLineEx((Vector2){tx+width*0.06f,gy},
                       (Vector2){tx+width*(t==0 ? 0.22f : -0.10f),gy},line,foreground);
        }
    }
    for (int w=0;w<3;w++) {
        float wx=x+width*(0.04f+w*0.33f);
        DrawLineEx((Vector2){wx,deck+hull+line*2},
                   (Vector2){wx+width*0.20f,deck+hull+line*2},line,(Color){88,124,143,190});
    }
}

void map_render_naval_markers(const WorldSnapshot *world, const Camera2D *camera,
                              MapSeaZone selected_fleet, int selected_port_id, int selected_movement_id, int selected_battle_id) {
    if (!world || !camera) return;
    MapNavalMarker markers[MAP_MAX_NAVAL_MARKERS];
    int count = map_collect_naval_markers(world, camera, markers, MAP_MAX_NAVAL_MARKERS);
    const DbFleetMovement *selected_move = map_player_fleet_movement(world, selected_movement_id);
    if (selected_move) {
        int from = naval_route_index(selected_move->from_zone), to = naval_route_index(selected_move->to_zone);
        int direction = to > from ? 1 : -1;
        if (from >= 0 && to >= 0) for (int leg = from; leg != to; leg += direction) {
            int edge = direction > 0 ? leg : leg-1, point_count;
            const Vector2 *points = fleet_leg_points(edge,&point_count);
            for (int p = 1; p < point_count; p++) {
                Vector2 a=GetWorldToScreen2D(points[p-1],*camera), b=GetWorldToScreen2D(points[p],*camera);
                DrawLineEx(a,b,(float)ui_s(2),(Color){176,183,135,180});
            }
        }
    }
    if (selected_move) {
        if (selected_move->from_port_id>0) {
            Vector2 a=GetWorldToScreen2D((Vector2){(float)selected_move->from_port_x,(float)selected_move->from_port_y},*camera);
            Vector2 b=GetWorldToScreen2D(sea_anchor(selected_move->from_zone),*camera);
            DrawLineEx(a,b,(float)ui_s(2),(Color){176,183,135,180});
        }
        if (selected_move->destination_port_id>0) {
            Vector2 a=GetWorldToScreen2D(sea_anchor(selected_move->to_zone),*camera);
            Vector2 b=GetWorldToScreen2D((Vector2){(float)selected_move->destination_port_x,(float)selected_move->destination_port_y},*camera);
            DrawLineEx(a,b,(float)ui_s(2),(Color){176,183,135,180});
        }
    }
    Color nation = map_parse_hex_color(world->player_nation.color_hex);
    for (int i = 0; i < count; i++) {
        const MapNavalMarker *marker = &markers[i];
        Rectangle r = marker->bounds;
        bool battle = marker->battle_id > 0;
        bool active = battle ? marker->battle_id == selected_battle_id
                    : marker->movement_id > 0 ? marker->movement_id == selected_movement_id
                    : selected_movement_id == 0 && marker->zone == selected_fleet && marker->port_id==selected_port_id;
        DrawRectangleRec(r, battle ? (Color){65, 36, 34, 245}
                                  : active ? (Color){31, 53, 43, 245} : (Color){21, 33, 43, 245});
        DrawRectangleLinesEx(r, active ? 2.0f : 1.0f,
            active ? (battle ? (Color){229, 192, 123, 255} : (Color){132, 210, 140, 255})
                   : (Color){100, 145, 169, 255});
        float x = r.x + ui_s(5), y = r.y + ui_s(5);
        Color fg = battle ? (Color){231, 167, 127, 255} : (Color){212, 225, 233, 255};
        if (battle) {
            DrawLineEx((Vector2){x, y}, (Vector2){x + ui_s(14), y + ui_s(12)}, (float)ui_s(3), fg);
            DrawLineEx((Vector2){x + ui_s(14), y}, (Vector2){x, y + ui_s(12)}, (float)ui_s(3), fg);
            DrawCircleV((Vector2){x + ui_s(2), y + ui_s(11)}, (float)ui_s(2), fg);
            DrawCircleV((Vector2){x + ui_s(12), y + ui_s(11)}, (float)ui_s(2), fg);
        } else {
            const DbFleetMovement *movement = map_player_fleet_movement(world, marker->movement_id);
            const DbFleet *fleet = movement ? NULL : map_player_fleet(world, marker->zone);
            int dd = movement ? movement->destroyers : fleet ? fleet->destroyers : 0;
            int bb = movement ? movement->battleships : fleet ? fleet->battleships : 0;
            double port_hp=0; int port_ships=0;
            if (marker->port_id>0) {
                dd=bb=0;
                for (int n=0;n<world->naval_ship_count;n++) if (world->naval_ships[n].port_id==marker->port_id) {
                    const DbNavalShip *ship=&world->naval_ships[n];
                    if (strcmp(ship->ship_type,"BATTLESHIP")==0) bb++; else dd++;
                    port_hp+=ship->hp; port_ships++;
                }
            }
            DrawRectangleRec((Rectangle){r.x, r.y, (float)counter_s(3), r.height}, nation);
            int max_count=dd>bb ? dd : bb;
            float number_width=(float)ui_s(max_count>=1000 ? 30 : max_count>=100 ? 24 : 20);
            Rectangle numbers={r.x+r.width-counter_s(2)-number_width,r.y+counter_s(2),
                               number_width,r.height-counter_s(4)};
            Rectangle ship_area={r.x+counter_s(5),r.y+counter_s(3),
                                  numbers.x-r.x-counter_s(8),r.height-counter_s(7)};
            draw_fleet_ship(ship_area,bb>0,fg);
            DrawRectangleRec(numbers, (Color){174,170,155,255});
            DrawRectangleRec((Rectangle){numbers.x,numbers.y,numbers.width,numbers.height*0.5f},
                             (Color){194,174,128,255});
            const int values[] = {bb > 0 ? bb : 0, dd > 0 ? dd : 0};
            for (int row = 0; row < 2; row++) {
                char number[16]; snprintf(number,sizeof(number),"%d",values[row]);
                int fs = 14;
                while (fs > 11 && ui_measure_text(number,fs)+ui_s(2)>numbers.width) fs--;
                float row_height = numbers.height*0.5f;
                int tx=(int)(numbers.x+(numbers.width-ui_measure_text(number,fs))*0.5f);
                int ty=(int)(numbers.y+row*row_height+(row_height-ui_s(fs))*0.5f);
                ui_draw_text(number,tx,ty,fs,(Color){16,20,26,255});
                if (row==0) ui_draw_text(number,tx+1,ty,fs,(Color){37,32,19,255});
            }
            if (marker->port_id>0 && port_ships>0) {
                Rectangle repair={r.x+1,r.y+r.height-ui_s(2),(r.width-2)*(float)(port_hp/port_ships/100.0),(float)ui_s(1)};
                if (repair.width>0) DrawRectangleRec(repair,(Color){132,210,140,255});
            }
            if (movement && movement->travel_days > 0) {
                Rectangle progress = {r.x+1,r.y+r.height-ui_s(2),r.width-2,(float)ui_s(1)};
                DrawRectangleRec(progress,(Color){50,65,68,255});
                progress.width *= (float)movement->elapsed_days/movement->travel_days;
                if (progress.width > 0) DrawRectangleRec(progress,(Color){132,210,140,255});
            }
        }
    }
}

static void draw_capital_star(Vector2 pos, float r, Color fill, Color border) {
    DrawCircleV(pos, r + 1.4f, border);
    DrawCircleV(pos, r, fill);
    DrawPoly(pos, 4, r * 0.62f, 45.0f, (Color){20, 23, 28, 255});
}

typedef enum {
    MAP_RES_OIL = 0,
    MAP_RES_STEEL,
    MAP_RES_RUBBER,
    MAP_RES_FOOD
} MapResIcon;

static void draw_map_resource_icon(MapResIcon type, float x, float y, float size) {
    float cx = x + size * 0.5f;
    float cy = y + size * 0.5f;
    float r = size * 0.42f;
    switch (type) {
        case MAP_RES_OIL: {
            Color col = (Color){214, 142, 62, 255};
            DrawCircle((int)cx, (int)(y + size * 0.62f), size * 0.28f, col);
            DrawTriangle(
                (Vector2){cx - size * 0.25f, y + size * 0.56f},
                (Vector2){cx + size * 0.25f, y + size * 0.56f},
                (Vector2){cx, y + size * 0.12f}, col);
            DrawCircle((int)(cx - size * 0.08f), (int)(y + size * 0.60f),
                       size * 0.07f, (Color){248, 215, 148, 210});
            break;
        }
        case MAP_RES_STEEL: {
            Color top = (Color){188, 200, 214, 255};
            Color bot = (Color){118, 132, 148, 255};
            DrawRectangle((int)(x + size * 0.12f), (int)(y + size * 0.20f),
                          (int)(size * 0.76f), (int)(size * 0.18f), top);
            DrawRectangle((int)(x + size * 0.32f), (int)(y + size * 0.38f),
                          (int)(size * 0.36f), (int)(size * 0.28f), bot);
            DrawRectangle((int)(x + size * 0.12f), (int)(y + size * 0.66f),
                          (int)(size * 0.76f), (int)(size * 0.18f), top);
            break;
        }
        case MAP_RES_RUBBER: {
            Color outer = (Color){78, 178, 118, 255};
            Color inner = (Color){44, 112, 72, 255};
            Color hi = (Color){164, 230, 186, 220};
            DrawPoly((Vector2){cx, cy}, 4, r * 1.02f, 45.0f, outer);
            DrawPoly((Vector2){cx, cy}, 4, r * 0.58f, 45.0f, inner);
            DrawCircle((int)(cx - size * 0.08f), (int)(cy - size * 0.08f), size * 0.08f, hi);
            break;
        }
        case MAP_RES_FOOD: {
            Color col = (Color){222, 198, 108, 255};
            DrawLineEx((Vector2){cx - size * 0.18f, y + size * 0.86f},
                       (Vector2){cx + size * 0.22f, y + size * 0.16f}, 2.0f, col);
            DrawCircle((int)(cx - size * 0.04f), (int)(y + size * 0.60f), size * 0.11f, col);
            DrawCircle((int)(cx + size * 0.12f), (int)(y + size * 0.44f), size * 0.11f, col);
            DrawCircle((int)(cx - size * 0.16f), (int)(y + size * 0.44f), size * 0.10f, col);
            DrawCircle((int)(cx + size * 0.04f), (int)(y + size * 0.26f), size * 0.10f, col);
            break;
        }
    }
}

static bool unit_is_selected(int unit_id, const int *selected_unit_ids, int selected_unit_count) {
    for (int i = 0; i < selected_unit_count; i++) {
        if (selected_unit_ids[i] == unit_id) {
            return true;
        }
    }
    return false;
}


MapUnitType map_unit_type(const DbUnit *unit) {
    if (!unit) return MAP_UNIT_UNKNOWN;
    if (strstr(unit->template_name, "Mountain")) return MAP_UNIT_MOUNTAIN;
    if (strstr(unit->template_name, "Garrison")) return MAP_UNIT_GARRISON;
    if (unit->req_tank > 0 || strstr(unit->template_name, "Panzer") ||
        strstr(unit->template_name, "Tank")) return MAP_UNIT_ARMOR;
    if (unit->req_truck > 0 || strstr(unit->template_name, "Motorized")) return MAP_UNIT_MOTORIZED;
    return MAP_UNIT_INFANTRY;
}

static int compare_counters(const void *a, const void *b) {
    const MapUnitCounter *ca = a, *cb = b;
    if (ca->nation_id != cb->nation_id) return ca->nation_id < cb->nation_id ? -1 : 1;
    return (int)ca->type - (int)cb->type;
}

static double unit_stat_fraction(double value, double maximum) {
    if (maximum <= 0.0) return 0.0;
    return fmax(0.0, fmin(1.0, value / maximum));
}

int map_collect_unit_counters(const WorldSnapshot *world, const Camera2D *camera,
                              MapUnitCounter *out, int capacity) {
    if (!world || !camera || !out || capacity <= 0) return 0;
    int count = 0;
    for (int p = 0; p < world->province_count; p++) {
        const DbProvince *province = &world->provinces[p];
        int intel = world_province_intel(world, province->id);
        int first = count;
        for (int u = 0; u < world->unit_count; u++) {
            const DbUnit *unit = &world->units[u];
            if (unit->province_id != province->id) continue;
            bool friendly = world_is_friendly_nation(world, unit->nation_id);
            if (!friendly && intel < 2 &&
                !(intel == 1 && world_is_enemy_nation(world, unit->nation_id))) continue;
            bool masked = !friendly && intel < 2;
            MapUnitType type = masked ? MAP_UNIT_UNKNOWN : map_unit_type(unit);
            int g = first;
            for (; g < count; g++) {
                if (out[g].nation_id == unit->nation_id && out[g].type == type) break;
            }
            if (g == count) {
                if (count >= capacity) continue;
                out[count++] = (MapUnitCounter){
                    .province_id = province->id, .nation_id = unit->nation_id,
                    .type = type, .masked = masked
                };
            }
            out[g].count++;
            out[g].encircled_count += unit->is_encircled != 0;
            out[g].moving_count += unit->target_province_id > 0;
            out[g].has_army |= unit->army_id > 0;
            if (!masked) {
                out[g].org_fraction += unit_stat_fraction(unit->org, unit->max_org);
                out[g].hp_fraction += unit_stat_fraction(unit->hp, unit->max_hp);
            }
        }
        int groups = count - first;
        if (groups == 0) continue;
        qsort(out + first, (size_t)groups, sizeof(*out), compare_counters);
        Vector2 center = GetWorldToScreen2D((Vector2){(float)province->center_x,
                                                     (float)province->center_y}, *camera);
        int width_px = 36;
        for (int g = first; g < count; g++) {
            out[g].org_fraction /= out[g].count;
            out[g].hp_fraction /= out[g].count;
            // Keep rare three/four-digit counts readable, with aligned stack edges.
            int needed = out[g].count >= 1000 ? 48 : out[g].count >= 100 ? 42 : 36;
            if (needed > width_px) width_px = needed;
        }
        float width = (float)counter_s(width_px), height = (float)counter_s(20), gap = (float)counter_s(2);
        float top = center.y - (height * groups + gap * (groups - 1)) * 0.5f;
        for (int g = 0; g < groups; g++) {
            out[first + g].bounds = (Rectangle){center.x - width * 0.5f,
                                                top + g * (height + gap), width, height};
        }
    }
    return count;
}

bool map_pick_unit_counter(const WorldSnapshot *world, const Camera2D *camera,
                           Vector2 screen_pos, MapUnitCounter *out) {
    if (!out) return false;
    MapUnitCounter counters[MAP_MAX_UNITS];
    int count = map_collect_unit_counters(world, camera, counters, MAP_MAX_UNITS);
    // Later counters are painted over earlier ones.
    for (int i = count - 1; i >= 0; i--) {
        if (CheckCollisionPointRec(screen_pos, counters[i].bounds)) {
            *out = counters[i];
            return true;
        }
    }
    return false;
}

int map_select_counter_units(const WorldSnapshot *world, const MapUnitCounter *counter,
                             int *out_ids, int capacity) {
    if (!world || !counter || !out_ids || capacity <= 0 || counter->masked ||
        counter->nation_id != world->player_nation.id) return 0;
    int count = 0;
    for (int i = 0; i < world->unit_count && count < capacity; i++) {
        const DbUnit *unit = &world->units[i];
        if (unit->province_id == counter->province_id && unit->nation_id == counter->nation_id &&
            map_unit_type(unit) == counter->type) out_ids[count++] = unit->id;
    }
    return count;
}

static void draw_unit_symbol(MapUnitType type, Rectangle r, Color color) {
    float x = r.x, y = r.y, w = r.width, h = r.height;
    float line = fmaxf(1.0f, (float)counter_s(1));
    switch (type) {
        case MAP_UNIT_ARMOR:
            DrawRectangleRoundedLinesEx((Rectangle){x, y + h * 0.42f, w, h * 0.46f},
                                         0.7f, 6, line, color);
            DrawRectangleRec((Rectangle){x + w * 0.28f, y + h * 0.20f, w * 0.4f, h * 0.3f}, color);
            DrawLineEx((Vector2){x + w * 0.55f, y + h * 0.27f},
                       (Vector2){x + w, y + h * 0.27f}, line * 1.5f, color);
            break;
        case MAP_UNIT_MOTORIZED:
            DrawRectangleRec((Rectangle){x, y + h * 0.18f, w * 0.57f, h * 0.45f}, color);
            DrawRectangleLinesEx((Rectangle){x + w * 0.59f, y + h * 0.32f, w * 0.4f, h * 0.31f}, line, color);
            DrawCircleV((Vector2){x + w * 0.22f, y + h * 0.8f}, h * 0.14f, color);
            DrawCircleV((Vector2){x + w * 0.8f, y + h * 0.8f}, h * 0.14f, color);
            break;
        case MAP_UNIT_MOUNTAIN:
            DrawLineEx((Vector2){x, y + h}, (Vector2){x + w * 0.38f, y}, line, color);
            DrawLineEx((Vector2){x + w * 0.38f, y}, (Vector2){x + w * 0.72f, y + h}, line, color);
            DrawLineEx((Vector2){x + w * 0.56f, y + h * 0.55f}, (Vector2){x + w * 0.75f, y + h * 0.2f}, line, color);
            DrawLineEx((Vector2){x + w * 0.75f, y + h * 0.2f}, (Vector2){x + w, y + h}, line, color);
            break;
        case MAP_UNIT_GARRISON: {
            Vector2 a = {x + w * 0.12f, y}, b = {x + w * 0.88f, y};
            Vector2 c = {b.x, y + h * 0.6f}, d = {x + w * 0.5f, y + h};
            Vector2 e = {a.x, c.y};
            DrawLineEx(a, b, line, color); DrawLineEx(b, c, line, color);
            DrawLineEx(c, d, line, color); DrawLineEx(d, e, line, color);
            DrawLineEx(e, a, line, color);
            break;
        }
        case MAP_UNIT_INFANTRY:
            DrawLineEx((Vector2){x, y}, (Vector2){x + w, y + h}, line * 1.5f, color);
            DrawLineEx((Vector2){x + w, y}, (Vector2){x, y + h}, line * 1.5f, color);
            break;
        default:
            ui_draw_text("?", (int)x + counter_s(4), (int)y, 13, color);
            break;
    }
}

static void draw_unit_counter(const MapUnitCounter *counter, const WorldSnapshot *world,
                               const int *selected_ids, int selected_count) {
    bool selected = false;
    if (!counter->masked) {
        for (int u = 0; u < world->unit_count; u++) {
            const DbUnit *unit = &world->units[u];
            if (unit->province_id == counter->province_id && unit->nation_id == counter->nation_id &&
                map_unit_type(unit) == counter->type && unit_is_selected(unit->id, selected_ids, selected_count)) {
                selected = true;
                break;
            }
        }
    }
    Rectangle box = counter->bounds;
    const DbNation *nation = world_find_nation(world, counter->nation_id);
    Color nation_color = nation ? map_parse_hex_color(nation->color_hex) : (Color){80, 86, 94, 255};
    Color outline = counter->masked ? (Color){215, 118, 86, 235}
                  : counter->encircled_count ? (Color){215, 78, 78, 255}
                  : counter->moving_count ? (Color){132, 196, 138, 255}
                  : (Color){135, 146, 160, 220};
    if (selected) {
        DrawRectangleLinesEx((Rectangle){box.x - 2, box.y - 2, box.width + 4, box.height + 4},
                             1.5f, (Color){132, 210, 140, 255});
    }
    DrawRectangleRec(box, selected ? (Color){32, 52, 40, 248} : (Color){20, 24, 30, 242});
    DrawRectangleRec((Rectangle){box.x, box.y, (float)counter_s(3), box.height}, nation_color);
    DrawRectangleLinesEx(box, 1.0f, outline);
    Color foreground = counter->masked ? (Color){236, 186, 146, 255} : (Color){229, 233, 240, 255};
    draw_unit_symbol(counter->type, (Rectangle){box.x + counter_s(5), box.y + counter_s(2),
                                               (float)counter_s(11), (float)counter_s(10)}, foreground);
    // Keep the count readable without a bright panel competing with the map.
    Rectangle count_box = {box.x + counter_s(19), box.y + counter_s(1),
                           box.width - counter_s(21), (float)counter_s(12)};
    DrawRectangleRec(count_box, (Color){174, 170, 155, 255});
    char number[16];
    snprintf(number, sizeof(number), "%d", counter->count);
    int number_size = 14;
    while (number_size > 13 && ui_measure_text(number, number_size) + counter_s(2) > count_box.width) {
        number_size--;
    }
    int text_width = ui_measure_text(number, number_size);
    int tx = (int)(count_box.x + (count_box.width - text_width) * 0.5f);
    int ty = (int)(count_box.y + (count_box.height - ui_s(number_size)) * 0.5f);
    Color number_color = {16, 20, 26, 255};
    ui_draw_text(number, tx, ty, number_size, number_color);
    ui_draw_text(number, tx + 1, ty, number_size, number_color);
    if (counter->has_army && !counter->masked) {
        DrawRectangleRec((Rectangle){box.x + counter_s(15), box.y + 1,
                                      (float)counter_s(2), (float)counter_s(2)}, (Color){229, 192, 123, 255});
    }
    if (!counter->masked) {
        Rectangle org_bar = {box.x + counter_s(4), box.y + box.height - counter_s(6),
                              box.width - counter_s(6), (float)counter_s(2)};
        Rectangle hp_bar = org_bar;
        hp_bar.y = box.y + box.height - counter_s(3);
        DrawRectangleRec(org_bar, (Color){42, 48, 48, 255});
        DrawRectangleRec(hp_bar, (Color){48, 44, 38, 255});
        org_bar.width *= (float)counter->org_fraction;
        hp_bar.width *= (float)counter->hp_fraction;
        if (org_bar.width > 0) DrawRectangleRec(org_bar, (Color){91, 157, 112, 255});
        if (hp_bar.width > 0) DrawRectangleRec(hp_bar, (Color){190, 158, 92, 255});
    }
}

static void draw_movement_arrow(Vector2 from, Vector2 to, double progress,
                                bool is_attack, float inv_zoom) {
    Vector2 diff = {to.x - from.x, to.y - from.y};
    float len = hypotf(diff.x, diff.y);
    if (len < 6.0f) {
        return;
    }
    Vector2 dir = {diff.x / len, diff.y / len};
    Vector2 perp = {-dir.y, dir.x};

    Vector2 start = {from.x + dir.x * 12.0f, from.y + dir.y * 12.0f};
    Vector2 end   = {to.x - dir.x * 14.0f, to.y - dir.y * 14.0f};
    Vector2 cur   = {
        start.x + (end.x - start.x) * (float)(progress < 0.0 ? 0.0 : (progress > 1.0 ? 1.0 : progress)),
        start.y + (end.y - start.y) * (float)(progress < 0.0 ? 0.0 : (progress > 1.0 ? 1.0 : progress))
    };

    Color bg_col = is_attack ? (Color){145, 58, 52, 160} : (Color){62, 112, 86, 160};
    Color fg_col = is_attack ? (Color){230, 108, 86, 240} : (Color){142, 212, 152, 240};

    float thick = 2.6f * inv_zoom;
    if (thick < 1.6f) thick = 1.6f;
    if (thick > 4.0f) thick = 4.0f;

    DrawLineEx(start, end, thick, bg_col);
    DrawLineEx(start, cur, thick * 1.25f, fg_col);

    float head = 7.0f * inv_zoom;
    if (head < 5.0f) head = 5.0f;
    if (head > 10.0f) head = 10.0f;
    Vector2 tip = end;
    Vector2 left = {end.x - dir.x * head + perp.x * head * 0.55f,
                    end.y - dir.y * head + perp.y * head * 0.55f};
    Vector2 right = {end.x - dir.x * head - perp.x * head * 0.55f,
                     end.y - dir.y * head - perp.y * head * 0.55f};
    DrawLineEx(tip, left, thick, fg_col);
    DrawLineEx(tip, right, thick, fg_col);
}

void map_render_world(const MapGeometry *geo,
                      const WorldSnapshot *world,
                      const Camera2D *camera,
                      MapMode mode,
                      int hovered_province_id,
                      int selected_province_id,
                      bool show_seas,
                      MapSeaZone hovered_sea,
                      MapSeaZone selected_sea,
                      const int *selected_unit_ids,
                      int selected_unit_count) {
    if (!geo || !world || !camera) {
        return;
    }

    g_last_map_mode = mode;
    g_seas_visible=show_seas;

    draw_grid_backdrop(geo->world_bounds);
    if (show_seas) draw_sea_regions(camera, hovered_sea, selected_sea);

    float inv_zoom = 1.0f / (camera->zoom > 0.1f ? camera->zoom : 1.0f);
    float border_thick = 1.15f * inv_zoom;
    if (border_thick < 0.7f) border_thick = 0.7f;
    if (border_thick > 2.0f) border_thick = 2.0f;

    float halo_thick = 8.0f * inv_zoom;
    if (halo_thick < 4.0f) halo_thick = 4.0f;
    if (halo_thick > 12.0f) halo_thick = 12.0f;
    for (int i = 0; i < geo->geo_count; i++) {
        draw_province_polygon_outline(&geo->geos[i], halo_thick, (Color){22, 36, 52, 220});
    }

    for (int i = 0; i < geo->geo_count; i++) {
        const MapProvinceGeo *pg = &geo->geos[i];
        const DbProvince *prov = &world->provinces[i];
        const DbNation *ctrl = world_find_nation(world, prov->controller_id);

        Color fill = ctrl ? map_parse_hex_color(ctrl->color_hex) : (Color){70, 74, 80, 255};
        fill = terrain_tint(fill, prov->terrain);

        if (g_build_mode[0] != '\0') {
            if (prov->controller_id == world->player_nation.id) {
                fill = build_mode_can_build(world, prov, g_build_mode)
                           ? (Color){52, 128, 76, 255}
                           : (Color){126, 56, 58, 255};
            } else {
                fill = (Color){30, 34, 40, 255};
            }
        } else if (mode == MAP_MODE_SUPPLY) {
            if (prov->controller_id == world->player_nation.id) {
                const DbProvinceSupply *ps = world_find_supply(world, prov->id);
                if (!ps || ps->hops < 0 || ps->ratio <= 0.001) {
                    fill = (Color){138, 46, 52, 255};
                } else if (ps->ratio < 0.50) {
                    fill = (Color){154, 82, 42, 255};
                } else if (ps->ratio < 0.85) {
                    fill = (Color){138, 122, 54, 255};
                } else {
                    fill = (Color){46, 102, 82, 255};
                }
                if (prov->has_supply_hub || prov->id == world->player_nation.capital_province_id) {
                    fill = adjust_color(fill, 14);
                }
            } else {
                fill = (Color){36, 41, 48, 255};
            }
        } else if (mode == MAP_MODE_ESCALATION) {
            int reg_id = db_province_region_id(prov->id);
            double lvl = 0.0;
            for (int r = 0; r < world->escalation_region_count; r++) {
                if (world->escalation_regions[r].id == reg_id) {
                    lvl = world->escalation_regions[r].level;
                    break;
                }
            }
            if (lvl >= 70.0)      fill = (Color){150, 50, 50, 255};
            else if (lvl >= 45.0) fill = (Color){152, 92, 48, 255};
            else if (lvl >= 20.0) fill = (Color){114, 108, 58, 255};
            else                  fill = (Color){46, 58, 70, 255};
        } else if (mode == MAP_MODE_RESOURCES) {
            fill = resource_mode_color(prov);
        } else if (mode == MAP_MODE_NAVY) {
            if (prov->has_port) {
                fill = (Color){44, 122, 168, 255};
            } else if (prov->is_coastal) {
                fill = (Color){38, 74, 108, 255};
            } else {
                fill = (Color){32, 36, 44, 255};
            }
        } else if (mode == MAP_MODE_AIR) {
            int reg_id = db_province_region_id(prov->id);
            double asup = (reg_id >= 1 && reg_id <= 4) ? g_air_sup[reg_id - 1] : 0.5;
            if (asup >= 0.60)      fill = (Color){44, 118, 66, 255};
            else if (asup <= 0.40) fill = (Color){136, 46, 46, 255};
            else                   fill = (Color){118, 108, 48, 255};
            if (prov->airfield_level > 0) fill = adjust_color(fill, 18);
        }

        if (mode == MAP_MODE_POLITICAL && world->player_nation.id > 0 &&
            world_province_intel(world, prov->id) == 0) {
            fill = adjust_color(fill, -15);
        }

        if (prov->id == selected_province_id) {
            fill = adjust_color(fill, 24);
        } else if (prov->id == hovered_province_id) {
            fill = adjust_color(fill, 14);
        }

        for (int t = 0; t < pg->tri_count; t++) {
            int base = t * 3;
            DrawTriangle(pg->tris[base + 0], pg->tris[base + 1], pg->tris[base + 2], fill);
        }

        if (prov->owner_id != prov->controller_id && mode == MAP_MODE_POLITICAL) {
            const DbNation *own = world_find_nation(world, prov->owner_id);
            if (own) {
                draw_province_polygon_outline(pg, border_thick * 1.4f,
                                              adjust_color(map_parse_hex_color(own->color_hex), 20));
            }
        }
    }

    for (int i = 0; i < geo->geo_count; i++) {
        draw_province_polygon_outline(&geo->geos[i], border_thick, (Color){20, 24, 30, 255});
    }

    if (mode == MAP_MODE_SUPPLY) {
        for (int i = 0; i < world->neighbor_count; i++) {
            const DbNeighbor *nb = &world->neighbors[i];
            if (nb->province_a_id >= nb->province_b_id || nb->rail_level <= 0) {
                continue;
            }
            const DbProvince *pa = world_find_province(world, nb->province_a_id);
            const DbProvince *pb = world_find_province(world, nb->province_b_id);
            if (!pa || !pb) continue;

            bool both_own = (pa->controller_id == world->player_nation.id &&
                             pb->controller_id == world->player_nation.id);
            if (!both_own &&
                world_province_intel(world, pa->id) < 1 &&
                world_province_intel(world, pb->id) < 1) {
                continue;
            }

            Vector2 va = {(float)pa->center_x, (float)pa->center_y};
            Vector2 vb = {(float)pb->center_x, (float)pb->center_y};

            int lvl = nb->rail_level;
            float base_t = both_own ? (1.4f + 0.55f * (float)lvl) : 1.15f;
            float thick = base_t * inv_zoom;
            if (thick < 1.1f) thick = 1.1f;
            if (thick > 5.5f) thick = 5.5f;

            Color rcol;
            if (!both_own) {
                rcol = (Color){96, 106, 120, 105};
            } else if (lvl >= 5) {
                rcol = (Color){242, 212, 112, 245};
            } else if (lvl >= 3) {
                rcol = (Color){222, 174, 92, 225};
            } else {
                rcol = (Color){154, 174, 198, 200};
            }

            if (both_own) {
                DrawLineEx(va, vb, thick + 1.8f * inv_zoom, (Color){16, 20, 26, 210});
            }
            DrawLineEx(va, vb, thick, rcol);

            if (both_own && camera->zoom >= 0.85f) {
                Vector2 mid = {(va.x + vb.x) * 0.5f, (va.y + vb.y) * 0.5f};
                float mr = 3.2f * inv_zoom;
                if (mr < 2.2f) mr = 2.2f;
                DrawCircleV(mid, mr, (Color){20, 24, 30, 235});
                DrawCircleLinesV(mid, mr, rcol);
            }
        }

        for (int i = 0; i < world->province_count; i++) {
            const DbProvince *prov = &world->provinces[i];
            if (!prov->has_supply_hub && prov->id != world->player_nation.capital_province_id) {
                continue;
            }
            if (prov->controller_id != world->player_nation.id &&
                world_province_intel(world, prov->id) < 2) {
                continue;
            }
            Vector2 c = {(float)prov->center_x, (float)prov->center_y};
            float hr = (prov->id == world->player_nation.capital_province_id ? 10.5f : 8.5f) * inv_zoom;
            if (hr < 6.0f) hr = 6.0f;
            if (hr > 14.0f) hr = 14.0f;
            Color hcol = (prov->id == world->player_nation.capital_province_id)
                             ? (Color){229, 192, 123, 255}
                             : (Color){82, 186, 162, 245};
            DrawPoly(c, 4, hr + 1.8f * inv_zoom, 45.0f, (Color){16, 20, 26, 240});
            DrawPoly(c, 4, hr, 45.0f, hcol);
            DrawPoly(c, 4, hr * 0.45f, 45.0f, (Color){22, 28, 34, 240});
        }
    }

    draw_army_frontlines(geo, world, inv_zoom);

    if (selected_province_id > 0) {
        const DbProvince *sel = world_find_province(world, selected_province_id);
        if (sel) {
            Vector2 sc = {(float)sel->center_x, (float)sel->center_y};
            for (int i = 0; i < world->neighbor_count; i++) {
                const DbNeighbor *nb = &world->neighbors[i];
                int other_id = 0;
                if (nb->province_a_id == selected_province_id) other_id = nb->province_b_id;
                else if (nb->province_b_id == selected_province_id) other_id = nb->province_a_id;
                if (other_id == 0) {
                    continue;
                }
                const DbProvince *other = world_find_province(world, other_id);
                if (!other) {
                    continue;
                }
                Vector2 oc = {(float)other->center_x, (float)other->center_y};
                Color link_col = nb->has_river ? (Color){82, 148, 210, 150} : (Color){205, 195, 155, 100};
                DrawLineEx(sc, oc, 1.5f * inv_zoom, link_col);
                if (nb->has_river) {
                    Vector2 mid = {(sc.x + oc.x) * 0.5f, (sc.y + oc.y) * 0.5f};
                    DrawCircleV(mid, 3.6f * inv_zoom, (Color){44, 96, 150, 220});
                    DrawCircleLinesV(mid, 3.6f * inv_zoom, (Color){160, 210, 250, 220});
                }
            }
        }
    }

    for (int i = 0; i < geo->geo_count; i++) {
        const MapProvinceGeo *pg = &geo->geos[i];
        if (pg->province_id == hovered_province_id && pg->province_id != selected_province_id) {
            draw_province_polygon_outline(pg, border_thick * 1.7f, (Color){190, 200, 215, 220});
        }
    }
    for (int i = 0; i < geo->geo_count; i++) {
        const MapProvinceGeo *pg = &geo->geos[i];
        if (pg->province_id == selected_province_id) {
            draw_province_polygon_outline(pg, border_thick * 2.4f, (Color){229, 192, 123, 255});
        }
    }

    for (int u = 0; u < world->unit_count; u++) {
        const DbUnit *unit = &world->units[u];
        if (unit->target_province_id <= 0) {
            continue;
        }
        int from_intel = world_province_intel(world, unit->province_id);
        int to_intel = world_province_intel(world, unit->target_province_id);
        if (!world_is_friendly_nation(world, unit->nation_id) &&
            from_intel < 1 && to_intel < 2) {
            continue;
        }
        const DbProvince *from = world_find_province(world, unit->province_id);
        const DbProvince *to = world_find_province(world, unit->target_province_id);
        if (!from || !to) {
            continue;
        }
        bool is_attack = (to->controller_id != unit->nation_id);
        draw_movement_arrow((Vector2){(float)from->center_x, (float)from->center_y},
                            (Vector2){(float)to->center_x, (float)to->center_y},
                            unit->move_progress, is_attack, inv_zoom);

        if (unit->nation_id == world->player_nation.id && world->waypoint_count > 0) {
            bool is_sel = unit_is_selected(unit->id, selected_unit_ids, selected_unit_count);
            Color wp_line = is_sel ? (Color){236, 204, 128, 225} : (Color){160, 198, 168, 130};
            Color wp_node = is_sel ? (Color){248, 220, 146, 240} : (Color){168, 208, 176, 155};
            float wp_thick = (is_sel ? 2.4f : 1.7f) * inv_zoom;
            if (wp_thick < 1.2f) wp_thick = 1.2f;
            if (wp_thick > 3.6f) wp_thick = 3.6f;
            float dash_len = 8.0f * inv_zoom;
            float gap_len = 5.0f * inv_zoom;
            int prev_id = unit->target_province_id;

            for (int w = 0; w < world->waypoint_count; w++) {
                const DbUnitWaypoint *wp = &world->waypoints[w];
                if (wp->unit_id != unit->id) {
                    continue;
                }
                const DbProvince *pa = world_find_province(world, prev_id);
                const DbProvince *pb = world_find_province(world, wp->province_id);
                if (pa && pb) {
                    Vector2 a = {(float)pa->center_x, (float)pa->center_y};
                    Vector2 b = {(float)pb->center_x, (float)pb->center_y};
                    Vector2 d = {b.x - a.x, b.y - a.y};
                    float dist = hypotf(d.x, d.y);
                    if (dist > 4.0f) {
                        Vector2 dir = {d.x / dist, d.y / dist};
                        for (float pos = 0.0f; pos < dist; pos += dash_len + gap_len) {
                            float seg_end = pos + dash_len;
                            if (seg_end > dist) seg_end = dist;
                            Vector2 s0 = {a.x + dir.x * pos, a.y + dir.y * pos};
                            Vector2 s1 = {a.x + dir.x * seg_end, a.y + dir.y * seg_end};
                            DrawLineEx(s0, s1, wp_thick, wp_line);
                        }
                        float nr = (is_sel ? 4.2f : 3.0f) * inv_zoom;
                        if (nr < 2.2f) nr = 2.2f;
                        if (nr > 6.0f) nr = 6.0f;
                        DrawCircleV(b, nr, wp_node);
                    }
                }
                prev_id = wp->province_id;
            }
        }
    }
}

static double unit_combat_factor(const DbUnit *u) {
    double eq = u->equip_ratio > 0.1 ? u->equip_ratio : 0.1;
    double org_f = (u->max_org > 0.0) ? (u->org / u->max_org) : 0.0;
    if (org_f < 0.0) org_f = 0.0;
    if (org_f > 1.0) org_f = 1.0;
    double hp_f = (u->max_hp > 0.0) ? (0.5 + 0.5 * (u->hp / u->max_hp)) : 0.5;
    if (hp_f < 0.5) hp_f = 0.5;
    if (hp_f > 1.0) hp_f = 1.0;
    return eq * org_f * hp_f;
}

typedef struct {
    int from_id;
    int to_id;
    int atk_nation_id;
    double atk_power;
} BattleEdge;

static void draw_battle_bubbles(const WorldSnapshot *world, const Camera2D *camera) {
    BattleEdge edges[128];
    int edge_count = 0;

    for (int u = 0; u < world->unit_count; u++) {
        const DbUnit *unit = &world->units[u];
        if (unit->target_province_id <= 0) {
            continue;
        }
        int from_intel = world_province_intel(world, unit->province_id);
        int to_intel = world_province_intel(world, unit->target_province_id);
        if (!world_is_friendly_nation(world, unit->nation_id) &&
            from_intel < 1 && to_intel < 2) {
            continue;
        }
        const DbProvince *to = world_find_province(world, unit->target_province_id);
        if (!to || to->controller_id == unit->nation_id) {
            continue;
        }

        double pwr = unit->attack * unit_combat_factor(unit);
        int idx = -1;
        for (int e = 0; e < edge_count; e++) {
            if (edges[e].from_id == unit->province_id &&
                edges[e].to_id == unit->target_province_id) {
                idx = e;
                break;
            }
        }
        if (idx >= 0) {
            edges[idx].atk_power += pwr;
        } else if (edge_count < 128) {
            edges[edge_count].from_id = unit->province_id;
            edges[edge_count].to_id = unit->target_province_id;
            edges[edge_count].atk_nation_id = unit->nation_id;
            edges[edge_count].atk_power = pwr;
            edge_count++;
        }
    }

    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    int fs = camera->zoom >= 1.35f ? 11 : 10;
    float r = (float)ui_s(fs + 4);
    if (r < 11.0f) r = 11.0f;

    for (int e = 0; e < edge_count; e++) {
        const BattleEdge *edge = &edges[e];
        const DbProvince *from = world_find_province(world, edge->from_id);
        const DbProvince *to = world_find_province(world, edge->to_id);
        if (!from || !to) {
            continue;
        }

        double total_atk_power = 0.0;
        int origin_ids[64];
        int dir_count = 0;
        for (int e2 = 0; e2 < edge_count; e2++) {
            if (edges[e2].to_id != edge->to_id) {
                continue;
            }
            total_atk_power += edges[e2].atk_power;
            int op = edges[e2].from_id;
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
        double flank_mult = 1.0 + 0.10 * (double)(dir_count > 1 ? dir_count - 1 : 0);
        if (flank_mult > 1.40) flank_mult = 1.40;
        double eff_atk_power = total_atk_power * flank_mult;

        int def_count = 0;
        double def_power = 0.0;
        bool player_is_def = false;
        for (int u = 0; u < world->unit_count; u++) {
            const DbUnit *du = &world->units[u];
            if (du->province_id != edge->to_id) {
                continue;
            }
            if (du->nation_id == edge->atk_nation_id) {
                continue;
            }
            def_count++;
            def_power += du->defense * unit_combat_factor(du);
            if (world->player_nation.id > 0 && du->nation_id == world->player_nation.id) {
                player_is_def = true;
            }
        }
        if (def_count == 0) {
            continue;
        }

        double total = eff_atk_power + def_power;
        int pct = (total > 0.0) ? (int)(100.0 * eff_atk_power / total + 0.5) : 50;
        if (pct < 1) pct = 1;
        if (pct > 99) pct = 99;
        if (player_is_def) {
            pct = 100 - pct;
        }

        Vector2 mid_w = {
            (float)((from->center_x + to->center_x) * 0.5),
            (float)((from->center_y + to->center_y) * 0.5)
        };
        Vector2 sc = GetWorldToScreen2D(mid_w, *camera);
        if (sc.x < -40.0f || sc.x > (float)sw + 40.0f ||
            sc.y < -40.0f || sc.y > (float)sh + 40.0f) {
            continue;
        }

        Color ring_col;
        if (pct < 35) {
            ring_col = (Color){215, 78, 78, 255};
        } else if (pct < 65) {
            ring_col = (Color){229, 178, 86, 255};
        } else {
            ring_col = (Color){96, 200, 122, 255};
        }

        DrawCircleV(sc, r + 2.0f, ring_col);
        DrawCircleV(sc, r - 0.5f, (Color){18, 22, 28, 245});
        DrawCircleLinesV(sc, r + 2.0f, (Color){12, 14, 18, 220});

        char buf[16];
        snprintf(buf, sizeof(buf), "%d", pct);
        int tw = ui_measure_text(buf, fs);
        int tx = (int)(sc.x - (float)tw * 0.5f);
        int ty = (int)(sc.y - (float)ui_s(fs) * 0.5f);
        ui_draw_text(buf, tx, ty, fs, ring_col);
    }
}

void map_render_labels(const WorldSnapshot *world,
                       const Camera2D *camera,
                       const int *selected_unit_ids,
                       int selected_unit_count) {
    if (!world || !camera) {
        return;
    }

    int sw = GetScreenWidth();
    int sh = GetScreenHeight();

    int prov_fs = 11;
    int cap_fs = 11;
    if (camera->zoom >= 2.25f) {
        prov_fs = 13;
        cap_fs = 13;
    } else if (camera->zoom >= 1.35f) {
        prov_fs = 12;
        cap_fs = 12;
    }

    MapUnitCounter counters[MAP_MAX_UNITS];
    int counter_count = map_collect_unit_counters(world, camera, counters, MAP_MAX_UNITS);

    for (int i = 0; i < world->province_count; i++) {
        const DbProvince *p = &world->provinces[i];
        Vector2 sc = GetWorldToScreen2D((Vector2){(float)p->center_x, (float)p->center_y}, *camera);

        if (sc.x < -160.0f || sc.x > (float)sw + 160.0f ||
            sc.y < -120.0f || sc.y > (float)sh + 120.0f) {
            continue;
        }

        bool is_capital = false;
        const DbNation *cap_nation = NULL;
        for (int n = 0; n < world->nation_count; n++) {
            if (world->nations[n].capital_province_id == p->id) {
                is_capital = true;
                cap_nation = &world->nations[n];
                break;
            }
        }

        bool show_badge = false;
        float badge_top = sc.y, badge_bot = sc.y;
        for (int c = 0; c < counter_count; c++) {
            if (counters[c].province_id != p->id) continue;
            Rectangle box = counters[c].bounds;
            if (!show_badge || box.y < badge_top) badge_top = box.y;
            if (!show_badge || box.y + box.height > badge_bot) badge_bot = box.y + box.height;
            show_badge = true;
            draw_unit_counter(&counters[c], world, selected_unit_ids, selected_unit_count);
        }

        if (is_capital) {
            float star_r = (float)ui_s(4);
            if (star_r < 3.0f) star_r = 3.0f;
            float star_y = show_badge ? (badge_top - star_r - (float)ui_s(3))
                                      : (sc.y - (float)ui_s(8));
            draw_capital_star((Vector2){sc.x, star_y}, star_r,
                              (Color){229, 192, 123, 255}, (Color){18, 21, 26, 255});

            if (cap_nation && camera->zoom >= 0.80f) {
                const char *ntag = i18n_nation_short(cap_nation->tag);
                int tag_w = ui_measure_text(ntag, cap_fs);
                int tx = (int)(sc.x - (float)tag_w * 0.5f);
                int ty = (int)(star_y - star_r - (float)ui_s(cap_fs) - (float)ui_s(3));
                ui_draw_text(ntag, tx + 1, ty + 1, cap_fs, (Color){12, 14, 18, 225});
                ui_draw_text(ntag, tx, ty, cap_fs, (Color){229, 192, 123, 245});
            }
        }

        if (camera->zoom >= 0.70f) {
            const char *pname = i18n_province_name(p->name);
            int tw = ui_measure_text(pname, prov_fs);
            int tx = (int)(sc.x - (float)tw * 0.5f);
            int ty = show_badge ? (int)(badge_bot + (float)ui_s(3))
                                : (int)(sc.y + (float)ui_s(4));
            ui_draw_text(pname, tx + 1, ty + 1, prov_fs, (Color){12, 14, 18, 225});
            ui_draw_text(pname, tx, ty, prov_fs, (Color){222, 228, 238, 230});

            if (g_build_mode[0] != '\0' && p->controller_id == world->player_nation.id) {
                char bbuf[24];
                bool can_b = build_mode_can_build(world, p, g_build_mode);
                if (strcmp(g_build_mode, "CIV") == 0 || strcmp(g_build_mode, "MIL") == 0) {
                    snprintf(bbuf, sizeof(bbuf), "%d/%d",
                             p->factories_civ + p->factories_mil + p->dockyards + queued_factory_count(world, p->id),
                             build_mode_slot_limit(p));
                } else if (strcmp(g_build_mode, "DOCKYARD") == 0) {
                    snprintf(bbuf, sizeof(bbuf), "%s", p->is_coastal ? "+DOCK" : "INLAND");
                } else if (strcmp(g_build_mode, "PORT") == 0) {
                    snprintf(bbuf, sizeof(bbuf), "%s", !p->is_coastal ? "INLAND" : (p->has_port ? "PORT" : "+PORT"));
                } else if (strcmp(g_build_mode, "AIRFIELD") == 0) {
                    snprintf(bbuf, sizeof(bbuf), "AF %d/3", p->airfield_level);
                } else if (strcmp(g_build_mode, "INFRA") == 0) {
                    snprintf(bbuf, sizeof(bbuf), "INF %d/5", p->infrastructure);
                } else if (strcmp(g_build_mode, "HUB") == 0) {
                    snprintf(bbuf, sizeof(bbuf), "%s", p->has_supply_hub ? "HUB" : "+HUB");
                } else {
                    snprintf(bbuf, sizeof(bbuf), "RAIL");
                }
                int b_fs = 10;
                int bw_t = ui_measure_text(bbuf, b_fs);
                float pw = (float)bw_t + (float)ui_s(10);
                float ph = (float)ui_s(16);
                Rectangle bpill = {sc.x - pw * 0.5f, (float)(ty + ui_s(prov_fs + 4)), pw, ph};
                DrawRectangleRounded(bpill, 0.35f, 4, (Color){18, 22, 28, 228});
                DrawRectangleRoundedLinesEx(bpill, 0.35f, 4, 1.0f,
                                            can_b ? (Color){108, 212, 132, 230}
                                                  : (Color){214, 96, 96, 220});
                ui_draw_text(bbuf,
                             (int)(bpill.x + (pw - (float)bw_t) * 0.5f),
                             (int)(bpill.y + (ph - (float)ui_s(b_fs)) * 0.5f),
                             b_fs,
                             can_b ? (Color){180, 236, 190, 255} : (Color){232, 152, 152, 255});
            } else if (g_last_map_mode == MAP_MODE_RESOURCES) {
                MapResIcon ricons[4];
                int rcount = 0;
                if (p->oil > 0) ricons[rcount++] = MAP_RES_OIL;
                if (p->steel > 0) ricons[rcount++] = MAP_RES_STEEL;
                if (p->rubber > 0) ricons[rcount++] = MAP_RES_RUBBER;
                if (strcmp(p->terrain, "PLAINS") == 0) ricons[rcount++] = MAP_RES_FOOD;

                if (rcount > 0) {
                    float isz = (float)ui_s(camera->zoom >= 1.35f ? 15 : 13);
                    float gap = (float)ui_s(3);
                    float pad_x = (float)ui_s(5);
                    float pad_y = (float)ui_s(3);
                    float total_w = (float)rcount * isz + (float)(rcount - 1) * gap;
                    float rx = sc.x - total_w * 0.5f;
                    float ry = (float)(ty + ui_s(prov_fs + 4));

                    Rectangle pill = {rx - pad_x, ry - pad_y, total_w + pad_x * 2.0f, isz + pad_y * 2.0f};
                    DrawRectangleRounded(pill, 0.35f, 4, (Color){16, 20, 26, 215});
                    DrawRectangleRoundedLinesEx(pill, 0.35f, 4, 1.0f, (Color){82, 92, 108, 170});

                    for (int ri = 0; ri < rcount; ri++) {
                        draw_map_resource_icon(ricons[ri], rx + (float)ri * (isz + gap), ry, isz);
                    }
                }
            } else if (g_seas_visible && (p->has_port || p->dockyards > 0)) {
                char nbuf[32];
                if (p->has_port && p->dockyards > 0) {
                    snprintf(nbuf, sizeof(nbuf), "%s • D:%d", i18n_t("PORT", "ПОРТ"), p->dockyards);
                } else if (p->has_port) {
                    snprintf(nbuf, sizeof(nbuf), "%s", i18n_t("PORT", "ПОРТ"));
                } else {
                    snprintf(nbuf, sizeof(nbuf), "D:%d", p->dockyards);
                }
                int n_fs = 10;
                int nw_t = ui_measure_text(nbuf, n_fs);
                float pw = (float)nw_t + (float)ui_s(10);
                float ph = (float)ui_s(16);
                Rectangle npill = {sc.x - pw * 0.5f, (float)(ty + ui_s(prov_fs + 4)), pw, ph};
                DrawRectangleRounded(npill, 0.35f, 4, (Color){14, 28, 42, 232});
                DrawRectangleRoundedLinesEx(npill, 0.35f, 4, 1.0f,
                                            p->has_port ? (Color){92, 196, 240, 235}
                                                        : (Color){78, 128, 168, 210});
                ui_draw_text(nbuf,
                             (int)(npill.x + (pw - (float)nw_t) * 0.5f),
                             (int)(npill.y + (ph - (float)ui_s(n_fs)) * 0.5f),
                             n_fs,
                             p->has_port ? (Color){168, 228, 255, 255} : (Color){140, 184, 218, 255});
            } else if (g_last_map_mode == MAP_MODE_AIR && p->airfield_level > 0) {
                char abuf[24];
                snprintf(abuf, sizeof(abuf), "%s %d", i18n_t("AF", "АЭР"), p->airfield_level);
                int a_fs = 10;
                int aw_t = ui_measure_text(abuf, a_fs);
                float pw = (float)aw_t + (float)ui_s(10);
                float ph = (float)ui_s(16);
                Rectangle apill = {sc.x - pw * 0.5f, (float)(ty + ui_s(prov_fs + 4)), pw, ph};
                DrawRectangleRounded(apill, 0.35f, 4, (Color){18, 26, 32, 232});
                DrawRectangleRoundedLinesEx(apill, 0.35f, 4, 1.0f, (Color){142, 214, 168, 230});
                ui_draw_text(abuf,
                             (int)(apill.x + (pw - (float)aw_t) * 0.5f),
                             (int)(apill.y + (ph - (float)ui_s(a_fs)) * 0.5f),
                             a_fs, (Color){196, 240, 210, 255});
            }
        }
    }

    draw_battle_bubbles(world, camera);
}
