#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "cfw.h"

static customCfwContext ctx;
static uint32_t now = 1000;
static int starts, stops, start_rc, wakes, pushes, push_ok = 1;
static void *handler;
static uint8_t record[UPLINK_MAX];
static uint8_t record_len;

customCfwContext *cfw_ctx_peek(void) { return &ctx; }
void cfw_post_wake(customCfwContext *c) { assert(c == &ctx); wakes++; }
int cfw_uplink_push(customCfwContext *c, const uint8_t *data, uint8_t len) {
    assert(c == &ctx && len <= UPLINK_MAX);
    if (!push_ok) return 0;
    memcpy(record, data, len); record_len = len; pushes++;
    return 1;
}
static uint32_t t_tick(void) { return now; }
static int register_rc;
static const uint64_t token = UINT64_C(0x1234567800000042);
static int t_register(void *cb, uint64_t *handle) {
    assert(!handler);
    if (register_rc) return register_rc;
    handler = cb;
    *handle = token;
    return 0;
}
static int t_start(uint64_t handle) { assert(handle == token && handler); starts++; return start_rc; }
static int t_stop(uint64_t handle) { assert(handle == token && handler); handler = NULL; stops++; return 0; }
#define fw_tick t_tick
#define fw_sensor_register_sync_imu_mag t_register
#define fw_sensor_start_sync_imu_mag t_start
#define fw_sensor_unregister_sync_imu_mag t_stop
#include "compass.c"
#include "imu.c"

static uint32_t fbits(double v) { float f = (float)v; uint32_t b; memcpy(&b, &f, 4); return b; }

static void feed(double ax, double ay, double az) {
    cfw_sensor_cb(0, 0, 0, fbits(ax), fbits(ay), fbits(az), fbits(0.5), fbits(-0.25), fbits(0), fbits(20), fbits(5), fbits(-30));
}

static void hold_pitch(double pitch_deg, uint32_t ms, double g) {
    double e = (pitch_deg + 26.0) * M_PI / 180.0;
    for (uint32_t t = 0; t < ms; t += 10) { now += 10; feed(g * cos(e), g * sin(e), 0); }
}

