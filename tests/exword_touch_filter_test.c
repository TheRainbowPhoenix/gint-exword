#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../src/touch/exword_filter.h"

int main(void)
{
    struct exword_touch_filter f = {0};
    int x = 100, y = 100;
    exword_touch_filter_apply(&f, 0, 10, &x, &y);
    assert(x == 100 && y == 100);
    x = 110; y = 113;
    exword_touch_filter_apply(&f, 0, 11, &x, &y);
    assert(x == 110 && y == 113);

    exword_touch_filter_reset(&f);
    x = 100; y = 100;
    exword_touch_filter_apply(&f, 4, 11059200u - 1, &x, &y);
    x = 100; y = 103;
    exword_touch_filter_apply(&f, 4, 0, &x, &y);
    assert(x == 100 && y > 100 && y < 103);
    x = 100; y = 98;
    exword_touch_filter_apply(&f, 4, 1, &x, &y);
    assert(y >= 98 && y <= 103);

    exword_touch_filter_reset(&f);
    x = 20; y = 100;
    exword_touch_filter_apply(&f, 4, 5, &x, &y);
    x = 50; y = 140;
    exword_touch_filter_apply(&f, 4, 6, &x, &y);
    assert(x == 50 && y == 140);

    exword_touch_filter_reset(&f);
    x = 50; y = 50;
    exword_touch_filter_apply(&f, 3, 80, &x, &y);
    x = 51; y = 51;
    exword_touch_filter_apply(&f, 3, 81, &x, &y);
    assert(y == 50 || y == 51);
    x = 200; y = 200;
    exword_touch_filter_reset(&f);
    exword_touch_filter_apply(&f, 3, 82, &x, &y);
    assert(x == 200 && y == 200);
    puts("touch filter host tests passed");
    return 0;
}
