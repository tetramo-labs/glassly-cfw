#include "glassly.h"
#include "text.h"

static void zero(void *to, uint32_t n)
{
    volatile uint8_t *d = to;
    while (n--) *d++ = 0;
}

static void copy_frame(uint8_t *to, const uint8_t *from)
{
    volatile uint32_t *d = (volatile uint32_t *)(void *)to;
    const volatile uint32_t *s = (const volatile uint32_t *)(const void *)from;
    for (uint32_t i = 0; i < NIMO_FRAME_BYTES / 4u; i++) d[i] = s[i];
}

static void reply(uint32_t key, const uint8_t *data, uint32_t n)
{
    uint32_t lane = NIMO_RAM->lane;
    nimo_crumb_stage(lane, NIMO_STAGE_REPLY);
    nimo_send_response(GLASSLY_CMD, key, data, n);
    nimo_crumb_stage(lane, NIMO_STAGE_DONE);
}

static void job_start(uint32_t key, uint32_t seq, uint32_t mode, uint32_t len)
{
    NIMO_RAM->lane = NIMO_LANE_UI;
    nimo_crumb_start(NIMO_LANE_UI, NIMO_STAGE_DISPATCH, seq, key, mode, len);
}

// external(NIMO firmware): auto-off turns the display off after a few ticks of a black stock canvas.
static void keep_lit(void)
{
    if (NIMO_RAM->dark) {
        NIMO_LIT = 0;
        return;
    }
    NIMO_LIT = 1;
    NIMO_BLANK = 0;
}

static int panel_off(void)
{
    return (NIMO_RAM->eye_off & (NIMO_IS_LEFT ? 1u : 2u)) != 0;
}

#define BLANK_ROWS 20u

__attribute__((noinline)) static void blank_panel(void)
{
    uint32_t bytes = BLANK_ROWS * NIMO_PANEL_STRIDE;
    uint8_t *rows = nimo_heap_free() >= bytes + NIMO_JOB_HEADROOM ? nimo_malloc(bytes) : 0;
    if (rows == 0) {
        NIMO_RAM->alloc_failures++;
        return;
    }
    zero(rows, bytes);
    void *mutex = nimo_display_mutex();
    for (uint32_t top = 0; top < NIMO_PANEL_H; top += BLANK_ROWS) {
        uint32_t n = NIMO_PANEL_H - top < BLANK_ROWS ? NIMO_PANEL_H - top : BLANK_ROWS;
        if (mutex != 0) nimo_os_lock(mutex);
        int rc = nimo_panel_flush((const uint8_t *)((uintptr_t)rows - top * NIMO_PANEL_STRIDE), 0, top, NIMO_PANEL_W, n);
        if (mutex != 0) nimo_os_unlock(mutex);
        if (rc != 0) break;
    }
    nimo_free(rows);
}

#if GLASSLY_CFW_REVISION >= 20
_Static_assert(NIMO_FRAME_BYTES / 4u <= UINT16_MAX, "lit_word indexes every canvas word");

static int find_lit_word(const uint32_t *w, uint32_t from, uint32_t to, uint16_t *lit_word)
{
    for (uint32_t i = from; i < to; i++)
        if (w[i] != 0u) {
            *lit_word = (uint16_t)i;
            return 1;
        }
    return 0;
}

static int frame_blank(const uint8_t *fb)
{
    const uint32_t *w = (const uint32_t *)(const void *)fb;
    nimo_session *s = NIMO_RAM->session;
    uint16_t untracked = 0, *lit_word = s && s->shadow == fb ? &s->lit_word : &untracked;
    uint32_t last_lit = *lit_word;
    return !find_lit_word(w, last_lit, NIMO_FRAME_BYTES / 4u, lit_word) && !find_lit_word(w, 0, last_lit, lit_word);
}
#else
static int frame_blank(const uint8_t *fb)
{
    const uint32_t *w = (const uint32_t *)(const void *)fb;
    for (uint32_t i = 0; i < NIMO_FRAME_BYTES / 4u; i++)
        if (w[i] != 0u) return 0;
    return 1;
}
#endif

