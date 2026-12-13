/* Halliday G2 build 2279 loadable module: shows what the phone drops at /data2/upload/g.fr on the
 * framebuffer the way pngplayer does. A file is a whole frame or a rectangle of one (frame_decode.h),
 * or messages for the retained scene (scene_file.h, scene_port.h). Every address is a 2279 PLT stub or function; Thumb code,
 * so each is called with bit 0 set. The module is never unloaded.
 * Changing an address here means running fingerprints.py again, or the module refuses to start.
 */
#include <stdint.h>
#include <stddef.h>
#include "frame_decode.h"
#include "scene_file.h"
#include "scene_port.h"
#include "firmware_marks.h"

#define FN(type, address) ((type)((uintptr_t)(address) | 1u))
#define os_open FN(int (*)(const char *, int, ...), 0x106d19a8)
#define os_close FN(int (*)(int), 0x106d3618)
#define os_read FN(int (*)(int, void *, unsigned), 0x106d3558)
#define os_write FN(int (*)(int, const void *, unsigned), 0x106d12a0)
#define os_ioctl FN(int (*)(int, int, void *), 0x106d2f48)
#define os_mmap FN(void *(*)(void *, unsigned, int, int, int, int64_t), 0x106d1b28)
#define os_malloc FN(void *(*)(unsigned), 0x106d3350)
#define os_free FN(void (*)(void *), 0x106d3f88)
#define os_mallinfo FN(struct heap_info (*)(void), 0x106d16c0)
#define os_clock_gettime FN(int (*)(int, struct clock_time *), 0x106d17b0)
#define os_unlink FN(int (*)(const char *), 0x106d3e00)
#define os_getpid FN(int (*)(void), 0x106d3ae0)
#define os_usleep FN(int (*)(unsigned), 0x106d32f8)
#define os_task_create FN(int (*)(const char *, int, int, int (*)(int, char **), char *const *), 0x106d1780)
#define os_lcd_control FN(int (*)(int), 0x1067f788)
#define os_bus_publish FN(int (*)(int, const char *, int, unsigned, int), 0x106850c8)
#define os_battery FN(unsigned (*)(void), 0x10674340)
#define os_display_on FN(int (*)(int), 0x10683600)
#define os_errno FN(int *(*)(void), 0x106d3c38)
#define os_json_object FN(void *(*)(void), 0x1068ccd0)
#define os_json_string FN(void *(*)(void *, const char *, const char *), 0x1068cc78)
#define os_json_delete FN(void (*)(void *), 0x1068c604)
#define os_link_send FN(void (*)(const char *, int, int, void *, int), 0x1066fbb0)

/* The phone hears from the module the way the firmware's status broadcaster (0x1067226c) talks
 * to it: a JSON object sent on the "glasses" link as business 1 command 8, dropped by the
 * firmware when no phone is connected. Values are strings because the firmware's number adder
 * takes a hard-float double and this module is built soft-float.
 */
#define LINK_NAME ((const char *)0x180677d1u)
/* posture_evaluate (0x10646a1c) keeps its state here: 0 uncalibrated, 1 neutral, 2 head up,
 * 3 head down. It only moves while the head_up_wake setting is on. */
#define HEAD_STATE ((const volatile uint8_t *)0x1823a1bcu)
/* A word of posture_evaluate's literal pool that holds the HEAD_STATE address. */
#define HEAD_STATE_LITERAL 0x10646c7cu

/* Wake method 2 repeats the call in notification_wake_service (0x106452e4):
 * publish(bus -1, "screen/wake", trigger 4, battery percent, async 0). The "screen/wake"
 * handler (0x1066bda9) takes the trigger as an index into the wake_up_trigger name table
 * (4 = "notification"), the next argument as battery_percent for the JSON it sends the phone,
 * and with async 0 only records a pending wake. The site then calls 0x10683600(1) to turn the
 * display on; this module does not. The name pointer is the firmware's own string.
 */
#define SCREEN_WAKE_NAME ((const char *)0x18067494u)

