#include "include.h"
#include "driver_touch_key.h"

// Bench wiring assumption. Confirm electrode order and thresholds on the board.
static const tkey_ch_t electrode = {
    .cdpr = CDPR, .type = 1, .itrim = 0x14, .tkpthd = 28, .tkrthd = 15
};
static tkey_cfg_t config = {
    .key = {&electrode, &electrode},
    .fil_low = FIL_LOW, .fil_high = FIL_HIGH, .fil_except = FIL_EXCEPT,
    .fil_val = FIL_VAL, .to_except = TO_EXCEPT,
    .tkpthd = TKPTHRESH, .tkrthd = TKRTHRESH, .pto_except = PTO_EXCEPT,
    .tksthd = SMALLTHD, .tklthd = LARGETHD, .tkvthd = 20,
    .tkarthd = 20, .tkaethd = SMALLTHD, .tkvfil = 7, .tkbadd = SMALLTHD,
    .press_vari_thd = 20, .rels_vari_thd = 20, .to_bcnt_thd = 10
};
static volatile u8 pads;
static bool initialized, attempted;

AT(.com_text.touch_key.isr)
void touch_key_range_isr(u32 channel, u16 count)
{
    if (channel >= 2) return;
    int delta = (int)count - (int)GET_REG_TKBCNT_TKBCNT();
    if (delta >= electrode.tkpthd) pads |= BIT(channel);
    else if (delta <= electrode.tkrthd) pads &= ~BIT(channel);
}

void bsp_touch_key_init(void)
{
    pads = 0;
    initialized = attempted = false;
}

// Run the SDK's blocking calibration in foreground only after FE02 setup.
// Advertising, discovery and maintenance connections need no electrodes.
void ring_touch_start(void)
{
    if (attempted) return;
    attempted = true;
    touch_key_sw_reset();
    initialized = touch_key_init(TOUCH_KEY, &config, 1, CLK_TOUCH_KEY_RC2M, 0) == 0;
}

// Keep pad contacts out of the SDK's power-button handler.
AT(.com_periph.touch.get_key_id)
u8 bsp_get_touch_key_id(void) { return KEY_ID_NO; }

u8 ring_pads(void) { return initialized ? pads : 0; }
