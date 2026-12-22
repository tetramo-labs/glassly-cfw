#include "include.h"
#include "driver_touch_key.h"
#include "bsp_pad.h"

// On 1.1.4, 838 and 595 cycles gave resting counts of 2586 and 2540.
// TK0 also drives the SDK long-press reset. Its shared hardware comparator
// had an 18-count threshold, smaller than the idle difference. Match the
// two resting counts and leave margin for drift on the hardware comparator.
// Software gestures still use independent, much smaller pad thresholds.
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
#ifndef TM21_LEGACY_WAKE
// The SDK calls bsp_touch_key_init again after sleep, before the next
// FE02 command is dispatched. Peripheral state can be lost on wake, but
// the original WK0 configuration belongs to the whole gesture session.
static bool owns_wk;
#endif
#ifndef TM21_LEGACY_STOP
// Match driver_touch_key.c touch_key_isr_init and touch_key_clk_init.
// IRQ 23 is shared with the frequency detector. Only mask touch sources.
enum {
    TOUCH_IRQ = 1u | (15u << 5) | (1u << 13),
    TOUCH_GATES = BIT_REG_TKCON1_TKAEN | BIT_REG_TKCON1_TKCEN | BIT_REG_TKCON1_TKVCEN,
    TOUCH_CLOCK = (3u << 12) | (1u << 19)
};
static u32 saved_clock;

// The Mac may cache the original GATT table without 010B. Expose only
// the relevant enables through the existing control/notification pair.
u8 ring_touch_status(void)
{
    u32 gates = TKCON1;
    return (initialized ? 1 : 0) | (owns_wk ? 2 : 0) | (restoring ? 4 : 0) |
           ((TKCON & 1) ? 8 : 0) | ((gates & BIT_REG_TKCON1_TKAEN) ? 16 : 0) |
           ((gates & BIT_REG_TKCON1_TKCEN) ? 32 : 0) |
           ((gates & BIT_REG_TKCON1_TKVCEN) ? 64 : 0) |
           ((RTCCON0 & (1u << 19)) ? 128 : 0);
}
#endif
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
#ifndef TM21_LEGACY_WAKE
    initialized = false;
#endif
    for (unsigned i = 0; i < 2; ++i) inputs[i] = (struct pad_filter){0};
    initialized = attempted = false;
}

// The SDK assigns the long-press reset to TK0 during touch_key_init.
// On the TM21 this reset fired even at rest (boot reason bit 19).
// Use only the WK0 field from gpio_reset_init's disable value. Do not
// overwrite the RTC watchdog, GPIO reset or pulse duration fields.
static void release_touch(void)
{
    // The SDK reset helper alone left samples arriving after stop on
    // 1.1.6. Gate the ISR before disabling the controller, then reset it.
    initialized = false;
#ifndef TM21_LEGACY_STOP
    INPCON &= ~TOUCH_IRQ;
#endif
    TKCON = 0;
#ifndef TM21_LEGACY_STOP
    // Acknowledge the timer and exception groups as in touch_key_isr.
    INPCPND = 1u << 16;
    INPCPND = 1u << 21;
    TKCON1 &= ~TOUCH_GATES;
#endif
    touch_key_sw_reset();
#ifndef TM21_LEGACY_STOP
    // The SDK reset helper unconditionally clears the shared RC2M enable.
    RTCCON0 = (RTCCON0 & ~TOUCH_CLOCK) | saved_clock;
#endif
    RTCCON1 = (RTCCON1 & ~WK_CONFIG) | saved_wk;
#ifndef TM21_LEGACY_WAKE
    owns_wk = false;
#endif
    stopped_at = tick_get();
    restoring = true;
}

AT(.com_text.touch_key.pending)
bool ring_touch_restoring(void) { return restoring; }

// Called even after disconnect. Never hold up radio or charger work while
// waiting for the old touch signal to clear. Only restore the WK0 field.
void ring_touch_process(void)
{
    if (!restoring || tick_get() - stopped_at < TOUCH_SETTLE_MS) return;
    RTCCON12 = (RTCCON12 & ~WK_RESET_MASK) | saved_reset;
    restoring = false;
}

void ring_touch_stop(void)
{
#ifdef TM21_LEGACY_WAKE
    if (!attempted) return;
    if (initialized) release_touch();
#else
    if (!attempted && !owns_wk) return;
    if (owns_wk) release_touch();
#endif
    bsp_touch_key_init();
}

// Run the SDK's blocking calibration in foreground only after FE02 setup.
// Advertising, discovery and maintenance connections need no electrodes.
void ring_touch_start(void)
{
    if (attempted || restoring) return;
    attempted = true;
#ifdef TM21_LEGACY_WAKE
    saved_wk = RTCCON1 & WK_CONFIG;
    u32 reset = RTCCON12;
    saved_reset = reset & WK_RESET_MASK;
#else
    u32 reset = RTCCON12;
    if (!owns_wk) {
        saved_wk = RTCCON1 & WK_CONFIG;
        saved_reset = reset & WK_RESET_MASK;
#ifndef TM21_LEGACY_STOP
        saved_clock = RTCCON0 & TOUCH_CLOCK;
#endif
        owns_wk = true;
    }
#endif
    RTCCON12 = (reset & ~WK_RESET_MASK) | WK_RESET_OFF;
    touch_key_sw_reset();
    initialized = touch_key_init(TOUCH_KEY, &config, 1, CLK_TOUCH_KEY_RC2M, 0) == 0;
    if (!initialized) release_touch();
}

// Keep pad contacts out of the SDK's power-button handler.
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

// A diagnostic read drains only the interval peak. Do not reset the detector.
AT(.com_text.touch_key.snapshot)
void ring_pad_snapshot(u8 channel, u8 *out)
{
    if (channel >= 2) return;
    volatile struct pad_filter *p = &inputs[channel];
    GLOBAL_INT_DISABLE();
    u16 samples = p->samples;
    u16 raw = p->raw;
    u16 base = (p->base_q8 + 128) >> 8;
    u8 threshold = p->threshold;
    u8 peak = p->peak;
    p->peak = 0;
    u8 flags = attempted | (initialized << 1) | ((threshold != 0) << 2) |
               (p->down << 3) | (p->clipped << 4);
    GLOBAL_INT_RESTORE();
    out[0] = flags;
    out[1] = samples >> 8;
    out[2] = samples;
    out[3] = raw >> 8;
    out[4] = raw;
    out[5] = base >> 8;
    out[6] = base;
    out[7] = threshold;
    out[8] = peak;
}
