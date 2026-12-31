#include "cfw_context.h"

#ifndef POWER_HOST_TEST
#define POWER_BATTERY_CHECK ((void (*)(void))0x004e00edU)
#define POWER_SLEEP ((uint32_t (*)(uint32_t))0x004718afU)
#define POWER_TICKS ((uint32_t (*)(void))0x0049d149U)
#define POWER_DEEP (*(volatile uint32_t *)0xe000ed10U & 4u)
#define POWER_UI_TICK ((void (*)(uint32_t))0x00479f75U)
#define POWER_UI_COUNT (*(volatile uint32_t *)0x40008204U)
#define POWER_UI_COMPARE (*(volatile uint32_t *)0x40008208U)
#define POWER_HEAD_UP (*(volatile uint32_t *)0x200779d4U)
#define POWER_HEAD_RESTORE ((void (*)(void))0x00470581U)
#endif

#define POWER_UI_MS 6000u
#define POWER_UI_IDLE (10u * POWER_UI_MS)
#define POWER_RETRY_TICKS 60000u
#define POWER_INPUT_MS 5000u

void power_ui_tick(void) {
    uint32_t period = POWER_UI_COMPARE;
    if (period == POWER_UI_MS || period == POWER_UI_IDLE) {
        customCfwContext *ctx = peekCustomCfwContext();
        int idle = ctx && ctx->power.blank && ctx->direct_active && ctx->diag_hide &&
            !ctx->direct_pending && !ctx->lens.sleep_disabled && (ctx->lens.idle || ctx->lens.dark);
        uint32_t next = idle ? POWER_UI_IDLE : POWER_UI_MS;
        if (next != period) {
#ifndef POWER_HOST_TEST
            uint32_t mask;
            __asm volatile("mrs %0, primask\ncpsid i" : "=r"(mask) :: "memory");
#endif
            if (POWER_UI_COUNT < POWER_UI_MS / 2u) POWER_UI_COMPARE = next;
#ifndef POWER_HOST_TEST
            __asm volatile("msr primask, %0" :: "r"(mask) : "memory");
#endif
        }
    }
    POWER_UI_TICK(period == POWER_UI_IDLE ? 10u : 1u);
}

uint32_t power_sleep(uint32_t expected) {
    uint32_t start = POWER_TICKS();
    uint32_t result = POWER_SLEEP(expected);
    uint32_t elapsed = POWER_TICKS() - start;
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx) {
        if (POWER_DEEP) {
            ctx->power.deep += elapsed;
            ctx->power.deep_entries++;
        } else {
            ctx->power.normal += elapsed;
            ctx->power.normal_entries++;
        }
    }
    return result;
}

BLE_COLD static void power_input(void) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (!ctx || !ctx->ble_saver) return;
    cfw_power *p = &ctx->power;
    p->input_tick = FW_MS_TICK;
    p->input = 1;
    p->slow = 0;
    if (BLE_WANTED_MODE == BLE_MODE_SLOW && ble_phone_linked() && ble_session_live(ctx)) ble_request(BLE_MODE_FAST);
}

CFW_CAVE static void power_light_resume(customCfwContext *ctx) {
    cfw_power *p = &ctx->power;
    if (!p->als) return;
    p->als = 0;
    if (ALS_SETTINGS[2] && !ctx->als_hooked && ALS_FW_FUNC_OPEN(ALS_HUB_FUNC_ID) != 0) p->als = 1;
}

