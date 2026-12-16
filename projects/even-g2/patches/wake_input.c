#include "cfw_context.h"

#ifndef WAKE_INPUT_HOST_TEST
#define WAKE_AUDIO_DISPATCH ((void (*)(const uint32_t *))0x00559511U)
#define WAKE_DMIC_OPEN ((int (*)(void))0x0059c159U)
#define WAKE_DMIC_CLOSE ((int (*)(void))0x0059c235U)
#define WAKE_EVEN_AI ((void (*)(uint32_t, uint32_t))0x004a6363U)
#endif

#define WAKE_RECHECK 0xf7u
#define WAKE_CHECK_MS 5000u
#define WAKE_COLD __attribute__((noinline, minsize))

static int wake_input_requested(customCfwContext *ctx) {
    return ctx && cfw_display_lease_live(ctx->wake_input_deadline, FW_MS_TICK);
}

WAKE_COLD void wake_voice_event(uint32_t op, uint32_t source) {
    if (!wake_input_requested(peekCustomCfwContext())) WAKE_EVEN_AI(op, source);
}

WAKE_COLD static void wake_input_sync(customCfwContext *ctx) {
    if (!*CODEC_POWER_ON) {
        ctx->wake_input_closed = 0;
        return;
    }
    if (*CODEC_I2S_INIT || *CODEC_ON_FLAG) return;
    if (!wake_input_requested(ctx)) {
        if (ctx->wake_input_closed && WAKE_DMIC_OPEN() == 0) ctx->wake_input_closed = 0;
        return;
    }
    if (ctx->wake_input_closed || ctx->mic_hw_armed || ctx->mic_settle_stage) return;
    for (unsigned i = 0; i < 8; i++) if (AUDIO_APP_SLOTS[i]) return;
    if (WAKE_DMIC_CLOSE() == 0) ctx->wake_input_closed = 1;
}

__attribute__((minsize)) void wake_audio_dispatch(const uint32_t *msg) {
    if (msg[0] != 0 || msg[1] != 1) {
        WAKE_AUDIO_DISPATCH(msg);
        return;
    }
    customCfwContext *ctx = peekCustomCfwContext();
    if (msg[2] != WAKE_RECHECK) {
        WAKE_AUDIO_DISPATCH(msg);
        if (!ctx) return;
        if (msg[2]) {
            ctx->wake_input_closed = 0;
            return;
        }
    }
    if (ctx && (ctx->wake_input_deadline || ctx->wake_input_closed)) wake_input_sync(ctx);
}

__attribute__((used, minsize)) static void wake_input_tick(void *arg) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (!ctx || ctx != arg) return;
    if (!wake_input_requested(ctx)) ctx->wake_input_deadline = 0;
    if (!ctx->wake_input_deadline && !ctx->wake_input_closed) return;
    if (FW_TIMER_START(ctx->wake_input_timer, WAKE_CHECK_MS) != 0) ctx->wake_input_deadline = 0;
    if (!!ctx->wake_input_deadline != ctx->wake_input_closed) FW_CODEC_CTRL(WAKE_RECHECK);
}

WAKE_COLD static void wake_input_control(customCfwContext *ctx, int disable) {
    if (!disable && !ctx->wake_input_deadline && !ctx->wake_input_closed) return;
    if (!ctx->wake_input_timer && disable)
        ctx->wake_input_timer = FW_TIMER_NEW(CFW_FN_ADDR(wake_input_tick), 0, ctx, 0);
    if (!ctx->wake_input_timer) return;
    ctx->wake_input_deadline = disable ? FW_MS_TICK + CFW_DISPLAY_LEASE_MS : 0;
    wake_input_tick(ctx);
}
