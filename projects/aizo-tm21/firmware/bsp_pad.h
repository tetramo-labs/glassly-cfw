#ifndef GLASSLY_TM21_PAD_H
#define GLASSLY_TM21_PAD_H
#include <stdint.h>
#include <stdbool.h>

// Each electrode has a different resting capacitance. TKBCNT is shared.
// Measure a quiet window on each input before allowing any gesture.
struct pad_filter {
    int32_t base_q8;
    uint16_t samples, raw, low, high;
    uint8_t settling, window, threshold, peak, strength;
    bool down, clipped;
};

static inline __attribute__((always_inline))
void pad_update(volatile struct pad_filter *p, uint16_t count)
{
    ++p->samples;
    p->raw = count;
    if (p->settling < 4) {
        ++p->settling;
        return;
    }
    if (!count || count >= 4095) {
        p->clipped = true;
        p->window = 0;
        p->threshold = 0;
        p->down = false;
        p->strength = 0;
        p->base_q8 = 0;
        return;
    }
    if (!p->threshold) {
        if (!p->window || count < p->low) p->low = count;
        if (!p->window || count > p->high) p->high = count;
        if (p->high - p->low > 16) {
            p->window = 0;
            return;
        }
        if (++p->window == 16) {
            p->base_q8 = (p->high + p->low) << 7;
            // On the worn TM21 a stationary hold raised the adjacent pad
            // by up to 13 counts. A direct touch raised it by about 80–100.
            unsigned threshold = 2 * (p->high - p->low) + 3;
            p->threshold = threshold < 20 ? 20 : threshold;
            p->peak = 0;
        }
        return;
    }

    int delta = count - ((p->base_q8 + 128) >> 8);
    if (delta > p->peak) p->peak = delta > 255 ? 255 : delta;
    if (delta >= p->threshold) p->down = true;
    else if (delta <= p->threshold / 2) p->down = false;
    p->strength = !p->down ? 0 : delta > 255 ? 255 : delta;
    // Track slow drift only at rest. A held finger must not become the baseline.
    if (!p->down && delta <= p->threshold / 2) {
        int error = ((int)count << 8) - p->base_q8;
        p->base_q8 += error / (delta < -(int)p->threshold ? 4 : 64);
    }
}

// 1.1.6 recorded peaks near 100 on TK0 and 80 on TK1. A stroke
// crosses a region where both channels are down. Track which end is
// stronger, with a central band to tolerate jitter during a hold.
static inline uint8_t pad_position(uint8_t tk0, uint8_t tk1)
{
    unsigned a = tk0 * 4u, b = tk1 * 5u;
    if (!a && !b) return 0;
    if (2 * a > 3 * b) return 1;
    if (2 * b > 3 * a) return 2;
    return 3;
}
#endif
