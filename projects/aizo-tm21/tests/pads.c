#include <assert.h>
#include <stdio.h>
#include "../firmware/bsp_pad.h"

static void rest(struct pad_filter *pad, unsigned base)
{
    for (unsigned i = 0; i < 32; ++i) {
        pad_update(pad, base + (i % 3) - 1);
        assert(!pad->down);
    }
    assert(pad->threshold == 20);
}

int main(void)
{
    assert(pad_position(0, 0) == 0);
    assert(pad_position(100, 40) == 1);
    assert(pad_position(100, 80) == 3);
    assert(pad_position(45, 80) == 2);
    struct pad_filter a = {0}, b = {0};
    rest(&a, 350);
    rest(&b, 2300);
    for (int i = 0; i < 300; ++i) {
        pad_update(&a, 380);
        pad_update(&b, 2300 + i % 3);
        assert(a.down && !b.down);
    }
    pad_update(&a, 365);
    assert(a.down);
    pad_update(&a, 352);
    assert(!a.down);
    for (int i = 0; i < 800; ++i) {
        pad_update(&a, 350 + i / 64);
        assert(!a.down);
    }
    pad_update(&a, 4095);
    assert(a.clipped && !a.threshold && !a.down);
    rest(&a, 500);
    a.samples = UINT16_MAX;
    pad_update(&a, 530);
    assert(a.down && a.samples == 0 && a.peak == 30);
    pad_update(&a, 0);
    assert(!a.threshold && !a.down && !a.strength);
    puts("Independent pad calibration, noise, hold, release, drift, saturation and rollover passed");
}
