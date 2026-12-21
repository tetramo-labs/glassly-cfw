#include "cfw.h"

#define HEAD_MOUNT_PITCH 260
#define HEAD_HYSTERESIS  100
#define HEAD_UP_MS       150u
#define HEAD_DOWN_MS     250u
#define IMU_PERIOD_MS    40u
#define IMU_BATCH        8u
#define IMU_BATCH_MIN    4u
#define IMU_BATCH_MS     120u
#define IMU_MS2_GRAVITY  4000
#define IMU_UPLINK_SPARE 4u

static int32_t imu_clamp16(int32_t v) {
    return v > 32767 ? 32767 : (v < -32767 ? -32767 : v);
}

static uint8_t imu_free_slots(const customCfwContext *ctx) {
    return (uint8_t)((ctx->uplink_head + UPLINK_QUEUE - ctx->uplink_tail - 1u) % UPLINK_QUEUE);
}

static int32_t imu_unit(const customCfwContext *ctx) {
    return ctx->head_gravity > IMU_MS2_GRAVITY ? 9807 : 1000;
}

void cfw_head_sample(customCfwContext *ctx, const int32_t a[3], uint32_t now) {
    for (unsigned i = 0; i < 3; i++) {
        if (!ctx->head_avg_valid) ctx->head_avg[i] = a[i];
        ctx->head_avg[i] += (a[i] - ctx->head_avg[i]) / 4;
    }
    ctx->head_avg_valid = 1;
    int32_t x = imu_clamp16(ctx->head_avg[0]);
    int32_t y = imu_clamp16(ctx->head_avg[1]);
    int32_t z = imu_clamp16(ctx->head_avg[2]);
    int32_t mag = cp_isqrt((uint32_t)(x * x) + (uint32_t)(y * y) + (uint32_t)(z * z));
    if (mag < 64) return;
    if (!ctx->head_gravity) ctx->head_gravity = mag;
    ctx->head_gravity += (mag - ctx->head_gravity) / 64;
    int32_t horizontal = cp_isqrt((uint32_t)(x * x) + (uint32_t)(z * z));
    int32_t elevation = (int32_t)cp_atan2_deci(y, horizontal);
    if (elevation > 1800) elevation -= 3600;
    int32_t pitch = elevation - HEAD_MOUNT_PITCH;
    ctx->head_pitch = (int16_t)pitch;
    if (!(ctx->sensor_users & SENSOR_HEAD) || !ctx->head_armed) return;
    int32_t off = mag - ctx->head_gravity;
    if (off < 0) off = -off;
    if (off * 4 > ctx->head_gravity) { ctx->head_candidate = 0; return; }
    int32_t up_at = (int32_t)ctx->head_angle * 10;
    uint8_t target = pitch >= up_at ? HEAD_UP : (pitch <= up_at - HEAD_HYSTERESIS ? HEAD_DOWN : 0u);
    if (!target || target == ctx->head_detect) { ctx->head_candidate = 0; return; }
    if (!ctx->head_detect) { ctx->head_detect = target; ctx->head_candidate = 0; return; }
    if (ctx->head_candidate != target) { ctx->head_candidate = target; ctx->head_since = now; return; }
    if (now - ctx->head_since < (target == HEAD_UP ? HEAD_UP_MS : HEAD_DOWN_MS)) return;
    ctx->head_detect = target;
    ctx->head_candidate = 0;
    ctx->head_cfw_events++;
    ctx->head_pending = target;
    cfw_post_wake(ctx);
}

static void imu_record(customCfwContext *ctx, const int32_t a[3], const int32_t g[3], uint32_t now) {
    if (ctx->imu_kept_tick && now - ctx->imu_kept_tick < IMU_PERIOD_MS) return;
    uint8_t w = ctx->imu_w, n = (uint8_t)((w + 1u) % IMU_RING);
    if (n == ctx->imu_r) return;
    ctx->imu_kept_tick = now;
    int32_t unit = imu_unit(ctx);
    for (unsigned i = 0; i < 3; i++) {
        int32_t ai = a[i] > 2000000 ? 2000000 : (a[i] < -2000000 ? -2000000 : a[i]);
        int32_t gi = g[i] > 3000000 ? 3000000 : (g[i] < -3000000 ? -3000000 : g[i]);
        ctx->imu_ring[w][i] = (int16_t)imu_clamp16(ai * 1000 / unit);
        ctx->imu_ring[w][3 + i] = (int16_t)imu_clamp16(gi * 573 / 100);
    }
    ctx->imu_tick[w] = now;
    ctx->imu_w = n;
}

