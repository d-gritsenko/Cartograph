#include "ui/icons.h"

#include <math.h>

void draw_hud_icon(HudIconType type, float x, float y, float size) {
    float cx = x + size * 0.5f;
    float cy = y + size * 0.5f;
    float r = size * 0.42f;

    switch (type) {
        case ICON_PP: {
            Color col = (Color){229, 192, 123, 255};
            DrawPoly((Vector2){cx, cy}, 5, r * 1.05f, -90.0f, col);
            DrawPoly((Vector2){cx, cy}, 5, r * 0.45f, -54.0f, (Color){44, 34, 18, 255});
            break;
        }
        case ICON_MANPOWER: {
            Color col = (Color){126, 178, 224, 255};
            DrawCircle((int)cx, (int)(y + size * 0.30f), size * 0.19f, col);
            DrawRectangleRounded(
                (Rectangle){cx - size * 0.31f, y + size * 0.52f, size * 0.62f, size * 0.40f},
                0.7f, 6, col);
            break;
        }
        case ICON_CIV_FACTORY: {
            Color col = (Color){218, 166, 94, 255};
            DrawRectangle((int)(x + size * 0.10f), (int)(y + size * 0.48f),
                          (int)(size * 0.80f), (int)(size * 0.42f), col);
            DrawTriangle(
                (Vector2){x + size * 0.10f, y + size * 0.48f},
                (Vector2){x + size * 0.50f, y + size * 0.48f},
                (Vector2){x + size * 0.50f, y + size * 0.22f}, col);
            DrawTriangle(
                (Vector2){x + size * 0.50f, y + size * 0.48f},
                (Vector2){x + size * 0.90f, y + size * 0.48f},
                (Vector2){x + size * 0.90f, y + size * 0.22f}, col);
            DrawRectangle((int)(x + size * 0.22f), (int)(y + size * 0.60f),
                          (int)(size * 0.16f), (int)(size * 0.16f), (Color){28, 32, 38, 255});
            DrawRectangle((int)(x + size * 0.60f), (int)(y + size * 0.60f),
                          (int)(size * 0.16f), (int)(size * 0.16f), (Color){28, 32, 38, 255});
            break;
        }
        case ICON_MIL_FACTORY: {
            Color col = (Color){142, 188, 126, 255};
            for (int i = 0; i < 6; i++) {
                float ang = (float)i * (3.14159265f / 3.0f);
                float px = cx + cosf(ang) * r * 0.85f;
                float py = cy + sinf(ang) * r * 0.85f;
                DrawCircle((int)px, (int)py, size * 0.13f, col);
            }
            DrawCircle((int)cx, (int)cy, r * 0.78f, col);
            DrawCircle((int)cx, (int)cy, r * 0.34f, (Color){24, 28, 34, 255});
            break;
        }
        case ICON_RAW_MATERIALS: {
            /* Silver-slate ore / ingot crate */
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
        case ICON_FUEL: {
            /* Warm amber oil droplet */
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
        case ICON_FOOD: {
            /* Warm green-gold wheat stalk / grain */
            Color col = (Color){168, 198, 108, 255};
            DrawLineEx((Vector2){cx - size * 0.18f, y + size * 0.86f},
                       (Vector2){cx + size * 0.22f, y + size * 0.16f}, 2.0f, col);
            DrawCircle((int)(cx - size * 0.04f), (int)(y + size * 0.60f), size * 0.11f, col);
            DrawCircle((int)(cx + size * 0.12f), (int)(y + size * 0.44f), size * 0.11f, col);
            DrawCircle((int)(cx - size * 0.16f), (int)(y + size * 0.44f), size * 0.10f, col);
            DrawCircle((int)(cx + size * 0.04f), (int)(y + size * 0.26f), size * 0.10f, col);
            break;
        }
        case ICON_BUDGET: {
            /* Muted gold treasury coin */
            Color outer = (Color){222, 188, 96, 255};
            Color inner = (Color){158, 126, 48, 255};
            DrawCircle((int)cx, (int)cy, r * 0.98f, outer);
            DrawCircleLinesV((Vector2){cx, cy}, r * 0.72f, inner);
            DrawRectangle((int)(cx - size * 0.07f), (int)(cy - size * 0.24f),
                          (int)(size * 0.14f) > 1 ? (int)(size * 0.14f) : 2, (int)(size * 0.48f), inner);
            DrawRectangle((int)(cx - size * 0.18f), (int)(cy - size * 0.08f),
                          (int)(size * 0.36f), (int)(size * 0.12f) > 1 ? (int)(size * 0.12f) : 2, inner);
            break;
        }
        case ICON_ESCALATION: {
            /* Crimson-amber warning flame / diamond */
            Color col = (Color){218, 96, 76, 255};
            DrawTriangle(
                (Vector2){cx - r * 0.95f, cy + r * 0.80f},
                (Vector2){cx + r * 0.95f, cy + r * 0.80f},
                (Vector2){cx, cy - r * 0.95f}, col);
            DrawRectangle((int)(cx - 1.0f), (int)(cy - size * 0.14f), 2, (int)(size * 0.28f),
                          (Color){24, 18, 18, 255});
            DrawCircle((int)cx, (int)(cy + size * 0.22f), size * 0.07f, (Color){24, 18, 18, 255});
            break;
        }
        case ICON_WAR: {
            /* Crossed swords notification emblem */
            Color blade = (Color){236, 224, 210, 255};
            Color hilt = (Color){229, 192, 123, 255};
            float t = size * 0.11f;
            if (t < 1.8f) t = 1.8f;

            Vector2 a1 = {x + size * 0.18f, y + size * 0.80f};
            Vector2 a2 = {x + size * 0.80f, y + size * 0.18f};
            Vector2 b1 = {x + size * 0.82f, y + size * 0.80f};
            Vector2 b2 = {x + size * 0.20f, y + size * 0.18f};
            DrawLineEx(a1, a2, t, blade);
            DrawLineEx(b1, b2, t, blade);

            /* Crossguards */
            DrawLineEx((Vector2){x + size * 0.24f, y + size * 0.56f},
                       (Vector2){x + size * 0.44f, y + size * 0.76f}, t, hilt);
            DrawLineEx((Vector2){x + size * 0.76f, y + size * 0.56f},
                       (Vector2){x + size * 0.56f, y + size * 0.76f}, t, hilt);

            /* Pommels */
            DrawCircleV(a1, t * 0.7f, hilt);
            DrawCircleV(b1, t * 0.7f, hilt);
            break;
        }
        case ICON_INF_KIT: {
            /* Stylized rifle & ammo crate */
            Color steel = (Color){200, 210, 222, 255};
            Color wood = (Color){168, 128, 86, 255};
            DrawLineEx((Vector2){x + size * 0.16f, y + size * 0.76f},
                       (Vector2){x + size * 0.50f, y + size * 0.44f}, size * 0.14f, wood);
            DrawLineEx((Vector2){x + size * 0.44f, y + size * 0.50f},
                       (Vector2){x + size * 0.86f, y + size * 0.18f}, size * 0.10f, steel);
            DrawRectangle((int)(x + size * 0.56f), (int)(y + size * 0.56f),
                          (int)(size * 0.30f), (int)(size * 0.24f), wood);
            break;
        }
        case ICON_TRUCK: {
            /* Military cargo truck silhouette */
            Color body = (Color){142, 178, 132, 255};
            Color cab = (Color){118, 152, 110, 255};
            Color wheel = (Color){28, 32, 38, 255};
            DrawRectangle((int)(x + size * 0.10f), (int)(y + size * 0.34f),
                          (int)(size * 0.50f), (int)(size * 0.36f), body);
            DrawRectangle((int)(x + size * 0.60f), (int)(y + size * 0.44f),
                          (int)(size * 0.28f), (int)(size * 0.26f), cab);
            DrawCircle((int)(x + size * 0.28f), (int)(y + size * 0.74f), size * 0.13f, wheel);
            DrawCircle((int)(x + size * 0.72f), (int)(y + size * 0.74f), size * 0.13f, wheel);
            break;
        }
        case ICON_TANK: {
            /* Armored tank silhouette */
            Color hull = (Color){214, 158, 92, 255};
            Color dark = (Color){52, 46, 38, 255};
            DrawRectangle((int)(x + size * 0.12f), (int)(y + size * 0.54f),
                          (int)(size * 0.74f), (int)(size * 0.24f), dark);
            DrawRectangle((int)(x + size * 0.18f), (int)(y + size * 0.44f),
                          (int)(size * 0.60f), (int)(size * 0.16f), hull);
            DrawRectangle((int)(x + size * 0.30f), (int)(y + size * 0.28f),
                          (int)(size * 0.34f), (int)(size * 0.18f), hull);
            DrawLineEx((Vector2){x + size * 0.62f, y + size * 0.36f},
                       (Vector2){x + size * 0.92f, y + size * 0.36f}, size * 0.10f, hull);
            break;
        }
        case ICON_INFRA: {
            /* Minimal highway / railway perspective bars */
            Color road = (Color){168, 178, 192, 255};
            Color mark = (Color){229, 192, 123, 255};
            DrawTriangle(
                (Vector2){x + size * 0.12f, y + size * 0.88f},
                (Vector2){x + size * 0.88f, y + size * 0.88f},
                (Vector2){cx, y + size * 0.12f}, road);
            DrawLineEx((Vector2){cx, y + size * 0.24f}, (Vector2){cx, y + size * 0.42f}, 1.5f, mark);
            DrawLineEx((Vector2){cx, y + size * 0.56f}, (Vector2){cx, y + size * 0.80f}, 2.0f, mark);
            break;
        }
        case ICON_RAIL: {
            /* Parallel steel rails with timber ties */
            Color tie = (Color){146, 114, 78, 255};
            Color rail = (Color){212, 218, 228, 255};
            float t = size * 0.10f;
            if (t < 1.3f) t = 1.3f;
            for (int i = 0; i < 3; i++) {
                float ty = y + size * (0.24f + 0.26f * (float)i);
                DrawLineEx((Vector2){x + size * 0.14f, ty}, (Vector2){x + size * 0.86f, ty}, t, tie);
            }
            DrawLineEx((Vector2){x + size * 0.30f, y + size * 0.12f}, (Vector2){x + size * 0.30f, y + size * 0.88f}, t, rail);
            DrawLineEx((Vector2){x + size * 0.70f, y + size * 0.12f}, (Vector2){x + size * 0.70f, y + size * 0.88f}, t, rail);
            break;
        }
        case ICON_HUB: {
            /* Supply Hub depot diamond with teal-gold core */
            Color outer = (Color){82, 186, 162, 255};
            Color core = (Color){229, 192, 123, 255};
            DrawPoly((Vector2){cx, cy}, 4, r * 1.05f, 45.0f, outer);
            DrawPoly((Vector2){cx, cy}, 4, r * 0.52f, 45.0f, (Color){22, 28, 34, 255});
            DrawCircle((int)cx, (int)cy, r * 0.26f, core);
            break;
        }
        case ICON_STABILITY: {
            /* Balanced scales representing stability & popular support */
            Color col = (Color){122, 182, 224, 255};
            DrawLineEx((Vector2){cx, y + size * 0.16f}, (Vector2){cx, y + size * 0.84f}, 1.8f, col);
            DrawLineEx((Vector2){x + size * 0.26f, y + size * 0.84f}, (Vector2){x + size * 0.74f, y + size * 0.84f}, 2.0f, col);
            DrawLineEx((Vector2){x + size * 0.16f, y + size * 0.30f}, (Vector2){x + size * 0.84f, y + size * 0.30f}, 1.8f, col);
            DrawCircle((int)(x + size * 0.22f), (int)(y + size * 0.52f), size * 0.14f, col);
            DrawCircle((int)(x + size * 0.78f), (int)(y + size * 0.52f), size * 0.14f, col);
            break;
        }
        case ICON_MORALE: {
            /* Rally flag / banner representing combat morale */
            Color pole = (Color){216, 222, 233, 255};
            Color flag = (Color){229, 192, 123, 255};
            DrawLineEx((Vector2){x + size * 0.24f, y + size * 0.14f}, (Vector2){x + size * 0.24f, y + size * 0.88f}, 2.0f, pole);
            DrawTriangle(
                (Vector2){x + size * 0.26f, y + size * 0.16f},
                (Vector2){x + size * 0.26f, y + size * 0.58f},
                (Vector2){x + size * 0.88f, y + size * 0.36f}, flag);
            break;
        }
    }
}
