#include <stdint.h>
#include "memory.h"
#include "cfw_context.h"
#include "rle.h"
#include "debug.h"
#include "message_transport.h"
#include "shapes.h"
#include "scene.h"
#include "stabilize.h"
#include "lens_panel.h"

static int image_worker(const uint8_t *src, uint32_t srclen, uint32_t start, uint8_t reply_cap, uint8_t *reply, uint8_t *reply_len);

int cfw_message_received(const uint8_t *data, uint16_t size, uint16_t checksum, uint32_t start,
                         uint8_t reply_cap, uint8_t *reply, uint8_t *reply_len) {
    *reply_len = 0;
    customCfwContext *ctx = getCustomCfwContext();
    if (!ctx) return -1;
    ctx->message_probe.snapshot = (uint32_t)size | ((uint32_t)checksum << 16);
    int r = image_worker(data, size, start, reply_cap, reply, reply_len);
    if (r != 0) {
        ctx->worker_fail_count++;
        ctx->worker_fail_mode = size ? data[0] : 0;
    }
    return r;
}

typedef void (*cacheflush_fn)(void *desc);
typedef uint32_t (*lens_side_fn)(void);
typedef void (*buzz_preset_fn)(uint32_t type);
typedef void (*buzz_note_fn)(uint32_t note, uint32_t tone, uint32_t beat);
typedef void (*buzz_reset_fn)(void);
typedef void (*buzz_raw_fn)(uint32_t freq, uint32_t duty);
typedef int  (*timer_start_fn)(uint32_t handle, uint32_t ms);
typedef uint32_t (*timer_new_fn)(void *cb, uint32_t type, void *arg, void *attr);
typedef int  (*timer_stop_fn)(uint32_t handle);
typedef int  (*timer_delete_fn)(uint32_t handle);
typedef void (*app_start_fn)(unsigned app_id, void *arg, unsigned arg_len, void *cb);
typedef void (*keepalive_reset_fn)(void);
typedef void (*display_gate_fn)(void);
typedef int  (*display_queue_fn)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
typedef void (*display_copy_fn)(void);
typedef int (*compass_control_fn)(void);
typedef int (*compass_config_fn)(uint32_t, const uint32_t *);

#define FW_FLUSH   ((cacheflush_fn)0x0047e317U)
#define FW_SIDE    ((lens_side_fn)0x00465d4dU)
#define FW_BUZZ_PRESET ((buzz_preset_fn)0x0051bccfU)
#define FW_BUZZ_NOTE   ((buzz_note_fn)0x0051bd6dU)
#define FW_BUZZ_RESET  ((buzz_reset_fn)0x0051bc39U)
#define FW_BUZZ_RAW    ((buzz_raw_fn)0x0051bdfdU)
#define FW_TIMER_START ((timer_start_fn)0x00442c4dU)
#define FW_TIMER_NEW   ((timer_new_fn)0x00442b65U)
#define FW_TIMER_STOP  ((timer_stop_fn)0x00442c8dU)
#define FW_TIMER_DELETE ((timer_delete_fn)0x00442cf3U)
#define FW_APP_START ((app_start_fn)0x0046a673U)
#define FW_KEEPALIVE_RESET ((keepalive_reset_fn)0x004f7cdfU)
#define FW_DISPLAY_WAIT   ((display_gate_fn)0x0047a31fU)
#define FW_DISPLAY_SIGNAL ((display_gate_fn)0x0047a36bU)
#define FW_DISPLAY_QUEUE  ((display_queue_fn)0x0047ac1fU)
#define FW_DISPLAY_COPY   ((display_copy_fn)0x00470aa1U)
#define FW_COMPASS_START  ((compass_control_fn)0x0056311bU)
#define FW_COMPASS_STOP   ((compass_control_fn)0x005631a3U)
#define FW_COMPASS_CONFIG ((compass_config_fn)0x004bb011U)
#define FW_DISPLAY_FB     (*(uint8_t * volatile *)0x200008b8U)
typedef int (*sem_take_fn)(void *sem, uint32_t ticks);
#define FW_SEM_TAKE        ((sem_take_fn)0x00442389U)
#define FW_DISPLAY_SEM     (*(void * volatile *)0x20077a34U)
#define FW_DISPLAY_GATE_TICKS 1000u
extern void cfw_time_calibrate(void);
static void cfw_timing_release(customCfwContext *ctx);
static int ble_phone_linked(void);
static int cfw_offline_present(customCfwContext *ctx);
#define BUZZ_TIMER_ADDR 0x20077834U

