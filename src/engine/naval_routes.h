#ifndef CARTOGRAPH_NAVAL_ROUTES_H
#define CARTOGRAPH_NAVAL_ROUTES_H

#include <string.h>

// Connected sea regions, with travel time in game days for each neighboring pair.
static inline const char *naval_route_zone(int index) {
    static const char *const zones[] = {"BALTIC", "NORTH_SEA", "CHANNEL", "MED"};
    return index >= 0 && index < 4 ? zones[index] : NULL;
}

static inline int naval_route_index(const char *zone) {
    if (zone) for (int i = 0; i < 4; i++) {
        if (strcmp(zone, naval_route_zone(i)) == 0) return i;
    }
    return -1;
}

static inline int naval_route_leg_days(int edge) {
    return edge >= 0 && edge < 3 ? (edge == 2 ? 4 : 2) : 0;
}

static inline int naval_route_days(const char *from, const char *to) {
    int a = naval_route_index(from), b = naval_route_index(to);
    if (a < 0 || b < 0) return 0;
    if (a > b) { int tmp = a; a = b; b = tmp; }
    int days = 0;
    for (int i = a; i < b; i++) days += naval_route_leg_days(i);
    return days;
}

#endif
