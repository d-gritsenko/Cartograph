#ifndef CARTOGRAPH_NAVY_PANEL_H
#define CARTOGRAPH_NAVY_PANEL_H

#include "ui/hud.h"

void navy_clear_selection(HudState *hud);
void navy_select_fleet(HudState *hud, const WorldSnapshot *world, MapSeaZone zone, int movement_id, int force_id, int port_id);
void navy_reconcile_selection(HudState *hud, const WorldSnapshot *world);
bool navy_panel_visible(const HudState *hud);
bool navy_view_active(const HudState *hud);
bool navy_panel_wants_mouse(const HudState *hud, Vector2 mouse, int screen_w, int screen_h);
bool navy_panel_draw(HudState *hud, HoIDB *db, const WorldSnapshot *world, int screen_w, int screen_h);

#endif