#define PANEL_W 640u
#define PANEL_H 480u
#define PANEL_STRIDE (PANEL_W / 2u)
#define PANEL_BYTES (PANEL_STRIDE * PANEL_H)
#define IMAGE_W PANEL_W
#define IMAGE_H PANEL_H
#define IMAGE_STRIDE (IMAGE_W / 2u)
#define IMAGE_BYTES (IMAGE_STRIDE * IMAGE_H)
#define IMAGE_X 0u
#define IMAGE_Y 0u

#define COMPASS_LINK_CHECK_MS 15000u

__attribute__((used)) static void compass_watchdog_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (ctx == 0 || ctx->magic != CFW_CTX_MAGIC || !ctx->compass_forward) return;
    if (ble_phone_linked()) {
        ctx->compass_unlinked = 0;
    } else if (++ctx->compass_unlinked >= 2u) {
        ctx->compass_unlinked = 0;
        ctx->compass_forward = 0;
        cfw_compass_release(ctx);
        return;
    }
    FW_TIMER_START(ctx->compass_watchdog_timer, COMPASS_LINK_CHECK_MS);
}

static void compass_watch(customCfwContext *ctx) {
    ctx->compass_unlinked = 0;
    if (ctx->compass_watchdog_timer == 0)
        ctx->compass_watchdog_timer = FW_TIMER_NEW(CFW_FN_ADDR(compass_watchdog_tick), 0, ctx, 0);
    if (ctx->compass_watchdog_timer == 0) return;
    FW_TIMER_STOP(ctx->compass_watchdog_timer);
    FW_TIMER_START(ctx->compass_watchdog_timer, COMPASS_LINK_CHECK_MS);
}

static void compass_unwatch(customCfwContext *ctx) {
    if (ctx->compass_watchdog_timer) FW_TIMER_STOP(ctx->compass_watchdog_timer);
}

__attribute__((used)) static void seq_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (ctx == 0 || ctx->magic != CFW_CTX_MAGIC) return;
    uint32_t c = ctx->seq_cursor;
    if (c >= ctx->seq_count) {
        ctx->seq_count = 0;
        FW_BUZZ_RESET();
        return;
    }
    const uint8_t *s = &ctx->seq_steps[c * 5];
    uint32_t freq = (uint32_t)s[0] | ((uint32_t)s[1] << 8);
    uint32_t duty = s[2];
    uint32_t ms   = (uint32_t)s[3] | ((uint32_t)s[4] << 8);
    if (freq < 1) freq = 1;
    if (freq > 20000) freq = 20000;
    if (duty > 100) duty = 100;
    if (ms < 1) ms = 1;
    ctx->seq_cursor = (uint8_t)(c + 1);
    if (duty == 0) FW_BUZZ_RESET();
    else FW_BUZZ_RAW(freq, duty);
    if (ctx->seq_timer) FW_TIMER_START(ctx->seq_timer, ms);
}

static uint8_t *cfw_shadow_buffer(void);
static void cfw_shadow_release(customCfwContext *ctx);
static int is_shadow_message(const uint8_t *src, uint32_t srclen);
static int cfw_cleanup_session(void);
static void mic_cleanup_session(void);
static void ancs_cleanup_session(void);
static void als_cleanup_session(void);
static void ble_cleanup_session(void);
int ring_battery_control(const uint8_t *src, uint32_t srclen);
int als_control(const uint8_t *src, uint32_t srclen);

static int decode_image_rle(const uint8_t *src, uint32_t size, uint8_t *base, uint32_t stride, uint32_t rowbytes, uint32_t rows);
static void present_shadow(uint32_t w, uint32_t h, cfw_rectlist *rl);
static void present_buffer(customCfwContext *ctx, const uint8_t *buf, cfw_rectlist *rl);
static void cfw_present_rows(customCfwContext *ctx, const uint8_t *buf, uint16_t ftop, uint16_t fbot,
                             cfw_rectlist *rl);