static void track_dark(const uint8_t *fb)
{
    nimo_ram *ram = NIMO_RAM;
    int dark = frame_blank(fb);
    if (!dark && !NIMO_DISPLAY_ON && ram->lane == NIMO_LANE_UI &&
        (GLASSLY_CFW_REVISION < 18 || !ram->session)) {
        ram->wakes++;
        nimo_display_wake();
    }
    if (dark && !ram->dark) ram->darks++;
    ram->dark = (uint8_t)dark;
}

static int lease_live(uint32_t until, uint32_t now)
{
    return until != 0 && (int32_t)(until - now) > 0;
}

#if GLASSLY_CFW_REVISION >= 18
static int panel_ready(void)
{
    return NIMO_DISPLAY_ON && NIMO_PANEL_UP;
}

static void queue_repaint(nimo_session *s)
{
    s->pend_top = 0;
    s->pend_bottom = NIMO_PANEL_H;
}

static void request_wake(nimo_session *s)
{
    if (NIMO_DISPLAY_ON || s->wake_attempts >= 3) return;
    uint32_t now = nimo_now_ms();
    if (s->wake_attempts && (int32_t)(now - s->next_wake) < 0) return;
    s->wake_attempts++;
    s->next_wake = now + 250u;
    NIMO_RAM->wakes++;
    nimo_display_wake();
}
#endif

static int flush_rows(const uint8_t *fb, uint32_t top, uint32_t bottom)
{
    nimo_ram *ram = NIMO_RAM;
#if GLASSLY_CFW_REVISION >= 21
    if (glassly_powering_off()) return 1;
#endif
#if GLASSLY_CFW_REVISION >= 18
    nimo_session *s = ram->session;
#endif
    if (panel_off()) {
#if GLASSLY_CFW_REVISION >= 18
        if (s) s->wake_attempts = 0;
#endif
        if (!ram->dark) blank_panel();
        ram->dark = 1;
        keep_lit();
        return 1;
    }
    track_dark(fb);
#if GLASSLY_CFW_REVISION >= 18
    if (s && ram->dark) s->wake_attempts = 0;
    if (s && !panel_ready()) {
        if (!ram->dark) request_wake(s);
        top = 0;
        bottom = NIMO_PANEL_H;
    }
#endif
    nimo_crumb_stage(ram->lane, NIMO_STAGE_PRESENT);
    void *mutex = nimo_display_mutex();
    if (mutex != 0) nimo_os_lock(mutex);
#if GLASSLY_CFW_REVISION >= 18
    int ready = panel_ready();
    int rc = ready ? nimo_panel_flush(fb, 0, top, NIMO_PANEL_W, bottom - top) : 1;
    ready = ready && panel_ready();
#else
    int rc = nimo_panel_flush(fb, 0, top, NIMO_PANEL_W, bottom - top);
#endif
    if (mutex != 0) nimo_os_unlock(mutex);
    keep_lit();
#if GLASSLY_CFW_REVISION >= 18
    if (!ready || (rc && bottom - top == NIMO_PANEL_H)) {
        if (s) queue_repaint(s);
        if (!ready) return 1;
    }
    if (s && rc == 0) s->wake_attempts = 0;
#endif
    if (rc == 0) {
        ram->presents++;
        ram->present_rows += bottom - top;
    } else {
        ram->flush_errors++;
    }
    return rc;
}

static void join_rows(uint16_t *top, uint16_t *bottom, uint32_t t, uint32_t b)
{
    if (b <= t) return;
    if (*bottom <= *top) {
        *top = (uint16_t)t;
        *bottom = (uint16_t)b;
        return;
    }
    if (t < *top) *top = (uint16_t)t;
    if (b > *bottom) *bottom = (uint16_t)b;
}

static void dirty_rows(const mm_scene_dirty *dirty, uint32_t *top, uint32_t *bottom)
{
    if (dirty == 0 || dirty->n >= MM_SCENE_RECT_MAX) {
        *top = 0;
        *bottom = NIMO_PANEL_H;
        return;
    }
    uint32_t t = NIMO_PANEL_H, b = 0;
    for (uint32_t i = 0; i < dirty->n; i++) {
        const mm_scene_rect *r = &dirty->r[i];
        if (r->w == 0 || r->h == 0) continue;
        if (r->t < t) t = r->t;
        if ((uint32_t)r->t + r->h > b) b = (uint32_t)r->t + r->h;
    }
    if (b > NIMO_PANEL_H) b = NIMO_PANEL_H;
    if (b <= t) t = b = 0;
    *top = t;
    *bottom = b;
}

