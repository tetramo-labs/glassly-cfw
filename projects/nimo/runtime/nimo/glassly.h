#ifndef NIMO_GLASSLY_H
#define NIMO_GLASSLY_H
#include <stdint.h>
#include "stock.h"
#include "scene_session.h"

enum {
    GLASSLY_CMD = 0x7E,
    KEY_IDENTITY = 0x01, KEY_ECHO = 0x02, KEY_CHECKSUM = 0x03, KEY_STATUS = 0x04, KEY_DRAW_TEST = 0x10,
    KEY_SCENE = 0x20, KEY_ACQUIRE = 0x21, KEY_RELEASE = 0x22, KEY_BRIGHTNESS = 0x23,
    KEY_SETTLED = 0x24, KEY_CANVAS = 0x25, KEY_INPUT = 0x26, KEY_ANCS_CONTROL = 0x27, KEY_ANCS_RECORD = 0x28, KEY_INPUT_CONTROL = 0x29,
    KEY_IMU_CONTROL = 0x2A, KEY_IMU = 0x2B, KEY_LIGHT_CONTROL = 0x2C, KEY_LIGHT = 0x2D, KEY_EYE_PANEL = 0x2E,
    KEY_POWER_OFF = 0x2F,
};
enum {
    STATUS_OK = 0, STATUS_INVALID = 1, STATUS_NO_MEMORY = 2, STATUS_NOT_OWNED = 3,
    STATUS_TOO_LARGE = 4, STATUS_UNSUPPORTED = 5, STATUS_BUSY = 6,
};

// external(NIMO firmware): the reassembler holds one message of at most 0x3000 bytes, header included.
#define NIMO_MAX_PAYLOAD (0x3000u - 4u)
#define NIMO_FRAME_BYTES (NIMO_PANEL_STRIDE * NIMO_PANEL_H)
#define NIMO_MAX_JOBS 4u
#define NIMO_JOB_HEADROOM (32u * 1024u)
#define NIMO_PUMP_MS 10u
#define NIMO_DARK_PUMP_MS 100u
#define NIMO_SESSION_MAGIC 0x53534e47u
#define NIMO_SETTLED_QUEUE 8u
#define NIMO_INPUT_BYTES 16u
#define NIMO_MSG_AUTO_BRIGHTNESS 0xa8u
#define NIMO_MSG_ANCS_RELAY 0x7e28u
#define NIMO_MSG_LIGHT_RELAY 0x7e2du
#define NIMO_MSG_POWER_OFF_RELAY 0x7e2fu
#define NIMO_LIGHT_LEASE_MS 90000u
#define NIMO_INPUT_LEASE_MS 90000u
#define NIMO_IMU_LEASE_MS 90000u
#define NIMO_DISPLAY_LEASE_MS 90000u
#define NIMO_MSG_HEAD_UP 0x86u
#define NIMO_MSG_HEAD_DOWN 0x87u

typedef struct nimo_session {
    uint32_t magic;
    mm_scene_session scene;
    uint8_t *shadow;
    uint16_t pend_top, pend_bottom;
    uint8_t eye;
    uint8_t settled_count;
    uint16_t settled[NIMO_SETTLED_QUEUE];
    uint8_t deferred;
#if GLASSLY_CFW_REVISION >= 18
    uint8_t wake_attempts;
    uint32_t next_wake;
#endif
#if GLASSLY_CFW_REVISION >= 20
    uint16_t lit_word;
#endif
} nimo_session;

typedef struct {
    uint32_t len;
    uint32_t seq;
    uint8_t data[];
} nimo_job;

#define NIMO_JOB_ARG(arg) ((uint32_t)(uintptr_t)(arg) & 0xFFu)
#define NIMO_JOB_SEQ(arg) ((uint32_t)(uintptr_t)(arg) >> 8)

uint32_t glassly_ancs_control(const uint8_t *payload, uint32_t len, uint8_t *reply);
int glassly_ancs_intake(const uintptr_t *intake);
int glassly_ancs_leased(void);
int glassly_ancs_forwarded(const uint8_t *data, uint32_t len);
void nimo_crumb_start(uint32_t lane, uint32_t stage, uint32_t seq, uint32_t key, uint32_t mode, uint32_t len);
void nimo_crumb_stage(uint32_t lane, uint32_t stage);
void nimo_job_finished(void);

void nimo_ui_scene(void *job);
void nimo_ui_acquire(void *unused);
void nimo_ui_release(void *unused);
void nimo_ui_brightness(void *level);
void nimo_ui_draw_test(void *pattern);
void nimo_ui_canvas(void *unused);
void nimo_ui_eye_panel(void *off);

uint32_t nimo_crc32(const uint8_t *data, uint32_t len);

int glassly_command(uint32_t cmd, uint32_t key, const uint8_t *payload, uint32_t len);
int glassly_input(uint32_t id, const uint8_t *param, uint32_t len);
void glassly_head_event(uint32_t up);
void glassly_imu_batch(const int16_t *records, uint32_t count);
uint32_t glassly_imu_control(const uint8_t *payload, uint32_t len, uint8_t *reply);
uint32_t glassly_light_control(const uint8_t *payload, uint32_t len, uint8_t *reply);
int glassly_light_forwarded(const uint8_t *data, uint32_t len);
#if GLASSLY_CFW_REVISION >= 21
void nimo_ui_power_off(void *seq);
int glassly_power_off_confirmed(const uint8_t *payload, uint32_t len);
int glassly_power_off_forwarded(const uint8_t *data, uint32_t len);
int glassly_powering_off(void);
#endif
#endif
