#include "ring.h"
#include <string.h>

static uint16_t crc16(const uint8_t *data, unsigned n)
{
    uint16_t crc = 0xffff;
    while (n--) {
        crc ^= (uint16_t)*data++ << 8;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0);
    }
    return crc;
}

static unsigned be16(const uint8_t *p) { return p[0] * 256u + p[1]; }

static bool reply(struct ring *r, const uint8_t *body, unsigned n)
{
    if (r->count == FIFO_SIZE || n > 12) {
        ++r->dropped;
        return false;
    }
    struct packet *p = &r->fifo[(r->head + r->count) % FIFO_SIZE];
    uint16_t crc = crc16(body, n);
    ++r->token;
    uint8_t header[] = {0, n + 2, 0x21, 0x40, r->token >> 8, r->token};
    memcpy(p->data, header, sizeof(header));
    memcpy(p->data + 6, body, n);
    p->data[6 + n] = crc >> 8;
    p->data[7 + n] = crc;
    p->size = n + 8;
    ++r->count;
    return true;
}

void ring_pop(struct ring *r)
{
    if (r->count) {
        r->head = (r->head + 1) % FIFO_SIZE;
        --r->count;
    }
}

void ring_reset(struct ring *r)
{
    // Glassly suppresses previously seen records across reconnects, even with a new token.
    r->started = r->enabled = r->stream = r->ready = r->power_reported = false;
    r->head = r->count = 0;
    r->touch = (struct touch){0};
}

static bool report_power(struct ring *r, uint8_t battery, bool charging)
{
    if (!reply(r, (uint8_t[]){0x79, 1, charging, battery}, 4)) return false;
    r->power_reported = true;
    r->charging = charging;
    return true;
}

void ring_power_changed(struct ring *r, uint8_t battery, bool charging)
{
    // Coalesce changes during backpressure and leave room for gestures.
    if (r->ready && r->power_reported && r->charging != charging && r->count < FIFO_SIZE - 2)
        report_power(r, battery, charging);
}

bool ring_write(struct ring *r, const uint8_t *frame, unsigned size, uint8_t battery, bool charging)
{
    if (size < 10 || size > MAX_WRITE || be16(frame) != size - 6 ||
        be16(frame + 2) != 0x8140 || crc16(frame + 6, size - 8) != be16(frame + size - 2))
        return false;

    const uint8_t *b = frame + 6;
    unsigned n = size - 8, op = be16(b);
    if (op == 0x3030 && n == 68 && b[2] == 1) {
        ring_reset(r);
        r->started = true;
        return reply(r, (uint8_t[]){0x70, 0x70, 1}, 3);
    }
    if (!r->started) return false;
    switch (op) {
    case 0x8118:
        return n == 3 && b[2] == 0;
    case 0x8104:
    case 0x8163:
        if (n != (op == 0x8104 ? 4u : 3u) || b[2] > 1) return false;
        if (op == 0x8104) r->enabled = b[2] && b[3] == 8;
        else r->stream = b[2];
        r->ready = false;
        r->touch = (struct touch){0};
        return true;
    case 0x3901:
        return n == 2 && report_power(r, battery, charging);
    case 0x8103:
        if (n != 2) return false;
        r->ready = r->enabled && r->stream;
        return reply(r, (uint8_t[]){0x82, 3, r->ready, 8}, 4);
    case 0x8152:
        return n == 3 && b[2] == 1;
    default:
        return false;
    }
}

static void emit(struct ring *r, enum gesture gesture)
{
    uint32_t id = ++r->sequence;
    uint8_t body[] = {0x81, 0x61, r->boot >> 8, r->boot, id >> 24, id >> 16,
                      id >> 8, id, 1, gesture};
    reply(r, body, sizeof(body));
}

// Logical pads are bottom (1), top (2), both (3), or released (0).
void ring_sample(struct ring *r, uint8_t pads, uint32_t ms)
{
    enum { DEBOUNCE = 15, DOUBLE_GAP = 280, LONG_PRESS = 600 };
    struct touch *t = &r->touch;
    if (!r->ready || pads > 3) return;
    if (pads != t->raw) {
        t->raw = pads;
        t->changed = ms;
    }
    if (t->pending && !t->stable && ms - t->released >= DOUBLE_GAP) {
        t->pending = false;
        emit(r, SINGLE);
    }
    if (pads != t->stable && ms - t->changed >= DEBOUNCE) {
        if (!t->stable) {
            t->pressed = ms;
            t->consumed = t->held = false;
            t->origin = 0;
        }
        t->stable = pads;
        if (!pads) {
            if (t->held) emit(r, RELEASE);
            if (!t->consumed) {
                if (t->pending) emit(r, DOUBLE);
                t->pending = !t->pending;
                t->released = ms;
            }
        } else if (!t->consumed && pads != 3) {
            if (t->origin && pads != t->origin) {
                if (t->pending) emit(r, SINGLE);
                t->pending = false;
                emit(r, t->origin == 1 ? UP : DOWN);
                t->consumed = true;
            }
            t->origin = pads;
        }
    }
    if (t->stable && !t->consumed && ms - t->pressed >= LONG_PRESS) {
        if (t->pending) emit(r, SINGLE);
        t->pending = false;
        t->consumed = t->held = true;
        emit(r, HOLD);
    }
}