static void present(void *user, const mm_raster *raster, const mm_scene_dirty *dirty)
{
    nimo_session *s = user;
    uint32_t top, bottom;
    dirty_rows(dirty, &top, &bottom);
    uint8_t lens = s->scene.lens;
    if (lens != 0 && lens != s->eye) {
        join_rows(&s->pend_top, &s->pend_bottom, top, bottom);
        s->deferred = 1;
        NIMO_RAM->presents_deferred++;
        return;
    }
    s->deferred = 0;
    join_rows(&s->pend_top, &s->pend_bottom, top, bottom);
    top = s->pend_top;
    bottom = s->pend_bottom;
    if (bottom <= top) return;
    s->pend_top = s->pend_bottom = 0;
    if (flush_rows(raster->pixels, top, bottom) != 0) join_rows(&s->pend_top, &s->pend_bottom, top, bottom);
}

static void send_settled(uint16_t tag)
{
    uint8_t out[3] = { STATUS_OK, (uint8_t)tag, (uint8_t)(tag >> 8) };
    reply(KEY_SETTLED, out, sizeof out);
    NIMO_RAM->settled_sent++;
}

static void settled(void *user, uint16_t tag)
{
    nimo_session *s = user;
    if (s->settled_count < NIMO_SETTLED_QUEUE) s->settled[s->settled_count++] = tag;
    else send_settled(tag);
}

static void flush_settled(nimo_session *s)
{
    for (uint32_t i = 0; i < s->settled_count; i++) send_settled(s->settled[i]);
    s->settled_count = 0;
}

static void *allocate(void *user, size_t n)
{
    (void)user;
    void *p = nimo_malloc((uint32_t)n);
    if (p == 0) NIMO_RAM->alloc_failures++;
    return p;
}

static void deallocate(void *user, void *p)
{
    (void)user;
    nimo_free(p);
}

static uint32_t free_bytes(void *user)
{
    (void)user;
    return nimo_heap_free();
}

static uint32_t now_ms(void *user)
{
    (void)user;
    return nimo_now_ms();
}

static int active(void *user)
{
    nimo_ram *ram = NIMO_RAM;
    return ram->owned && ram->session == user;
}

static void mark(void *user, unsigned what)
{
    (void)user;
    if (what == MM_SCENE_MARK_RENDER) nimo_crumb_stage(NIMO_RAM->lane, NIMO_STAGE_RENDER);
}

static uint8_t *pin_canvas(void)
{
    nimo_ram *ram = NIMO_RAM;
    void *mutex = nimo_display_mutex();
    if (mutex != 0) nimo_os_lock(mutex);
    nimo_critical_enter();
    uint8_t back = NIMO_FB_BACK, front = NIMO_FB_FRONT;
    int ok = back <= 1u && front <= 1u;
    if (ok) {
        ram->front = front;
        ram->back = back;
        NIMO_FB_FRONT = back;
        ram->pinned = 1;
        ram->owned = 1;
    }
    nimo_critical_exit();
    if (mutex != 0) nimo_os_unlock(mutex);
    return ok ? NIMO_FB(back ^ 1u) : 0;
}

static void unpin_canvas(void)
{
    nimo_ram *ram = NIMO_RAM;
    void *mutex = nimo_display_mutex();
    if (mutex != 0) nimo_os_lock(mutex);
    if (ram->pinned) copy_frame(NIMO_FB(ram->back ^ 1u), NIMO_FB(ram->back));
    nimo_critical_enter();
    if (ram->pinned) NIMO_FB_FRONT = ram->front;
    ram->pinned = 0;
    ram->owned = 0;
    nimo_critical_exit();
    if (mutex != 0) nimo_os_unlock(mutex);
}

static void check_pin(nimo_session *s)
{
    nimo_ram *ram = NIMO_RAM;
    if (!ram->pinned || (NIMO_FB_BACK == ram->back && NIMO_FB_FRONT == ram->back)) return;
    nimo_critical_enter();
    NIMO_FB_BACK = ram->back;
    NIMO_FB_FRONT = ram->back;
    nimo_critical_exit();
    ram->repins++;
#if GLASSLY_CFW_REVISION >= 18
    if (s->deferred) {
        queue_repaint(s);
        return;
    }
#endif
    s->pend_top = 0;
    s->pend_bottom = NIMO_PANEL_H;
    if (flush_rows(s->shadow, 0, NIMO_PANEL_H) == 0) s->pend_top = s->pend_bottom = 0;
}

