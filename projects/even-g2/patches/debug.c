#include "debug.h"

#define DWT_DEMCR   (*(volatile uint32_t *)0xE000EDFCU)
#define DWT_LAR     (*(volatile uint32_t *)0xE0001FB0U)
#define DWT_CTRL    (*(volatile uint32_t *)0xE0001000U)
#define DWT_CYCCNT  (*(volatile uint32_t *)0xE0001004U)
#define FW_CORE_HZ  (*(volatile uint32_t *)0x200774e0U)
#define DWT_UNLOCK_KEY 0xC5ACCE55U


static uint32_t cfw_cyc_per_ms(customCfwContext *ctx) {
    if (ctx->cyc_per_ms) return ctx->cyc_per_ms;
    uint32_t g = 500000u;
    uint32_t t0 = FW_MS_TICK;
    while (FW_MS_TICK == t0 && --g) ;
    if (g == 0) return 0;
    uint32_t c0 = DWT_CYCCNT, t1 = FW_MS_TICK;
    g = 500000u;
    while (FW_MS_TICK == t1 && --g) ;
    if (g == 0) return 0;
    ctx->cyc_per_ms = DWT_CYCCNT - c0;
    return ctx->cyc_per_ms;
}

static int cfw_timing_wanted(const customCfwContext *ctx) {
    return ctx && (ctx->perf_timing || !ctx->diag_hide);
}

static void cfw_timing_release(customCfwContext *ctx) {
    if (!ctx || !ctx->dwt_owned || cfw_timing_wanted(ctx)) return;
    if (!(ctx->dwt_prior & 1u)) DWT_CTRL &= ~1u;
    if (!(ctx->dwt_prior & 2u)) DWT_DEMCR &= ~(1u << 24);
    ctx->dwt_owned = 0;
}

static void cfw_time_start(uint32_t *t) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (!cfw_timing_wanted(ctx)) { *t = 0; return; }
    if (!ctx->dwt_owned) {
        ctx->dwt_prior = (uint8_t)((DWT_CTRL & 1u) | ((DWT_DEMCR >> 23) & 2u));
        ctx->dwt_owned = 1;
    }
    DWT_LAR   = DWT_UNLOCK_KEY;
    DWT_DEMCR |= (1u << 24);
    DWT_CTRL  |= 1u;
    *t = DWT_CYCCNT;
}

void cfw_time_calibrate(void) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (cfw_timing_wanted(ctx) && ctx->dwt_owned) cfw_cyc_per_ms(ctx);
}

static uint32_t cfw_time_end(const uint32_t *t) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (!cfw_timing_wanted(ctx) || !ctx->dwt_owned) return 0;
    uint32_t dc = DWT_CYCCNT - *t;
    uint32_t cpm = ctx ? ctx->cyc_per_ms : 0;
    uint32_t cyc_per_us = cpm ? (cpm / 1000u) : 250u;
    if (cyc_per_us == 0) cyc_per_us = 1;
    return dc / cyc_per_us;
}

static void cfw_diag(int has_fid, uint16_t fid) {
    customCfwContext *ctx = getCustomCfwContext();
    if (ctx == 0) return;
    ctx->diag_seen = 1;
    if (!has_fid) { ctx->fid_resync = 1; return; }

    for (uint32_t i = 0; i < CFW_FID_RING; i++)
        if (ctx->recent_fids[i] == fid) { ctx->f_dup = 1; return; }

    if (!ctx->fid_resync) {
        uint16_t d = (uint16_t)(fid - ctx->last_fid);
        if (d == 0 || d > 0x8000) ctx->f_reorder = 1;
        else if (d > 1) ctx->f_skip = 1;
    }
    ctx->fid_resync = 0;
    ctx->last_fid = fid;
    if (fid > ctx->high_fid) ctx->high_fid = fid;
    ctx->recent_fids[ctx->recent_pos] = fid;
    ctx->recent_pos = (uint8_t)((ctx->recent_pos + 1) % CFW_FID_RING);
}

static void rl_add(cfw_rectlist *rl, uint32_t l, uint32_t t, uint32_t w, uint32_t h) {
    if (!rl) return;
    if (rl->n < CFW_RECT_MAX) {
        rl->r[rl->n].l = (uint16_t)l; rl->r[rl->n].t = (uint16_t)t;
        rl->r[rl->n].w = (uint16_t)w; rl->r[rl->n].h = (uint16_t)h;
        rl->n++;
        return;
    }
    cfw_rect *last = &rl->r[CFW_RECT_MAX - 1];
    uint32_t l0 = last->l < l ? last->l : l;
    uint32_t t0 = last->t < t ? last->t : t;
    uint32_t r1 = (uint32_t)last->l + last->w, r2 = l + w;
    uint32_t b1 = (uint32_t)last->t + last->h, b2 = t + h;
    uint32_t r0 = r1 > r2 ? r1 : r2, b0 = b1 > b2 ? b1 : b2;
    last->l = (uint16_t)l0; last->t = (uint16_t)t0;
    last->w = (uint16_t)(r0 - l0); last->h = (uint16_t)(b0 - t0);
}

