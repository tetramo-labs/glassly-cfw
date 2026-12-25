#ifndef VOLUME_GATE_CORE_H
#define VOLUME_GATE_CORE_H
#include <stdint.h>

#define VG_SESSION_GAP_MS   1000u
#define VG_HEARTBEAT_MS     2000u
#define VG_MAX_HOLD_MS      60000u
#define VG_MAX_OPEN_MS      60000u

#define VG_EVENT_NONE       0u
#define VG_EVENT_OPENED     1u
#define VG_EVENT_CLOSED     2u
#define VG_EVENT_HEARTBEAT  3u

typedef struct {
    uint8_t  enabled;
    uint8_t  open;
    uint16_t threshold;
    uint16_t hold_ms;
    uint16_t min_open_ms;
    uint16_t last_rms;
    uint16_t peak_rms;
    uint32_t last_loud_tick;
    uint32_t open_until_tick;
    uint32_t last_frame_tick;
    uint32_t last_report_tick;
    uint32_t passed;
    uint32_t dropped;
} vg_state;

static inline uint32_t vg_isqrt(uint32_t v) {
    uint32_t r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

static inline uint32_t vg_udiv64(uint64_t n, uint32_t d) {
    uint64_t rem = 0, q = 0;
    for (int i = 63; i >= 0; i--) {
        rem = (rem << 1) | ((n >> i) & 1u);
        q <<= 1;
        if (rem >= d) { rem -= d; q |= 1u; }
    }
    return q > 0xffffffffull ? 0xffffffffu : (uint32_t)q;
}

static inline void vg_clamp(uint16_t *threshold, uint16_t *hold_ms, uint16_t *min_open_ms) {
    if (*threshold > 32767u) *threshold = 32767u;
    if (*hold_ms > VG_MAX_HOLD_MS) *hold_ms = (uint16_t)VG_MAX_HOLD_MS;
    if (*min_open_ms > VG_MAX_OPEN_MS) *min_open_ms = (uint16_t)VG_MAX_OPEN_MS;
}

static inline void vg_configure(vg_state *s, uint8_t enabled, uint16_t threshold,
                                uint16_t hold_ms, uint16_t min_open_ms) {
    vg_clamp(&threshold, &hold_ms, &min_open_ms);
    s->threshold = threshold;
    s->hold_ms = hold_ms;
    s->min_open_ms = min_open_ms;
    s->enabled = enabled ? 1u : 0u;
    s->open = 1u;
    s->last_frame_tick = 0u;
    s->last_report_tick = 0u;
}

static inline int vg_config_matches(const vg_state *s, uint8_t enabled, uint16_t threshold,
                                    uint16_t hold_ms, uint16_t min_open_ms) {
    vg_clamp(&threshold, &hold_ms, &min_open_ms);
    return s->enabled && enabled && s->threshold == threshold &&
           s->hold_ms == hold_ms && s->min_open_ms == min_open_ms;
}

static inline uint32_t vg_heard_tick(const vg_state *s, int leased, uint32_t tap_tick) {
    if (!s->enabled || !leased || s->open || s->last_frame_tick == 0u) return tap_tick;
    if (tap_tick != 0u && (int32_t)(tap_tick - s->last_frame_tick) >= 0) return tap_tick;
    return s->last_frame_tick;
}

static inline uint16_t vg_rms(const int16_t *pcm, uint32_t samples, uint64_t *sumsq_out) {
    if (samples > 4096u) samples = 4096u;
    uint64_t sumsq = 0;
    for (uint32_t i = 0; i < samples; i++) {
        int32_t v = pcm[i];
        sumsq += (uint64_t)(uint32_t)(v * v);
    }
    if (sumsq_out) *sumsq_out = sumsq;
    if (samples == 0u) return 0u;
    uint32_t ms = sumsq < 0x100000000ull ? (uint32_t)sumsq / samples : vg_udiv64(sumsq, samples);
    uint32_t r = vg_isqrt(ms);
    return r > 32767u ? 32767u : (uint16_t)r;
}

static inline int vg_process(vg_state *s, const int16_t *pcm, uint32_t samples,
                             uint32_t now, uint8_t *event) {
    *event = VG_EVENT_NONE;
    if (!s->enabled) { s->open = 1u; return 1; }

    uint64_t sumsq = 0;
    uint32_t measured = samples > 4096u ? 4096u : samples;
    uint16_t rms = vg_rms(pcm, samples, &sumsq);
    s->last_rms = rms;
    if (rms > s->peak_rms) s->peak_rms = rms;
    uint64_t floor_sq = (uint64_t)s->threshold * (uint64_t)s->threshold * (uint64_t)measured;
    int loud = measured == 0u ? 1 : (sumsq >= floor_sq);

    int fresh = s->last_frame_tick == 0u || (uint32_t)(now - s->last_frame_tick) > VG_SESSION_GAP_MS;
    s->last_frame_tick = now;
    if (fresh) {
        s->last_loud_tick = now;
        s->open_until_tick = now + s->min_open_ms;
        if (!s->open) *event = VG_EVENT_OPENED;
        s->open = 1u;
        s->passed++;
        return 1;
    }

    if (loud) {
        s->last_loud_tick = now;
        if (!s->open) {
            s->open = 1u;
            s->open_until_tick = now + s->min_open_ms;
            *event = VG_EVENT_OPENED;
        }
    } else if (s->open) {
        int min_open_done = (int32_t)(now - s->open_until_tick) >= 0;
        int held = (uint32_t)(now - s->last_loud_tick) >= s->hold_ms;
        if (min_open_done && held) {
            s->open = 0u;
            s->last_report_tick = now;
            *event = VG_EVENT_CLOSED;
        }
    }

    if (!s->open && *event == VG_EVENT_NONE &&
        (uint32_t)(now - s->last_report_tick) >= VG_HEARTBEAT_MS) {
        s->last_report_tick = now;
        *event = VG_EVENT_HEARTBEAT;
    }

    if (s->open) s->passed++; else s->dropped++;
    return s->open ? 1 : 0;
}

#endif