BLE_COLD static void power_idle(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    cfw_power *p = &ctx->power;
    int linked = ble_phone_linked();
    int lease = cfw_display_lease_live(p->deadline, FW_MS_TICK);
    int blank = linked && ctx->direct_active && ctx->diag_hide && !lp->sleep_disabled &&
        cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK) &&
        (lp->dark ? lease && (p->options & 2u) : lp->idle) &&
        !ctx->direct_pending && LENS_FW_PANEL_STATE() == 0;
    p->blank = blank;
    if (p->input && (uint32_t)(FW_MS_TICK - p->input_tick) >= POWER_INPUT_MS) p->input = 0;
    int slow = blank && ctx->ble_saver && !p->input && !ctx->mic_hw_armed && !ctx->mic_settle_stage &&
        !*CODEC_ON_FLAG && !*CODEC_I2S_INIT;
    if (!slow) {
        if ((p->slow || ble_holds_fast(ctx)) && linked && !ctx->ble_fast && BLE_WANTED_MODE == BLE_MODE_SLOW)
            ble_request(BLE_MODE_FAST);
        p->slow = 0;
    } else if (!p->slow || (uint32_t)(FW_MS_TICK - p->slow_tick) >= POWER_RETRY_TICKS) {
        const uint8_t *conn = BLE_CONN();
        int reverted = p->slow && BLE_WANTED_MODE == BLE_MODE_SLOW && BLE_APPLIED_MODE == BLE_MODE_SLOW &&
            conn && ble_read16(conn + BLE_CONN_INTERVAL) < 25u && !ble_read16(conn + BLE_CONN_LATENCY);
        if (BLE_WANTED_MODE == BLE_MODE_FAST || reverted) {
            p->slow_tick = FW_MS_TICK;
            p->slow = 1;
            ble_request(BLE_MODE_SLOW);
        }
    }
    if (FW_SIDE() != 1u) return;
    if (blank && !ctx->als_hooked && ALS_SETTINGS[2]) {
        if (ALS_OPENED && ALS_FW_FUNC_CLOSE(ALS_HUB_FUNC_ID) == 0) p->als = 1;
    } else {
        power_light_resume(ctx);
    }
    if (blank && lease && (p->options & 1u)) {
        if (POWER_HEAD_UP && ALS_FW_FUNC_CLOSE(1u) == 0) p->head = 1;
    } else if (p->head) {
        POWER_HEAD_RESTORE();
        p->head = 0;
    }
}

__attribute__((used)) static void power_sample(uint32_t type) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (!ctx) return;
    cfw_power *p = &ctx->power;
    int32_t mv = G2_CHARGER_CACHE[2], ma = G2_CHARGER_CACHE[3];
    if (mv >= 2000 && mv <= 5000 && ma >= -1000 && ma <= 1000) {
        p->microwatts += (uint32_t)(mv * ma);
        p->milliamps += (uint32_t)ma;
        p->high_current += ma >= 25;
        p->gauge_type = (uint8_t)type;
        p->samples++;
    }
}

#ifndef POWER_HOST_TEST
__attribute__((naked)) void power_npm(void) {
    __asm volatile(
        "push {r1, lr}\n"
        "movs r0, #1\n"
        "bl power_sample\n"
        "pop {r1, lr}\n"
        "ldrb.w r0, [sp, #12]\n"
        "bx lr\n"
    );
}

__attribute__((naked)) void power_bq(void) {
    __asm volatile(
        "str r6, [r1, #8]\n"
        "str r7, [r1, #12]\n"
        "push {r1, lr}\n"
        "movs r0, #2\n"
        "bl power_sample\n"
        "pop {r1, pc}\n"
    );
}
#endif

void power_check(void) {
    POWER_BATTERY_CHECK();
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx) power_idle(ctx);
}

BLE_COLD static unsigned power_append_status(unsigned char *buf, unsigned len, unsigned capacity) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (!ctx) return len;
    cfw_power *p = &ctx->power;
    uint32_t words[10];
#ifndef POWER_HOST_TEST
    uint32_t mask;
    __asm volatile("mrs %0, primask\ncpsid i" : "=r"(mask) :: "memory");
#endif
    words[0] = p->samples;
    words[1] = p->microwatts;
    words[2] = p->deep;
    words[3] = p->normal;
    words[4] = POWER_TICKS();
    words[6] = p->milliamps;
    words[7] = p->high_current;
    words[8] = p->deep_entries;
    words[9] = p->normal_entries;
#ifndef POWER_HOST_TEST
    __asm volatile("msr primask, %0" :: "r"(mask) : "memory");
#endif
    words[5] = p->blank | ((p->als && !ALS_OPENED) << 1) | ((p->head && !POWER_HEAD_UP) << 2) |
        ((p->slow && BLE_WANTED_MODE == BLE_MODE_SLOW) << 3) | (p->gauge_type << 4) |
        ((LENS_FW_PANEL_STATE() == 0) << 6) | ((POWER_UI_COMPARE == POWER_UI_IDLE) << 7);
    const uint8_t *conn = BLE_CONN();
    if (conn) words[5] |= (ble_read16(conn + BLE_CONN_INTERVAL) << 8) |
        (ble_read16(conn + BLE_CONN_LATENCY) << 24);
    return pb_append_bytes_field(buf, len, capacity, 138u, (const uint8_t *)words, sizeof(words));
}
