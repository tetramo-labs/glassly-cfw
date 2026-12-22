#ifndef GLASSLY_TM21_H
#define GLASSLY_TM21_H

#include <stdbool.h>
#include <stdint.h>

enum gesture { SINGLE = 1, DOUBLE, HOLD, UP, DOWN, RELEASE };
enum { MAX_WRITE = 96, FIFO_SIZE = 16 };

struct packet {
    _Alignas(4) uint8_t data[20];
    uint8_t size;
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
enum ring_command {
    CMD_INVALID, CMD_OPEN, CMD_WAKE, CMD_TOUCH_ON, CMD_TOUCH_OFF, CMD_STREAM_ON,
    CMD_STREAM_OFF, CMD_POWER, CMD_STATUS, CMD_ACK, CMD_PAD0, CMD_PAD1,
    CMD_PORT_A, CMD_PORT_B, CMD_PULL_A, CMD_PULL_B, CMD_CHARGER,
    CMD_WEAK_A, CMD_WEAK_B, CMD_ROUTES_A, CMD_ROUTES_B, CMD_RESET_INFO,
#ifndef TM21_LEGACY_STOP
    CMD_TOUCH_STATUS, CMD_BOARD_LAST = CMD_TOUCH_STATUS,
#else
    CMD_BOARD_LAST = CMD_RESET_INFO,
#endif
#ifdef TM21_LINE_VOLTAGE
    CMD_LINE_VOLTAGE,
#elif defined(TM21_INPUT_PROBE)
    CMD_INPUT_PROBE,
#ifdef TM21_INDICATOR_PROBE
    CMD_PULSE_FIRST, CMD_PULSE_LAST = CMD_PULSE_FIRST + 4,
#endif
#elif defined(TM21_OPTICAL_PROBE)
    CMD_OPTICAL_PROBE,
#elif defined(TM21_OPTICAL_READ)
    CMD_SENSOR_ID, CMD_SENSOR_FIFO_POS, CMD_SENSOR_CLOCK, CMD_SENSOR_CTRL,
    CMD_SENSOR_SLOTS, CMD_SENSOR_TIMING,
#ifdef TM21_OPTICAL_MAP
    CMD_SENSOR_EXTRA, CMD_SENSOR_LAST = CMD_SENSOR_EXTRA + 12,
#else
    CMD_SENSOR_LAST = CMD_SENSOR_TIMING,
#endif
#endif
};
enum ring_command ring_decode(const uint8_t *frame, unsigned size);
bool ring_apply(struct ring *r, enum ring_command command, uint8_t battery, bool charging);
#ifdef TM21_OPTICAL_PROBE
bool ring_probe_reply(struct ring *r, uint8_t result);
#endif
bool ring_diagnostic_reply(struct ring *r, enum ring_command cmd, const uint8_t snapshot[9]);
void ring_power_changed(struct ring *r, uint8_t battery, bool charging);
void ring_sample(struct ring *r, uint8_t pads, uint32_t ms);
void ring_pop(struct ring *r);

#endif