/* mm_mallinfo (0x102735bc) fills seven ints and asserts used + free == arena. */
struct heap_info { int arena, blocks, used_blocks, largest, used, free, small; };
/* The firmware's timespec: its callers read seconds as two words and nanoseconds at +8 (0x105d01f4). */
struct clock_time { int64_t seconds; int32_t nanoseconds, pad; };
_Static_assert(sizeof(struct heap_info) == 28, "heap info layout");
_Static_assert(sizeof(struct clock_time) == 16, "clock time layout");

enum { O_RD = 1, O_WR = 2, O_RW = 3, O_CREAT = 4, O_TRUNC = 32 };
enum { GET_VIDEO = 0x2801, GET_PLANE = 0x2802, PAN = 0x2818 };
enum { FMT_RGB565 = 11, FMT_RGB24 = 12 };
enum { CLOCK_MONOTONIC = 1 };
/* The task wakes every TICK_MS, or every ANIMATION_MS while the scene animates. It looks for a file every
 * TICK_MS while a frame is held, so the next one shows quickly, and every IDLE_POLL_MS otherwise. */
/* A held frame keeps the panel on by repeating its wake calls every WAKE_MS; the panel sleeps a few seconds after one. */
/* A hold ends by itself HOLD_MS after the last frame or keep, so glasses whose phone went away do not stay lit. */
/* The retained scene is given back to the heap SCENE_IDLE_MS after the last file, or sooner when the lock,
 * looked at every LOCK_CHECK_MS, is no longer this module's; the phone then starts it again with a RESET. */
enum { TICK_MS = 50, ANIMATION_MS = 10, IDLE_POLL_MS = 250, WAKE_MS = 2000, HELLO_MS = 10000, HOLD_MS = 60000,
       LOCK_CHECK_MS = 1000, SCENE_IDLE_MS = 600000, PAN_TRIES = 15 };
/* ERR_BASE: a GLF_RECT file whose base is not the frame on screen; the phone sends the whole frame instead.
 * ERR_SCENE: the heap cannot hold the scene's canvas; the phone goes back to sending frames. */
enum { ERR_MEMORY = -107, ERR_SCENE = -106, ERR_BASE = -105, ERR_LOCK = -104, ERR_BLIT = -103, ERR_MMAP = -102,
       ERR_FB = -101, ERR_OPEN = -100 };

/* Layouts read from pngplayer main (0x4640e0): video info at +8, plane info at +0x10 of its state. */
struct video { uint8_t fmt, pad; uint16_t width, height; uint8_t planes, overlays; };
struct plane { uint32_t memory, length; uint16_t stride; uint8_t display, bpp;
               uint32_t virtual_width, virtual_height, xoffset, yoffset; };
_Static_assert(sizeof(struct video) == 8, "video info layout");
_Static_assert(sizeof(struct plane) == 28, "plane info layout");

struct ctx {
    uint32_t last_seq, shown_seq;
    /* shown: the page still holds frame shown_seq, drawn by this module and held since. */
    int have_last, shown, fb, tries, error, hold, wake_in, quiet, left, poll_in;
    /* scene is allocated while the page belongs to the retained scene. pan_tries is how long its next pan may
     * retry: a file's first pan waits for the panel, an animation frame does not. */
    struct scene_port *scene;
    int scene_pan, pan_tries, scene_idle, lock_in, unlocked;
    uint8_t head;
    unsigned wake;
    struct plane plane;
    struct glf_page page;
};

static const char frame_path[] = "/data2/upload/g.fr";
static const char lock_path[] = "/data2/pngplayer.lock";
static const char status_path[] = "/tmp/glassly.mod";
static const char fb_path[] = "/dev/fb0";

