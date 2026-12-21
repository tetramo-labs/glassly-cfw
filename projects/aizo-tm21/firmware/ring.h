#ifndef GLASSLY_TM21_H
#define GLASSLY_TM21_H

#include <stdbool.h>
#include <stdint.h>

enum gesture { SINGLE = 1, DOUBLE, HOLD, UP, DOWN, RELEASE };
enum { MAX_WRITE = 96, FIFO_SIZE = 16 };

struct packet {
    uint8_t size, data[20];
};

struct touch {
    uint32_t changed, pressed, released;
    uint8_t raw, stable, origin;
    bool pending, consumed, held;
};

struct ring {
    struct touch touch;
    uint32_t sequence;
    uint16_t boot, token;
    bool started, enabled, stream, ready, power_reported, charging;
    struct packet fifo[FIFO_SIZE];
    uint8_t head, count;
    uint32_t dropped;
};

void ring_reset(struct ring *r);
bool ring_write(struct ring *r, const uint8_t *frame, unsigned size, uint8_t battery, bool charging);
void ring_power_changed(struct ring *r, uint8_t battery, bool charging);
void ring_sample(struct ring *r, uint8_t pads, uint32_t ms);
void ring_pop(struct ring *r);

#endif
