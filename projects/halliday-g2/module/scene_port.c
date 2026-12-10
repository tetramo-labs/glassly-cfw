#include "scene_port.h"

static void *allocate(void *user, size_t n) { struct scene_port *p = user; return p->os.allocate(p->os.user, n); }
static void deallocate(void *user, void *m) { struct scene_port *p = user; p->os.deallocate(p->os.user, m); }
static uint32_t free_bytes(void *user) { struct scene_port *p = user; return p->os.free_bytes(p->os.user); }
static uint32_t now_ms(void *user) { struct scene_port *p = user; return p->os.now_ms(p->os.user); }
static int active(void *user) { struct scene_port *p = user; return p->live; }
static void settled(void *user, uint16_t tag) { struct scene_port *p = user; p->os.settled(p->os.user, tag); }

/* A gray level 0..15 becomes the green byte with that nibble twice, so 15 is full green. */
static void blit(struct scene_port *p, unsigned l, unsigned t, unsigned w, unsigned h) {
    const struct glf_page *pg = &p->page;
    if (l >= GLF_W || t >= GLF_H) return;
    if (w > GLF_W - l) w = GLF_W - l;
    if (h > GLF_H - t) h = GLF_H - t;
    unsigned x0 = (pg->width - GLF_W) / 2, y0 = (pg->height - GLF_H) / 2;
    for (unsigned y = t; y < t + h; y++) {
        const uint8_t *src = p->shadow + y * SCENE_STRIDE;
        uint8_t *dst = pg->base + (y0 + y) * pg->stride + (x0 + l) * pg->bytes;
        for (unsigned x = l; x < l + w; x++, dst += pg->bytes) {
            unsigned v = (x & 1u ? src[x >> 1] : src[x >> 1] >> 4) & 15u;
            v |= v << 4;
            if (pg->bytes == 3) dst[1] = (uint8_t)v;
            else { unsigned g = (v >> 2) << 5; dst[0] = (uint8_t)g; dst[1] = (uint8_t)(g >> 8); }
        }
    }
}

static void present(void *user, const mm_raster *raster, const mm_scene_dirty *dirty) {
    struct scene_port *p = user;
    (void)raster;
    if (p->whole || !dirty || dirty->n >= MM_SCENE_RECT_MAX) { blit(p, 0, 0, GLF_W, GLF_H); p->whole = 0; }
    else for (unsigned i = 0; i < dirty->n; i++) blit(p, dirty->r[i].l, dirty->r[i].t, dirty->r[i].w, dirty->r[i].h);
    p->os.show(p->os.user);
}

int scene_open(struct scene_port *p, const struct scene_os *os, const struct glf_page *page) {
    if (!glf_page_ok(page)) return -1;
    p->os.user = os->user; p->os.allocate = os->allocate; p->os.deallocate = os->deallocate;
    p->os.free_bytes = os->free_bytes; p->os.now_ms = os->now_ms; p->os.show = os->show; p->os.settled = os->settled;
    p->page.base = page->base; p->page.length = page->length; p->page.stride = page->stride;
    p->page.width = page->width; p->page.height = page->height; p->page.bytes = page->bytes;
    p->shadow = os->allocate(os->user, SCENE_SHADOW_BYTES);
    if (!p->shadow) return -1;
    for (unsigned i = 0; i < SCENE_SHADOW_BYTES; i++) p->shadow[i] = 0;
    mm_scene_session_hooks hooks;
    hooks.user = p; hooks.allocate = allocate; hooks.deallocate = deallocate; hooks.free_bytes = free_bytes;
    hooks.now_ms = now_ms; hooks.active = active; hooks.present = present; hooks.settled = settled;
    hooks.mark = 0; hooks.builtin_text = 0;
    mm_raster raster;
    raster.pixels = p->shadow; raster.bytes = SCENE_SHADOW_BYTES; raster.width = GLF_W; raster.height = GLF_H;
    raster.stride = SCENE_STRIDE;
    if (mm_scene_session_init(&p->session, &hooks, &raster, SCENE_BUDGET, SCENE_HEADROOM, MM_SCENE_MAX_STORE)) {
        os->deallocate(os->user, p->shadow);
        p->shadow = 0;
        return -1;
    }
    p->session.core.cache_reply_cap = SCENE_REPLY_MAX;
    for (unsigned i = 0, e = page->stride * page->height; i < e; i++) page->base[i] = 0;
    p->live = 1; p->whole = 1;
    return 0;
}

void scene_close(struct scene_port *p) {
    if (!p->shadow) return;
    mm_scene_session_dispose(&p->session);
    p->os.deallocate(p->os.user, p->shadow);
    p->shadow = 0; p->live = 0;
}

void scene_run(struct scene_port *p, const uint8_t *m, unsigned bytes, unsigned count, struct scene_result *r) {
    unsigned pos = 0;
    r->done = 0; r->status = SCENE_RAN; r->reply_len = 0;
    for (unsigned i = 0; i < count; i++) {
        if (bytes - pos < 2) { r->status = SCENE_TRUNCATED; return; }
        unsigned n = m[pos] | ((unsigned)m[pos + 1] << 8);
        pos += 2;
        if (!n || n > bytes - pos) { r->status = SCENE_TRUNCATED; return; }
        int rc = mm_scene_session_dispatch(&p->session, m + pos, n);
        unsigned len = p->session.core.cache_reply_len;
        if (len > SCENE_REPLY_MAX) len = SCENE_REPLY_MAX;
        r->reply_len = len;
        for (unsigned k = 0; k < len; k++) r->reply[k] = p->session.core.cache_reply[k];
        if (rc) { r->status = rc == -2 ? SCENE_NO_LEASE : SCENE_MALFORMED; return; }
        /* A cache reply is [mode][request u16][status]...: 0 applied and 5 unchanged let the batch go on. */
        if (len >= 4 && r->reply[3] != 0 && r->reply[3] != 5) { r->status = SCENE_REFUSED; return; }
        pos += n;
        r->done++;
    }
}

void scene_pump(struct scene_port *p) { if (p->shadow) mm_scene_session_pump(&p->session); }

int scene_animating(const struct scene_port *p) { return p->shadow && p->session.timer_armed; }
