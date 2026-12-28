#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cfw.h"

static customCfwContext ctx;
static int ups, downs, room;

static uint32_t t_tick(void) { return 1234; }
static void *t_monitor(void) { return NULL; }
#define fw_tick t_tick
#define fw_input_monitor t_monitor

customCfwContext *cfw_ctx_peek(void) { return &ctx; }
int cfw_uplink_push(customCfwContext *c, const uint8_t *b, uint8_t n) {
    (void)c;
    assert(n == 7 && b[0] == RPL_GESTURE && b[2] == 0);
    if (!room) return 0;
    room--;
    if (b[1] == GEST_SWIPE_UP) ups++;
    else if (b[1] == GEST_SWIPE_DOWN) downs++;
    else assert(0);
    return 1;
}

#include "input.c"

static void start(uint8_t arg) {
    memset(&ctx, 0, sizeof ctx);
    ctx.page_open = 1;
    if (arg) cfw_input_crown_step(&ctx, arg);
    ups = downs = 0;
    room = 1000;
}
static void turn(int32_t delta) { cfw_wheel_cb(delta, NULL); }

int main(void) {
    puts("without a setting one 600-unit click is one step");
    start(0);
    turn(300); assert(ups == 0);
    turn(300); assert(ups == 1 && downs == 0);
    turn(-600); assert(downs == 1);

    puts("30 gives two steps per click and half a click counts");
    start(30);
    turn(300); assert(ups == 1);
    turn(600); assert(ups == 3);
    turn(-300); assert(downs == 1);

    puts("20 gives three steps per click");
    start(20);
    turn(-600); assert(downs == 3 && ups == 0);

    puts("90 needs a click and a half");
    start(90);
    turn(600); assert(ups == 0);
    turn(300); assert(ups == 1);

    puts("tiny arguments stop at 100 units and 0 restores 600");
    start(1);
    turn(99); assert(ups == 0);
    turn(1); assert(ups == 1);
    cfw_input_crown_step(&ctx, 0);
    turn(599); assert(ups == 1);
    turn(1); assert(ups == 2);

    puts("a new setting drops the part of a click already turned");
    start(0);
    turn(590);
    cfw_input_crown_step(&ctx, 20);
    turn(10); assert(ups == 0);

    puts("steps wait for room in the uplink");
    start(0);
    room = 1;
    turn(1200); assert(ups == 1 && ctx.crown_accum == 600);
    room = 10;
    turn(1); assert(ups == 2);

    puts("a hard spin sends at most 8 steps and keeps two");
    start(0);
    turn(600 * 20); assert(ups == 8 && ctx.crown_accum == 1200);
    turn(600 * 51); assert(ups == 8);

    puts("a closed page sends nothing");
    start(0);
    ctx.page_open = 0;
    turn(6000); assert(ups == 0);
    puts("crown: steps, limits and uplink room passed");
    return 0;
}
