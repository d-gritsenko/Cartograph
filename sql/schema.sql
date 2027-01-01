PRAGMA foreign_keys = ON;
PRAGMA journal_mode = WAL;

CREATE TABLE IF NOT EXISTS game_state (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    current_day INTEGER NOT NULL DEFAULT 1,
    start_date TEXT NOT NULL DEFAULT '1939-01-01'
);

CREATE TABLE IF NOT EXISTS nations (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    tag TEXT NOT NULL UNIQUE,
    name TEXT NOT NULL,
    color_hex TEXT NOT NULL,
    ideology TEXT NOT NULL CHECK (ideology IN ('FASCISM', 'COMMUNISM', 'DEMOCRACY', 'NON_ALIGNED')),
    political_power REAL NOT NULL DEFAULT 0.0,
    manpower INTEGER NOT NULL DEFAULT 0,
    initial_manpower INTEGER NOT NULL DEFAULT 0,
    stability REAL NOT NULL DEFAULT 65.0,
    morale REAL NOT NULL DEFAULT 65.0,
    resolve_base REAL NOT NULL DEFAULT 65.0,
    recent_casualties REAL NOT NULL DEFAULT 0.0,
    food_deficit_days INTEGER NOT NULL DEFAULT 0,
    rally_bonus_applied INTEGER NOT NULL DEFAULT 0,
    leader_name TEXT NOT NULL DEFAULT '',
    leader_title TEXT NOT NULL DEFAULT '',
    capital_province_id INTEGER REFERENCES provinces(id) DEFERRABLE INITIALLY DEFERRED,
    puppet_master_id INTEGER REFERENCES nations(id) ON DELETE SET NULL,
    is_capitulated INTEGER NOT NULL DEFAULT 0 CHECK (is_capitulated IN (0, 1)),
    conscription_law TEXT NOT NULL DEFAULT 'LIMITED',
    economy_law TEXT NOT NULL DEFAULT 'CIVILIAN',
    is_player INTEGER NOT NULL DEFAULT 0 CHECK (is_player IN (0, 1))
);

