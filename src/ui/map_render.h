#ifndef HOI_MAP_RENDER_H
#define HOI_MAP_RENDER_H

#include "db/db.h"
#include "raylib.h"
#include <stdbool.h>

#define MAP_MAX_NATIONS   64
#define MAP_MAX_PROVINCES 256
#define MAP_MAX_NEIGHBORS 1024
#define MAP_MAX_UNITS     1024
#define MAP_MAX_EVENTS    128
#define MAP_MAX_VERTS     48
#define MAP_MAX_TRIS      (MAP_MAX_VERTS - 2)
#define MAP_MAX_NAVAL_BATTLES 128
#define MAP_NAVAL_REPORT_DAYS 7
#define MAP_MAX_FLEET_MOVEMENTS 128
#define MAP_MAX_NAVAL_MARKERS (MAP_MAX_FLEET_MOVEMENTS + MAP_MAX_PROVINCES + 8)
#define MAP_MAX_NAVAL_SHIPS 1024
#define MAP_MAX_TASK_FORCES 64

typedef enum {
    MAP_MODE_POLITICAL  = 0,
    MAP_MODE_SUPPLY     = 1,
    MAP_MODE_ESCALATION = 2,
    MAP_MODE_RESOURCES  = 3,
    MAP_MODE_NAVY       = 4,
    MAP_MODE_AIR        = 5
} MapMode;

typedef struct {
    int army_id;
    int target_nation_id;
    char color_hex[16];
} ArmyFrontline;

typedef struct {
    int province_id;
    Vector2 verts[MAP_MAX_VERTS];
    int vert_count;
    Vector2 tris[MAP_MAX_TRIS * 3];
    int tri_count;
    Rectangle bounds;
} MapProvinceGeo;

typedef struct {
    DbNation nations[MAP_MAX_NATIONS];
    int nation_count;
    DbProvince provinces[MAP_MAX_PROVINCES];
    int province_count;
    DbNeighbor neighbors[MAP_MAX_NEIGHBORS];
    int neighbor_count;
    DbUnit units[MAP_MAX_UNITS];
    int unit_count;
    DbEvent events[MAP_MAX_EVENTS];
    int event_count;
    DbUnitTemplate templates[16];
    int template_count;
    DbEscalationRegion escalation_regions[8];
    int escalation_region_count;
    DbNationThreat nation_threats[MAP_MAX_NATIONS];
    int nation_threat_count;
    double global_escalation;
    bool at_war;
    DbWarParticipant war_side_a[16];
    int war_side_a_count;
    DbWarParticipant war_side_b[16];
    int war_side_b_count;
    int supplied_ids[MAP_MAX_PROVINCES];
    int supplied_count;
    DbProvinceSupply supply[MAP_MAX_PROVINCES];
    int supply_count;
    int ally_ids[MAP_MAX_NATIONS];
    int ally_count;
    int enemy_ids[MAP_MAX_NATIONS];
    int enemy_count;
    DbFrontlineEdge frontline[MAP_MAX_NEIGHBORS];
    int frontline_count;
    DbNation player_nation;
    DbNationEconomy player_econ;
    DbEquipmentStock player_equip;
    DbEquipProduction equip_prod[8];
    int equip_prod_count;
    DbTrainingItem training_queue[64];
    int training_count;
    DbConstructionItem construction_queue[64];
    int construction_count;
    DbUnitWaypoint waypoints[512];
    int waypoint_count;
    DbFleet fleets[16];
    int fleet_count;
    DbFleetMovement fleet_movements[MAP_MAX_FLEET_MOVEMENTS];
    int fleet_movement_count;
    double naval_superiority[4];
    DbNavalShip naval_ships[MAP_MAX_NAVAL_SHIPS];
    int naval_ship_count;
    DbNavalTaskForce task_forces[MAP_MAX_TASK_FORCES];
    int task_force_count;
    DbNavalAdmiral admirals[8];
    int admiral_count;
    DbNavalPort naval_ports[MAP_MAX_PROVINCES];
    int naval_port_count;
    DbNavalBattle naval_battles[MAP_MAX_NAVAL_BATTLES];
    int naval_battle_count;
    int game_day;
    char game_date[32];
} WorldSnapshot;

