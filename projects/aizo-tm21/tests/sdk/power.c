#include "include.h"
#include "driver_charge.c"
#include "bsp_charge.c"
#include "bsp_saradc_vbat.c"

static enum charge_light light;
void ring_indicator(enum charge_light next) { light = next; }
static u32 cell, reference = 2400;
static const u32 channels = ADC_CHANNEL_TSEN | ADC_CHANNEL_VBAT | ADC_CHANNEL_VRTC;
void saradc_channel_init(saradc_channel_init_typedef *cfg) { assert(cfg->channel == channels); }
void saradc_kick_start(u32 mask) { assert(mask == channels); }
FLAG_STATE saradc_get_channel_flag(u32 mask) { assert(mask == channels); return SET; }
u32 saradc_get_data(u32 channel)
{
    if (channel == ADC_CHANNEL_VBAT) return cell;
    if (channel == ADC_CHANNEL_VRTC) return reference;
    assert(channel == ADC_CHANNEL_TSEN);
    return 873;
}

static bool output_enabled(void)
{
    return (RTCCON8 & (1u << 6)) && !(RTCCON8 & (1u << 1));
}

static void poll(void)
{
    now += 100;
    if (now % 500 == 0) assert(bsp_vbat_proc());
    bsp_charge_process();
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    bool dock = strcmp(argv[1], "undocked") != 0;
    cell = !strcmp(argv[1], "floor") ? 3400 : 3500;
    if (!strcmp(argv[1], "no-reference")) reference = 0;
    RTCCON = dock ? (1u << 20) : 0;
    RTCCON8 = 1u << 6; // Simulate retained charger output at reset.
    PWRCON1 = 1u << 29;
    bsp_charge_init();
    assert(!output_enabled());
    bsp_vbat_detect_init();
    // Same ordering as bsp_sys_init / power_on_vbat_check.
    for (int i = 0; i < 20; ++i) assert(bsp_vbat_proc());
    assert(!output_enabled() && !ring_charging());
    if (!dock || !reference || cell == 3400) {
        assert(func_cb.sta == FUNC_PWROFF);
        assert(!ring_charge_holds_power());
        return 0;
    }

    assert(!func_cb.sta && ring_charge_holds_power());
    for (int i = 1; i <= 40; ++i) {
        poll();
        assert(!func_cb.sta && ring_charge_holds_power());
        assert(output_enabled() == (i >= 17));
        assert(ring_charging() == output_enabled());
    }
    assert((RTCCON7 & 0x3f) == CHARGE_CUR_5mA);
    assert((RTCCON8 & (3u << 8)) == CHARGE_CUTOFF_VOL_4V2);
    cell = 3800;
    for (int i = 0; i < 30; ++i) poll();
    assert(output_enabled() && bsp_get_vbat_level(0) == 50);
    assert(light == LIGHT_RED);
    cell = 3989;
    for (int i = 0; i < 5; ++i) poll();
    cell = 4000;
    for (int i = 0; i < 5; ++i) poll();
    assert(!output_enabled() && !ring_charging());
    cell = 3923;
    for (int i = 0; i < 30; ++i) poll();
    assert(!output_enabled() && light == LIGHT_GREEN);
    RTCCON = 0;
    for (int i = 0; i < 6; ++i) {
        poll();
        assert(!output_enabled() && light == LIGHT_OFF);
    }
    RTCCON = 1u << 20;
    for (int i = 0; i < 60; ++i) {
        poll();
        assert(!output_enabled() && light == LIGHT_GREEN);
    }
    RTCCON = 0;
    for (int i = 0; i < 12; ++i) poll();
    assert(light == LIGHT_OFF);
    RTCCON = 1u << 20;
    for (int i = 0; i < 20; ++i) poll();
    assert(output_enabled() && light == LIGHT_RED);
    reference = 0;
    for (int i = 0; i < 5; ++i) poll();
    assert(!output_enabled() && !ring_charging());
    puts("SDK charger and battery ADC passed startup, cutoff, re-dock and ADC failure");
}