static unsigned put_int(char *p, int v) {
    char r[11]; unsigned n = 0, k = 0;
    unsigned u = v < 0 ? 0u - (unsigned)v : (unsigned)v;
    if (v < 0) p[k++] = '-';
    do { r[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (n) p[k++] = r[--n];
    return k;
}

static void put_file(const char *text, unsigned n) {
    int fd = os_open(status_path, O_WR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    os_write(fd, text, n);
    os_close(fd);
}

static void put_status(uint32_t seq, int pan, int wake, int tries, int error) {
    char t[80]; unsigned n = 0;
    t[n++] = 's'; t[n++] = 'e'; t[n++] = 'q'; t[n++] = '=';
    n += put_int(t + n, (int)seq);
    t[n++] = ' '; t[n++] = 'p'; t[n++] = 'a'; t[n++] = 'n'; t[n++] = '=';
    n += put_int(t + n, pan);
    t[n++] = ' '; t[n++] = 'w'; t[n++] = 'a'; t[n++] = 'k'; t[n++] = 'e'; t[n++] = '=';
    n += put_int(t + n, wake);
    t[n++] = ' '; t[n++] = 't'; t[n++] = 'r'; t[n++] = 'i'; t[n++] = 'e'; t[n++] = 's'; t[n++] = '=';
    n += put_int(t + n, tries);
    t[n++] = ' '; t[n++] = 'e'; t[n++] = 'r'; t[n++] = 'r'; t[n++] = 'n'; t[n++] = 'o'; t[n++] = '=';
    n += put_int(t + n, error);
    t[n++] = '\n';
    put_file(t, n);
}

static unsigned read_full(int fd, uint8_t *dst, unsigned want) {
    unsigned got = 0;
    while (got < want) {
        int n = os_read(fd, dst + got, want - got);
        if (n <= 0 || (unsigned)n > want - got) break;
        got += (unsigned)n;
    }
    return got;
}

static unsigned pid_text(char *t) {
    unsigned n = put_int(t, os_getpid());
    t[n++] = '\n';
    return n;
}

static int own_lock(const char *t, unsigned n) {
    char d[32];
    int fd = os_open(lock_path, O_RD);
    if (fd < 0) return 0;
    int got = os_read(fd, d, sizeof d);
    os_close(fd);
    if (got != (int)n) return 0;
    for (unsigned i = 0; i < n; i++) if (d[i] != t[i]) return 0;
    return 1;
}

/* Same sequence as pngplayer: unlink, then create with O_TRUNC|O_CREAT|O_WR mode 0644 and
 * write "%ld\n" of the pid. */
static int take_lock(void) {
    char t[16]; unsigned n = pid_text(t);
    if (own_lock(t, n)) return 0;
    os_unlink(lock_path);
    int fd = os_open(lock_path, O_WR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    int w = os_write(fd, t, n);
    os_close(fd);
    return w == (int)n && own_lock(t, n) ? 0 : -1;
}

static int holds_lock(void) {
    char t[16]; unsigned n = pid_text(t);
    return own_lock(t, n);
}

static void release_lock(void) {
    if (holds_lock()) os_unlink(lock_path);
}

/* The wake byte is a mask so the phone can try the calls separately or together. */
static int apply_wake(unsigned mask) {
    if (mask & 1) os_lcd_control(1);
    if (mask & 2) os_bus_publish(-1, SCREEN_WAKE_NAME, 4, os_battery(), 0);
    if (mask & 4) os_display_on(1);
    return (int)(mask & 7);
}

static int open_fb(struct ctx *c) {
    struct video v; struct plane *p = &c->plane;
    uint8_t *z = (uint8_t *)&v; for (unsigned i = 0; i < sizeof v; i++) z[i] = 0;
    z = (uint8_t *)p; for (unsigned i = 0; i < sizeof *p; i++) z[i] = 0;
    int fd = os_open(fb_path, O_RW);
    if (fd < 0) return ERR_OPEN;
    unsigned bytes = 0;
    if (os_ioctl(fd, GET_VIDEO, &v) < 0 || os_ioctl(fd, GET_PLANE, p) < 0
        || !((v.fmt == FMT_RGB565 && p->bpp == 16) || (v.fmt == FMT_RGB24 && p->bpp == 24))
        || v.width < GLF_W || v.height < GLF_H
        || p->stride < v.width * (bytes = p->bpp / 8u)
        || p->length < (unsigned)p->stride * v.height || p->length > 4u * 1024 * 1024) {
        os_close(fd);
        return ERR_FB;
    }
    void *m = os_mmap(0, p->length, 3, 9, fd, 0);
    if (m == (void *)-1 || !m) { os_close(fd); return ERR_MMAP; }
    c->page.base = m; c->page.length = p->length; c->page.stride = p->stride;
    c->page.width = v.width; c->page.height = v.height; c->page.bytes = bytes;
    c->fb = fd;
    return 0;
}

static int pan(struct ctx *c, int tries) {
    c->plane.xoffset = 0; c->plane.yoffset = 0;
    for (c->tries = 1; ; c->tries++) {
        int rc = os_ioctl(c->fb, PAN, &c->plane);
        c->error = rc < 0 ? *os_errno() : 0;
        if (rc >= 0 || c->tries >= tries) return rc;
        os_usleep(100000);
    }
}

static int draw(struct ctx *c, const struct glf_header *h, const uint8_t *rle, unsigned n) {
    if (c->fb < 0) { int e = open_fb(c); if (e) return e; }
    int blit = h->flags & GLF_RECT ? glf_blit_rect(&c->page, h->x, h->y, h->w, h->h, rle, n) : glf_blit(&c->page, rle, n);
    if (blit < 0) return ERR_BLIT;
    return pan(c, PAN_TRIES);
}

static uint32_t now_ms(void) {
    struct clock_time t;
    t.seconds = 0; t.nanoseconds = 0; t.pad = 0;
    os_clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)t.seconds * 1000u + (uint32_t)t.nanoseconds / 1000000u;
}

static uint32_t heap_free(void) {
    struct heap_info i = os_mallinfo();
    return i.free > 0 ? (uint32_t)i.free : 0;
}

static void *new_json(struct ctx *c) {
    char head[12];
    void *o = os_json_object();
    if (!o) return 0;
    os_json_string(o, "glassly", "3");
    head[put_int(head, c->head)] = 0;
    os_json_string(o, "head", head);
    return o;
}

static void send_json(struct ctx *c, void *o) {
    os_link_send(LINK_NAME, 1, 8, o, 0);
    os_json_delete(o);
    c->quiet = 0;
}

static void add_int(void *o, const char *name, int v) {
    char t[12];
    t[put_int(t, v)] = 0;
    os_json_string(o, name, t);
}

/* Without a frame this is the hello: it also says that scene files are understood, on which canvas, and how
 * much heap is free for them. */
static void tell(struct ctx *c, int frame, uint32_t seq, int pan) {
    void *o = new_json(c);
    if (!o) return;
    if (frame) { add_int(o, "frame", (int)seq); add_int(o, "pan", pan); }
    else { os_json_string(o, "scene", "640x480"); add_int(o, "heap", (int)(heap_free() >> 10)); }
    send_json(c, o);
}

/* done counts the messages that ran, rc is a SCENE_* status and reply the last cache reply in hex. */
static void tell_scene(struct ctx *c, uint32_t seq, int pan, const struct scene_result *r) {
    char hex[2 * SCENE_REPLY_MAX + 1];
    void *o = new_json(c);
    if (!o) return;
    add_int(o, "frame", (int)seq); add_int(o, "pan", pan);
    add_int(o, "done", (int)r->done); add_int(o, "rc", r->status);
    gls_hex(hex, r->reply, r->reply_len);
    os_json_string(o, "reply", hex);
    send_json(c, o);
}

static void *scene_allocate(void *user, size_t n) { (void)user; return os_malloc((unsigned)n); }
static void scene_deallocate(void *user, void *m) { (void)user; os_free(m); }
static uint32_t scene_free_bytes(void *user) { (void)user; return heap_free(); }
static uint32_t scene_now(void *user) { (void)user; return now_ms(); }
static void scene_show(void *user) { struct ctx *c = user; c->scene_pan = pan(c, c->pan_tries); c->pan_tries = 1; }
static void scene_settled(void *user, uint16_t tag) {
    struct ctx *c = user;
    void *o = new_json(c);
    if (!o) return;
    add_int(o, "settled", tag);
    send_json(c, o);
}

static void drop_scene(struct ctx *c) {
    if (!c->scene) return;
    scene_close(c->scene);
    os_free(c->scene);
    c->scene = 0;
}

static int start_scene(struct ctx *c) {
    struct scene_os os;
    os.user = c; os.allocate = scene_allocate; os.deallocate = scene_deallocate; os.free_bytes = scene_free_bytes;
    os.now_ms = scene_now; os.show = scene_show; os.settled = scene_settled;
    struct scene_port *p = os_malloc(sizeof *p);
    if (!p) return -1;
    uint8_t *z = (uint8_t *)p; for (unsigned i = 0; i < sizeof *p; i++) z[i] = 0;
    if (scene_open(p, &os, &c->page) < 0) { os_free(p); return -1; }
    c->scene = p;
    return 0;
}

/* Status pan= codes: the ioctl result, or ERR_* when the frame never reached it; 0 for release. */
static void show(struct ctx *c, const struct glf_header *h, const uint8_t *rle, unsigned n) {
    if (h->flags & GLF_KEEP) { c->left = HOLD_MS; tell(c, 1, h->seq, 0); return; }
    /* A rectangle is only right on top of the frame it was cut from, still held and still under this module's lock;
     * refused, it changes nothing, so the frame on screen stays held. */
    if ((h->flags & GLF_RECT)
        && !(c->hold && c->shown && h->base == c->shown_seq && ((h->flags & GLF_NOLOCK) || holds_lock()))) {
        put_status(h->seq, ERR_BASE, 0, 0, 0); tell(c, 1, h->seq, ERR_BASE); return;
    }
    drop_scene(c);
    c->hold = (h->flags & (GLF_HOLD | GLF_RELEASE)) == GLF_HOLD;
    c->left = HOLD_MS;
    c->wake = h->wake;
    c->shown = 0;
    if (h->flags & GLF_RELEASE) { release_lock(); put_status(h->seq, 0, 0, 0, 0); tell(c, 1, h->seq, 0); return; }
    if (!(h->flags & GLF_NOLOCK) && take_lock() < 0) { put_status(h->seq, ERR_LOCK, 0, 0, 0); tell(c, 1, h->seq, ERR_LOCK); return; }
    int wake = apply_wake(h->wake);
    c->wake_in = WAKE_MS;
    c->tries = 0; c->error = 0;
    int pan = draw(c, h, rle, n);
    if (pan >= 0 && c->hold) { c->shown = 1; c->shown_seq = h->seq; }
    put_status(h->seq, pan, wake, c->tries, c->error);
    tell(c, 1, h->seq, pan);
}

/* Runs a scene file's messages. The scene keeps the page from its first file until a frame file, a release, a
 * lost lock or SCENE_IDLE_MS without a file ends it. */
static void show_scene(struct ctx *c, const struct glf_header *h, unsigned count, const uint8_t *messages, unsigned n) {
    struct scene_result r;
    int result = 0, wake = 0;
    r.done = 0; r.status = SCENE_RAN; r.reply_len = 0;
    c->shown = 0;
    c->tries = 0; c->error = 0;
    if (h->flags & GLF_RELEASE) {
        drop_scene(c);
        c->hold = 0;
        release_lock();
    } else if (!(h->flags & GLF_NOLOCK) && take_lock() < 0) result = ERR_LOCK;
    else if (c->fb < 0 && (result = open_fb(c)) != 0) ;
    else if (!c->scene && start_scene(c) < 0) result = ERR_SCENE;
    else {
        c->hold = (h->flags & GLF_HOLD) != 0;
        c->left = HOLD_MS;
        c->wake = h->wake;
        c->unlocked = (h->flags & GLF_NOLOCK) != 0;
        wake = apply_wake(h->wake);
        c->wake_in = WAKE_MS;
        c->scene_idle = 0; c->lock_in = LOCK_CHECK_MS;
        c->scene_pan = 0; c->pan_tries = PAN_TRIES;
        scene_run(c->scene, messages, n, count, &r);
        c->pan_tries = 1;
        result = c->scene_pan;
    }
    put_status(h->seq, result, wake, c->tries, c->error);
    tell_scene(c, h->seq, result, &r);
}

static void poll_frame(struct ctx *c) {
    struct glf_header h;
    uint8_t head[GLF_HDR];
    unsigned count = 0;
    int fd = os_open(frame_path, O_RD);
    if (fd < 0) return;
    unsigned got = read_full(fd, head, GLF_HDR);
    int scene = gls_parse(head, got, &h, &count) == 0;
    if ((!scene && glf_parse(head, got, &h) < 0) || (c->have_last && h.seq == c->last_seq)) { os_close(fd); return; }
    uint8_t *buf = os_malloc(h.total);
    if (!buf) {
        os_close(fd);
        c->last_seq = h.seq; c->have_last = 1;
        put_status(h.seq, ERR_MEMORY, 0, 0, 0); tell(c, 1, h.seq, ERR_MEMORY);
        return;
    }
    for (unsigned i = 0; i < GLF_HDR; i++) buf[i] = head[i];
    got += read_full(fd, buf + got, h.total - got);
    os_close(fd);
    if (got < h.total) { os_free(buf); return; }
    unsigned data = GLF_HDR;
    c->last_seq = h.seq; c->have_last = 1;
    if (scene) show_scene(c, &h, count, buf + data, h.total - data);
    else if (!(h.flags & GLF_RECT)) show(c, &h, buf + data, h.total - data);
    else if (glf_parse_rect(buf, got, &h) < 0) { put_status(h.seq, ERR_BLIT, 0, 0, 0); tell(c, 1, h.seq, ERR_BLIT); }
    else show(c, &h, buf + data + GLF_RECT_HDR, h.total - data - GLF_RECT_HDR);
    os_free(buf);
}

/* A frame left from before a restart must not come back on screen by itself. */
static void skip_stale(struct ctx *c) {
    uint8_t head[GLF_HDR]; struct glf_header h;
    unsigned count;
    int fd = os_open(frame_path, O_RD);
    if (fd < 0) return;
    unsigned got = read_full(fd, head, GLF_HDR);
    os_close(fd);
    if (glf_parse(head, got, &h) == 0 || gls_parse(head, got, &h, &count) == 0) { c->last_seq = h.seq; c->have_last = 1; }
}

static void tend_scene(struct ctx *c, int ms) {
    if (!c->scene) return;
    if ((c->lock_in -= ms) <= 0) {
        c->lock_in = LOCK_CHECK_MS;
        if (!c->unlocked && !holds_lock()) { drop_scene(c); return; }
    }
    if ((c->scene_idle += ms) >= SCENE_IDLE_MS) { drop_scene(c); return; }
    scene_pump(c->scene);
}

static int worker(int argc, char **argv) {
    struct ctx c;
    uint8_t *z = (uint8_t *)&c; for (unsigned i = 0; i < sizeof c; i++) z[i] = 0;
    (void)argc; (void)argv;
    c.fb = -1;
    put_file("up\n", 3);
    skip_stale(&c);
    uint32_t before = now_ms();
    for (;;) {
        os_usleep((c.scene && scene_animating(c.scene) ? ANIMATION_MS : TICK_MS) * 1000);
        uint32_t now = now_ms();
        int ms = (int)(now - before);
        before = now;
        if (ms < 0 || ms > 1000) ms = TICK_MS;
        if ((c.poll_in -= ms) <= 0) { c.poll_in = c.hold ? TICK_MS : IDLE_POLL_MS; poll_frame(&c); }
        if (c.hold && (c.left -= ms) <= 0) { c.hold = 0; c.shown = 0; }
        if (c.hold && (c.wake_in -= ms) <= 0) { c.wake_in = WAKE_MS; apply_wake(c.wake); }
        tend_scene(&c, ms);
        uint8_t head = *HEAD_STATE;
        if (head != c.head || (c.quiet += ms) >= HELLO_MS) { c.head = head; tell(&c, 0, 0, 0); }
    }
}

/* Loaded into another build, the addresses above point at unrelated code, so the module starts only
 * when the firmware holds the bytes firmware_marks.h recorded at each of them, and calls nothing otherwise. */
static int firmware_matches(void) {
    for (unsigned i = 0; i < sizeof firmware_marks / sizeof firmware_marks[0]; i++) {
        const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)firmware_marks[i].address;
        for (unsigned k = 0; k < firmware_marks[i].length; k++)
            if (p[k] != firmware_marks[i].bytes[k]) return 0;
    }
    return 1;
}

static void glassly_init(void) {
    if (firmware_matches()) os_task_create("glassly", 100, 16384, worker, NULL);
}
__attribute__((section(".init_array"), used)) static void (*const init_entry)(void) = glassly_init;