static nimo_session *session_create(uint8_t *canvas)
{
    nimo_ram *ram = NIMO_RAM;
    if (nimo_heap_free() < sizeof(nimo_session) + NIMO_JOB_HEADROOM) {
        ram->alloc_failures++;
        return 0;
    }
    nimo_session *s = nimo_malloc(sizeof *s);
    if (s == 0) {
        ram->alloc_failures++;
        return 0;
    }
    zero(s, sizeof *s);
    s->shadow = canvas;
    zero(s->shadow, NIMO_FRAME_BYTES);
    mm_raster raster = { s->shadow, NIMO_FRAME_BYTES, NIMO_PANEL_W, NIMO_PANEL_H, NIMO_PANEL_STRIDE };
    mm_scene_session_hooks hooks = { s, allocate, deallocate, free_bytes, now_ms, active, present, settled, mark,
                                      nimo_builtin_text };
    uint32_t store_limit = 64u * 1024u;
#ifdef MM_SMALL_STORE_FALLBACK
    uint32_t available = nimo_heap_free();
    uint32_t reserve = MM_SCENE_SESSION_HEADROOM + 58u * 1024u;
    if (available < reserve + store_limit)
        store_limit = available > reserve + MM_SCENE_MIN_STORE ? available - reserve : MM_SCENE_MIN_STORE;
#endif
    if (mm_scene_session_init(&s->scene, &hooks, &raster, MM_SCENE_SESSION_BUDGET,
                              MM_SCENE_SESSION_HEADROOM, store_limit) != 0) {
        nimo_free(s);
        return 0;
    }
    if (ram->epoch != 0) {
        uint16_t epoch = (uint16_t)(ram->epoch + 1u);
        s->scene.core.cache_epoch = epoch != 0 ? epoch : 1u;
    }
    s->eye = NIMO_IS_LEFT ? 1u : 2u;
    s->scene.core.eye = s->eye;
    s->magic = NIMO_SESSION_MAGIC;
    return s;
}

static void session_destroy(nimo_session *s)
{
    nimo_ram *ram = NIMO_RAM;
    if (s->scene.core.cache_epoch != 0) ram->epoch = s->scene.core.cache_epoch;
    mm_scene_session_dispose(&s->scene);
    s->magic = 0;
    nimo_free(s);
}

