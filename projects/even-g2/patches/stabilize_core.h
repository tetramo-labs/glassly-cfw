#ifndef STABILIZE_CORE_H
#define STABILIZE_CORE_H
#include <stdint.h>

#define STAB_CONFIG_LEN        16u
#define STAB_FLAG_ENABLED      0x01u
#define STAB_FLAG_STOCK_BATCH  0x02u
#define STAB_AXIS_INVERT       0x80u
#define STAB_AXIS_MASK         0x03u

#define STAB_GAIN_MAX          960u
#define STAB_TRAVEL_H_MAX      320u
#define STAB_TRAVEL_V_MAX      480u
#define STAB_LEAD_MAX_MS       100u
#define STAB_PERIOD_MIN_MS     10u
#define STAB_PERIOD_MAX_MS     100u
#define STAB_PERIOD_DEFAULT_MS 20u
#define STAB_BATCH_MAX         10u
#define STAB_BATCH_DEFAULT     2u

#define STAB_SAMPLE_US_DEFAULT 10000u
#define STAB_SAMPLE_US_MIN     1000u
#define STAB_SAMPLE_US_MAX     50000u
#define STAB_RATE_WINDOW       100u
#define STAB_STILL_RATE        (3 * 65536)
#define STAB_BIAS_SHIFT        8
#define STAB_WARMUP_SAMPLES    64u
#define STAB_WARMUP_SHIFT      3
#define STAB_RESUME_SAMPLES    8u
#define STAB_WINDOW_GAP_MS     250u
#define STAB_STEP_H_LOG2       1u
#define STAB_STEP_V_LOG2       0u

typedef struct {
    uint8_t  flags;
    uint8_t  axis_h;
    uint8_t  axis_v;
    uint8_t  lead_ms;
    uint8_t  period_ms;
    uint8_t  batch;
    uint16_t max_h;
    uint16_t max_v;
    uint16_t gain_h;
    uint16_t gain_v;
    uint16_t recenter_cs;
} stab_config;

typedef struct {
    stab_config cfg;
    int32_t  pos[2];
    int32_t  vel[2];
    int32_t  bias[3];
    int32_t  peak[3];
    uint32_t scale[2];
    uint32_t leak;
    uint32_t lead_q8;
    uint32_t sample_us;
    uint32_t samples;
    uint32_t window_tick;
    uint32_t last_tick;
    uint16_t window_count;
    uint16_t warmup;
    int16_t  out[2];
} stab_state;

