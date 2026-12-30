#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cfw_context.h"

static customCfwContext ctx;
static customCfwContext *peekCustomCfwContext(void) { return &ctx; }
static uint32_t now, posts, stock, events, opens, closes;
static uint8_t power, i2s, codec_on, slots[8];
static int timer_error, command_error, restart_fixes;
static uint32_t restarts, side = 2;

#undef FW_MS_TICK
#define FW_MS_TICK now
#define WAKE_INPUT_HOST_TEST
#define CODEC_POWER_ON (&power)
#define CODEC_I2S_INIT (&i2s)
#define CODEC_ON_FLAG (&codec_on)
#define AUDIO_APP_SLOTS slots
#define WAKE_SIDE() side
#define WAKE_DMIC_OPEN() (opens++, command_error)
#define WAKE_DMIC_CLOSE() (closes++, command_error)
#define WAKE_I2S_START() (i2s = 1)
#define WAKE_CODEC_RESTART(quick) (assert(i2s && !(quick)), restarts++, command_error = restart_fixes ? 0 : command_error)
#define WAKE_AUDIO_DISPATCH stock_dispatch
#define WAKE_EVEN_AI(op,src) (assert((op) == 1 && !(src)), events++)
#define FW_TIMER_NEW(cb,type,arg,attr) 7u
#define FW_TIMER_START(timer,ms) (assert((timer) == 7 && (ms) == 5000), timer_error)
#define FW_CODEC_CTRL(param) (assert((param) == 0xf7), posts++)

static void stock_dispatch(const uint32_t *msg);

#include "../wake_input.c"

static void stock_dispatch(const uint32_t *msg) {
    stock++;
    if (msg[0] == 0) i2s = codec_on = msg[2] && wake_recording_delay();
}

static void dispatch(unsigned param) {
    uint32_t msg[] = {0, 1, param};
    wake_audio_dispatch(msg);
}

static void drain(void) {
    assert(posts);
    while (posts) { posts--; dispatch(0xf7); }
}

int main(void) {
    now = UINT32_MAX - 60000;
    power = 1;
    wake_input_control(&ctx, 0);
    assert(!posts && !ctx.wake_input_timer);
    wake_voice_event(1, 0);
    wake_input_control(&ctx, 1);
    drain();
    assert(closes == 1 && ctx.wake_input_closed && stock == 0);
    wake_voice_event(1, 0);
    assert(events == 1);
    now += 30000;
    wake_input_control(&ctx, 1);
    assert(!posts);
    dispatch(1);
    assert(stock == 1 && i2s && !ctx.wake_input_closed);
    wake_input_tick(&ctx);
    drain();
    assert(closes == 1);
    dispatch(0);
    assert(stock == 2 && closes == 2 && ctx.wake_input_closed);
    now += 89999;
    wake_input_tick(&ctx);
    assert(!posts);
    now++;
    wake_input_tick(&ctx);
    command_error = -1;
    drain();
    assert(opens == 2 && ctx.wake_input_closed);
    command_error = 0;
    wake_input_tick(&ctx);
    drain();
    assert(opens == 3 && !ctx.wake_input_closed);
    wake_voice_event(1, 0);
    assert(events == 2);
    wake_input_control(&ctx, 1);
    wake_input_control(&ctx, 0);
    drain();
    assert(closes == 2);
    wake_input_control(&ctx, 1);
    power = 0;
    drain();
    power = 1;
    uint8_t *busy[] = {&ctx.mic_hw_armed, &ctx.mic_settle_stage, &slots[0], &slots[7], &i2s, &codec_on};
    for (unsigned i = 0; i < sizeof busy / sizeof *busy; i++) {
        *busy[i] = 1;
        wake_input_tick(&ctx);
        drain();
        *busy[i] = 0;
        assert(closes == 2);
    }
    command_error = -1;
    wake_input_tick(&ctx);
    drain();
    assert(!ctx.wake_input_closed && closes == 3);
    command_error = 0;
    wake_input_tick(&ctx);
    drain();
    assert(ctx.wake_input_closed && closes == 4);
    wake_input_control(&ctx, 0);
    drain();
    assert(opens == 4 && !ctx.wake_input_closed);
    timer_error = 1;
    wake_input_control(&ctx, 1);
    assert(!ctx.wake_input_deadline && !posts);
    uint32_t pcm[] = {2, 1, 0xf7};
    wake_audio_dispatch(pcm);
    assert(stock == 3);
    timer_error = 0;
    wake_input_control(&ctx, 1);
    drain();
    command_error = -1;
    dispatch(1);
    assert(opens == 7 && restarts == 1 && ctx.wake_input_closed && !i2s && ctx.mic_open_flags == 28);
    slots[5] = slots[3] = 1;
    assert(mic_state_bits(&ctx) == (28 | 64 | 128));
    slots[3] = 0;
    restart_fixes = 1;
    dispatch(1);
    assert(opens == 10 && restarts == 2 && !ctx.wake_input_closed && i2s && ctx.mic_open_flags == 20);
    assert(mic_state_bits(&ctx) == (20 | 32 | 64));
    slots[5] = 0;
    dispatch(0);
    assert(ctx.wake_input_closed);
    wake_input_control(&ctx, 0);
    drain();
    assert(opens == 11 && !ctx.wake_input_closed);
    dispatch(1);
    assert(opens == 12 && restarts == 2 && i2s && ctx.mic_open_flags == 0);
    dispatch(0);
    side = 1;
    wake_input_control(&ctx, 1);
    drain();
    assert(ctx.wake_input_closed);
    uint32_t right_closes = closes;
    now += 90000;
    wake_input_tick(&ctx);
    drain();
    assert(opens == 12 && !ctx.wake_input_closed);
    wake_input_tick(&ctx);
    assert(!posts);
    wake_input_control(&ctx, 1);
    drain();
    assert(closes == right_closes + 1 && ctx.wake_input_closed);
    wake_input_control(&ctx, 0);
    drain();
    assert(opens == 12 && !ctx.wake_input_closed);
    puts("PASS: idle input lease, audio priority, retries, expiry and wake events");
}
