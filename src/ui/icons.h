#ifndef HOI_ICONS_H
#define HOI_ICONS_H

#include "raylib.h"

typedef enum {
    ICON_PP = 0,
    ICON_MANPOWER,
    ICON_CIV_FACTORY,
    ICON_MIL_FACTORY,
    ICON_RAW_MATERIALS,
    ICON_FUEL,
    ICON_FOOD,
    ICON_BUDGET,
    ICON_ESCALATION,
    ICON_WAR,
    ICON_INF_KIT,
    ICON_TRUCK,
    ICON_TANK,
    ICON_INFRA,
    ICON_RAIL,
    ICON_HUB,
    ICON_STABILITY,
    ICON_MORALE,
    ICON_RUBBER
} HudIconType;

void draw_hud_icon(HudIconType type, float x, float y, float size);

#endif
