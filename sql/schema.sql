PRAGMA foreign_keys = ON;
PRAGMA journal_mode = WAL;

CREATE TABLE IF NOT EXISTS game_state (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    current_day INTEGER NOT NULL DEFAULT 1,
    start_date TEXT NOT NULL DEFAULT '1939-09-01'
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
    capital_province_id INTEGER REFERENCES provinces(id) DEFERRABLE INITIALLY DEFERRED,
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
    req_tank INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS units (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    template_id INTEGER NOT NULL REFERENCES unit_templates(id),
    province_id INTEGER NOT NULL REFERENCES provinces(id),
    target_province_id INTEGER REFERENCES provinces(id),
    move_progress REAL NOT NULL DEFAULT 0.0,
    org REAL NOT NULL,
    hp REAL NOT NULL DEFAULT 100.0,
    equip_ratio REAL NOT NULL DEFAULT 1.0,
    is_encircled INTEGER NOT NULL DEFAULT 0 CHECK (is_encircled IN (0, 1))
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
    PRIMARY KEY (nation_a_id, nation_b_id),
    CHECK (nation_a_id < nation_b_id)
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
    tanks REAL NOT NULL DEFAULT 0.0
);

CREATE TABLE IF NOT EXISTS equipment_production (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    nation_id INTEGER NOT NULL REFERENCES nations(id) ON DELETE CASCADE,
    equip_type TEXT NOT NULL CHECK (equip_type IN ('INF_KIT', 'TRUCK', 'TANK')),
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
    building_type TEXT NOT NULL CHECK (building_type IN ('CIV', 'MIL', 'INFRA', 'RAIL', 'HUB')),
    progress REAL NOT NULL DEFAULT 0.0,
    cost REAL NOT NULL DEFAULT 600.0
);

CREATE INDEX IF NOT EXISTS idx_provinces_owner_id ON provinces(owner_id);
CREATE INDEX IF NOT EXISTS idx_provinces_controller_id ON provinces(controller_id);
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

    -- Morale & stability shock from capturing / losing capitals (+10 / -15) or city/factory provinces (+1 / -1.5)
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

    -- Capitulation fires when a nation loses its capital AND either holds no core
    -- provinces or has <= 1/3 of its owned provinces left (for nations with 3+ cores).
    INSERT INTO event_log (game_day, event_type, description)
    SELECT
        COALESCE((SELECT current_day FROM game_state WHERE id = 1), 1),
        'CAPITULATION',
        old_n.name || ' (' || old_n.tag || ') has capitulated!'
    FROM nations old_n
    WHERE old_n.id = OLD.controller_id
      AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = old_n.id) > 0
      AND NOT EXISTS (
          SELECT 1 FROM provinces cap
          WHERE cap.id = old_n.capital_province_id
            AND cap.controller_id = old_n.id
      )
      AND (
          (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = old_n.id AND p.controller_id = old_n.id) = 0
          OR (
              (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = old_n.id) >= 3
              AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = old_n.id AND p.controller_id = old_n.id) * 3
                  <= (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = old_n.id)
          )
      );

    -- Disband all remaining divisions of the capitulated nation
    DELETE FROM units
    WHERE nation_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM provinces p WHERE p.owner_id = OLD.controller_id)
      AND NOT EXISTS (
          SELECT 1 FROM provinces cap
          WHERE cap.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id)
            AND cap.controller_id = OLD.controller_id
      )
      AND (
          (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) = 0
          OR (
              (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id) >= 3
              AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) * 3
                  <= (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id)
          )
      );

    -- Clear production lines and training queue of the capitulated nation
    DELETE FROM production_lines
    WHERE nation_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM provinces p WHERE p.owner_id = OLD.controller_id)
      AND NOT EXISTS (
          SELECT 1 FROM provinces cap
          WHERE cap.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id)
            AND cap.controller_id = OLD.controller_id
      )
      AND (
          (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) = 0
          OR (
              (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id) >= 3
              AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) * 3
                  <= (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id)
          )
      );

    DELETE FROM training_queue
    WHERE nation_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM provinces p WHERE p.owner_id = OLD.controller_id)
      AND NOT EXISTS (
          SELECT 1 FROM provinces cap
          WHERE cap.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id)
            AND cap.controller_id = OLD.controller_id
      )
      AND (
          (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) = 0
          OR (
              (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id) >= 3
              AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) * 3
                  <= (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id)
          )
      );

    DELETE FROM construction_queue
    WHERE nation_id = OLD.controller_id
      AND EXISTS (SELECT 1 FROM provinces p WHERE p.owner_id = OLD.controller_id)
      AND NOT EXISTS (
          SELECT 1 FROM provinces cap
          WHERE cap.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id)
            AND cap.controller_id = OLD.controller_id
      )
      AND (
          (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) = 0
          OR (
              (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id) >= 3
              AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) * 3
                  <= (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id)
          )
      );

    -- End active wars involving the capitulated nation
    UPDATE diplomacy
    SET relation_type = 'NEUTRAL', opinion = 0
    WHERE (nation_a_id = OLD.controller_id OR nation_b_id = OLD.controller_id)
      AND relation_type = 'WAR'
      AND EXISTS (SELECT 1 FROM provinces p WHERE p.owner_id = OLD.controller_id)
      AND NOT EXISTS (
          SELECT 1 FROM provinces cap
          WHERE cap.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id)
            AND cap.controller_id = OLD.controller_id
      )
      AND (
          (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) = 0
          OR (
              (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id) >= 3
              AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) * 3
                  <= (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id)
          )
      );

    -- Liberate any foreign provinces occupied by the capitulated nation back to their owner
    UPDATE provinces
    SET controller_id = owner_id
    WHERE controller_id = OLD.controller_id
      AND owner_id <> OLD.controller_id
      AND EXISTS (SELECT 1 FROM provinces p WHERE p.owner_id = OLD.controller_id)
      AND NOT EXISTS (
          SELECT 1 FROM provinces cap
          WHERE cap.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id)
            AND cap.controller_id = OLD.controller_id
      )
      AND (
          (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) = 0
          OR (
              (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id) >= 3
              AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) * 3
                  <= (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id)
          )
      );

    -- Annex all provinces owned by the capitulated nation to their controller (or victor if still held)
    UPDATE provinces
    SET owner_id = CASE WHEN controller_id = OLD.controller_id THEN NEW.controller_id ELSE controller_id END,
        controller_id = CASE WHEN controller_id = OLD.controller_id THEN NEW.controller_id ELSE controller_id END
    WHERE owner_id = OLD.controller_id
      AND NOT EXISTS (
          SELECT 1 FROM provinces cap
          WHERE cap.id = (SELECT capital_province_id FROM nations WHERE id = OLD.controller_id)
            AND cap.controller_id = OLD.controller_id
      )
      AND (
          (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) = 0
          OR (
              (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id) >= 3
              AND (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id AND p.controller_id = OLD.controller_id) * 3
                  <= (SELECT COUNT(*) FROM provinces p WHERE p.owner_id = OLD.controller_id)
          )
      );
END;