static void append_free_kib(char *out, uint32_t free_bytes, uint32_t maxlen) {
    if (free_bytes == TLSF_FREE_INVALID)
        strlcat(out, "?", maxlen);
    else
        u_to_dec(out, free_bytes >> 10, maxlen);
}

static void append_heap_kib(char *out, cfw_heap_stats stats, uint32_t maxlen) {
    append_free_kib(out, stats.free_bytes, maxlen);
    strlcat(out, "/", maxlen);
    append_free_kib(out, stats.max_alloc, maxlen);
}

static void cfw_draw_flags(uint8_t *disp, uint32_t w, uint32_t h) {
    customCfwContext *ctx = getCustomCfwContext();
    if (ctx == 0 || ctx->diag_hide) return;

    char line[96];
    line[0] = 0;
    uint32_t num_flags = 0;
    #define ADD_FLAG(cond, text) do { if (cond) { strlcat(line, text, sizeof(line)); num_flags++; } } while (0)
    ADD_FLAG(ctx->f_reorder, "REORDER ");
    ADD_FLAG(ctx->f_skip,    "SKIP ");
    ADD_FLAG(ctx->f_dup,     "DUP ");
    ADD_FLAG(cfw_alloc_diag() & 1u, "ALLOC ");
    #undef ADD_FLAG
    if (num_flags == 0) strlcat(line, "OK ", sizeof(line));

    strlcat(line, "w", sizeof(line));
    u_to_dec(line, ctx->last_worker_us, sizeof(line));
    strlcat(line, "us p", sizeof(line));
    u_to_dec(line, ctx->last_present_us, sizeof(line));
    strlcat(line, "us", sizeof(line));
    draw_string(disp, w, h, IMAGE_X + 2, IMAGE_Y + 2, line, 15, 0);

    uint32_t probe = ctx->message_probe.snapshot;
    strlcpy(line, "rx ", sizeof(line));
    u_to_dec(line, probe & 0xffffu, sizeof(line));
    strlcat(line, " crc ", sizeof(line));
    char hex[5];
    for (unsigned i = 0; i < 4; ++i) {
        unsigned digit = (probe >> (28 - 4 * i)) & 15u;
        hex[i] = (char)(digit < 10 ? '0' + digit : 'A' + digit - 10);
    }
    hex[4] = 0;
    strlcat(line, hex, sizeof(line));
    draw_string(disp, w, h, IMAGE_X + 2, IMAGE_Y + 14, line, 15, 0);

    cfw_heap_stats heap_13 = heap_object_stats(0x20000358u, 0x2013519cu, 0x000cd000u);
    cfw_heap_stats heap_20 = {TLSF_FREE_INVALID, TLSF_FREE_INVALID};
    if (CFW_HEAP_READ32(0x20077ed0u) == 0x2020219cu)
        heap_20 = tlsf_arena_stats(0x2020219cu, 0x00070800u);
    cfw_heap_stats heap_27 = heap_object_stats(0x2000033cu, 0x2027299cu, 0x0002cc00u);
    strlcpy(line, "free/max KiB: LVGL ", sizeof(line));
    append_heap_kib(line, heap_13, sizeof(line));
    strlcat(line, " EvenHub ", sizeof(line));
    append_heap_kib(line, heap_20, sizeof(line));
    strlcat(line, " Other ", sizeof(line));
    append_heap_kib(line, heap_27, sizeof(line));
    draw_string(disp, w, h, IMAGE_X + 2, IMAGE_Y + 26, line, 15, 0);

    strlcpy(line, "nack ", sizeof(line));
    u_to_dec(line, ctx->nack_count, sizeof(line));
    strlcat(line, " r", sizeof(line));
    u_to_dec(line, ctx->nack_reason, sizeof(line));
    strlcat(line, " fail ", sizeof(line));
    u_to_dec(line, ctx->worker_fail_count, sizeof(line));
    strlcat(line, " m", sizeof(line));
    u_to_dec(line, ctx->worker_fail_mode, sizeof(line));
    strlcat(line, " alloc ", sizeof(line));
    u_to_dec(line, ctx->alloc_fail_count, sizeof(line));
    strlcat(line, " ", sizeof(line));
    u_to_dec(line, ctx->alloc_fail_bytes, sizeof(line));
    strlcat(line, "b h", sizeof(line));
    u_to_dec(line, ctx->alloc_fail_heap, sizeof(line));
    strlcat(line, " gate ", sizeof(line));
    u_to_dec(line, ctx->gate_timeouts, sizeof(line));
    draw_string(disp, w, h, IMAGE_X + 2, IMAGE_Y + 38, line, 15, 0);
}