static void pump(void *timer)
{
    (void)timer;
    nimo_ram *ram = NIMO_RAM;
    nimo_session *s = ram->session;
    uint32_t tick = ++ram->pump_ticks;
#if GLASSLY_CFW_REVISION >= 21
    if (glassly_powering_off()) return;
#endif
    if (!ram->owned || s == 0 || s->magic != NIMO_SESSION_MAGIC) return;
    if (!lease_live(ram->display_lease_until, nimo_now_ms())) {
        if (!ram->expiry_posted) {
            ram->expiry_posted = 1;
            if (!nimo_gui_post_async(nimo_ui_release, 0)) {
                ram->expiry_posted = 0;
                ram->busy++;
            }
        }
        return;
    }
    ram->lane = NIMO_LANE_PUMP;
    nimo_crumb_start(NIMO_LANE_PUMP, NIMO_STAGE_TICK, tick, 0, 0, 0);
    keep_lit();
    check_pin(s);
#if GLASSLY_CFW_REVISION >= 18
    if (!ram->dark && !panel_ready()) {
        queue_repaint(s);
        if (!s->deferred && !panel_off()) request_wake(s);
    }
    if (s->pend_bottom > s->pend_top && !s->deferred && !panel_off() && panel_ready()) {
#else
    if (s->pend_bottom > s->pend_top && !s->deferred && NIMO_DISPLAY_ON) {
#endif
        uint32_t top = s->pend_top, bottom = s->pend_bottom;
        s->pend_top = s->pend_bottom = 0;
        if (flush_rows(s->shadow, top, bottom) != 0) join_rows(&s->pend_top, &s->pend_bottom, top, bottom);
    }
    mm_scene_session_pump(&s->scene);
    flush_settled(s);
    nimo_crumb_stage(NIMO_LANE_PUMP, NIMO_STAGE_DONE);
}

static void sync_pump(nimo_session *s)
{
    nimo_ram *ram = NIMO_RAM;
    int retry = !s->deferred && s->pend_bottom > s->pend_top && !panel_off();
    uint8_t period = ram->dark && !retry && !s->scene.timer_armed ? NIMO_DARK_PUMP_MS : NIMO_PUMP_MS;
    if (ram->timer && ram->pump_period == period) return;
    if (ram->timer) nimo_lv_timer_delete(ram->timer);
    ram->timer = nimo_lv_timer_create(pump, period, 0);
    ram->pump_period = period;
}

void nimo_ui_acquire(void *arg)
{
    job_start(KEY_ACQUIRE, NIMO_JOB_SEQ(arg), 0, 0);
    nimo_ram *ram = NIMO_RAM;
    uint8_t out[4] = { STATUS_OK, 0xFF, NIMO_DISPLAY_ON, NIMO_IS_LEFT ? 1u : 2u };
    nimo_session *s = ram->session;
    uint32_t until = nimo_now_ms() + NIMO_DISPLAY_LEASE_MS;
    if (NIMO_JOB_ARG(arg) == 1u) {
        if (ram->owned && s != 0 && s->magic == NIMO_SESSION_MAGIC) ram->display_lease_until = until != 0 ? until : 1u;
        else out[0] = STATUS_NOT_OWNED;
        reply(KEY_ACQUIRE, out, sizeof out);
        return;
    }
    if (s == 0) {
        uint8_t *canvas = pin_canvas();
        if (canvas == 0) {
            out[0] = STATUS_INVALID;
            reply(KEY_ACQUIRE, out, sizeof out);
            return;
        }
        s = session_create(canvas);
        if (s == 0) {
            unpin_canvas();
            out[0] = STATUS_NO_MEMORY;
            reply(KEY_ACQUIRE, out, sizeof out);
            return;
        }
        ram->session = s;
    }
    if (!ram->acquired) {
        ram->lease_brightness = (uint8_t)NIMO_PANEL_BRIGHTNESS;
        ram->brightness_changed = 0;
        ram->acquired = 1;
    }
    ram->eye = s->eye;
    ram->display_lease_until = until != 0 ? until : 1u;
    ram->expiry_posted = 0;
    ram->owned = 1;
    ram->acquires++;
    nimo_cancel_auto_off(2);
    s->pend_top = 0;
    s->pend_bottom = NIMO_PANEL_H;
    int rc = flush_rows(s->shadow, 0, NIMO_PANEL_H);
    if (rc == 0) s->pend_top = s->pend_bottom = 0;
    sync_pump(s);
    out[1] = (uint8_t)rc;
    reply(KEY_ACQUIRE, out, sizeof out);
}

void nimo_ui_release(void *arg)
{
    job_start(KEY_RELEASE, NIMO_JOB_SEQ(arg), 0, 0);
    nimo_ram *ram = NIMO_RAM;
    uint8_t out[1] = { STATUS_OK };
    nimo_session *s = ram->session;
    ram->session = 0;
    if (ram->timer != 0) {
        nimo_lv_timer_delete(ram->timer);
        ram->timer = 0;
    }
    if (s != 0) session_destroy(s);
    unpin_canvas();
    ram->display_lease_until = 0;
    ram->expiry_posted = 0;
    ram->dark = 0;
    if (ram->acquired && ram->brightness_changed) nimo_set_brightness(ram->lease_brightness);
    ram->acquired = 0;
    ram->brightness_changed = 0;
    ram->releases++;
    nimo_repaint_all();
    nimo_lv_obj_invalidate(nimo_lv_screen_active());
    reply(KEY_RELEASE, out, sizeof out);
}

void nimo_ui_scene(void *arg)
{
    nimo_job *job = arg;
    job_start(KEY_SCENE, job->seq, job->data[0], job->len);
    nimo_ram *ram = NIMO_RAM;
    uint8_t out[1 + sizeof(((mm_scene_context *)0)->cache_reply)];
    uint32_t n = 1;
    nimo_session *s = ram->session;
    if (!ram->owned || s == 0 || s->magic != NIMO_SESSION_MAGIC) {
        out[0] = STATUS_NOT_OWNED;
        s = 0;
    } else {
        int rc = mm_scene_session_dispatch(&s->scene, job->data, job->len);
        if (rc == 0) {
            out[0] = STATUS_OK;
            ram->scene_messages++;
            uint32_t len = s->scene.core.cache_reply_len;
            for (uint32_t i = 0; i < len && n < sizeof out; i++) out[n++] = s->scene.core.cache_reply[i];
        } else {
            out[0] = rc == -2 ? STATUS_NOT_OWNED : STATUS_INVALID;
            ram->scene_failures++;
        }
    }
    nimo_free(job);
    nimo_job_finished();
    reply(KEY_SCENE, out, n);
    if (s != 0) {
        sync_pump(s);
        flush_settled(s);
    }
}

void nimo_ui_brightness(void *arg)
{
    uint32_t level = NIMO_JOB_ARG(arg);
    job_start(KEY_BRIGHTNESS, NIMO_JOB_SEQ(arg), 0, 1);
    nimo_ram *ram = NIMO_RAM;
    if (level == 255u) {
        ram->brightness_changed = 0;
        ram->brightness_set = 0;
        uint8_t out[2] = { STATUS_OK, 0 };
        reply(KEY_BRIGHTNESS, out, sizeof out);
        return;
    }
    int rc = nimo_set_brightness(level);
    uint8_t out[2] = { rc == 0 ? STATUS_OK : STATUS_INVALID, (uint8_t)rc };
    if (rc == 0) {
        ram->brightness = (uint8_t)level;
        ram->brightness_set = 1;
        if (ram->acquired) ram->brightness_changed = 1;
    }
    reply(KEY_BRIGHTNESS, out, sizeof out);
}

static void put(uint8_t *fb, uint32_t x, uint32_t y, uint32_t level)
{
    uint8_t *p = fb + y * NIMO_PANEL_STRIDE + (x >> 1);
    *p = (x & 1u) ? (uint8_t)((*p & 0xF0u) | (level & 0x0Fu)) : (uint8_t)((*p & 0x0Fu) | (level << 4));
}

static void fill_rect(uint8_t *fb, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint32_t level)
{
    for (uint32_t y = y0; y < y0 + h && y < NIMO_PANEL_H; y++)
        for (uint32_t x = x0; x < x0 + w && x < NIMO_PANEL_W; x++) put(fb, x, y, level);
}

static void draw_pattern(uint8_t *fb, uint32_t pattern, int left)
{
    zero(fb, NIMO_FRAME_BYTES);
    if (pattern == 0) {
        for (uint32_t x = 0; x < NIMO_PANEL_W; x++)
            for (uint32_t y = 0; y < NIMO_PANEL_H; y++) put(fb, x, y, x * 16u / NIMO_PANEL_W);
    } else if (pattern == 1) {
        fill_rect(fb, 0, 0, NIMO_PANEL_W, 4, 15);
        fill_rect(fb, 0, NIMO_PANEL_H - 4, NIMO_PANEL_W, 4, 15);
        fill_rect(fb, 0, 0, 4, NIMO_PANEL_H, 15);
        fill_rect(fb, NIMO_PANEL_W - 4, 0, 4, NIMO_PANEL_H, 15);
        for (uint32_t y = 0; y < NIMO_PANEL_H; y++) fill_rect(fb, y * NIMO_PANEL_W / NIMO_PANEL_H, y, 3, 1, 10);
    }
    if (pattern != 2) fill_rect(fb, left ? 20u : NIMO_PANEL_W - 80u, 110, 60, 60, 15);
}

void nimo_ui_draw_test(void *arg)
{
    uint32_t pattern = NIMO_JOB_ARG(arg);
    job_start(KEY_DRAW_TEST, NIMO_JOB_SEQ(arg), 0, 1);
    uint8_t out[3] = { STATUS_NO_MEMORY, 0xFF, NIMO_IS_LEFT };
    nimo_session *s = NIMO_RAM->session;
    uint8_t *fb = s != 0 ? s->shadow : nimo_malloc(NIMO_FRAME_BYTES);
    if (fb != 0) {
        nimo_crumb_stage(NIMO_LANE_UI, NIMO_STAGE_RENDER);
        if (s != 0) mm_scene_takeover(&s->scene.core);
        draw_pattern(fb, pattern, NIMO_IS_LEFT != 0);
        int rc = flush_rows(fb, 0, NIMO_PANEL_H);
        if (s == 0) nimo_free(fb);
        else if (rc == 0) s->pend_top = s->pend_bottom = 0;
        else {
            s->pend_top = 0;
            s->pend_bottom = NIMO_PANEL_H;
        }
        if (s != 0) sync_pump(s);
        out[0] = rc == 0 ? STATUS_OK : STATUS_INVALID;
        out[1] = (uint8_t)rc;
    }
    reply(KEY_DRAW_TEST, out, sizeof out);
}

void nimo_ui_canvas(void *arg)
{
    job_start(KEY_CANVAS, NIMO_JOB_SEQ(arg), 0, 0);
    nimo_session *s = NIMO_RAM->session;
    uint8_t out[6] = { STATUS_NOT_OWNED, 0, 0, 0, 0, NIMO_IS_LEFT ? 1u : 2u };
    if (NIMO_RAM->owned && s != 0 && s->magic == NIMO_SESSION_MAGIC) {
        uint32_t crc = nimo_crc32(s->shadow, NIMO_FRAME_BYTES);
        out[0] = STATUS_OK;
        for (uint32_t i = 0; i < 4; i++) out[1 + i] = (uint8_t)(crc >> (8u * i));
    }
    reply(KEY_CANVAS, out, sizeof out);
}

void nimo_ui_eye_panel(void *arg)
{
    uint32_t off = NIMO_JOB_ARG(arg);
    job_start(KEY_EYE_PANEL, NIMO_JOB_SEQ(arg), 0, 1);
    nimo_ram *ram = NIMO_RAM;
    int was_off = panel_off();
    ram->eye_off = (uint8_t)off;
    nimo_session *s = ram->session;
    if (ram->owned && s != 0 && s->magic == NIMO_SESSION_MAGIC && was_off != panel_off()) {
        s->deferred = 0;
        s->pend_top = 0;
        s->pend_bottom = NIMO_PANEL_H;
        if (flush_rows(s->shadow, 0, NIMO_PANEL_H) == 0) s->pend_top = s->pend_bottom = 0;
        sync_pump(s);
    }
    uint8_t out[4] = { STATUS_OK, (uint8_t)off, NIMO_IS_LEFT ? 1u : 2u, NIMO_DISPLAY_ON };
    reply(KEY_EYE_PANEL, out, sizeof out);
}

int glassly_input(uint32_t id, const uint8_t *param, uint32_t len)
{
    nimo_ram *ram = NIMO_RAM;
    if (id == NIMO_MSG_ANCS_RELAY) return glassly_ancs_forwarded(param, len);
    if (id == NIMO_MSG_LIGHT_RELAY) return glassly_light_forwarded(param, len);
#if GLASSLY_CFW_REVISION >= 21
    if (id == NIMO_MSG_POWER_OFF_RELAY) return glassly_power_off_forwarded(param, len);
#endif
    if (id == NIMO_MSG_AUTO_BRIGHTNESS && !ram->owned) return 0;
    uint32_t now = nimo_now_ms();
    int input_leased = ram->input_lease_until != 0 && (int32_t)(ram->input_lease_until - now) > 0;
    if (!ram->owned && !input_leased) return 0;
    if (id == NIMO_MSG_HEAD_UP || id == NIMO_MSG_HEAD_DOWN) return nimo_is_master();
    if (id == NIMO_MSG_AUTO_BRIGHTNESS) {
        if (!ram->brightness_changed) return 0;
        ram->gate_skips++;
        return 1;
    }
    uint32_t seq = ++ram->inputs;
    job_start(KEY_INPUT, seq, id, len);
    uint8_t out[3 + NIMO_INPUT_BYTES];
    uint32_t n = param == 0 ? 0 : len < NIMO_INPUT_BYTES ? len : NIMO_INPUT_BYTES;
    out[0] = STATUS_OK;
    out[1] = (uint8_t)id;
    out[2] = (uint8_t)(len > 255u ? 255u : len);
    for (uint32_t i = 0; i < n; i++) out[3 + i] = param[i];
    reply(KEY_INPUT, out, 3 + n);
    return nimo_is_master();
}

static void head_job(void *arg)
{
    uint32_t packed = (uint32_t)(uintptr_t)arg;
    uint8_t out[3] = {STATUS_OK, (uint8_t)packed, 0};
    job_start(KEY_INPUT, packed >> 8, packed & 0xFFu, 0);
    reply(KEY_INPUT, out, sizeof out);
}

void glassly_head_event(uint32_t up)
{
    nimo_ram *ram = NIMO_RAM;
    if (!ram->owned && !lease_live(ram->input_lease_until, nimo_now_ms())) return;
    uint32_t seq = ++ram->heads;
    uint32_t id = up ? NIMO_MSG_HEAD_UP : NIMO_MSG_HEAD_DOWN;
    if (!nimo_gui_post_async(head_job, (void *)(uintptr_t)((seq << 8) | id))) ram->busy++;
}

#define IMU_HEAD 9u

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void imu_job(void *arg)
{
    (void)arg;
    nimo_ram *ram = NIMO_RAM;
    ram->imu_posted = 0;
    for (;;) {
        uint16_t read = ram->imu_read;
        uint32_t n = (uint16_t)(ram->imu_write - read);
        if (n == 0) return;
        if (n > NIMO_IMU_RING) n = NIMO_IMU_RING;
        uint8_t out[IMU_HEAD + NIMO_IMU_RING * 6u];
        uint32_t seq = ++ram->imu_batches;
        job_start(KEY_IMU, seq, 0, n);
        out[0] = STATUS_OK;
        out[1] = (uint8_t)seq;
        out[2] = (uint8_t)(seq >> 8);
        out[3] = ram->imu_overruns;
        out[4] = (uint8_t)n;
        put_u32(out + 5, ram->imu_time);
        for (uint32_t i = 0; i < n; i++) {
            const int16_t *sample = ram->imu_ring[(uint16_t)(read + i) % NIMO_IMU_RING];
            for (uint32_t axis = 0; axis < 3; axis++) {
                uint16_t v = (uint16_t)sample[axis];
                out[IMU_HEAD + i * 6u + axis * 2u] = (uint8_t)v;
                out[IMU_HEAD + i * 6u + axis * 2u + 1u] = (uint8_t)(v >> 8);
            }
        }
        ram->imu_read = (uint16_t)(read + n);
        reply(KEY_IMU, out, IMU_HEAD + n * 6u);
    }
}

void glassly_imu_batch(const int16_t *records, uint32_t count)
{
    nimo_ram *ram = NIMO_RAM;
    uint32_t now = nimo_now_ms();
    if (!lease_live(ram->imu_lease_until, now)) return;
    nimo_still_reset();
    uint16_t write = ram->imu_write;
    for (uint32_t i = 0; i < count; i++, records += 7) {
        if ((uint16_t)(write - ram->imu_read) >= NIMO_IMU_RING) {
            ram->imu_overruns++;
            continue;
        }
        int16_t *slot = ram->imu_ring[write % NIMO_IMU_RING];
        slot[0] = records[0];
        slot[1] = records[1];
        slot[2] = records[2];
        write++;
    }
    ram->imu_time = now;
    ram->imu_write = write;
    if (ram->imu_posted) return;
    ram->imu_posted = 1;
    if (!nimo_gui_post_async(imu_job, 0)) {
        ram->imu_posted = 0;
        ram->busy++;
    }
}

uint32_t glassly_imu_control(const uint8_t *payload, uint32_t len, uint8_t *out)
{
    nimo_ram *ram = NIMO_RAM;
    if (len != 1 || payload[0] > 1u) {
        out[0] = STATUS_INVALID;
        return 1;
    }
    uint32_t now = nimo_now_ms();
    ram->imu_lease_until = payload[0] ? now + NIMO_IMU_LEASE_MS : 0;
    if (payload[0] && ram->imu_lease_until == 0) ram->imu_lease_until = 1;
    out[0] = STATUS_OK;
    out[1] = (uint8_t)lease_live(ram->imu_lease_until, now);
    out[2] = ram->imu_overruns;
    out[3] = (uint8_t)ram->imu_batches;
    out[4] = (uint8_t)(ram->imu_batches >> 8);
    out[5] = (uint8_t)ram->heads;
    out[6] = (uint8_t)(ram->heads >> 8);
    return 7;
}
