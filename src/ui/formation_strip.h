#ifndef CARTOGRAPH_FORMATION_STRIP_H
#define CARTOGRAPH_FORMATION_STRIP_H

#include "ui/i18n.h"

// Shared by the army and navy: compact cards followed by the same large '+' button.
static inline Rectangle formation_strip_bounds(int count, bool show, int min_x, int sw, int sh) {
    if (count<=0 && !show) return (Rectangle){0};
    int max_x=sw-ui_s(62), available=max_x-min_x;
    if (available<=0) return (Rectangle){0};
    int width=ui_s(12)+ui_s(54)+count*(ui_s(182)+ui_s(6));
    if (width>available) width=available;
    int x=(sw-width)/2;
    if (x<min_x) x=min_x;
    if (x+width>max_x) x=max_x-width;
    return (Rectangle){(float)x,(float)(sh-ui_s(88)),(float)width,(float)ui_s(54)};
}

#endif