static int image_dispatch(const uint8_t *src, uint32_t srclen, int present, cfw_rectlist *rl);


static int is_shadow_message(const uint8_t *src, uint32_t srclen) {
    if (src == 0 || srclen == 0) return 0;
    uint8_t mode = src[0] & 0x7fu;
    return mode == 3 || mode == 6 || mode == 8 || mode == 9 || mode == 11 ||
           mode == 15 || mode == 19 || mode == 20 || mode == 36 ||
           (mode >= 37 && mode <= 41);
}

#define CFW_IMAGE_MUTEX_NEW ((uint32_t (*)(void *))0x00442ef7u)
#define CFW_IMAGE_MUTEX_TAKE ((int (*)(uint32_t, uint32_t))0x00442f91u)
#define CFW_IMAGE_MUTEX_GIVE ((int (*)(uint32_t))0x00442ff7u)
#define CFW_IMAGE_MUTEX_DELETE ((int (*)(uint32_t))0x00443049u)
static int image_worker_locked(const uint8_t *src, uint32_t size, int *presented);
static int image_worker(const uint8_t *src, uint32_t size, uint32_t start, uint8_t reply_cap, uint8_t *reply, uint8_t *reply_len) {
    customCfwContext *ctx = getCustomCfwContext();
    if (!ctx) return -1;
    uint32_t mutex = __atomic_load_n(&ctx->image_mutex, __ATOMIC_ACQUIRE);
    if (!mutex) {
        mutex = CFW_IMAGE_MUTEX_NEW(0);
        if (!mutex) return -1;
        uint32_t expected = 0;
        if (!__atomic_compare_exchange_n(&ctx->image_mutex, &expected, mutex,
                                         0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            CFW_IMAGE_MUTEX_DELETE(mutex);
            mutex = expected;
        }
    }
    if (CFW_IMAGE_MUTEX_TAKE(mutex, 0xffffffffu) != 0) return -1;
    ctx->cache_reply_len = 0;
    ctx->cache_reply_cap = reply_cap;
    ctx->op_start = start;
    // external(Even G2 firmware): the display task has a 2 KiB stack, too small for these handlers; the receiving tasks have 16 KiB.
    int held = 0;
    if (is_shadow_message(src, size)) {
        if ((src[0] & 0x7fu) == 39u) lens_timer_init(ctx);
        cfw_cache_prepare(ctx, src[0] & 0x7fu, src + 1, size - 1u);
        void *sem = FW_DISPLAY_SEM;
        if (sem != 0) {
            held = FW_SEM_TAKE(sem, FW_DISPLAY_GATE_TICKS) != 0;
            if (!held) { ctx->gate_timeouts++; CFW_IMAGE_MUTEX_GIVE(mutex); return -1; }
        }
        ctx->gate_held = (uint8_t)held;
        uint8_t mode = src[0] & 0x7fu;
        if (ctx->lens.powered_down && !ctx->lens.dark &&
            ((mode <= 36u && mode != 11u) || (mode == 38u && size > 5u && (src[5] & 1u))) &&
            !lens_idle_end(ctx)) {
            if (held) { ctx->gate_held = 0; FW_DISPLAY_SIGNAL(); }
            CFW_IMAGE_MUTEX_GIVE(mutex);
            return -1;
        }
    }
    int presented = 0;
    int result = image_worker_locked(src, size, &presented);
    if (held && !presented) { ctx->gate_held = 0; FW_DISPLAY_SIGNAL(); }
    {
        uint32_t n = ctx->cache_reply_len;
        if (n > CFW_REPLY_MAX_SIZE - CFW_REPLY_HDR_SIZE) n = 0;
        for (uint32_t i = 0; i < n; i++) reply[i] = ctx->cache_reply[i];
        *reply_len = (uint8_t)n;
        ctx->cache_reply_len = 0;
    }
    CFW_IMAGE_MUTEX_GIVE(mutex);
    return result;
}

static int image_worker_locked(const uint8_t *src, uint32_t srclen, int *presented) {
    // external(Even G2 firmware): only the sid-0x0c heartbeat resets the keepalive counter, and past 899 ticks the page is torn down.
    FW_KEEPALIVE_RESET();

    cfw_rectlist rl;
    rl.n = 0;
    rl.direct_submitted = 0;
    rl.sleep_blank = 0;
    rl.direct_failed = 0;

    customCfwContext *ctx = getCustomCfwContext();
    uint32_t t;
    cfw_time_calibrate();
    cfw_time_start(&t);
    int r = image_dispatch(src, srclen, 1, &rl);
    if (rl.direct_failed) r = -1;
    if (presented) *presented = rl.direct_submitted;
    uint32_t us = cfw_time_end(&t);
    if (ctx) ctx->last_worker_us = us;
    return r;
}

static int image_dispatch(const uint8_t *src, uint32_t srclen, int present, cfw_rectlist *rl) {
    if (src == 0 || srclen < 1) return -1;

    int lenses_differ = src[0] & 0x80;
    uint8_t mode = src[0] & 0x7f;

    if (mode == 3 || mode == 6 || mode == 9 || mode == 15 || mode == 19 || mode == 20 ||
        mode == 36) {
        customCfwContext *ctx = getCustomCfwContext();
        if (ctx) {
            cfw_scene_takeover(ctx);
            if (ctx->shadow_stale) {
                if (mode != 6) cfw_scene_resync_shadow(ctx, cfw_shadow_buffer());
                ctx->shadow_stale = 0;
            }
        }
    }

    if (mode == 5) {
        uint8_t kind = (srclen >= 2) ? src[1] : 0xffu;
        customCfwContext *ctx = getCustomCfwContext();

        if (ctx && ctx->seq_count) {
            if (ctx->seq_timer) FW_TIMER_STOP(ctx->seq_timer);
            ctx->seq_count = 0;
        }

        if (kind == 0 && srclen >= 3) {
            if (src[2] <= 8) FW_BUZZ_PRESET(src[2]);
        } else if (kind == 1 && srclen >= 5) {
            uint8_t note = src[2], oct = src[3], beat = src[4];
            // external(Even G2 firmware): the buzzer driver divides by 0xffff - table[index], which can be zero outside indexes 0..27.
            if (note >= 1 && note <= 7 && oct <= 3 && beat != 0)
                FW_BUZZ_NOTE(note, oct, beat);
        } else if (kind == 2) {
            FW_BUZZ_RESET();
        } else if (kind == 3 && srclen >= 7) {
            uint32_t freq = (uint32_t)src[2] | ((uint32_t)src[3] << 8);
            uint32_t duty = src[4];
            uint32_t ms   = (uint32_t)src[5] | ((uint32_t)src[6] << 8);
            if (freq < 1) freq = 1;
            if (freq > 20000) freq = 20000;
            if (duty > 100) duty = 100;
            if (ms < 1) ms = 1;
            FW_BUZZ_RAW(freq, duty);
            uint32_t h = *(volatile uint32_t *)BUZZ_TIMER_ADDR;
            if (h) FW_TIMER_START(h, ms);
        } else if (kind == 4 && srclen >= 3 && ctx) {
            uint32_t avail = (srclen - 3) / 5;
            uint32_t n = src[2];
            if (n > avail) n = avail;
            if (n > CFW_SEQ_MAX) n = CFW_SEQ_MAX;
            memcpy(ctx->seq_steps, src + 3, n * 5);
            ctx->seq_count = (uint8_t)n;
            ctx->seq_cursor = 0;
            if (n) {
                if (ctx->seq_timer == 0)
                    ctx->seq_timer = FW_TIMER_NEW(CFW_FN_ADDR(seq_tick), 0, ctx, 0);
                if (ctx->seq_timer) FW_TIMER_START(ctx->seq_timer, 1);
                else { ctx->seq_count = 0; FW_BUZZ_RESET(); }
            }
        }
        return 0;
    }

    if (mode == 7) {
        customCfwContext *ctx = getCustomCfwContext();
        uint8_t sub = (srclen >= 2) ? src[1] : 0xffu;
        if (ctx) {
            if (sub == 0) {
                ctx->f_reorder = ctx->f_skip = ctx->f_dup = 0;
                cfw_alloc_diag_clear();
                ctx->diag_seen = ctx->fid_resync = 0;
                ctx->last_fid = ctx->high_fid = 0;
                ctx->nack_count = 0; ctx->nack_reason = 0;
                ctx->worker_fail_count = 0; ctx->worker_fail_mode = 0;
                ctx->alloc_fail_count = 0; ctx->alloc_fail_bytes = 0; ctx->alloc_fail_heap = 0;
                ctx->gate_timeouts = 0;
                for (uint32_t i = 0; i < CFW_FID_RING; i++) ctx->recent_fids[i] = 0xffff;
                ctx->recent_pos = 0;
            } else if (sub == 1) {
                ctx->diag_hide = 1;
                cfw_timing_release(ctx);
            } else if (sub == 2) {
                ctx->diag_hide = 0;
            } else if (sub == 3) {
                ctx->perf_timing = 1;
            } else if (sub == 4) {
                ctx->perf_timing = 0;
                cfw_timing_release(ctx);
            }
        }
        return 0;
    }

    if (mode == 10) {
        if (srclen < 2) return -1;
        customCfwContext *ctx = getCustomCfwContext();
        if (ctx == 0) return -1;
        if (src[1] == 0) {
            compass_unwatch(ctx);
            ctx->compass_forward = 0;
            return FW_SIDE() == 1 ? cfw_compass_release(ctx) : 0;
        }
        uint8_t enabled = src[1];
        if (enabled == 1 || enabled == 2) {
            uint32_t config[2];
            if (enabled == 2) {
                if (srclen < 6) return -1;
                config[0] = (uint32_t)src[2] | ((uint32_t)src[3] << 8);
                config[1] = (uint32_t)src[4] | ((uint32_t)src[5] << 8);
                if (config[0] < 50u) config[0] = 50u;
                if (config[0] > 2000u) config[0] = 2000u;
            }
            ctx->compass_forward = 1;
            if (FW_SIDE() == 1) {
                int r = FW_COMPASS_START();
                if (r == 0 && enabled == 2) {
                    r = FW_COMPASS_CONFIG(2, config);
                    if (r != 0) cfw_compass_release(ctx);
                }
                if (r != 0) ctx->compass_forward = 0;
                else compass_watch(ctx);
                return r;
            }
            return 0;
        }
        return -1;
    }

    if (mode == 17) {
        return ring_battery_control(src, srclen);
    }

    if (mode == 16) {
        return als_control(src, srclen);
    }

    if (mode == 11) {
        return cfw_cleanup_session();
    }

    uint32_t w = IMAGE_W;
    uint32_t h = IMAGE_H;

    if (mode == 15 || mode == 19 || mode == 20 || mode == 36) {
        uint8_t *shadow = cfw_shadow_buffer();
        if (shadow == 0) return -1;
        int r;
        if (mode == 19 || mode == 20)
            r = cfw_cache_immediate(getCustomCfwContext(), mode, shadow, (w + 1u) >> 1, w, h,
                                    src + 1, srclen - 1, rl);
        else if (mode == 15)
            r = cfw_builtin_draw_string(shadow, (w + 1u) >> 1, w, h,
                                        src + 1, srclen - 1, rl);
        else
            r = cfw_shapes_immediate(shadow, (w + 1u) >> 1, w, h,
                                     src + 1, srclen - 1, rl);
        if (r != 0) return r;
        if (present) present_shadow(w, h, rl);
        return 0;
    }

    if (mode >= 37 && mode <= 41) {
        return cfw_scene_dispatch(getCustomCfwContext(), mode, src + 1, srclen - 1,
                                  present, rl);
    }

    if (mode == 8) {
        if (!present) return -1;
        if (srclen < 2) return -1;
        uint32_t count = src[1];
        uint32_t pos = 2;
        for (uint32_t i = 0; i < count; i++) {
            if (pos + 2 > srclen) return -1;
            uint32_t seglen = rd16(src + pos);
            pos += 2;
            if (seglen < 1 || pos + seglen > srclen) return -1;
            uint8_t submode = src[pos] & 0x7fu;
            if (submode != 3 && submode != 6 && submode != 9 &&
                submode != 15 && submode != 19 && submode != 20 &&
                submode != 36 && (submode < 37 || submode > 41)) return -1;
            if (image_dispatch(src + pos, seglen, 0, rl) != 0) return -1;
            pos += seglen;
        }
        present_shadow(w, h, rl);
        return 0;
    }

    if (mode == 9) {
        const uint8_t *r = src + 1;
        uint32_t need = lenses_differ ? 32u : 16u;
        if (srclen < 1 + need) return -1;
        if (lenses_differ && FW_SIDE() != 2) r += 16;
        uint32_t sL = rd16(r),     sT = rd16(r + 2),  sW = rd16(r + 4),  sH = rd16(r + 6);
        uint32_t dL = rd16(r + 8), dT = rd16(r + 10), dW = rd16(r + 12), dH = rd16(r + 14);
        if (sW == 0 || sH == 0 || sW != dW || sH != dH) return -1;
        if (sL + sW > w || sT + sH > h || dL + dW > w || dT + dH > h) return -1;
        uint8_t *shadow = cfw_shadow_buffer();
        if (shadow == 0) return -1;
        rect_copy_4bpp(shadow, (w + 1) >> 1, sL, sT, dL, dT, sW, sH);
        rl_add(rl, dL, dT, dW, dH);
        if (present) present_shadow(w, h, rl);
        return 0;
    }

    if ((mode != 3 && mode != 6) || srclen < 3)
        return -1;

    if (mode == 6) {
        cfw_diag(0, 0);
        uint32_t stride = (w + 1) >> 1;
        uint8_t *dst = cfw_shadow_buffer();
        if (dst == 0) return -1;
        if (!decode_image_rle(src + 1, srclen - 1, dst, stride, stride, h)) return -1;
        customCfwContext *ctx = peekCustomCfwContext();
        if (present && rl && ctx && ctx->lens.dark) rl->sleep_blank = lens_black_keyframe(dst);
        rl_add(rl, 0, 0, w, h);
        if (present) present_shadow(w, h, rl);
        return 0;
    }

    if (mode == 3) {
        uint32_t box_off, fid_off, z_off;
        if (lenses_differ) {
            if (srclen < 12) return -1;
            if (src[3] != src[7] || src[4] != src[8]) return -1;
            box_off = (FW_SIDE() == 2) ? 1 : 5;
            fid_off = 9;
            z_off   = 11;
        } else {
            if (srclen < 8) return -1;
            box_off = 1;
            fid_off = 5;
            z_off   = 7;
        }
        uint32_t left = (uint32_t)src[box_off]     * 4;
        uint32_t top  = (uint32_t)src[box_off + 1] * 2;
        uint32_t bw   = (uint32_t)src[box_off + 2] * 4;
        uint32_t bh   = (uint32_t)src[box_off + 3] * 2;
        uint16_t fid  = (uint16_t)rd16(src + fid_off);
        if (bw == 0 || bh == 0 || left + bw > w || top + bh > h) return -1;

        cfw_diag(1, fid);

        uint32_t sstride = (w + 1) >> 1;
        uint8_t *shadow = cfw_shadow_buffer();
        if (shadow == 0) return -1;
        uint32_t rowbytes = bw >> 1;

        if (!decode_image_rle(src + z_off, srclen - z_off, shadow + top * sstride + (left >> 1), sstride, rowbytes, bh))
            return -1;

        rl_add(rl, left, top, bw, bh);
        if (present) present_shadow(w, h, rl);
        return 0;
    }

    return -1;
}


static void present_shadow(uint32_t w, uint32_t h, cfw_rectlist *rl) {
    customCfwContext *ctx = getCustomCfwContext();
    uint8_t *shadow = cfw_shadow_buffer();
    if (ctx == 0 || shadow == 0 || w != IMAGE_W || h != IMAGE_H) {
        if (rl) rl->direct_failed = 1;
        return;
    }
    present_buffer(ctx, shadow, rl);
}

static void present_buffer(customCfwContext *ctx, const uint8_t *buf, cfw_rectlist *rl) {
    if (ctx == 0 || buf == 0) { if (rl) rl->direct_failed = 1; return; }
    uint16_t ftop = (uint16_t)PANEL_H, fbot = 0u;
    if (rl && rl->n) {
        for (uint32_t i = 0; i < rl->n; i++) {
            uint32_t rt = rl->r[i].t;
            uint32_t rb = rt + rl->r[i].h;
            if (rb > PANEL_H) rb = PANEL_H;
            if (rt > PANEL_H) rt = PANEL_H;
            if ((uint16_t)rt < ftop) ftop = (uint16_t)rt;
            if ((uint16_t)rb > fbot) fbot = (uint16_t)rb;
        }
    } else {
        ftop = 0u; fbot = (uint16_t)PANEL_H;
    }
    cfw_present_rows(ctx, buf, ftop, fbot, rl);
}

__attribute__((noinline)) static void cfw_present_rows(customCfwContext *ctx, const uint8_t *buf,
                                                       uint16_t ftop, uint16_t fbot, cfw_rectlist *rl) {
    if (!lens_prepare(ctx, rl && rl->sleep_blank)) {
        if (rl) rl->direct_failed = 1;
        return;
    }
    cfw_stab_job(ctx, &ftop, &fbot);
    cfw_lens_rows(ctx, &ftop, &fbot);
    if (!ctx->diag_hide && ftop > 50u) ftop = 0u;
    if (ctx->direct_pending && ctx->direct_dirty_bot != 0u) {
        if (ctx->direct_dirty_top < ftop) ftop = ctx->direct_dirty_top;
        if (ctx->direct_dirty_bot > fbot) fbot = ctx->direct_dirty_bot;
    }
    if (fbot <= ftop) { ftop = 0u; fbot = (uint16_t)PANEL_H; }
    ctx->direct_dirty_top = ftop;
    ctx->direct_dirty_bot = fbot;

    ctx->direct_shadow = buf;
    ctx->direct_pending = 1;
    uint32_t q_y0 = ftop, q_y1 = (uint32_t)fbot - 1u;
    if (q_y1 >= PANEL_H) q_y1 = PANEL_H - 1u;
    if (q_y0 > q_y1) { q_y0 = 0u; q_y1 = PANEL_H - 1u; }
    if (FW_DISPLAY_QUEUE(0, 0, 0, q_y0, PANEL_W - 1u, q_y1) != 0) {
        ctx->direct_pending = 0;
        ctx->direct_shadow = 0;
        ctx->direct_dirty_bot = 0u;
        ctx->stab.job_full = 0u;
        ctx->lens.pending_blank = 0u;
        ctx->lens.full = 1u;
        if (rl) rl->direct_failed = 1;
        return;
    }
    if (rl) rl->direct_submitted = 1;
}


static int decode_image_rle(const uint8_t *src, uint32_t size, uint8_t *base,
                            uint32_t stride, uint32_t rowbytes, uint32_t rows) {
    rle_state rs;
    rle_init(&rs, base, stride, rowbytes, rows);
    rle_feed(&rs, src, size);
    return !rs.err && rs.left == 0 && rs.st == 0;
}

static int cfw_cleanup_session(void) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx == 0) return 0;

    ctx->direct_lease_deadline = 0;
    lens_idle_end(ctx);
    ctx->direct_active = 0;
    ctx->direct_pending = 0;
    ctx->direct_shadow = 0;
    ctx->direct_failed = 0;
    ctx->cache_lost = 0;
    cfw_scene_release(ctx);
    cfw_shadow_release(ctx);
    ctx->shadow_stale = 0;
    if (ctx->scene_timer) {
        FW_TIMER_STOP(ctx->scene_timer);
        if (FW_TIMER_DELETE(ctx->scene_timer) == 0) ctx->scene_timer = 0;
    }

    ctx->seq_count = 0;
    ctx->seq_cursor = 0;
    if (ctx->seq_timer) {
        FW_TIMER_STOP(ctx->seq_timer);
        if (FW_TIMER_DELETE(ctx->seq_timer) == 0) ctx->seq_timer = 0;
    }
    FW_BUZZ_RESET();

    ctx->vg_lease_deadline = 0;
    ancs_cleanup_session();

    als_cleanup_session();
    ble_cleanup_session();

    cfw_stab_cleanup(ctx);
    int compass_was_forwarding = ctx->compass_forward != 0;
    ctx->compass_forward = 0;
    compass_unwatch(ctx);
    if (ctx->compass_watchdog_timer && FW_TIMER_DELETE(ctx->compass_watchdog_timer) == 0)
        ctx->compass_watchdog_timer = 0;
    if (compass_was_forwarding && FW_SIDE() == 1) FW_COMPASS_STOP();

    int launch_dashboard = ctx->wake_dashboard_pending != 0;
    ctx->wake_lease_deadline = 0;
    ctx->wake_dashboard_pending = 0;
    ctx->wake_nonce = 0;
    if (ctx->wake_fallback_timer) {
        FW_TIMER_STOP(ctx->wake_fallback_timer);
        if (FW_TIMER_DELETE(ctx->wake_fallback_timer) == 0)
            ctx->wake_fallback_timer = 0;
    }

    ctx->diag_hide = 1;
    cfw_timing_release(ctx);

    if (launch_dashboard) FW_APP_START(1, 0, 0, 0);
    return 0;
}