static int16_t rd(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

int main(void) {
    puts("one stream for every user");
    register_rc = -28;
    cfw_sensor_acquire(&ctx, SENSOR_HEAD);
    assert(!starts && !stops && !ctx.sensor_started && ctx.sensor_rc == -28);
    register_rc = 0;
    start_rc = -5;
    cfw_sensor_acquire(&ctx, SENSOR_HEAD);
    assert(starts == 1 && !ctx.sensor_started && ctx.sensor_rc == -5 && ctx.sensor_users == SENSOR_HEAD);
    assert(!handler && stops == 1);
    start_rc = 0;
    cfw_sensor_acquire(&ctx, SENSOR_IMU);
    assert(starts == 2 && ctx.sensor_started && handler == (void *)cfw_sensor_cb);
    cfw_compass_control(&ctx, 1);
    assert(starts == 2 && ctx.compass_started && ctx.sensor_users == (SENSOR_HEAD | SENSOR_IMU | SENSOR_COMPASS));
    cfw_compass_control(&ctx, 0);
    cfw_sensor_release(&ctx, SENSOR_IMU);
    assert(stops == 1 && ctx.sensor_users == SENSOR_HEAD);
    cfw_sensor_release(&ctx, SENSOR_HEAD);
    assert(stops == 2 && !handler && !ctx.sensor_started && !ctx.sensor_users);
    feed(0, 9.8, 0);
    assert(!ctx.head_avg_valid);

    puts("head up and down from the accelerometer");
    ctx.head_angle = 30;
    ctx.head_armed = 1;
    cfw_sensor_acquire(&ctx, SENSOR_HEAD);
    hold_pitch(0, 500, 9.80665);
    assert(ctx.head_detect == HEAD_DOWN && !ctx.head_pending && !wakes && ctx.head_cfw_events == 0);
    assert(ctx.head_pitch > -15 && ctx.head_pitch < 15);
    hold_pitch(40, 100, 9.80665);
    assert(ctx.head_detect == HEAD_DOWN && !wakes);
    hold_pitch(40, 200, 9.80665);
    assert(ctx.head_detect == HEAD_UP && ctx.head_pending == HEAD_UP && wakes == 1 && ctx.head_cfw_events == 1);
    assert(ctx.head_pitch > 390 && ctx.head_pitch < 410);
    ctx.head_pending = 0;
    hold_pitch(24, 600, 9.80665);
    assert(ctx.head_detect == HEAD_UP && !ctx.head_pending);
    hold_pitch(10, 150, 9.80665);
    assert(ctx.head_detect == HEAD_UP);
    hold_pitch(10, 200, 9.80665);
    assert(ctx.head_detect == HEAD_DOWN && ctx.head_pending == HEAD_DOWN && wakes == 2);
    ctx.head_pending = 0;
    hold_pitch(50, 400, 9.80665 * 1.6);
    assert(ctx.head_detect == HEAD_DOWN && !ctx.head_pending);
    hold_pitch(50, 400, 9.80665);
    assert(ctx.head_detect == HEAD_UP && wakes == 3);

    puts("g units read the same as m/s2");
    cfw_sensor_release(&ctx, SENSOR_HEAD);
    ctx.head_detect = 0; ctx.head_pending = 0;
    cfw_sensor_acquire(&ctx, SENSOR_HEAD);
    hold_pitch(0, 400, 1.0);
    assert(ctx.head_detect == HEAD_DOWN);
    hold_pitch(45, 400, 1.0);
    assert(ctx.head_detect == HEAD_UP && ctx.head_pending == HEAD_UP);

    puts("the IMU stream");
    cfw_imu_control(&ctx, 1);
    assert(ctx.sensor_users & SENSOR_IMU);
    cfw_imu_tick(&ctx);
    assert(pushes == 0);
    hold_pitch(0, 70, 9.80665);
    cfw_imu_tick(&ctx);
    assert(pushes == 0);
    now += 200;
    cfw_imu_tick(&ctx);
    assert(pushes == 1 && record[0] == RPL_IMU && record[1] >= 1 && record[1] <= 3 && record[2] == 40);
    hold_pitch(-26, 600, 9.80665);
    cfw_imu_tick(&ctx);
    assert(pushes == 2 && record[1] == 8 && record_len == 7 + 8 * 12);
    const uint8_t *s = record + 7 + 7 * 12;
    assert(rd(s) > 990 && rd(s) < 1010 && rd(s + 2) > -10 && rd(s + 2) < 10 && rd(s + 4) == 0);
    assert(rd(s + 6) == 286 && rd(s + 8) == -143 && rd(s + 10) == 0);
    uint32_t tick = (uint32_t)record[3] | (uint32_t)record[4] << 8 | (uint32_t)record[5] << 16 | (uint32_t)record[6] << 24;
    assert(tick <= now && now - tick >= 240 && now - tick < 400);
    cfw_imu_tick(&ctx);
    assert(pushes == 3 && record[1] >= 4);
    ctx.uplink_tail = (uint8_t)(ctx.uplink_head + UPLINK_QUEUE - 3u) % UPLINK_QUEUE;
    hold_pitch(0, 400, 9.80665);
    cfw_imu_tick(&ctx);
    assert(pushes == 3);
    ctx.uplink_tail = ctx.uplink_head;
    for (int i = 0; i < 40; i++) hold_pitch(0, 40, 9.80665);
    assert((uint8_t)((ctx.imu_w + IMU_RING - ctx.imu_r) % IMU_RING) == IMU_RING - 1);
    push_ok = 0; cfw_imu_tick(&ctx); assert(pushes == 3);
    push_ok = 1; cfw_imu_tick(&ctx); assert(pushes == 4 && record[1] == 8);

    puts("link loss disarms the detector and stops the stream");
    int before = stops;
    cfw_imu_link_lost(&ctx);
    assert(!ctx.head_armed && !ctx.head_state && !ctx.head_detect && !ctx.head_pending && !ctx.sensor_users && stops == before + 1);
    assert(ctx.imu_r == ctx.imu_w);
    puts("imu: stream sharing, head detection with hysteresis, debounce and motion rejection, IMU records passed");
    return 0;
}
