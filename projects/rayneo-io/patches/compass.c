#include "cfw.h"

static int32_t cp_f2i(uint32_t bits, int32_t scale) {
    int32_t exp = (int32_t)((bits >> 23) & 0xffu);
    uint32_t mant = bits & 0x7fffffu;
    if (exp == 0) return 0;
    if (exp == 255) return bits & 0x80000000u ? -2147483647 : 2147483647;
    mant |= 0x800000u;
    int64_t v = (int64_t)mant * scale;
    int32_t sh = exp - 150;
    if (sh > 0) { if (sh > 30) return bits & 0x80000000u ? -2147483647 : 2147483647; v <<= sh; }
    else if (sh < 0) { if (sh < -63) v = 0; else v >>= -sh; }
    if (v > 2147483647LL) v = 2147483647LL;
    int32_t r = (int32_t)v;
    return bits & 0x80000000u ? -r : r;
}

static int32_t cp_isqrt(uint32_t v) {
    uint32_t r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1;
        bit >>= 2;
    }
    return (int32_t)r;
}

static uint32_t cp_atan2_deci(int32_t y, int32_t x) {
    if (x == 0 && y == 0) return 0;
    int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    int32_t big = ax > ay ? ax : ay;
    while (big > 0x7fff) { ax >>= 1; ay >>= 1; big >>= 1; }
    int32_t num = ax < ay ? ax : ay, den = big ? big : 1;
    int32_t r = (num << 15) / den;
    int32_t rm1 = r - 32768;
    int32_t poly = 140 + (int32_t)(((int64_t)38 * r) >> 15);
    int32_t a = (int32_t)(((int64_t)450 * r) >> 15) - (int32_t)((((int64_t)r * rm1) >> 15) * poly >> 15);
    if (ay > ax) a = 900 - a;
    if (x < 0) a = 1800 - a;
    if (y < 0) a = -a;
    a %= 3600;
    if (a < 0) a += 3600;
    return (uint32_t)a;
}

#define CP_ACCEL_SCALE 1000
#define CP_GYRO_SCALE  100
#define CP_MAG_SCALE   100
#define COMPASS_DEVICE_MAP 0x20u
#define CP_SPAN_MIN    1500
#define CP_SPAN_GOOD   3000
#define CP_SPAN_MAX    13000

static void cp_track_range(customCfwContext *ctx, const int32_t m[3]) {
    int restart = !ctx->compass_span_valid;
    for (unsigned i = 0; i < 3 && !restart; i++) {
        if (m[i] < ctx->compass_min[i]) ctx->compass_min[i] = m[i];
        if (m[i] > ctx->compass_max[i]) ctx->compass_max[i] = m[i];
        restart = ctx->compass_max[i] - ctx->compass_min[i] > CP_SPAN_MAX;
    }
    if (!restart) return;
    for (unsigned i = 0; i < 3; i++) ctx->compass_min[i] = ctx->compass_max[i] = m[i];
    ctx->compass_span_valid = 1;
    ctx->compass_avg_valid = 0;
}