static void copy_panel_rows(uint8_t *fb, const uint8_t *shadow, uint32_t top, uint32_t bot,
                            uint32_t *out_off, uint32_t *out_len) {
    if (bot > PANEL_H) bot = PANEL_H;
    if (top >= bot) { *out_off = 0; *out_len = 0; return; }
    uint32_t off = top * PANEL_STRIDE;
    uint32_t len = (bot - top) * PANEL_STRIDE;
    uint32_t *dst = (uint32_t *)(void *)(fb + off);
    const uint32_t *src = (const uint32_t *)(const void *)(shadow + off);
    for (uint32_t i = 0; i < len / 4u; i++) dst[i] = src[i];
    *out_off = off; *out_len = len;
}

void display_copy_hook(void) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx != 0 && ctx->lens.dark && cfw_display_lease_live(ctx->lens.lease_deadline, FW_MS_TICK)) {
        cfw_lens_dark_copy(ctx);
        return;
    }
    if (ctx == 0 || !ctx->direct_pending || ctx->direct_shadow == 0) {
        if (ctx && cfw_offline_present(ctx)) return;
        if (ctx && ctx->cache_lost && !ctx->cache_preparing && ctx->magic == CFW_CTX_MAGIC) cfw_cache_reap(ctx);
        if (ctx && ctx->direct_active) {
            uint32_t deadline = ctx->direct_lease_deadline;
            if (cfw_display_lease_live(deadline, FW_MS_TICK))
                return;
            ctx->direct_active = 0;
        }
        FW_DISPLAY_COPY();
        return;
    }

    const uint8_t *shadow = ctx->direct_shadow;
    uint8_t *fb = FW_DISPLAY_FB;
    uint32_t t;
    cfw_time_start(&t);
    cfw_scene_render_if_due(ctx, (uint8_t *)shadow);
    int ok = fb != 0;
    uint32_t fl_off = 0u, fl_len = PANEL_BYTES;
    if (ok) {
        uint32_t top = ctx->direct_dirty_top, bot = ctx->direct_dirty_bot;
        if (bot == 0u || bot > PANEL_H || top >= bot) { top = 0u; bot = PANEL_H; }
        if (cfw_stab_shifted(ctx)) {
            cfw_stab_copy_rows(ctx, fb, shadow, top, bot);
            fl_off = top * PANEL_STRIDE;
            fl_len = (bot - top) * PANEL_STRIDE;
        } else {
            copy_panel_rows(fb, shadow, top, bot, &fl_off, &fl_len);
        }
        cfw_stab_copied(ctx, shadow);
        if (fl_len == 0u) { fl_off = 0u; fl_len = PANEL_BYTES; }
        cfw_draw_flags(fb, PANEL_W, PANEL_H);
    }

    ctx->direct_pending = 0;
    ctx->direct_shadow = 0;
    ctx->gate_held = 0;
    ctx->direct_dirty_bot = 0u;
    if (ok) {
        uint32_t desc[2] = {(uint32_t)(uintptr_t)(fb + fl_off), fl_len};
        FW_FLUSH(desc);
        ctx->direct_active = 1;
        if (ctx->lens.waking) {
            ctx->lens.waking = 0u;
            cfw_scene_restart_clock(ctx);
        }
        cfw_offline_settled(ctx, shadow);
        lens_copied(ctx);
    } else {
        ctx->direct_active = 0;
        ctx->direct_failed = 1;
        FW_DISPLAY_COPY();
    }
    ctx->last_present_us = cfw_time_end(&t);
}