void cfw_sensor_cb(uint32_t ts_lo, uint32_t ts_hi, uint32_t unused,
                   uint32_t fax, uint32_t fay, uint32_t faz, uint32_t fgx, uint32_t fgy, uint32_t fgz,
                   uint32_t fmx, uint32_t fmy, uint32_t fmz) {
    (void)ts_lo; (void)ts_hi; (void)unused;
    customCfwContext *ctx = cfw_ctx_peek();
    if (!ctx || !ctx->sensor_users) return;
    int32_t a[3] = { cp_f2i(fax, CP_ACCEL_SCALE), cp_f2i(fay, CP_ACCEL_SCALE), cp_f2i(faz, CP_ACCEL_SCALE) };
    int32_t g[3] = { cp_f2i(fgx, CP_GYRO_SCALE), cp_f2i(fgy, CP_GYRO_SCALE), cp_f2i(fgz, CP_GYRO_SCALE) };
    if ((ctx->sensor_users & SENSOR_COMPASS) && ctx->compass_mode) {
        int32_t m[3] = { cp_f2i(fmx, CP_MAG_SCALE), cp_f2i(fmy, CP_MAG_SCALE), cp_f2i(fmz, CP_MAG_SCALE) };
        cfw_compass_sample(ctx, a, g, m);
    }
    if (!(ctx->sensor_users & (SENSOR_HEAD | SENSOR_IMU))) return;
    uint32_t now = fw_tick();
    cfw_head_sample(ctx, a, now);
    if (ctx->sensor_users & SENSOR_IMU) imu_record(ctx, a, g, now);
}

void cfw_sensor_acquire(customCfwContext *ctx, uint8_t user) {
    ctx->sensor_users |= user;
    if (ctx->sensor_started) return;
    int rc = fw_sensor_register_sync_imu_mag(cfw_sensor_cb, &ctx->sensor_handle);
    if (rc == 0) {
        rc = fw_sensor_start_sync_imu_mag(ctx->sensor_handle);
        if (rc != 0) fw_sensor_unregister_sync_imu_mag(ctx->sensor_handle);
    }
    ctx->sensor_started = rc == 0;
    ctx->sensor_rc = (int8_t)rc;
}

void cfw_sensor_release(customCfwContext *ctx, uint8_t user) {
    ctx->sensor_users &= (uint8_t)~user;
    if (ctx->sensor_users || !ctx->sensor_started) return;
    fw_sensor_unregister_sync_imu_mag(ctx->sensor_handle);
    ctx->sensor_started = 0;
    ctx->head_avg_valid = 0;
    ctx->head_gravity = 0;
}

void cfw_imu_control(customCfwContext *ctx, uint8_t arg) {
    ctx->imu_r = ctx->imu_w;
    ctx->imu_kept_tick = 0;
    ctx->imu_sent_tick = fw_tick();
    if (arg) cfw_sensor_acquire(ctx, SENSOR_IMU);
    else cfw_sensor_release(ctx, SENSOR_IMU);
}

void cfw_imu_link_lost(customCfwContext *ctx) {
    ctx->head_armed = 0;
    ctx->head_state = 0;
    ctx->head_detect = 0;
    ctx->head_candidate = 0;
    ctx->head_pending = 0;
    ctx->imu_r = ctx->imu_w;
    cfw_sensor_release(ctx, SENSOR_HEAD | SENSOR_IMU);
}

void cfw_imu_tick(customCfwContext *ctx) {
    if (!(ctx->sensor_users & SENSOR_IMU)) return;
    uint8_t r = ctx->imu_r, w = ctx->imu_w;
    uint8_t avail = (uint8_t)((w + IMU_RING - r) % IMU_RING);
    if (!avail) return;
    uint32_t now = fw_tick();
    if (avail < IMU_BATCH_MIN && now - ctx->imu_sent_tick < IMU_BATCH_MS) return;
    if (imu_free_slots(ctx) < IMU_UPLINK_SPARE) return;
    uint8_t count = avail > IMU_BATCH ? (uint8_t)IMU_BATCH : avail;
    uint8_t b[7 + IMU_BATCH * 12];
    b[0] = RPL_IMU;
    b[1] = count;
    b[2] = (uint8_t)IMU_PERIOD_MS;
    uint8_t *p = b + 7;
    uint8_t last = r;
    for (uint8_t i = 0; i < count; i++) {
        last = (uint8_t)((r + i) % IMU_RING);
        for (unsigned k = 0; k < 6; k++) { cfw_put16(p, (uint16_t)ctx->imu_ring[last][k]); p += 2; }
    }
    cfw_put32(b + 3, ctx->imu_tick[last]);
    if (!cfw_uplink_push(ctx, b, (uint8_t)(p - b))) return;
    ctx->imu_r = (uint8_t)((r + count) % IMU_RING);
    ctx->imu_sent_tick = now;
}