typedef struct {
    MapProvinceGeo geos[MAP_MAX_PROVINCES];
    int geo_count;
    Rectangle world_bounds;
} MapGeometry;

typedef enum {
    MAP_SEA_NONE = -1,
    MAP_SEA_CHANNEL = 0,
    MAP_SEA_NORTH,
    MAP_SEA_BALTIC,
    MAP_SEA_MED,
    MAP_SEA_COUNT
} MapSeaZone;

typedef struct {
    const char *code;
    const char *name_en;
    const char *name_ru;
    Vector2 label_position;
    MapProvinceGeo geometry;
} MapSeaRegion;

const MapSeaRegion *map_sea_region(MapSeaZone zone);
MapSeaZone map_pick_sea_region(const MapGeometry *geo, Vector2 world_pos);
void map_render_sea_labels(const MapGeometry *geo, const Camera2D *camera,
                           MapSeaZone hovered, MapSeaZone selected,
                           bool show_superiority, const double superiority[MAP_SEA_COUNT]);

typedef struct {
    MapSeaZone zone;
    int battle_id; // Zero means the player's fleet; positive means a recent battle report.
    int movement_id; // Positive for ships currently traveling.
    int port_id;
    Rectangle bounds;
} MapNavalMarker;

const DbFleet *map_player_fleet(const WorldSnapshot *world, MapSeaZone zone);
const DbFleetMovement *map_player_fleet_movement(const WorldSnapshot *world, int movement_id);
const DbNavalPort *map_player_port(const WorldSnapshot *world,int port_id);
Vector2 map_fleet_movement_position(const DbFleetMovement *movement);

int map_collect_naval_markers(const WorldSnapshot *world, const Camera2D *camera,
                              MapNavalMarker *out, int capacity);
bool map_pick_naval_marker(const WorldSnapshot *world, const Camera2D *camera,
                           Vector2 screen_pos, MapNavalMarker *out);
void map_render_naval_markers(const WorldSnapshot *world, const Camera2D *camera,
                              MapSeaZone selected_fleet, int selected_port_id, int selected_movement_id, int selected_battle_id);

typedef enum {
    MAP_UNIT_INFANTRY,
    MAP_UNIT_MOTORIZED,
    MAP_UNIT_ARMOR,
    MAP_UNIT_MOUNTAIN,
    MAP_UNIT_GARRISON,
    MAP_UNIT_UNKNOWN
} MapUnitType;

typedef struct {
    int province_id;
    int nation_id;
    MapUnitType type;
    int count;
    int encircled_count;
    int moving_count;
    bool has_army;
    bool masked;
    double org_fraction; // Mean per-division fraction, 0..1; hidden groups stay at zero.
    double hp_fraction;
    Rectangle bounds;  // Screen coordinates, shared by drawing and picking.
} MapUnitCounter;

MapUnitType map_unit_type(const DbUnit *unit);
int map_collect_unit_counters(const WorldSnapshot *world, const Camera2D *camera,
                              MapUnitCounter *out, int capacity);
bool map_pick_unit_counter(const WorldSnapshot *world, const Camera2D *camera,
                           Vector2 screen_pos, MapUnitCounter *out);
int map_select_counter_units(const WorldSnapshot *world, const MapUnitCounter *counter,
                             int *out_ids, int capacity);

int map_geometry_build(MapGeometry *geo, const DbProvince *provinces, int province_count);
int map_pick_province(const MapGeometry *geo, Vector2 world_pos);

void map_render_set_build_mode(const char *build_type);
void map_render_set_slot_tech_level(int level);
void map_render_set_air_superiority(const double region_sup[4]);
void map_render_set_army_frontlines(const ArmyFrontline *items, int count);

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
                      int selected_unit_count);

void map_render_labels(const WorldSnapshot *world,
                       const Camera2D *camera,
                       const int *selected_unit_ids,
                       int selected_unit_count);

Color map_parse_hex_color(const char *hex);
const DbNation *world_find_nation(const WorldSnapshot *world, int nation_id);
const DbProvince *world_find_province(const WorldSnapshot *world, int province_id);
bool world_is_province_supplied(const WorldSnapshot *world, int province_id);
const DbProvinceSupply *world_find_supply(const WorldSnapshot *world, int province_id);
int world_province_intel(const WorldSnapshot *world, int province_id);

#endif
