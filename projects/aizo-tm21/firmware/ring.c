#include "ring.h"

static uint16_t crc16(const uint8_t *data, unsigned n)
{
    uint16_t crc = 0xffff;
    while (n--) {
        // One CCITT-FALSE byte per step, without an eight-iteration inner loop.
        unsigned x = (crc >> 8) ^ *data++;
        x ^= x >> 4;
        crc = (crc << 8) ^ (x << 12) ^ (x << 5) ^ x;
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
    p->data[0] = 0;
    p->data[1] = n + 2;
    p->data[2] = 0x21;
    p->data[3] = 0x40;
    p->data[4] = r->token >> 8;
    p->data[5] = r->token;
    for (unsigned i = 0; i < n; ++i) p->data[i + 6] = body[i];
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

bool ring_diagnostic_reply(struct ring *r, enum ring_command cmd, const uint8_t snapshot[9])
{
    if (!r->started || cmd < CMD_PAD0) return false;
#ifdef TM21_OPTICAL_READ
    if (cmd > CMD_SENSOR_LAST) return false;
#elif defined(TM21_LINE_VOLTAGE)
    if (cmd > CMD_LINE_VOLTAGE) return false;
#elif defined(TM21_INDICATOR_PROBE)
    if (cmd > CMD_PULSE_LAST) return false;
#elif defined(TM21_INPUT_PROBE)
    if (cmd > CMD_INPUT_PROBE) return false;
#else
    if (cmd > CMD_BOARD_LAST) return false;
#endif
    uint8_t body[12];
    body[0] = 0x79;
    body[1] = cmd < CMD_PORT_A ? 0xf0 : 0xf1;
    body[2] = cmd < CMD_PORT_A ? cmd - CMD_PAD0 : cmd - CMD_PORT_A;
#ifdef TM21_OPTICAL_READ
    if (cmd >= CMD_SENSOR_ID) {
        body[1] = 0xf3;
        body[2] = cmd - CMD_SENSOR_ID;
    }
#endif
#ifdef TM21_INPUT_PROBE
    if (cmd >= CMD_INPUT_PROBE) { body[1] = 0xf4; body[2] = cmd - CMD_INPUT_PROBE; }
#endif
#ifdef TM21_LINE_VOLTAGE
    if (cmd == CMD_LINE_VOLTAGE) { body[1] = 0xf5; body[2] = 0; }
#endif
    volatile uint8_t *out = body + 3;
    for (unsigned i = 0; i < 9; ++i) out[i] = snapshot[i];
    return reply(r, body, sizeof(body));
}

#ifdef TM21_OPTICAL_PROBE
bool ring_probe_reply(struct ring *r, uint8_t result)
{
    return r->started && reply(r, (uint8_t[]){0x79, 0xf2, 0x33, result}, 4);
}
#endif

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

enum ring_command ring_decode(const uint8_t *frame, unsigned size)
{
    if (size < 10 || size > MAX_WRITE || be16(frame) != size - 6 ||
        be16(frame + 2) != 0x8140) return CMD_INVALID;

    const uint8_t *b = frame + 6;
    unsigned n = size - 8;
    enum ring_command cmd = CMD_INVALID;
    switch (be16(b)) {
    case 0x3030:
        if (n == 68 && b[2] == 1) cmd = CMD_OPEN;
        break;
    case 0x8118:
        if (n == 3 && b[2] == 0) cmd = CMD_WAKE;
        break;
    case 0x8104:
        if (n == 4 && b[2] <= 1) cmd = b[2] && b[3] == 8 ? CMD_TOUCH_ON : CMD_TOUCH_OFF;
        break;
    case 0x8163:
        if (n == 3 && b[2] <= 1) cmd = b[2] ? CMD_STREAM_ON : CMD_STREAM_OFF;
        break;
    case 0x39f0:
        if (n == 3 && b[2] < 2) cmd = b[2] ? CMD_PAD1 : CMD_PAD0;
        break;
    case 0x39f1:
        if (n == 3 && b[2] <= CMD_BOARD_LAST - CMD_PORT_A) cmd = CMD_PORT_A + b[2];
        break;
#ifdef TM21_OPTICAL_PROBE
    case 0x39f2:
        if (n == 3 && b[2] == 0x33) cmd = CMD_OPTICAL_PROBE;
        break;
#elif defined(TM21_OPTICAL_READ)
    case 0x39f3:
        if (n == 3 && b[2] <= CMD_SENSOR_LAST - CMD_SENSOR_ID) cmd = CMD_SENSOR_ID + b[2];
        break;
#endif
#ifdef TM21_INPUT_PROBE
    case 0x39f4:
        if (n == 3 && b[2] == 0) cmd = CMD_INPUT_PROBE;
#ifdef TM21_INDICATOR_PROBE
        if (n == 3 && b[2] >= 1 && b[2] <= 5) cmd = CMD_PULSE_FIRST + b[2] - 1;
#endif
        break;
#endif
#ifdef TM21_LINE_VOLTAGE
    case 0x39f5:
        if (n == 3 && b[2] == 0) cmd = CMD_LINE_VOLTAGE;
        break;
#endif
    case 0x3901:
        if (n == 2) cmd = CMD_POWER;
        break;
    case 0x8103:
        if (n == 2) cmd = CMD_STATUS;
        break;
    case 0x8152:
        if (n == 3 && b[2] == 1) cmd = CMD_ACK;
        break;
    }
    return cmd != CMD_INVALID && crc16(b, n) == be16(b + n) ? cmd : CMD_INVALID;
}

bool ring_apply(struct ring *r, enum ring_command command, uint8_t battery, bool charging)
{
    if (command == CMD_OPEN) {
        ring_reset(r);
        r->started = true;
        return reply(r, (uint8_t[]){0x70, 0x70, 1}, 3);
    }
    if (!r->started) return false;
    switch (command) {
    case CMD_WAKE:
    case CMD_ACK:
        return true;
    case CMD_TOUCH_ON:
    case CMD_TOUCH_OFF:
    case CMD_STREAM_ON:
    case CMD_STREAM_OFF:
        if (command == CMD_TOUCH_ON || command == CMD_TOUCH_OFF)
            r->enabled = command == CMD_TOUCH_ON;
        else r->stream = command == CMD_STREAM_ON;
        r->ready = false;
        r->touch = (struct touch){0};
        return true;
    case CMD_POWER:
        return report_power(r, battery, charging);
    case CMD_STATUS:
        r->ready = r->enabled && r->stream;
        return reply(r, (uint8_t[]){0x82, 3, r->ready, 8}, 4);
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

// Preserve the wire convention TK0 -> TK1 = UP. The wearer can rotate
// the ring. The signal identifies a traversal, not a physical orientation.
void ring_sample(struct ring *r, uint8_t pads, uint32_t ms)
{
    enum { DEBOUNCE = 15, DOUBLE_GAP = 280, LONG_PRESS = 1000 };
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
        // A slow stroke can spend most of a second on each side. Only
        // stationary contact counts toward a hold, including in the center.
        if (pads) t->pressed = ms;
        if (!t->stable) {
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
    if (t->stable && pads == t->stable && !t->consumed && ms - t->pressed >= LONG_PRESS) {
        if (t->pending) emit(r, SINGLE);
        t->pending = false;
        t->consumed = t->held = true;
        emit(r, HOLD);
    }
}
