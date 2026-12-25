#include "include.h"
#include "driver_touch_key.h"
#include "bsp_pad.h"

enum { HW_PRESS = 128, HW_RELEASE = 64 };
static const tkey_ch_t electrode[2] = {
    {.cdpr = 823 - 1, .type = 1, .itrim = 0x14, .tkpthd = HW_PRESS, .tkrthd = HW_RELEASE},
    {.cdpr = 595 - 1, .type = 1, .itrim = 0x14, .tkpthd = HW_PRESS, .tkrthd = HW_RELEASE}
};
static tkey_cfg_t config = {
    .key = {&electrode[0], &electrode[1]},
    .fil_low = FIL_LOW, .fil_high = FIL_HIGH, .fil_except = FIL_EXCEPT,
    .fil_val = FIL_VAL, .to_except = TO_EXCEPT,
    .tkpthd = HW_PRESS, .tkrthd = HW_RELEASE, .pto_except = PTO_EXCEPT,
    .tksthd = SMALLTHD, .tklthd = (HW_PRESS * 3), .tkvthd = 20,
    .tkarthd = 20, .tkaethd = SMALLTHD, .tkvfil = 7, .tkbadd = SMALLTHD,
    .press_vari_thd = 20, .rels_vari_thd = 20, .to_bcnt_thd = 10
};
static volatile struct pad_filter inputs[2];
static volatile bool initialized, restoring;
static bool attempted;
static bool owns_wk;
enum {
    TOUCH_IRQ = 1u | (15u << 5) | (1u << 13),
    TOUCH_GATES = BIT_REG_TKCON1_TKAEN | BIT_REG_TKCON1_TKCEN | BIT_REG_TKCON1_TKVCEN,
    TOUCH_CLOCK = (3u << 12) | (1u << 19)
};
static u32 saved_clock;

// external(macOS): the cached GATT table can predate characteristic 010B.
u8 ring_touch_status(void)
{
    u32 gates = TKCON1;
    return (initialized ? 1 : 0) | (owns_wk ? 2 : 0) | (restoring ? 4 : 0) |
           ((TKCON & 1) ? 8 : 0) | ((gates & BIT_REG_TKCON1_TKAEN) ? 16 : 0) |
           ((gates & BIT_REG_TKCON1_TKCEN) ? 32 : 0) |
           ((gates & BIT_REG_TKCON1_TKVCEN) ? 64 : 0) |
           ((RTCCON0 & (1u << 19)) ? 128 : 0);
}
static u32 stopped_at;
enum { TOUCH_SETTLE_MS = 250 };
static u32 saved_wk, saved_reset;
enum { WK_CONFIG = (1u << 4) | (1u << 8), WK_RESET_MASK = 15u, WK_RESET_OFF = 10u };

AT(.com_text.touch_key.isr)
void touch_key_range_isr(u32 channel, u16 count)
{
    if (!initialized || channel >= 2) return;
    pad_update(&inputs[channel], count);
}

void bsp_touch_key_init(void)
{
    initialized = false;
    for (unsigned i = 0; i < 2; ++i) inputs[i] = (struct pad_filter){0};
    initialized = attempted = false;
}

// external(Bluetrum SDK): touch_key_init puts the long-press reset on TK0, which fires at rest on the TM21.
static void release_touch(void)
{
    // external(Bluetrum SDK): the reset helper alone leaves samples arriving after a stop, so the ISR is gated first.
    initialized = false;
    INPCON &= ~TOUCH_IRQ;
    TKCON = 0;
    INPCPND = 1u << 16;
    INPCPND = 1u << 21;
    TKCON1 &= ~TOUCH_GATES;
    touch_key_sw_reset();
    RTCCON0 = (RTCCON0 & ~TOUCH_CLOCK) | saved_clock;
    RTCCON1 = (RTCCON1 & ~WK_CONFIG) | saved_wk;
    owns_wk = false;
    stopped_at = tick_get();
    restoring = true;
}

AT(.com_text.touch_key.pending)
bool ring_touch_restoring(void) { return restoring; }

void ring_touch_process(void)
{
    if (!restoring || tick_get() - stopped_at < TOUCH_SETTLE_MS) return;
    RTCCON12 = (RTCCON12 & ~WK_RESET_MASK) | saved_reset;
    restoring = false;
}

void ring_touch_stop(void)
{
    if (!attempted && !owns_wk) return;
    if (owns_wk) release_touch();
    bsp_touch_key_init();
}

void ring_touch_start(void)
{
    if (attempted || restoring) return;
    attempted = true;
    u32 reset = RTCCON12;
    if (!owns_wk) {
        saved_wk = RTCCON1 & WK_CONFIG;
        saved_reset = reset & WK_RESET_MASK;
        saved_clock = RTCCON0 & TOUCH_CLOCK;
        owns_wk = true;
    }
    RTCCON12 = (reset & ~WK_RESET_MASK) | WK_RESET_OFF;
    touch_key_sw_reset();
    initialized = touch_key_init(TOUCH_KEY, &config, 1, CLK_TOUCH_KEY_RC2M, 0) == 0;
    if (!initialized) release_touch();
}

AT(.com_periph.touch.get_key_id)
u8 bsp_get_touch_key_id(void) { return KEY_ID_NO; }

AT(.com_text.touch_key.pads)
u8 ring_pads(void)
{
    if (!initialized) return 0;
    GLOBAL_INT_DISABLE();
    u8 a = inputs[0].strength, b = inputs[1].strength;
    GLOBAL_INT_RESTORE();
    return pad_position(a, b);
}
