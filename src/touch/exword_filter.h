#ifndef EXWORD_TOUCH_FILTER_H
#define EXWORD_TOUCH_FILTER_H

#include <stdint.h>

struct exword_touch_filter {
    int32_t x_q8, y_q8;
    int raw_x, raw_y;
    uint32_t tick;
    int active;
};

static inline void exword_touch_filter_reset(struct exword_touch_filter *f)
{
    f->active = 0;
}

static inline void exword_touch_filter_apply(struct exword_touch_filter *f,
    int level, uint32_t tick, int *x, int *y)
{
    int rx = *x, ry = *y;
    if (!f->active || level <= 0) {
        f->x_q8 = rx << 8;
        f->y_q8 = ry << 8;
        f->active = 1;
    }
    else {
        static const int base_x[5] = {256, 184, 144, 112, 80};
        static const int base_y[5] = {256, 152, 112, 80, 56};
        uint32_t elapsed = tick >= f->tick ? tick - f->tick :
            11059200u - f->tick + tick;
        if (!elapsed) elapsed = 1;
        if (elapsed > 32) elapsed = 32;
        int dx = rx - f->raw_x, dy = ry - f->raw_y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        int speed = (dx > dy ? dx : dy) / (int)elapsed;
        int ax = base_x[level], ay = base_y[level];
        if (speed >= 10) {
            ax = ay = 256;
        }
        else if (speed >= 5) {
            ax += (256 - ax) * 3 / 4;
            ay += (256 - ay) * 3 / 4;
        }
        else if (speed >= 3) {
            ax += (256 - ax) / 2;
            ay += (256 - ay) / 2;
        }
        else if (speed >= 1) {
            ax += (256 - ax) / 4;
            ay += (256 - ay) / 4;
        }
        f->x_q8 += (((rx << 8) - f->x_q8) * ax) / 256;
        f->y_q8 += (((ry << 8) - f->y_q8) * ay) / 256;
    }
    f->raw_x = rx;
    f->raw_y = ry;
    f->tick = tick;
    *x = (f->x_q8 + 128) >> 8;
    *y = (f->y_q8 + 128) >> 8;
}

#endif
