#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cfw.h"
static customCfwContext context, *active;
static int stock_calls, pushes, flushes, writes, applies, available = 1, fail_key;
static int32_t prefs[0x30];
static uint8_t packet[80];
customCfwContext *cfw_ctx_peek(void) { return active; }
static int rebonding, stock_wakes;
static void test_handle(void *handler, const void *arg) {
    assert(handler == &context); stock_calls++;
    if (rebonding) return; /* reproduces the stock early return that defeated v12 */
    const TIONativeMessage *message = arg;
    if (message && message->reserved == 2) stock_wakes++;
}
static void deliver(uint32_t direction) {
    TIONativeMessage message = {0}; message.id = 0x1d; message.reserved = direction;
    cfw_head_hook(&context, &message);
}
static uint32_t test_now = 0x12345678u;
static uint32_t test_tick(void) { return test_now; }
static void *test_monitor(void) { return available ? &context : NULL; }
static int test_read(uint32_t key, int32_t *value) { *value = prefs[key]; return 0; }
static int test_write(uint32_t key, int32_t value) {
    assert(key == 0x2d || key == 0x2e); writes++;
    if ((int)key == fail_key) return -1;
    prefs[key] = value; return 0;
}
static void test_apply(void *monitor) { assert(monitor == &context); applies++; }
static int screen_on, focus, screen_wakes, acquired;
static int test_screen_on(void) { return screen_on; }
static int test_focus(void) { return focus; }
static void test_headup_screen_on(void *monitor) { assert(monitor == &context); screen_wakes++; }
void cfw_sensor_acquire(customCfwContext *ctx, uint8_t user) { assert(ctx == &context); ctx->sensor_users |= user; acquired++; }
int cfw_uplink_push(customCfwContext *ctx, const uint8_t *data, uint8_t len) {
    assert(ctx == &context && len <= sizeof(packet)); memcpy(packet, data, len); pushes++; return 1;
}
void cfw_uplink_flush(customCfwContext *ctx) { assert(ctx == &context); flushes++; }
#define fw_handle_head test_handle
#define fw_tick test_tick
#define fw_sysstate_monitor test_monitor
#define fw_pref_read test_read
#define fw_pref_write test_write
#define fw_apply_wakeup test_apply
#define fw_display_is_screen_on test_screen_on
#define fw_focus_mode test_focus
#define fw_headup_screen_on test_headup_screen_on
static int debug_ups, debug_downs, deliver_probe = 1;
static void deliver(uint32_t direction);
static void test_debug_up(void) { debug_ups++; if (deliver_probe) deliver(2); }
static void test_debug_down(void) { debug_downs++; if (deliver_probe) deliver(1); }
#define fw_neck_debug_head_up test_debug_up
#define fw_neck_debug_head_down test_debug_down
static uint8_t ram[16] = {0, 1, 1, 1};
static uint8_t bound = 1;
static uint8_t test_ram8(uint32_t a) {
    if (a >= NECK_MANAGER_FLAGS && a < NECK_MANAGER_FLAGS + 4) return ram[a - NECK_MANAGER_FLAGS];
    if (a == NECK_THRESHOLD_PENDING) return 0;
    if (a == NECK_BOUND) return bound;
    if (a == SM_STATE) return 0;
    assert(0); return 0;
}
static uint32_t test_ram32(uint32_t a) {
    if (a == NECK_HEAD_UP_HANDLER) return 0x106dc1ddu;
    if (a == NECK_HEAD_DOWN_HANDLER) return 0;
    if (a == NECK_THRESHOLD) return 0x41a00000u;
    assert(0); return 0;
}
#define cfw_ram8 test_ram8
#define cfw_ram32 test_ram32
#include "input.c"
#include "head.c"
static void test_mallinfo(cfw_mallinfo *info) { memset(info, 0, sizeof(*info)); }
#define fw_mallinfo test_mallinfo
uint8_t *cfw_rn_entry(void) { return NULL; }
uint8_t cfw_font_line_height(void) { return 16; }
void cfw_zero(void *p, uint32_t n) { memset(p, 0, n); }
#include "ident.c"
int main(void) {
    deliver(2); assert(stock_calls == 1 && pushes == 0);
    active = &context;
    deliver(2); assert(stock_calls == 2 && pushes == 0);
    rebonding = 1; int wakes = stock_wakes;
    context.queried = 1; /* page remains closed: looking up must still open it */
    deliver(2);
    assert(pushes == 1 && flushes == 1);
    const uint8_t up[] = {7, 12, 2, 0x78, 0x56, 0x34, 0x12};
    assert(!memcmp(packet, up, sizeof(up)));
    deliver(1); assert(pushes == 2 && packet[1] == 15 && flushes == 2);
    deliver(0); deliver(3);
    assert(stock_calls == 6 && pushes == 2 && flushes == 2);
    context.uplink_tail = UPLINK_QUEUE - 2; /* protect reply reserve */
    deliver(2); assert(stock_calls == 7 && pushes == 2 && flushes == 3);
    assert(stock_wakes == wakes && context.head_events == 3 && context.head_direction == 2);
    TIONativeMessage wrong = {0}; wrong.id = 0x1c; wrong.reserved = 2;
    cfw_head_hook(&context, &wrong); cfw_head_hook(&context, NULL);
    assert(stock_calls == 9 && pushes == 2 && context.head_events == 3);
    prefs[0x2f] = 73; /* crown must survive head configuration */
    cfw_head_angle(&context, 45); assert(context.head_config_status == 1 && prefs[0x2d] == 1 && prefs[0x2e] == 45 && writes == 2 && applies == 1);
    assert(context.head_armed && (context.sensor_users & SENSOR_HEAD) && acquired == 1);
    cfw_head_angle(&context, 45); assert(writes == 2 && applies == 2);
    cfw_head_angle(&context, 255); assert(prefs[0x2e] == 90 && writes == 3 && applies == 3);
    cfw_head_angle(&context, 0); assert(prefs[0x2e] == 0 && writes == 4 && applies == 4);
    fail_key = 0x2e; cfw_head_angle(&context, 40); assert(context.head_config_status == 3 && prefs[0x2e] == 0 && applies == 4);
    fail_key = 0x2d; prefs[0x2d] = 0; cfw_head_angle(&context, 0); assert(context.head_config_status == 4 && applies == 4);
    available = 0; int count = writes; cfw_head_angle(&context, 50); assert(context.head_config_status == 2 && writes == count && applies == 4);
    assert(prefs[0x2f] == 73);
    context.head_pitch = -123; context.head_cfw_events = 0x0102; context.sensor_rc = -7;
    uint8_t diag[80]; memset(diag, 0xa5, sizeof(diag));
    assert(cfw_diag_fill(diag, DIAG_SRC_UI, &context) == 77);
    assert(diag[0] == RPL_DIAG && diag[51] == 3 && diag[52] == 0 && diag[53] == 0 && diag[54] == 0);
    assert(diag[55] == 2 && diag[56] == 50 && diag[57] == 2);
    assert(diag[58] == 0x85 && diag[59] == 0xff && diag[60] == 0x02 && diag[61] == 0x01);
    assert(diag[62] == context.sensor_users && diag[63] == 0xf9);
    assert(diag[64] == 0 && diag[65] == 0 && diag[66] == 1 && diag[67] == 1 && diag[68] == 1);
    assert(diag[69] == 1 && diag[70] == 0 && diag[71] == 1 && diag[72] == 0);
    assert(diag[73] == 0x00 && diag[74] == 0x00 && diag[75] == 0xa0 && diag[76] == 0x41 && diag[77] == 0xa5);
    assert(cfw_diag_fill(diag, DIAG_SRC_RX, NULL) == 77);
    for (int i = 51; i < 77; i++) assert(diag[i] == 0);

    context.uplink_tail = context.uplink_head = 0;
    context.head_state = HEAD_DOWN; available = 1;
    int before = pushes;
    context.head_pending = HEAD_DOWN; cfw_head_tick(&context);
    assert(pushes == before && !context.head_pending);
    context.head_pending = HEAD_UP; screen_on = 0; cfw_head_tick(&context);
    assert(pushes == before + 1 && packet[1] == GEST_HEAD_UP && packet[2] == HEAD_SRC_CFW && screen_wakes == 1);
    deliver(2); assert(pushes == before + 1);
    deliver(1); assert(pushes == before + 2 && packet[2] == HEAD_SRC_STOCK && context.head_state == HEAD_DOWN);
    screen_on = 1; context.head_pending = HEAD_UP; cfw_head_tick(&context);
    assert(pushes == before + 3 && screen_wakes == 1);
    screen_on = 0; focus = 1; context.head_pending = HEAD_DOWN; cfw_head_tick(&context);
    context.head_pending = HEAD_UP; cfw_head_tick(&context);
    assert(pushes == before + 5 && screen_wakes == 1);
    focus = 0; context.uplink_tail = UPLINK_QUEUE - 2;
    context.head_pending = HEAD_DOWN; cfw_head_tick(&context);
    assert(pushes == before + 5 && context.head_state == HEAD_UP);
    context.uplink_tail = context.uplink_head = 0;
    int stock_before = stock_calls, pushes_before = pushes, events_before = (int)context.head_events;
    cfw_head_probe(&context);
    assert(debug_ups == 1 && debug_downs == 1 && context.probe_seen == 2 && context.probe_active);
    assert(stock_calls == stock_before && pushes == pushes_before && (int)context.head_events == events_before);
    cfw_head_tick(&context);
    assert(!context.probe_active && pushes == pushes_before + 1 && packet[0] == RPL_DIAG && packet[64] == 2);
    deliver_probe = 0;
    cfw_head_probe(&context);
    cfw_head_tick(&context);
    assert(context.probe_active && pushes == pushes_before + 1);
    test_now += HEAD_PROBE_MS;
    cfw_head_tick(&context);
    assert(!context.probe_active && pushes == pushes_before + 2 && packet[64] == 0);
    deliver(2); assert(stock_calls == stock_before + 1);
    bound = 0; int ups = debug_ups;
    cfw_head_probe(&context);
    assert(!context.probe_active && context.probe_seen == 0xff && debug_ups == ups);
    puts("head: stock forwarding, query gating, closed-page uplink, reply reserve, angle bounds, preference failures, de-duplication and head-up wake passed");
}
