#ifndef NIMO_RAM_H
#define NIMO_RAM_H

#ifdef NIMO_1164
#define NIMO_BASE_VERSION "1.1.6.4"
#define NIMO_RAM_BASE 0x020ac6c4
#define NIMO_CRUMB_BASE 0x020ad6c4
#define NIMO_LIT_FLAG 0x02012154
#define NIMO_BLANK_TICKS 0x02013554
#else
#define NIMO_BASE_VERSION "1.1.5.1"
#define NIMO_RAM_BASE 0x0209be74
#define NIMO_CRUMB_BASE 0x0209ce74

#define NIMO_LIT_FLAG 0x02011a3a
#define NIMO_BLANK_TICKS 0x02012a38
#endif

#define NIMO_RAM_BYTES 0x1000
#define NIMO_RAM_OWNED 8
#define NIMO_RAM_GATE_SKIPS 12
#define NIMO_RAM_DARK 0x7f
#define NIMO_CRUMB_BYTES 0x100
#define NIMO_IMU_RING 64u

#ifndef __ASSEMBLER__
#include <stddef.h>
#include <stdint.h>

#define NIMO_RAM_MAGIC 0x394d524eu
#define NIMO_CRUMB_MAGIC 0x3642434eu

struct nimo_session;

enum { NIMO_LANE_ROUTER, NIMO_LANE_UI, NIMO_LANE_PUMP, NIMO_LANES };
enum {
    NIMO_STAGE_IDLE, NIMO_STAGE_ROUTER, NIMO_STAGE_POSTED, NIMO_STAGE_DISPATCH, NIMO_STAGE_RENDER,
    NIMO_STAGE_PRESENT, NIMO_STAGE_REPLY, NIMO_STAGE_DONE, NIMO_STAGE_TICK, NIMO_STAGES
};

typedef struct {
    uint32_t seq;
    uint32_t len;
    uint8_t stage;
    uint8_t key;
    uint8_t mode;
    uint8_t reserved;
} nimo_crumb;

typedef struct {
    uint32_t magic;
    uint32_t check;
    uint32_t boot;
    uint32_t reserved;
    nimo_crumb lane[NIMO_LANES];
} nimo_crumbs;

typedef struct {
    uint32_t magic;
    struct nimo_session *session;
    volatile uint8_t owned;
    uint8_t brightness;
    uint8_t brightness_set;
    uint8_t eye;
    volatile uint32_t gate_skips;
    void *timer;
    volatile uint32_t jobs;
    uint16_t epoch;
    uint16_t reserved;
    uint32_t commands;
    uint32_t scene_messages;
    uint32_t scene_failures;
    uint32_t presents;
    uint32_t present_rows;
    uint32_t presents_deferred;
    uint32_t flush_errors;
    uint32_t settled_sent;
    uint32_t busy;
    uint32_t alloc_failures;
    uint32_t acquires;
    uint32_t releases;
    uint32_t pump_ticks;
    uint32_t boot;
    uint8_t crumbs;
    uint8_t lane;
    uint8_t reserved2[2];
    nimo_crumb last[NIMO_LANES];
    uint8_t pinned;
    uint8_t front;
    uint8_t back;
    uint8_t dark;
    uint32_t repins;
    uint32_t inputs;
    uint8_t lease_brightness;
    uint8_t brightness_changed;
    uint8_t acquired;
    uint8_t pump_period;
    uint32_t ancs_lease_until;
    uint32_t ancs_notifications;
    uint16_t ancs_sent;
    uint16_t ancs_drops;
    uint32_t ancs_allowed;
    uint32_t input_lease_until;
    uint8_t ancs_send_errors;
    volatile uint8_t imu_posted;
    uint8_t imu_overruns;
    uint8_t reserved5;
    uint32_t imu_lease_until;
    volatile uint16_t imu_write;
    volatile uint16_t imu_read;
    uint32_t imu_time;
    uint16_t imu_batches;
    uint16_t heads;
    int16_t imu_ring[NIMO_IMU_RING][3];
    uint32_t light_lease_until;
    void *light_timer;
    uint16_t light_interval;
    uint16_t light_period;
    uint16_t light_samples;
    uint16_t light_failures;
    volatile uint8_t light_posted;
    uint8_t light_forced;
    uint8_t expiry_posted;
    uint8_t eye_off;
    uint32_t display_lease_until;
    uint16_t darks;
    uint16_t wakes;
    void *power_off_timer;
    uint32_t power_off_retry_at;
    uint32_t power_off_limit;
} nimo_ram;

_Static_assert(sizeof(nimo_ram) <= NIMO_RAM_BYTES, "RAM block layout exceeds the carve");
_Static_assert(sizeof(nimo_crumbs) <= NIMO_CRUMB_BYTES - 16, "breadcrumbs exceed their carve");
#ifndef NIMO_HOST
_Static_assert(offsetof(nimo_ram, owned) == NIMO_RAM_OWNED, "flush gate reads the owned flag here");
_Static_assert(offsetof(nimo_ram, gate_skips) == NIMO_RAM_GATE_SKIPS, "flush gate counts here");
_Static_assert(offsetof(nimo_ram, dark) == NIMO_RAM_DARK, "flush gate reads the dark flag here");
_Static_assert(offsetof(nimo_ram, last) == 0x58 && offsetof(nimo_ram, repins) == 0x80 &&
               offsetof(nimo_ram, inputs) == 0x84 && offsetof(nimo_ram, ancs_lease_until) == 0x8c &&
               offsetof(nimo_ram, input_lease_until) == 0x9c &&
               offsetof(nimo_ram, ancs_send_errors) == 0xa0 && offsetof(nimo_ram, imu_lease_until) == 0xa4 &&
               offsetof(nimo_ram, imu_ring) == 0xb4 && offsetof(nimo_ram, light_lease_until) == 0x234 &&
               offsetof(nimo_ram, light_posted) == 0x244 && offsetof(nimo_ram, display_lease_until) == 0x248 &&
               offsetof(nimo_ram, power_off_timer) == 0x250 && sizeof(nimo_ram) == 0x25c, "layout offsets documented above");
_Static_assert(NIMO_RAM_BASE + NIMO_RAM_BYTES == NIMO_CRUMB_BASE, "breadcrumbs follow the block");
#endif

#ifdef NIMO_HOST
extern unsigned char nimo_host_ram[NIMO_RAM_BYTES];
extern unsigned char nimo_host_crumbs[NIMO_CRUMB_BYTES];
#define NIMO_RAM ((nimo_ram *)(void *)nimo_host_ram)
#define NIMO_CRUMBS ((nimo_crumbs *)(void *)nimo_host_crumbs)
#else
#define NIMO_RAM ((nimo_ram *)NIMO_RAM_BASE)
#define NIMO_CRUMBS ((nimo_crumbs *)NIMO_CRUMB_BASE)
#endif
#endif
#endif