void cfw_compass_sample(customCfwContext *ctx, const int32_t a_in[3], const int32_t g[3], const int32_t m_in[3]) {
    int32_t a[3] = { a_in[0], a_in[1], a_in[2] };
    int32_t m[3] = { m_in[0], m_in[1], m_in[2] };
    int32_t m0[3] = { m[0], m[1], m[2] };
    uint32_t axes = 0;
    cp_track_range(ctx, m);
    for (unsigned i = 0; i < 3; i++) {
        int32_t span = ctx->compass_max[i] - ctx->compass_min[i];
        if (span >= CP_SPAN_GOOD) axes += 2; else if (span >= CP_SPAN_MIN) axes += 1;
        if (span >= CP_SPAN_MIN) m[i] -= (ctx->compass_min[i] + ctx->compass_max[i]) / 2;
    }
    for (unsigned i = 0; i < 3; i++) {
        if (!ctx->compass_avg_valid) { ctx->compass_avg_m[i] = m[i]; ctx->compass_avg_a[i] = a[i]; }
        ctx->compass_avg_m[i] += (m[i] - ctx->compass_avg_m[i]) / 4;
        ctx->compass_avg_a[i] += (a[i] - ctx->compass_avg_a[i]) / 4;
        m[i] = ctx->compass_avg_m[i]; a[i] = ctx->compass_avg_a[i];
    }
    ctx->compass_avg_valid = 1;
    uint8_t accuracy = (uint8_t)(axes >= 5 ? 3 : (axes >= 3 ? 2 : (axes >= 1 ? 1 : 0)));
    int32_t d[3] = { -a[0], -a[1], -a[2] };
    int32_t len = cp_isqrt((uint32_t)(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    if (len < 64) return;
    for (unsigned i = 0; i < 3; i++) d[i] = d[i] * 1024 / len;
    for (unsigned i = 0; i < 3; i++) m[i] >>= 2;
    int32_t e[3];
    e[0] = d[1] * m[2] - d[2] * m[1];
    e[1] = d[2] * m[0] - d[0] * m[2];
    e[2] = d[0] * m[1] - d[1] * m[0];
    for (unsigned i = 0; i < 3; i++) e[i] >>= 8;
    int32_t n[3];
    n[0] = e[1] * d[2] - e[2] * d[1];
    n[1] = e[2] * d[0] - e[0] * d[2];
    n[2] = e[0] * d[1] - e[1] * d[0];
    for (unsigned i = 0; i < 3; i++) n[i] >>= 10;
    uint32_t map = ctx->compass_axes & 0xf0u ? ctx->compass_axes : COMPASS_DEVICE_MAP;
    uint32_t axis = ((map >> 4) & 3u) - 1u;
    if (axis > 2) axis = 0;
    int32_t fe = e[axis], fn = n[axis];
    if (map & 0x40u) { fe = -fe; fn = -fn; }
    uint32_t heading = cp_atan2_deci(fe, fn);
    if (map & 0x80u) heading = (3600u - heading) % 3600u;
    ctx->compass_heading = (uint16_t)heading;
    ctx->compass_accuracy = accuracy;
    if (ctx->compass_mode >= 2) {
        for (unsigned i = 0; i < 3; i++) {
            ctx->compass_raw[i] = (int16_t)(a[i] > 32767 ? 32767 : (a[i] < -32768 ? -32768 : a[i]));
            ctx->compass_raw[3 + i] = (int16_t)(g[i] > 32767 ? 32767 : (g[i] < -32768 ? -32768 : g[i]));
            ctx->compass_raw[6 + i] = (int16_t)(m0[i] > 32767 ? 32767 : (m0[i] < -32768 ? -32768 : m0[i]));
        }
    }
    ctx->compass_seq++;
}

#define COMPASS_MIN_GAP_MS 200u
#define COMPASS_RAW_MS     100u
#define COMPASS_MIN_DELTA  20u

void cfw_compass_control(customCfwContext *ctx, uint8_t arg) {
    uint8_t mode = arg & 3u;
    ctx->compass_axes = arg & 0xf0u;
    if (!mode) {
        cfw_compass_stop(ctx);
        return;
    }
    if (!ctx->compass_mode) {
        ctx->compass_avg_valid = 0;
        ctx->compass_seq = ctx->compass_sent_seq = 0;
        ctx->compass_last_heading = 0xffffu;
    }
    ctx->compass_mode = mode;
    cfw_sensor_acquire(ctx, SENSOR_COMPASS);
    ctx->compass_started = ctx->sensor_started;
    ctx->compass_rc = ctx->sensor_rc;
}

void cfw_compass_stop(customCfwContext *ctx) {
    ctx->compass_mode = 0;
    ctx->compass_started = 0;
    cfw_sensor_release(ctx, SENSOR_COMPASS);
}

void cfw_compass_tick(customCfwContext *ctx) {
    if (!ctx->compass_mode || ctx->compass_seq == ctx->compass_sent_seq) return;
    uint32_t now = fw_tick();
    uint16_t h = ctx->compass_heading;
    uint8_t acc = ctx->compass_accuracy;
    if (ctx->compass_mode >= 2 && (now - ctx->compass_raw_tick) >= COMPASS_RAW_MS) {
        uint8_t b[1 + 18 + 3];
        b[0] = RPL_COMPASS_RAW;
        for (unsigned i = 0; i < 9; i++) cfw_put16(b + 1 + 2 * i, (uint16_t)ctx->compass_raw[i]);
        cfw_put16(b + 19, h); b[21] = acc;
        if (cfw_uplink_push(ctx, b, sizeof(b))) ctx->compass_raw_tick = now;
    }
    uint32_t delta = h > ctx->compass_last_heading ? h - ctx->compass_last_heading : ctx->compass_last_heading - h;
    if (delta > 1800u) delta = 3600u - delta;
    if (ctx->compass_last_heading != 0xffffu && (delta < COMPASS_MIN_DELTA || (now - ctx->compass_sent_tick) < COMPASS_MIN_GAP_MS)) {
        ctx->compass_sent_seq = ctx->compass_seq;
        return;
    }
    uint8_t b[4] = { RPL_COMPASS, (uint8_t)h, (uint8_t)(h >> 8), acc };
    if (cfw_uplink_push(ctx, b, sizeof(b))) {
        ctx->compass_last_heading = h;
        ctx->compass_sent_tick = now;
        ctx->compass_sent_seq = ctx->compass_seq;
    }
}