CREATE TABLE IF NOT EXISTS provinces (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL UNIQUE,
    owner_id INTEGER NOT NULL REFERENCES nations(id),
    controller_id INTEGER NOT NULL REFERENCES nations(id),
    terrain TEXT NOT NULL CHECK (terrain IN ('PLAINS', 'FOREST', 'HILLS', 'MOUNTAIN', 'URBAN', 'MARSH')),
    factories_civ INTEGER NOT NULL DEFAULT 0,
    factories_mil INTEGER NOT NULL DEFAULT 0,
    dockyards INTEGER NOT NULL DEFAULT 0,
    has_port INTEGER NOT NULL DEFAULT 0 CHECK (has_port IN (0, 1)),
    is_coastal INTEGER NOT NULL DEFAULT 0 CHECK (is_coastal IN (0, 1)),
    airfield_level INTEGER NOT NULL DEFAULT 0 CHECK (airfield_level >= 0 AND airfield_level <= 3),
    infrastructure INTEGER NOT NULL DEFAULT 3 CHECK (infrastructure >= 0 AND infrastructure <= 5),
    has_supply_hub INTEGER NOT NULL DEFAULT 0 CHECK (has_supply_hub IN (0, 1)),
    steel INTEGER NOT NULL DEFAULT 0,
    oil INTEGER NOT NULL DEFAULT 0,
    rubber INTEGER NOT NULL DEFAULT 0,
    center_x REAL NOT NULL,
    center_y REAL NOT NULL,
    polygon_json TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS province_neighbors (
    province_a_id INTEGER NOT NULL REFERENCES provinces(id) ON DELETE CASCADE,
    province_b_id INTEGER NOT NULL REFERENCES provinces(id) ON DELETE CASCADE,
    has_river INTEGER NOT NULL DEFAULT 0 CHECK (has_river IN (0, 1)),
    rail_level INTEGER NOT NULL DEFAULT 1 CHECK (rail_level >= 0 AND rail_level <= 5),
    PRIMARY KEY (province_a_id, province_b_id),
    CHECK (province_a_id <> province_b_id)
);

CREATE TABLE IF NOT EXISTS unit_templates (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL UNIQUE,
    attack REAL NOT NULL,
    defense REAL NOT NULL,
    max_org REAL NOT NULL,
    supply_use REAL NOT NULL,
    prod_cost REAL NOT NULL,
    soft_attack REAL NOT NULL DEFAULT 18.0,
    soft_defense REAL NOT NULL DEFAULT 25.0,
    hard_attack REAL NOT NULL DEFAULT 4.0,
    hard_defense REAL NOT NULL DEFAULT 6.0,
    max_hp REAL NOT NULL DEFAULT 100.0,
    req_inf_kit INTEGER NOT NULL DEFAULT 800,
    req_truck INTEGER NOT NULL DEFAULT 0,
    req_tank INTEGER NOT NULL DEFAULT 0,
    speed REAL NOT NULL DEFAULT 1.0
);

CREATE TABLE IF NOT EXISTS commanders (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    name TEXT NOT NULL,
    attack_bonus REAL NOT NULL DEFAULT 0.0,
    defense_bonus REAL NOT NULL DEFAULT 0.0,
    speed_bonus REAL NOT NULL DEFAULT 0.0,
    supply_bonus REAL NOT NULL DEFAULT 0.0
);

CREATE TABLE IF NOT EXISTS armies (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    commander_id INTEGER REFERENCES commanders(id) ON DELETE SET NULL,
    name TEXT NOT NULL,
    color_hex TEXT NOT NULL DEFAULT '#D4A843'
);

CREATE TABLE IF NOT EXISTS units (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    template_id INTEGER NOT NULL REFERENCES unit_templates(id),
    province_id INTEGER NOT NULL REFERENCES provinces(id),
    target_province_id INTEGER REFERENCES provinces(id),
    army_id INTEGER REFERENCES armies(id) ON DELETE SET NULL,
    move_progress REAL NOT NULL DEFAULT 0.0,
    org REAL NOT NULL,
    hp REAL NOT NULL DEFAULT 100.0,
    equip_ratio REAL NOT NULL DEFAULT 1.0,
    is_encircled INTEGER NOT NULL DEFAULT 0 CHECK (is_encircled IN (0, 1))
);

CREATE TABLE IF NOT EXISTS unit_waypoints (
    unit_id INTEGER NOT NULL REFERENCES units(id) ON DELETE CASCADE,
    step_order INTEGER NOT NULL,
    province_id INTEGER NOT NULL REFERENCES provinces(id) ON DELETE CASCADE,
    PRIMARY KEY (unit_id, step_order)
);

CREATE TABLE IF NOT EXISTS production_lines (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    template_id INTEGER NOT NULL REFERENCES unit_templates(id),
    factories_assigned INTEGER NOT NULL DEFAULT 1,
    progress REAL NOT NULL DEFAULT 0.0
);

CREATE TABLE IF NOT EXISTS diplomacy (
    nation_a_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    nation_b_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    relation_type TEXT NOT NULL DEFAULT 'NEUTRAL' CHECK (relation_type IN ('NEUTRAL', 'ALLIANCE', 'WAR')),
    opinion INTEGER NOT NULL DEFAULT 0,
    war_start_day INTEGER NOT NULL DEFAULT 0,
    war_score_a REAL NOT NULL DEFAULT 0.0,
    war_score_b REAL NOT NULL DEFAULT 0.0,
    PRIMARY KEY (nation_a_id, nation_b_id),
    CHECK (nation_a_id < nation_b_id)
);

CREATE TABLE IF NOT EXISTS war_reparations (
    payer_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    receiver_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    daily_amount REAL NOT NULL DEFAULT 0.0,
    days_left INTEGER NOT NULL DEFAULT 365,
    PRIMARY KEY (payer_id, receiver_id)
);

CREATE TABLE IF NOT EXISTS peace_conferences (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    victor_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    loser_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    war_score_left REAL NOT NULL DEFAULT 100.0,
    round INTEGER NOT NULL DEFAULT 1,
    active INTEGER NOT NULL DEFAULT 1 CHECK (active IN (0, 1))
);

CREATE TABLE IF NOT EXISTS event_log (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    game_day INTEGER NOT NULL,
    event_type TEXT NOT NULL,
    description TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS nation_resources (
    nation_id INTEGER PRIMARY KEY REFERENCES nations(id) ON DELETE CASCADE,
    budget_treasury REAL NOT NULL DEFAULT 250.0,
    food_stock REAL NOT NULL DEFAULT 100.0
);

CREATE TABLE IF NOT EXISTS escalation_regions (
    id INTEGER PRIMARY KEY,
    code TEXT NOT NULL UNIQUE,
    level REAL NOT NULL DEFAULT 0.0
);

CREATE TABLE IF NOT EXISTS nation_threat (
    nation_id INTEGER PRIMARY KEY REFERENCES nations(id) ON DELETE CASCADE,
    threat_level REAL NOT NULL DEFAULT 0.0,
    threat_delta REAL NOT NULL DEFAULT 0.0
);

CREATE TABLE IF NOT EXISTS war_casualties (
    nation_id INTEGER PRIMARY KEY REFERENCES nations(id) ON DELETE CASCADE,
    manpower_lost INTEGER NOT NULL DEFAULT 0,
    divisions_lost INTEGER NOT NULL DEFAULT 0,
    inf_kit_lost INTEGER NOT NULL DEFAULT 0,
    trucks_lost INTEGER NOT NULL DEFAULT 0,
    tanks_lost INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS equipment_stockpile (
    nation_id INTEGER PRIMARY KEY REFERENCES nations(id) ON DELETE CASCADE,
    inf_kit REAL NOT NULL DEFAULT 0.0,
    trucks REAL NOT NULL DEFAULT 0.0,
    tanks REAL NOT NULL DEFAULT 0.0,
    fighters REAL NOT NULL DEFAULT 0.0,
    cas REAL NOT NULL DEFAULT 0.0,
    strat REAL NOT NULL DEFAULT 0.0
);

CREATE TABLE IF NOT EXISTS equipment_production (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    equip_type TEXT NOT NULL CHECK (equip_type IN ('INF_KIT', 'TRUCK', 'TANK', 'FIGHTER', 'CAS', 'STRAT')),
    factories_assigned INTEGER NOT NULL DEFAULT 0,
    UNIQUE (nation_id, equip_type)
);

CREATE TABLE IF NOT EXISTS training_queue (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    template_id INTEGER NOT NULL REFERENCES unit_templates(id),
    deploy_province_id INTEGER REFERENCES provinces(id),
    alloc_inf_kit INTEGER NOT NULL DEFAULT 0,
    alloc_truck INTEGER NOT NULL DEFAULT 0,
    alloc_tank INTEGER NOT NULL DEFAULT 0,
    req_inf_kit INTEGER NOT NULL DEFAULT 800,
    req_truck INTEGER NOT NULL DEFAULT 0,
    req_tank INTEGER NOT NULL DEFAULT 0,
    training_progress REAL NOT NULL DEFAULT 0.0,
    created_day INTEGER NOT NULL DEFAULT 1
);

CREATE TABLE IF NOT EXISTS construction_queue (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    province_id INTEGER NOT NULL REFERENCES provinces(id) ON DELETE CASCADE,
    target_province_id INTEGER REFERENCES provinces(id) ON DELETE CASCADE,
    building_type TEXT NOT NULL CHECK (building_type IN ('CIV', 'MIL', 'DOCKYARD', 'PORT', 'AIRFIELD', 'INFRA', 'RAIL', 'HUB')),
    progress REAL NOT NULL DEFAULT 0.0,
    cost REAL NOT NULL DEFAULT 600.0
);

CREATE TABLE IF NOT EXISTS nation_fleets (
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    sea_zone TEXT NOT NULL CHECK (sea_zone IN ('CHANNEL', 'NORTH_SEA', 'BALTIC', 'MED')),
    destroyers INTEGER NOT NULL DEFAULT 0,
    battleships INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (nation_id, sea_zone)
);

CREATE TABLE IF NOT EXISTS fleet_movements (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    from_zone TEXT NOT NULL CHECK (from_zone IN ('CHANNEL', 'NORTH_SEA', 'BALTIC', 'MED')),
    to_zone TEXT NOT NULL CHECK (to_zone IN ('CHANNEL', 'NORTH_SEA', 'BALTIC', 'MED')),
    destroyers INTEGER NOT NULL CHECK (destroyers >= 0),
    battleships INTEGER NOT NULL CHECK (battleships >= 0),
    from_port_id INTEGER REFERENCES provinces(id),
    destination_port_id INTEGER REFERENCES provinces(id),
    elapsed_days INTEGER NOT NULL DEFAULT 0 CHECK (elapsed_days BETWEEN 0 AND travel_days),
    travel_days INTEGER NOT NULL CHECK (travel_days > 0),
    CHECK ((from_zone <> to_zone OR COALESCE(from_port_id,0) <> COALESCE(destination_port_id,0))
           AND destroyers + battleships > 0)
);

CREATE TABLE IF NOT EXISTS naval_port_regions (
    province_id INTEGER PRIMARY KEY REFERENCES provinces(id) ON DELETE CASCADE,
    sea_zone TEXT NOT NULL CHECK (sea_zone IN ('CHANNEL','NORTH_SEA','BALTIC','MED'))
);

CREATE TABLE IF NOT EXISTS naval_admirals (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    slot INTEGER NOT NULL CHECK (slot BETWEEN 1 AND 3),
    skill INTEGER NOT NULL CHECK (skill BETWEEN 1 AND 5),
    UNIQUE(nation_id, slot)
);

CREATE TABLE IF NOT EXISTS naval_task_forces (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    admiral_id INTEGER UNIQUE REFERENCES naval_admirals(id) ON DELETE SET NULL
);

CREATE TABLE IF NOT EXISTS naval_ships (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    ship_type TEXT NOT NULL CHECK (ship_type IN ('DESTROYER','BATTLESHIP')),
    sea_zone TEXT CHECK (sea_zone IN ('CHANNEL','NORTH_SEA','BALTIC','MED')),
    movement_id INTEGER REFERENCES fleet_movements(id) ON DELETE CASCADE,
    task_force_id INTEGER REFERENCES naval_task_forces(id) ON DELETE SET NULL,
    pending_task_force_id INTEGER REFERENCES naval_task_forces(id) ON DELETE SET NULL,
    port_id INTEGER REFERENCES provinces(id),
    hp REAL NOT NULL DEFAULT 100 CHECK (hp BETWEEN 0 AND 100),
    FOREIGN KEY(nation_id,sea_zone) REFERENCES nation_fleets(nation_id,sea_zone) ON DELETE CASCADE,
    CHECK ((sea_zone IS NOT NULL AND movement_id IS NULL) OR
           (sea_zone IS NULL AND movement_id IS NOT NULL)),
    CHECK (port_id IS NULL OR movement_id IS NULL)
);
CREATE INDEX IF NOT EXISTS idx_naval_ships_location ON naval_ships(nation_id,sea_zone,movement_id,ship_type);
CREATE INDEX IF NOT EXISTS idx_naval_ships_force ON naval_ships(task_force_id);

CREATE TABLE IF NOT EXISTS naval_battles (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    game_day INTEGER NOT NULL CHECK (game_day >= 0),
    sea_zone TEXT NOT NULL CHECK (sea_zone IN ('CHANNEL', 'NORTH_SEA', 'BALTIC', 'MED')),
    nation_a INTEGER NOT NULL REFERENCES nations(id),
    nation_b INTEGER NOT NULL REFERENCES nations(id),
    a_dd INTEGER NOT NULL CHECK (a_dd >= 0),
    a_bb INTEGER NOT NULL CHECK (a_bb >= 0),
    b_dd INTEGER NOT NULL CHECK (b_dd >= 0),
    b_bb INTEGER NOT NULL CHECK (b_bb >= 0),
    a_dd_lost INTEGER NOT NULL CHECK (a_dd_lost BETWEEN 0 AND a_dd),
    a_bb_lost INTEGER NOT NULL CHECK (a_bb_lost BETWEEN 0 AND a_bb),
    b_dd_lost INTEGER NOT NULL CHECK (b_dd_lost BETWEEN 0 AND b_dd),
    b_bb_lost INTEGER NOT NULL CHECK (b_bb_lost BETWEEN 0 AND b_bb),
    CHECK (nation_a <> nation_b),
    UNIQUE (game_day, sea_zone, nation_a, nation_b)
);
CREATE INDEX IF NOT EXISTS idx_naval_battles_recent ON naval_battles(game_day DESC, id DESC);

CREATE TABLE IF NOT EXISTS ship_production (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    ship_type TEXT NOT NULL CHECK (ship_type IN ('DESTROYER', 'BATTLESHIP')),
    sea_zone TEXT NOT NULL CHECK (sea_zone IN ('CHANNEL', 'NORTH_SEA', 'BALTIC', 'MED')),
    port_id INTEGER REFERENCES provinces(id),
    dockyards_assigned INTEGER NOT NULL DEFAULT 1,
    progress REAL NOT NULL DEFAULT 0.0,
    cost REAL NOT NULL DEFAULT 2000.0
);

CREATE TABLE IF NOT EXISTS nation_tech (
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    tech_code TEXT NOT NULL,
    level INTEGER NOT NULL DEFAULT 0,
    progress REAL NOT NULL DEFAULT 0.0,
    PRIMARY KEY (nation_id, tech_code)
);

CREATE TABLE IF NOT EXISTS trade_contracts (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    buyer_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    seller_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    resource_type TEXT NOT NULL CHECK (resource_type IN ('RAW', 'FUEL', 'FOOD')),
    amount INTEGER NOT NULL CHECK (amount > 0),
    price_per_unit REAL NOT NULL DEFAULT 1.0,
    UNIQUE(buyer_id, seller_id, resource_type)
);

CREATE TABLE IF NOT EXISTS trade_embargoes (
    issuer_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    target_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    PRIMARY KEY (issuer_id, target_id)
);

CREATE TABLE IF NOT EXISTS nation_decisions (
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    decision_code TEXT NOT NULL,
    active INTEGER NOT NULL DEFAULT 0 CHECK (active IN (0, 1)),
    days_left INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (nation_id, decision_code)
);

CREATE TABLE IF NOT EXISTS army_frontlines (
    army_id INTEGER PRIMARY KEY REFERENCES armies(id) ON DELETE CASCADE,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    target_nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    autoplan INTEGER NOT NULL DEFAULT 0 CHECK (autoplan IN (0, 1))
);

CREATE INDEX IF NOT EXISTS idx_provinces_owner_id ON provinces(owner_id);
CREATE INDEX IF NOT EXISTS idx_provinces_controller_id ON provinces(controller_id);
CREATE INDEX IF NOT EXISTS idx_commanders_nation_id ON commanders(nation_id);
CREATE INDEX IF NOT EXISTS idx_armies_nation_id ON armies(nation_id);
CREATE INDEX IF NOT EXISTS idx_units_army_id ON units(army_id);
CREATE INDEX IF NOT EXISTS idx_units_province_id ON units(province_id);
CREATE INDEX IF NOT EXISTS idx_units_target_province_id ON units(target_province_id);
CREATE INDEX IF NOT EXISTS idx_units_nation_id ON units(nation_id);
CREATE INDEX IF NOT EXISTS idx_production_lines_nation_id ON production_lines(nation_id);
CREATE INDEX IF NOT EXISTS idx_training_queue_nation_id ON training_queue(nation_id);
CREATE INDEX IF NOT EXISTS idx_construction_queue_nation_id ON construction_queue(nation_id);
CREATE INDEX IF NOT EXISTS idx_province_neighbors_a ON province_neighbors(province_a_id);
CREATE INDEX IF NOT EXISTS idx_province_neighbors_b ON province_neighbors(province_b_id);
CREATE INDEX IF NOT EXISTS idx_event_log_day ON event_log(game_day);

DROP VIEW IF EXISTS v_nation_economy;
CREATE VIEW v_nation_economy AS
SELECT
    n.id AS nation_id,
    n.tag AS tag,
    n.name AS name,
    COUNT(p.id) AS provinces_controlled,
    COALESCE(SUM(p.factories_civ), 0) AS factories_civ,
    COALESCE(SUM(p.factories_mil), 0) AS factories_mil,
    COALESCE(SUM(p.steel), 0) AS steel,
    COALESCE(SUM(p.oil), 0) AS oil,
    COALESCE(SUM(p.rubber), 0) AS rubber,
    COALESCE((
        SELECT SUM(ep.factories_assigned)
        FROM equipment_production ep
        WHERE ep.nation_id = n.id
    ), 0) AS assigned_mil_factories,
    COALESCE(SUM(p.steel + p.rubber), 0) AS raw_materials,
    COALESCE(SUM(p.oil), 0) AS fuel,
    COALESCE(SUM(
        CASE p.terrain
            WHEN 'PLAINS' THEN 6
            WHEN 'HILLS' THEN 4
            WHEN 'FOREST' THEN 3
            WHEN 'URBAN' THEN 2
            WHEN 'MARSH' THEN 2
            ELSE 1
        END
    ), 0) AS food,
    COALESCE((
        SELECT COUNT(*) * 2
        FROM units u
        WHERE u.nation_id = n.id
    ), 0) AS food_demand,
    COALESCE(SUM(p.factories_civ * 4 + CASE WHEN p.terrain = 'URBAN' THEN 4 ELSE 1 END), 0) AS budget_income,
    COALESCE((
        SELECT COUNT(*) * 3
        FROM units u
        WHERE u.nation_id = n.id
    ), 0) AS army_upkeep,
    COALESCE((
        SELECT nr.budget_treasury
        FROM nation_resources nr
        WHERE nr.nation_id = n.id
    ), 250.0) AS budget_treasury,
    COALESCE((
        SELECT nr.food_stock
        FROM nation_resources nr
        WHERE nr.nation_id = n.id
    ), 100.0) AS food_stock
FROM nations n
LEFT JOIN provinces p ON p.controller_id = n.id
GROUP BY n.id, n.tag, n.name;

DROP VIEW IF EXISTS v_war_summary;
CREATE VIEW v_war_summary AS
SELECT
    n.id AS nation_id,
    n.tag AS tag,
    n.name AS name,
    n.color_hex AS color_hex,
    (SELECT COUNT(*) FROM units u WHERE u.nation_id = n.id) AS divisions,
    COALESCE(e.factories_civ, 0) AS factories_civ,
    COALESCE(e.factories_mil, 0) AS factories_mil,
    COALESCE(e.factories_civ, 0) + COALESCE(e.factories_mil, 0) AS total_factories,
    COALESCE(wc.manpower_lost, 0) AS manpower_lost,
    COALESCE(wc.divisions_lost, 0) AS divisions_lost,
    COALESCE(wc.inf_kit_lost, 0) AS inf_kit_lost,
    COALESCE(wc.trucks_lost, 0) AS trucks_lost,
    COALESCE(wc.tanks_lost, 0) AS tanks_lost
FROM nations n
LEFT JOIN v_nation_economy e ON e.nation_id = n.id
LEFT JOIN war_casualties wc ON wc.nation_id = n.id;

CREATE VIEW IF NOT EXISTS v_frontline_status AS
SELECT
    n1.id AS nation_id,
    n1.tag AS nation_tag,
    p1.id AS province_id,
    p1.name AS province_name,
    n2.id AS enemy_nation_id,
    n2.tag AS enemy_tag,
    p2.id AS enemy_province_id,
    p2.name AS enemy_province_name,
    pn.has_river AS has_river,
    (SELECT COUNT(*) FROM units u1 WHERE u1.province_id = p1.id AND u1.nation_id = n1.id) AS friendly_units,
    (SELECT COUNT(*) FROM units u2 WHERE u2.province_id = p2.id AND u2.nation_id = n2.id) AS enemy_units
FROM province_neighbors pn
JOIN provinces p1 ON p1.id = pn.province_a_id
JOIN provinces p2 ON p2.id = pn.province_b_id
JOIN nations n1 ON n1.id = p1.controller_id
JOIN nations n2 ON n2.id = p2.controller_id
JOIN diplomacy d ON d.nation_a_id = MIN(n1.id, n2.id) AND d.nation_b_id = MAX(n1.id, n2.id)
WHERE p1.controller_id <> p2.controller_id
  AND d.relation_type = 'WAR';

DROP VIEW IF EXISTS v_capitulation_candidates;
CREATE VIEW v_capitulation_candidates AS
SELECT
    n.id AS nation_id,
    n.name AS name,
    n.tag AS tag
FROM nations n
JOIN provinces p ON p.owner_id = n.id
WHERE NOT EXISTS (
    SELECT 1 FROM provinces cap
    WHERE cap.id = n.capital_province_id
      AND cap.controller_id = n.id
)
GROUP BY n.id, n.name, n.tag
HAVING SUM(CASE WHEN p.controller_id = n.id THEN 1 ELSE 0 END) = 0
    OR (
        COUNT(*) >= 3
        AND (
            (n.tag <> 'SOV' AND SUM(CASE WHEN p.controller_id = n.id THEN 1 ELSE 0 END) * 3 <= COUNT(*))
            OR (n.tag = 'SOV' AND SUM(CASE WHEN p.controller_id = n.id THEN 1 ELSE 0 END) * 5 <= COUNT(*))
        )
    );

DROP TRIGGER IF EXISTS trg_province_controller_change;
CREATE TRIGGER trg_province_controller_change
AFTER UPDATE OF controller_id ON provinces
FOR EACH ROW
WHEN OLD.controller_id <> NEW.controller_id
BEGIN
    INSERT INTO event_log (game_day, event_type, description)
    VALUES (
        COALESCE((SELECT current_day FROM game_state WHERE id = 1), 1),
        'CAPTURE',
        (SELECT tag FROM nations WHERE id = NEW.controller_id) ||
        ' captured ' || NEW.name || ' from ' ||
        (SELECT tag FROM nations WHERE id = OLD.controller_id)
    );

    UPDATE nations
    SET morale = MIN(100.0, morale + CASE
            WHEN NEW.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id) THEN 10.0
            WHEN NEW.terrain = 'URBAN' OR NEW.factories_civ > 0 OR NEW.factories_mil > 0 THEN 1.0
            ELSE 0.0
        END),
        stability = MIN(100.0, stability + CASE
            WHEN NEW.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id) THEN 3.0
            WHEN NEW.terrain = 'URBAN' OR NEW.factories_civ > 0 OR NEW.factories_mil > 0 THEN 0.4
            ELSE 0.0
        END)
    WHERE id = NEW.controller_id;

    UPDATE nations
    SET morale = MAX(0.0, morale - CASE
            WHEN NEW.id = capital_province_id THEN 15.0
            WHEN NEW.terrain = 'URBAN' OR NEW.factories_civ > 0 OR NEW.factories_mil > 0 THEN 1.5
            ELSE 0.0
        END),
        stability = MAX(0.0, stability - CASE
            WHEN NEW.id = capital_province_id THEN 6.0
            WHEN NEW.terrain = 'URBAN' OR NEW.factories_civ > 0 OR NEW.factories_mil > 0 THEN 0.8
            ELSE 0.0
        END)
    WHERE id = OLD.controller_id;

    INSERT INTO event_log (game_day, event_type, description)
    SELECT
        COALESCE((SELECT current_day FROM game_state WHERE id = 1), 1),
        'CAPITULATION',
        c.name || ' (' || c.tag || ') has capitulated!'
    FROM v_capitulation_candidates c
    WHERE c.nation_id = OLD.controller_id;

    DELETE FROM units
    WHERE nation_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM v_capitulation_candidates WHERE nation_id = OLD.controller_id);

    DELETE FROM production_lines
    WHERE nation_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM v_capitulation_candidates WHERE nation_id = OLD.controller_id);

    DELETE FROM training_queue
    WHERE nation_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM v_capitulation_candidates WHERE nation_id = OLD.controller_id);

    DELETE FROM construction_queue
    WHERE nation_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM v_capitulation_candidates WHERE nation_id = OLD.controller_id);

    UPDATE provinces
    SET controller_id = NEW.controller_id
    WHERE controller_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM v_capitulation_candidates WHERE nation_id = OLD.controller_id);
END;

CREATE TABLE IF NOT EXISTS nation_air_wings (
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    region_id INTEGER NOT NULL,
    fighters INTEGER NOT NULL DEFAULT 0,
    cas INTEGER NOT NULL DEFAULT 0,
    strat INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (nation_id, region_id)
);

CREATE TABLE IF NOT EXISTS nation_template_modifiers (
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    template_id INTEGER NOT NULL REFERENCES unit_templates(id) ON DELETE CASCADE,
    attack_mult REAL NOT NULL DEFAULT 1.0,
    defense_mult REAL NOT NULL DEFAULT 1.0,
    max_org_mult REAL NOT NULL DEFAULT 1.0,
    supply_mult REAL NOT NULL DEFAULT 1.0,
    prod_cost_mult REAL NOT NULL DEFAULT 1.0,
    hp_mult REAL NOT NULL DEFAULT 1.0,
    equip_mult REAL NOT NULL DEFAULT 1.0,
    manpower_mult REAL NOT NULL DEFAULT 1.0,
    speed_mult REAL NOT NULL DEFAULT 1.0,
    PRIMARY KEY (nation_id, template_id)
);
