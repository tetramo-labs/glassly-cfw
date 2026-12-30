#include "cfw_context.h"

#ifndef WAKE_INPUT_HOST_TEST
#define WAKE_AUDIO_DISPATCH ((void (*)(const uint32_t *))0x00559511U)
#define WAKE_SIDE ((uint32_t (*)(void))0x00465d4dU)
#define WAKE_DMIC_OPEN ((int (*)(void))0x0059c159U)
#define WAKE_DMIC_CLOSE ((int (*)(void))0x0059c235U)
#define WAKE_EVEN_AI ((void (*)(uint32_t, uint32_t))0x004a6363U)
#define WAKE_I2S_START ((void (*)(void))0x00598fe5U)
#define WAKE_CODEC_RESTART ((void (*)(uint32_t))0x0059919fU)
#endif

#define WAKE_RECORDING_SIDE 2u
#define WAKE_RECHECK 0xf7u
#define WAKE_CHECK_MS 5000u
#define MIC_OPEN_RETRIED 4u
#define MIC_OPEN_FAILED 8u
#define MIC_CODEC_RESTARTED 16u
#define MIC_I2S_RUNNING 32u
#define MIC_APP_HELD 64u
#define MIC_OTHER_HELD 128u
#define MIC_APP_SLOT 5u
#define WAKE_COLD __attribute__((noinline, minsize))

static int wake_input_requested(customCfwContext *ctx) {
    return ctx && cfw_display_lease_live(ctx->wake_input_deadline, FW_MS_TICK);
}

WAKE_COLD void wake_voice_event(uint32_t op, uint32_t source) {
    if (!wake_input_requested(peekCustomCfwContext())) WAKE_EVEN_AI(op, source);
}

static int wake_restore_mic(void) {
    if (WAKE_SIDE() != WAKE_RECORDING_SIDE) return 1;
    return WAKE_DMIC_OPEN() == 0;
}

WAKE_COLD static void wake_input_sync(customCfwContext *ctx) {
    if (!*CODEC_POWER_ON) {
        ctx->wake_input_closed = 0;
        return;
    }
    if (*CODEC_I2S_INIT || *CODEC_ON_FLAG) return;
    if (!wake_input_requested(ctx)) {
        if (ctx->wake_input_closed && wake_restore_mic()) ctx->wake_input_closed = 0;
        return;
    }
    if (ctx->wake_input_closed || ctx->mic_hw_armed || ctx->mic_settle_stage) return;
    for (unsigned i = 0; i < 8; i++) if (AUDIO_APP_SLOTS[i]) return;
    if (WAKE_DMIC_CLOSE() == 0) ctx->wake_input_closed = 1;
}

// external(Even G2 firmware): both recording starts ignore a failed DMIC open.
WAKE_COLD unsigned wake_recording_open(void) {
    customCfwContext *ctx = peekCustomCfwContext();
    unsigned flags = 0;
    if (WAKE_DMIC_OPEN() != 0) {
        flags = MIC_OPEN_RETRIED;
        if (WAKE_DMIC_OPEN() != 0) {
            flags |= MIC_CODEC_RESTARTED;
            WAKE_I2S_START();
            WAKE_CODEC_RESTART(0);
            if (WAKE_DMIC_OPEN() != 0) flags |= MIC_OPEN_FAILED;
        }
    }
    if (ctx) {
        ctx->mic_open_flags = (uint8_t)flags;
        if (!(flags & MIC_OPEN_FAILED)) ctx->wake_input_closed = 0;
    }
    return !(flags & MIC_OPEN_FAILED);
}

WAKE_COLD static unsigned mic_state_bits(const customCfwContext *ctx) {
    unsigned state = ctx->mic_open_flags;
    if (*CODEC_I2S_INIT) state |= MIC_I2S_RUNNING;
    for (unsigned i = 1; i < 8; i++)
        if (AUDIO_APP_SLOTS[i]) state |= i == MIC_APP_SLOT ? MIC_APP_HELD : MIC_OTHER_HELD;
    return state;
}

WAKE_COLD unsigned wake_recording_delay(void) {
    return wake_recording_open() ? 50u : 0u;
}

__attribute__((minsize)) void wake_audio_dispatch(const uint32_t *msg) {
    if (msg[0] != 0 || msg[1] != 1) {
        WAKE_AUDIO_DISPATCH(msg);
        return;
    }
    customCfwContext *ctx = peekCustomCfwContext();
    if (msg[2] != WAKE_RECHECK) {
        WAKE_AUDIO_DISPATCH(msg);
        if (msg[2]) return;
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
