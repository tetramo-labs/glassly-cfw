#define ANCS_HOST_TEST 1
#include <stdint.h>
#include "utils.c"
#include <stdio.h>
#include <stdlib.h>

#include "cfw_context.h"

static void h_memcpy(void *dst, const void *src, uint32_t n) {
    uint8_t *d = dst; const uint8_t *s = src;
    for (uint32_t i = 0; i < n; i++) d[i] = s[i];
}
static int h_memcmp(const void *a, const void *b, uint32_t n) {
    const uint8_t *x = a, *y = b;
    for (uint32_t i = 0; i < n; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
static void h_memset(void *dst, int v, uint32_t n) {
    uint8_t *d = dst;
    for (uint32_t i = 0; i < n; i++) d[i] = (uint8_t)v;
}
static uint32_t h_strlen(const char *s) { return strnlen(s, 0xffffu); }

static uint8_t fake_cb[0x800];
static uint32_t now_ms = 1000;
static uint32_t host_side = 1;
static customCfwContext ctx_storage;

static int stock_push_calls, stock_remove_calls, stock_attr_calls, stock_parse_calls;
static int perform_calls;
static uint32_t perform_uid, perform_action;
static uint16_t *perform_hdl;

static int stock_push(uint8_t *n) { (void)n; stock_push_calls++; return 1; }
static void stock_remove(uint8_t *n) { (void)n; stock_remove_calls++; }
static void stock_attr(uint8_t *a) { (void)a; stock_attr_calls++; }
static int stock_parse(void) { stock_parse_calls++; return 1; }
static void stock_perform(uint16_t *hdl, uint32_t uid, uint32_t action) {
    perform_calls++; perform_hdl = hdl; perform_uid = uid; perform_action = action;
}

static uint16_t handles[5] = { 0x10, 0x11, 0x12, 0x13, 0x14 };
static uint8_t notify_switch, file_transfer;
static uint32_t ota_active, encrypted_tick;
static const uint8_t *event_value;
static int stock_value_calls;

#define ATT_MAX 64
static struct { int write; uint32_t conn, handle; uint8_t value; } att[ATT_MAX];
static int att_n;
static void stock_value(const uint8_t *event) { (void)event; stock_value_calls++; }
static void att_read(uint32_t conn, uint32_t handle) {
    att[att_n].write = 0; att[att_n].conn = conn; att[att_n].handle = handle; att[att_n].value = 0; att_n++;
}
static void att_write(uint32_t conn, uint32_t handle, uint32_t len, const uint8_t *value) {
    if (len != 2 || value[1] != 0) abort();
    att[att_n].write = 1; att[att_n].conn = conn; att[att_n].handle = handle; att[att_n].value = value[0]; att_n++;
}
static uint32_t ota(void) { return ota_active; }

#define SENT_MAX 64
static uint8_t sent[SENT_MAX][200];
static uint32_t sent_len[SENT_MAX];
static int sent_n;
static int send_fail;
static int host_send(const uint8_t *buf, uint32_t len) {
    if (send_fail) return -1;
    if (sent_n < SENT_MAX) { h_memcpy(sent[sent_n], buf, len); sent_len[sent_n] = len; }
    sent_n++;
    return 0;
}
static void sent_reset(void) { sent_n = 0; }

static void (*timer_cb)(void *);
static void *timer_arg;
static int timer_pending, timer_start_calls, timer_stop_calls, timer_delete_calls;
static uint32_t timer_ms;
static uint32_t host_timer_new(void *cb, void *arg) { timer_cb = (void (*)(void *))cb; timer_arg = arg; return 0x1234; }
static int host_timer_start(uint32_t t, uint32_t ms) {
    (void)t; timer_pending = 1; timer_ms = ms; timer_start_calls++; return 0;
}
static int host_timer_stop(uint32_t t) { (void)t; timer_pending = 0; timer_stop_calls++; return 0; }
static int host_timer_delete(uint32_t t) { (void)t; timer_delete_calls++; return 0; }
static int run_timer(void) {
    if (!timer_pending) return 0;
    timer_pending = 0;
    timer_cb(timer_arg);
    return 1;
}
static void drain(void) { int guard = 0; while (run_timer() && ++guard < 1000) {} }

#define FW_ANCC_LIST_PUSH stock_push
#define FW_ANCC_REMOVE_CB stock_remove
#define FW_ANCC_ATTR_CB   stock_attr
#define FW_ANCC_PARSE_APP stock_parse
#define FW_ANCC_PERFORM   stock_perform
#define FW_ANCC_VALUE     stock_value
#define FW_ATTC_READ      att_read
#define FW_ATTC_WRITE     att_write
#define FW_OTA_ACTIVE     ota
#define FW_NOTIFY_SWITCH  notify_switch
#define FW_FILE_TRANSFER  file_transfer
#define FW_ENCRYPTED_TICK encrypted_tick
#define ANCS_HANDLES(addr)     ((addr) == 0x20001000u ? (const uint16_t *)handles : (const uint16_t *)0)
#define ANCS_EVENT_VALUE(event) ((void)(event), event_value)
#define ANCS_CB           ((volatile uint8_t *)fake_cb)
#define ANCS_SEND(buf, len)     host_send((buf), (len))
#define ANCS_NOW()              now_ms
#define ANCS_SIDE()             host_side
#define ANCS_CTX()              (&ctx_storage)
#define ANCS_PEEK()             (&ctx_storage)
#define ANCS_ALLOC(n)           malloc(n)
#define ANCS_TIMER_NEW(cb, arg) host_timer_new((void *)(cb), (arg))
#define ANCS_TIMER_START(t, ms) host_timer_start((t), (ms))
#define ANCS_TIMER_STOP(t)      host_timer_stop(t)
#define ANCS_TIMER_DELETE(t)    host_timer_delete(t)

#include "ancs_relay.c"

static int failures;
#define CHECK(cond) do { if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static const uint8_t frame_hdr[6] = { 0x08, 0x03, 0x10, 0x00, 0xEA, 0x07 };

static const uint8_t *payload(int i, uint32_t *len) {
    uint32_t hdr = 7, body;
    CHECK(h_memcmp(sent[i], frame_hdr, 6) == 0);
    if (sent[i][6] & 0x80) {
        hdr = 8;
        body = (sent[i][6] & 0x7fu) | ((uint32_t)sent[i][7] << 7);
    } else body = sent[i][6];
    CHECK(body == sent_len[i] - hdr);
    CHECK(body < 0x80 ? hdr == 7 : hdr == 8);
    CHECK(sent[i][hdr] == 'A' && sent[i][hdr + 1] == 'N' && sent[i][hdr + 2] == ANCS_PROTO_VERSION);
    *len = sent_len[i] - hdr;
    return sent[i] + hdr;
}

static void control(uint8_t op, const uint8_t *extra, uint32_t extra_len) {
    uint8_t msg[16] = { 'A', 'N', ANCS_PROTO_VERSION, op };
    if (extra_len) h_memcpy(msg + 4, extra, extra_len);
    ancs_apply_control(msg, 4 + extra_len);
}

static uint8_t *active(void) { return fake_cb + ANCC_CB_ACTIVE; }

static void set_attr(uint8_t id, uint32_t uid, const uint8_t *data, uint32_t len, uint32_t parse_index) {
    uint8_t *a = active();
    a[ANCC_ACTIVE_PARSE_IDX] = (uint8_t)parse_index;
    a[ANCC_ACTIVE_PARSE_IDX + 1] = (uint8_t)(parse_index >> 8);
    a[ANCC_ACTIVE_ATTR_LEN] = (uint8_t)len;
    a[ANCC_ACTIVE_ATTR_LEN + 1] = (uint8_t)(len >> 8);
    a[ANCC_ACTIVE_ATTR_ID] = id;
    for (int i = 0; i < 4; i++) a[ANCC_ACTIVE_UID + i] = (uint8_t)(uid >> (8 * i));
    h_memcpy(a + ANCC_ACTIVE_ATTR_BUF + parse_index, data, len);
}

static void reset_all(void) {
    h_memset(&ctx_storage, 0, sizeof ctx_storage);
    ctx_storage.magic = CFW_CTX_MAGIC;
    h_memset(fake_cb, 0, sizeof fake_cb);
    sent_reset(); send_fail = 0;
    timer_pending = 0; timer_start_calls = timer_stop_calls = timer_delete_calls = 0;
    stock_push_calls = stock_remove_calls = stock_attr_calls = stock_parse_calls = perform_calls = 0;
    host_side = 1; now_ms = 100000;
    notify_switch = 1; file_transfer = 0; ota_active = 0; encrypted_tick = 1000;
    att_n = 0; stock_value_calls = 0; event_value = 0;
}

static void link_up(void) {
    uint32_t addr = 0x20001000u;
    fake_cb[ANCC_CB_CONN_ID] = 1;
    h_memcpy(fake_cb + ANCC_CB_HDL_LIST, &addr, 4);
}

static void att_event(uint8_t kind, uint8_t conn, uint16_t handle, uint8_t status, const uint8_t *value, uint16_t len) {
    uint8_t event[12] = { conn, 0, kind, status, 0, 0, 0, 0, (uint8_t)len, (uint8_t)(len >> 8),
                          (uint8_t)handle, (uint8_t)(handle >> 8) };
    event_value = value;
    ancs_hook_value(event);
}

static const uint8_t *status(void) {
    uint32_t n;
    sent_reset();
    control(ANCS_OP_QUERY, 0, 0);
    CHECK(sent_n == 1);
    const uint8_t *p = payload(0, &n);
    CHECK(n == 24 && p[3] == ANCS_KIND_STATUS);
    return p;
}

static void answer(uint8_t kind, uint8_t code, const uint8_t *value, uint16_t len) {
    att_event(kind, 1, (uint16_t)att[att_n - 1].handle, code, value, len);
}

static void test_left_lens_and_disabled(void) {
    reset_all();
    host_side = 2;
    control(ANCS_OP_ENABLE, 0, 0);
    CHECK(ctx_storage.ancs_ring == 0 && sent_n == 0);
    host_side = 1;
    uint8_t notif[8] = { 0, 0, 4, 1, 0x78, 0x56, 0x34, 0x12 };
    CHECK(ancs_hook_source(notif) == 1);
    CHECK(stock_push_calls == 1 && ctx_storage.ancs_head == 0);
    ancs_hook_attr(active());
    CHECK(stock_attr_calls == 1 && ctx_storage.ancs_head == 0);
    CHECK(ancs_hook_app() == 1 && stock_parse_calls == 1);
}

static void test_enable_status_and_source(void) {
    reset_all();
    control(ANCS_OP_ENABLE, 0, 0);
    CHECK(ctx_storage.ancs_ring != 0 && ctx_storage.ancs_timer == 0x1234);
    CHECK(ctx_storage.ancs_lease_deadline == now_ms + ANCS_LEASE_MS);
    CHECK(ctx_storage.ancs_epoch == 1);
    CHECK(sent_n == 1);
    uint32_t n; const uint8_t *p = payload(0, &n);
    CHECK(n == 24 && p[3] == ANCS_KIND_STATUS && p[4] == 1 && p[5] == 1);
    sent_reset();

    uint8_t notif[8] = { 0, 0x04, 4, 1, 0x78, 0x56, 0x34, 0x12 };
    CHECK(ancs_hook_source(notif) == 1);
    CHECK(stock_push_calls == 1);
    CHECK(timer_pending && timer_ms == ANCS_TICK_MS && ctx_storage.ancs_idle == 0);
    drain();
    CHECK(sent_n == 1);
    p = payload(0, &n);
    CHECK(n == 12 && p[3] == ANCS_KIND_SOURCE && h_memcmp(p + 4, notif, 8) == 0);
    CHECK(ctx_storage.ancs_idle == 1 && ctx_storage.ancs_seq == 1);
    sent_reset();

    uint8_t removed[8] = { 2, 0, 4, 0, 0x78, 0x56, 0x34, 0x12 };
    ancs_hook_remove(removed);
    CHECK(stock_remove_calls == 1);
    drain();
    CHECK(sent_n == 1);
    p = payload(0, &n);
    CHECK(n == 12 && p[3] == ANCS_KIND_SOURCE && p[4] == 2);
    sent_reset();

    now_ms += 5000;
    control(ANCS_OP_ENABLE, 0, 0);
    CHECK(ctx_storage.ancs_epoch == 1 && ctx_storage.ancs_lease_deadline == now_ms + ANCS_LEASE_MS);
    control(ANCS_OP_RENEW, 0, 0);
    control(ANCS_OP_QUERY, 0, 0);
    CHECK(sent_n == 2);
}

static void test_attr_chunking(void) {
    reset_all();
    control(ANCS_OP_ENABLE, 0, 0);
    sent_reset();
    uint8_t body[300];
    for (int i = 0; i < 300; i++) body[i] = (uint8_t)(i * 7 + 1);
    set_attr(3, 0xdeadbeef, body, 300, 37);
    ancs_hook_attr(active());
    CHECK(stock_attr_calls == 1);
    drain();
    CHECK(sent_n == 3);
    uint32_t chunk_max = ANCS_MSG_MAX - ANCS_ATTR_FIXED;
    uint32_t off = 0;
    for (int i = 0; i < 3; i++) {
        uint32_t n; const uint8_t *p = payload(i, &n);
        CHECK(p[3] == ANCS_KIND_ATTR);
        CHECK(rd32(p + 4) == 0xdeadbeef && p[8] == 3);
        CHECK(rd16(p + 9) == 300 && rd16(p + 11) == off);
        uint32_t chunk = n - ANCS_ATTR_FIXED;
        CHECK(chunk == (300 - off < chunk_max ? 300 - off : chunk_max));
        CHECK(h_memcmp(p + ANCS_ATTR_FIXED, body + off, chunk) == 0);
        off += chunk;
    }
    CHECK(off == 300);
    sent_reset();

    set_attr(2, 0x11, body, 0, 5);
    ancs_hook_attr(active());
    drain();
    CHECK(sent_n == 1);
    uint32_t n; const uint8_t *p = payload(0, &n);
    CHECK(n == ANCS_ATTR_FIXED && p[8] == 2 && rd16(p + 9) == 0);
    sent_reset();

    set_attr(1, 0x22, body, 10, 0x3f8);
    ancs_hook_attr(active());
    drain();
    CHECK(sent_n == 0 && stock_attr_calls == 3);
}

static void test_app_attr(void) {
    reset_all();
    control(ANCS_OP_ENABLE, 0, 0);
    sent_reset();
    const char *id = "com.apple.MobileSMS";
    const char *name = "Messages";
    uint8_t *buf = fake_cb + ANCC_CB_ATTR_BUF;
    uint32_t n = 0;
    buf[n++] = 1;
    h_memcpy(buf + n, id, h_strlen(id) + 1); n += (uint32_t)h_strlen(id) + 1;
    buf[n++] = 0;
    buf[n++] = (uint8_t)h_strlen(name); buf[n++] = 0;
    h_memcpy(buf + n, name, h_strlen(name)); n += (uint32_t)h_strlen(name);

    uint32_t partial = n - 3;
    fake_cb[ANCC_CB_BUF_INDEX] = (uint8_t)partial; fake_cb[ANCC_CB_BUF_INDEX + 1] = (uint8_t)(partial >> 8);
    CHECK(ancs_hook_app() == 1 && stock_parse_calls == 1);
    drain();
    CHECK(sent_n == 0);

    fake_cb[ANCC_CB_BUF_INDEX] = (uint8_t)n; fake_cb[ANCC_CB_BUF_INDEX + 1] = (uint8_t)(n >> 8);
    CHECK(ancs_hook_app() == 1 && stock_parse_calls == 2);
    drain();
    CHECK(sent_n == 1);
    uint32_t len; const uint8_t *p = payload(0, &len);
    CHECK(p[3] == ANCS_KIND_APP);
    CHECK(rd16(p + 4) == h_strlen(name) && rd16(p + 6) == 0 && p[8] == h_strlen(id));
    CHECK(h_memcmp(p + 9, id, h_strlen(id)) == 0);
    CHECK(len == ANCS_APP_FIXED + h_strlen(id) + h_strlen(name));
    CHECK(h_memcmp(p + 9 + h_strlen(id), name, h_strlen(name)) == 0);
    sent_reset();

    buf[h_strlen(id) + 2] = 5;
    CHECK(ancs_hook_app() == 1);
    drain();
    CHECK(sent_n == 0);
}

static void test_ring_full_and_pacing(void) {
    reset_all();
    control(ANCS_OP_ENABLE, 0, 0);
    sent_reset();
    uint8_t notif[8] = { 0, 0, 1, 1, 1, 0, 0, 0 };
    int pushed = 0;
    for (int i = 0; i < 400; i++) {
        uint32_t before = ctx_storage.ancs_head;
        ancs_hook_source(notif);
        if (ctx_storage.ancs_head != before) pushed++;
    }
    CHECK(pushed == (int)((ANCS_RING_BYTES) / 14u));
    CHECK(ctx_storage.ancs_drops == 400 - pushed);
    int ticks = 0;
    while (run_timer()) {
        ticks++;
        if (sent_n < pushed) CHECK(timer_ms == ANCS_TICK_MS);
    }
    CHECK(sent_n == pushed);
    CHECK(ticks == (pushed + (int)ANCS_BURST - 1) / (int)ANCS_BURST);
    CHECK(ctx_storage.ancs_head == ctx_storage.ancs_tail && ctx_storage.ancs_idle == 1);
    sent_reset();
    ancs_hook_source(notif);
    drain();
    CHECK(sent_n == 1);
}

static void test_lease_expiry_and_epoch(void) {
    reset_all();
    control(ANCS_OP_ENABLE, 0, 0);
    sent_reset();
    uint8_t notif[8] = { 0, 0, 1, 1, 9, 0, 0, 0 };
    ancs_hook_source(notif);
    now_ms += ANCS_LEASE_MS + 1;
    ancs_hook_source(notif);
    CHECK(ctx_storage.ancs_drops == 0);
    drain();
    CHECK(sent_n == 0 && ctx_storage.ancs_lease_deadline == 0);
    CHECK(ctx_storage.ancs_head == ctx_storage.ancs_tail && ctx_storage.ancs_idle == 1);

    control(ANCS_OP_ENABLE, 0, 0);
    sent_reset();
    ancs_hook_source(notif);
    control(ANCS_OP_DISABLE, 0, 0);
    CHECK(ctx_storage.ancs_lease_deadline == 0 && timer_pending);
    sent_reset();
    control(ANCS_OP_ENABLE, 0, 0);
    CHECK(ctx_storage.ancs_epoch == 3);
    sent_reset();
    notif[4] = 10;
    ancs_hook_source(notif);
    drain();
    CHECK(sent_n == 1);
    uint32_t n; const uint8_t *p = payload(0, &n);
    CHECK(p[4 + 4] == 10);
}

static void test_send_failure(void) {
    reset_all();
    control(ANCS_OP_ENABLE, 0, 0);
    sent_reset();
    uint8_t notif[8] = { 0, 0, 1, 1, 1, 0, 0, 0 };
    ancs_hook_source(notif);
    ancs_hook_source(notif);
    send_fail = 1;
    run_timer();
    CHECK(ctx_storage.ancs_send_errs == 1 && timer_pending && timer_ms == ANCS_RETRY_MS);
    send_fail = 0;
    drain();
    CHECK(sent_n == 1 && ctx_storage.ancs_seq == 1);
    control(ANCS_OP_QUERY, 0, 0);
    uint32_t n; const uint8_t *p = payload(sent_n - 1, &n);
    CHECK(p[3] == ANCS_KIND_STATUS && rd16(p + 6) == 0 && rd16(p + 8) == 1 && p[10] == 1);
}

static void test_action(void) {
    reset_all();
    uint8_t arg[5] = { 0x78, 0x56, 0x34, 0x12, 1 };
    control(ANCS_OP_ACTION, arg, 5);
    CHECK(perform_calls == 0);
    fake_cb[ANCC_CB_CONN_ID] = 1;
    uint32_t bad = 0x20001001u;
    h_memcpy(fake_cb + ANCC_CB_HDL_LIST, &bad, 4);
    control(ANCS_OP_ACTION, arg, 5);
    CHECK(perform_calls == 0);
    uint32_t fake_ptr = 0x20001000u;
    h_memcpy(fake_cb + ANCC_CB_HDL_LIST, &fake_ptr, 4);
    control(ANCS_OP_ACTION, arg, 5);
    CHECK(perform_calls == 1 && perform_uid == 0x12345678 && perform_action == 1);
    CHECK(perform_hdl == handles);
    arg[4] = 2;
    control(ANCS_OP_ACTION, arg, 5);
    CHECK(perform_calls == 1);
    control(ANCS_OP_ACTION, arg, 3);
    CHECK(perform_calls == 1);
}

static void test_cleanup(void) {
    reset_all();
    control(ANCS_OP_ENABLE, 0, 0);
    uint8_t notif[8] = { 0, 0, 1, 1, 1, 0, 0, 0 };
    ancs_hook_source(notif);
    ancs_cleanup_session();
    CHECK(ctx_storage.ancs_lease_deadline == 0 && ctx_storage.ancs_timer == 0);
    CHECK(ctx_storage.ancs_ring != 0 && ctx_storage.ancs_idle == 1);
    CHECK(timer_stop_calls == 1 && timer_delete_calls == 1);
    ancs_hook_source(notif);
    CHECK(stock_push_calls == 2);
    sent_reset();
    control(ANCS_OP_ENABLE, 0, 0);
    CHECK(ctx_storage.ancs_timer == 0x1234 && ctx_storage.ancs_epoch == 2);
    sent_reset();
    ancs_hook_source(notif);
    drain();
    CHECK(sent_n == 1);
}

static void test_blocked_counts(void) {
    reset_all();
    link_up();
    uint8_t added[8] = { 0, 0, 4, 1, 1, 0, 0, 0 };
    uint8_t old[8] = { 0, 4, 4, 1, 2, 0, 0, 0 };
    att_event(ATTC_HANDLE_NTF, 1, 0x10, 0, added, 8);
    CHECK(stock_value_calls == 1);
    const uint8_t *p = status();
    CHECK(p[11] == 0 && p[12] == 0 && rd16(p + 15) == 1 && rd16(p + 17) == 0 && rd16(p + 19) == 0);

    att_event(ATTC_HANDLE_NTF, 1, 0x10, 0, old, 8);
    p = status();
    CHECK(rd16(p + 15) == 2 && rd16(p + 17) == 0 && rd16(p + 19) == 1);

    notify_switch = 0;
    att_event(ATTC_HANDLE_NTF, 1, 0x10, 0, added, 8);
    p = status();
    CHECK(p[11] == 0x01 && p[12] == 0x01 && rd16(p + 17) == 1);
    notify_switch = 1; ota_active = 1; file_transfer = 1;
    att_event(ATTC_HANDLE_NTF, 1, 0x10, 0, added, 8);
    p = status();
    CHECK(p[11] == 0x06 && p[12] == 0x06 && rd16(p + 17) == 2);
    ota_active = 0; file_transfer = 0; encrypted_tick = now_ms - 4999;
    att_event(ATTC_HANDLE_NTF, 1, 0x10, 0, added, 8);
    p = status();
    CHECK(p[11] == 0x08 && p[12] == 0x08 && rd16(p + 15) == 5 && rd16(p + 17) == 3);
    encrypted_tick = now_ms - 5000;
    CHECK(status()[11] == 0 && status()[12] == 0x08);

    att_event(ATTC_HANDLE_NTF, 1, 0x13, 0, added, 8);
    att_event(ATTC_HANDLE_NTF, 2, 0x10, 0, added, 8);
    CHECK(rd16(status() + 15) == 5);
    CHECK(stock_value_calls == 7);
    att_event(ATTC_WRITE_RSP, 1, 0x12, 0, 0, 0);
    att_event(ATTC_WRITE_CMD_RSP, 1, 0x12, 0, 0, 0);
    CHECK(stock_value_calls == 7);
    att_event(ATTC_READ_RSP, 1, 0x40, 0, added, 2);
    CHECK(stock_value_calls == 8);
}

static void test_subscription_check(void) {
    static const uint8_t on[2] = { 1, 0 }, off[2] = { 0, 0 };
    reset_all();
    control(ANCS_OP_CHECK, 0, 0);
    CHECK(att_n == 0 && status()[13] == ANCS_SUB_NO_LINK && status()[11] == 0x10);

    link_up();
    control(ANCS_OP_CHECK, 0, 0);
    CHECK(att_n == 1 && !att[0].write && att[0].conn == 1 && att[0].handle == 0x11);
    CHECK(status()[13] == (0x80 | ANCS_SUB_NO_LINK));
    control(ANCS_OP_CHECK, 0, 0);
    CHECK(att_n == 1);
    att_event(ATTC_READ_RSP, 2, 0x11, 0, off, 2);
    CHECK(run_timer() && ctx_storage.ancs_sub_step == ANCS_SUB_READ);
    answer(ATTC_READ_RSP, 0, on, 2);
    sent_reset();
    CHECK(run_timer() && !timer_pending && sent_n == 1);
    uint32_t n;
    CHECK(payload(0, &n)[13] == ANCS_SUB_ACTIVE);

    control(ANCS_OP_CHECK, 0, 0);
    answer(ATTC_READ_RSP, 0, off, 2);
    run_timer();
    CHECK(status()[13] == ANCS_SUB_INACTIVE && status()[14] == 0);

    control(ANCS_OP_CHECK, 0, 0);
    for (int i = 0; i < 20; i++) {
        answer(ATTC_READ_RSP, 0x05, 0, 0);
        CHECK(run_timer());
        if (i < 19) { CHECK(timer_ms == ANCS_SUB_RETRY_MS); run_timer(); }
    }
    CHECK(!timer_pending && status()[13] == ANCS_SUB_FAILED && status()[14] == 0x05);
}

static void test_resubscribe(void) {
    static const uint8_t on[2] = { 1, 0 };
    reset_all();
    link_up();
    control(ANCS_OP_RESUBSCRIBE, 0, 0);
    CHECK(att_n == 1 && att[0].write && att[0].handle == 0x11 && att[0].value == 0);
    answer(ATTC_WRITE_RSP, 0, 0, 0);
    run_timer(); run_timer();
    CHECK(att_n == 2 && att[1].write && att[1].handle == 0x11 && att[1].value == 1);
    answer(ATTC_WRITE_RSP, 0x76, 0, 0);
    run_timer(); run_timer();
    CHECK(att_n == 3 && att[2].write && att[2].handle == 0x11 && att[2].value == 1);
    ancs_cleanup_session();
    timer_pending = 1;
    answer(ATTC_WRITE_RSP, 0, 0, 0);
    run_timer(); run_timer();
    CHECK(att_n == 4 && att[3].write && att[3].handle == 0x14 && att[3].value == 1);
    answer(ATTC_WRITE_RSP, 0, 0, 0);
    run_timer(); run_timer();
    CHECK(att_n == 5 && !att[4].write && att[4].handle == 0x11);
    answer(ATTC_READ_RSP, 0, on, 2);
    run_timer();
    const uint8_t *p = status();
    CHECK(p[13] == ANCS_SUB_ACTIVE && p[14] == 0x76 && p[21] == 1);
    CHECK(stock_value_calls == 1);

    control(ANCS_OP_RESUBSCRIBE, 0, 0);
    answer(ATTC_WRITE_RSP, 0x01, 0, 0);
    run_timer(); run_timer();
    CHECK(att[att_n - 1].handle == 0x11 && att[att_n - 1].value == 1);
    fake_cb[ANCC_CB_CONN_ID] = 2;
    run_timer();
    CHECK(!timer_pending && status()[13] == ANCS_SUB_NO_LINK);
}

static void test_subscription_no_reply(void) {
    reset_all();
    link_up();
    control(ANCS_OP_RESUBSCRIBE, 0, 0);
    int ticks = 0;
    while (att_n == 1 && ticks < 1000) { CHECK(run_timer()); ticks++; }
    CHECK(ticks == 321 && att[1].value == 1 && att[1].handle == 0x11);
    CHECK(status()[14] == 0xff);
    now_ms += ANCS_SUB_STALE_MS;
    control(ANCS_OP_CHECK, 0, 0);
    CHECK(att_n == 3 && !att[2].write);
}

static void test_quiet_minutes(void) {
    uint8_t added[8] = { 0, 0, 4, 1, 1, 0, 0, 0 };
    reset_all();
    link_up();
    control(ANCS_OP_ENABLE, 0, 0);
    CHECK(rd16(status() + 22) == 0);
    now_ms += 6u * 60u * 60000u + 59999u;
    CHECK(rd16(status() + 22) == 360);
    att_event(ATTC_HANDLE_NTF, 1, 0x10, 0, added, 8);
    CHECK(rd16(status() + 22) == 0);
    now_ms += 120000u;
    CHECK(rd16(status() + 22) == 2);
    control(ANCS_OP_CHECK, 0, 0);
    CHECK(rd16(status() + 22) == 2);
    now_ms += ANCS_SUB_STALE_MS;
    control(ANCS_OP_RESUBSCRIBE, 0, 0);
    CHECK(rd16(status() + 22) == 0);
}

int main(void) {
    test_quiet_minutes();
    test_blocked_counts();
    test_subscription_check();
    test_resubscribe();
    test_subscription_no_reply();
    test_left_lens_and_disabled();
    test_enable_status_and_source();
    test_attr_chunking();
    test_app_attr();
    test_ring_full_and_pacing();
    test_lease_expiry_and_epoch();
    test_send_failure();
    test_action();
    test_cleanup();
    if (failures) { fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    printf("ancs_relay host test: all checks passed\n");
    return 0;
}