static inline uint32_t stab_clamp_u(uint32_t v, uint32_t lo, uint32_t hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static inline int32_t stab_clamp_s(int32_t v, int32_t limit) {
    return v > limit ? limit : v < -limit ? -limit : v;
}

static inline int32_t stab_mul_shift(int32_t a, uint32_t b, unsigned shift) {
    return (int32_t)(((int64_t)a * (int32_t)b) >> shift);
}

static __attribute__((noinline)) void stab_retune(stab_state *s) {
    for (unsigned i = 0; i < 2; i++) {
        uint32_t gp = (uint32_t)(i ? s->cfg.gain_v : s->cfg.gain_h) * s->sample_us;
        s->scale[i] = gp + gp / 15625u * 759u + gp % 15625u * 759u / 15625u;
    }
    if (s->cfg.recenter_cs == 0u) {
        s->leak = 0u;
    } else {
        uint32_t leak = s->sample_us * 8192u / 125u / ((uint32_t)s->cfg.recenter_cs * 10u);
        s->leak = leak > 65536u ? 65536u : leak;
    }
    s->lead_q8 = (uint32_t)s->cfg.lead_ms * 256000u / s->sample_us;
}

static inline void stab_recenter(stab_state *s) {
    s->pos[0] = s->pos[1] = 0;
    s->vel[0] = s->vel[1] = 0;
    s->out[0] = s->out[1] = 0;
}

static inline void stab_begin(stab_state *s) {
    stab_recenter(s);
    s->warmup = s->samples >= STAB_WARMUP_SAMPLES ? STAB_RESUME_SAMPLES : STAB_WARMUP_SAMPLES;
    s->window_count = 0u;
}

static __attribute__((noinline)) int stab_parse_config(stab_config *c, const uint8_t *b, uint32_t len) {
    if (len < STAB_CONFIG_LEN) return 0;
    c->flags = b[0] & (STAB_FLAG_ENABLED | STAB_FLAG_STOCK_BATCH);
    c->axis_h = b[1] & (STAB_AXIS_MASK | STAB_AXIS_INVERT);
    c->axis_v = b[2] & (STAB_AXIS_MASK | STAB_AXIS_INVERT);
    if ((c->axis_h & STAB_AXIS_MASK) > 2u || (c->axis_v & STAB_AXIS_MASK) > 2u) return 0;
    c->max_h = (uint16_t)(stab_clamp_u((uint32_t)b[3] | ((uint32_t)b[14] << 8), 0u, STAB_TRAVEL_H_MAX) & ~1u);
    c->max_v = (uint16_t)stab_clamp_u((uint32_t)b[4] | ((uint32_t)b[15] << 8), 0u, STAB_TRAVEL_V_MAX);
    c->lead_ms = (uint8_t)stab_clamp_u(b[5], 0u, STAB_LEAD_MAX_MS);
    c->period_ms = (uint8_t)stab_clamp_u(b[6] ? b[6] : STAB_PERIOD_DEFAULT_MS,
                                         STAB_PERIOD_MIN_MS, STAB_PERIOD_MAX_MS);
    c->batch = (uint8_t)stab_clamp_u(b[7] ? b[7] : STAB_BATCH_DEFAULT, 1u, STAB_BATCH_MAX);
    c->gain_h = (uint16_t)stab_clamp_u((uint32_t)b[8] | ((uint32_t)b[9] << 8), 0u, STAB_GAIN_MAX);
    c->gain_v = (uint16_t)stab_clamp_u((uint32_t)b[10] | ((uint32_t)b[11] << 8), 0u, STAB_GAIN_MAX);
    c->recenter_cs = (uint16_t)((uint32_t)b[12] | ((uint32_t)b[13] << 8));
    if (c->gain_h == 0u && c->gain_v == 0u) c->flags &= (uint8_t)~STAB_FLAG_ENABLED;
    return 1;
}

static inline void stab_write_config(const stab_config *c, uint8_t *b) {
    b[0] = c->flags; b[1] = c->axis_h; b[2] = c->axis_v; b[3] = (uint8_t)c->max_h;
    b[4] = (uint8_t)c->max_v; b[5] = c->lead_ms; b[6] = c->period_ms; b[7] = c->batch;
    b[8] = (uint8_t)c->gain_h; b[9] = (uint8_t)(c->gain_h >> 8);
    b[10] = (uint8_t)c->gain_v; b[11] = (uint8_t)(c->gain_v >> 8);
    b[12] = (uint8_t)c->recenter_cs; b[13] = (uint8_t)(c->recenter_cs >> 8);
    b[14] = (uint8_t)(c->max_h >> 8); b[15] = (uint8_t)(c->max_v >> 8);
}

static __attribute__((noinline)) void stab_configure(stab_state *s, const stab_config *c) {
    s->cfg.flags = c->flags;
    s->cfg.axis_h = c->axis_h;
    s->cfg.axis_v = c->axis_v;
    s->cfg.max_h = c->max_h;
    s->cfg.max_v = c->max_v;
    s->cfg.lead_ms = c->lead_ms;
    s->cfg.period_ms = c->period_ms;
    s->cfg.batch = c->batch;
    s->cfg.gain_h = c->gain_h;
    s->cfg.gain_v = c->gain_v;
    s->cfg.recenter_cs = c->recenter_cs;
    if (s->sample_us == 0u) s->sample_us = STAB_SAMPLE_US_DEFAULT;
    stab_retune(s);
    s->pos[0] = c->gain_h ? stab_clamp_s(s->pos[0], (int32_t)c->max_h << 16) : 0;
    s->pos[1] = c->gain_v ? stab_clamp_s(s->pos[1], (int32_t)c->max_v << 16) : 0;
    if (!(c->flags & STAB_FLAG_ENABLED)) stab_recenter(s);
}

static __attribute__((noinline)) void stab_measure_rate(stab_state *s, uint32_t now) {
    if (s->window_count != 0u && now - s->last_tick > STAB_WINDOW_GAP_MS) s->window_count = 0u;
    s->last_tick = now;
    if (s->window_count == 0u) s->window_tick = now;
    if (++s->window_count <= STAB_RATE_WINDOW) return;
    uint32_t elapsed = now - s->window_tick;
    s->window_count = 1u;
    s->window_tick = now;
    uint32_t us = elapsed * 1000u / STAB_RATE_WINDOW;
    if (us < STAB_SAMPLE_US_MIN || us > STAB_SAMPLE_US_MAX) return;
    uint32_t gap = us > s->sample_us ? us - s->sample_us : s->sample_us - us;
    if (gap * 10u <= s->sample_us) us = (s->sample_us * 3u + us + 2u) / 4u;
    if (us == s->sample_us) return;
    s->sample_us = us;
    stab_retune(s);
}

static inline void stab_sample(stab_state *s, const int32_t rate[3], uint32_t now) {
    int32_t corrected[3];
    unsigned bias_shift = s->warmup ? STAB_WARMUP_SHIFT : STAB_BIAS_SHIFT;
    stab_measure_rate(s, now);
    s->samples++;
    for (unsigned i = 0; i < 3; i++) {
        int32_t d = rate[i] - s->bias[i];
        if (d > -STAB_STILL_RATE && d < STAB_STILL_RATE) {
            s->bias[i] += d >> bias_shift;
            d = rate[i] - s->bias[i];
        }
        corrected[i] = d;
        int32_t mag = d < 0 ? -d : d, top = s->peak[i] < 0 ? -s->peak[i] : s->peak[i];
        if (mag > top) s->peak[i] = d;
    }
    if (s->warmup) {
        s->warmup--;
        return;
    }
    for (unsigned i = 0; i < 2; i++) {
        uint8_t axis = i ? s->cfg.axis_v : s->cfg.axis_h;
        int32_t limit = (int32_t)(i ? s->cfg.max_v : s->cfg.max_h) << 16;
        int32_t r = corrected[axis & STAB_AXIS_MASK];
        if (axis & STAB_AXIS_INVERT) r = -r;
        int32_t step = stab_mul_shift(r, s->scale[i], 24);
        int32_t p = s->pos[i] + step;
        p -= stab_mul_shift(p, s->leak, 16);
        s->pos[i] = stab_clamp_s(p, limit);
        s->vel[i] += (step - s->vel[i]) >> 1;
    }
}

static inline void stab_settle(stab_state *s) {
    for (unsigned i = 0; i < 2; i++) {
        s->pos[i] -= s->pos[i] >> 2;
        s->vel[i] = 0;
    }
}

static inline int16_t stab_quantize(int32_t p, int16_t held, unsigned step_log2) {
    int32_t delta = p - (int32_t)held * 65536;
    int32_t threshold = 49152 << step_log2;
    if (delta < threshold && delta > -threshold) return held;
    int32_t units = (p + (32768 << step_log2)) >> (16u + step_log2);
    return (int16_t)(units * (1 << step_log2));
}

static inline int stab_output(stab_state *s, int16_t *dx, int16_t *dy) {
    int16_t next[2];
    for (unsigned i = 0; i < 2; i++) {
        int32_t limit = (int32_t)(i ? s->cfg.max_v : s->cfg.max_h) << 16;
        int32_t p = stab_clamp_s(s->pos[i] + stab_mul_shift(s->vel[i], s->lead_q8, 8), limit);
        next[i] = stab_quantize(p, s->out[i], i ? STAB_STEP_V_LOG2 : STAB_STEP_H_LOG2);
    }
    int changed = next[0] != s->out[0] || next[1] != s->out[1];
    s->out[0] = next[0];
    s->out[1] = next[1];
    *dx = next[0];
    *dy = next[1];
    return changed;
}

#endif
