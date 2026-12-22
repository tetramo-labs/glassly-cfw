#include "include.h"
#include "driver_charge.h"
#include "../firmware/bsp_charge.h"
#include "../firmware/ring.h"
#include <assert.h>
#include <stdio.h>

static u32 now;
static u8 status;
static CHARGE_DC_STATUS_TYPEDEF dc;
static bool full, stalled;
static enum charge_light light;
void ring_indicator(enum charge_light next) { light = next; }

u32 tick_get(void) { return now; }
void charge_deinit(void) { status = CHARGE_STA_UNINIT; }
void charge_init(charge_init_typedef *s)
{
    assert(status == CHARGE_STA_UNINIT);
    assert(s->const_curr == CHARGE_CUR_5mA && s->trick_curr == CHARGE_CUR_5mA);
    assert(s->trick_curr_en == ENABLE && s->cutoff_curr == CHARGE_CUTOFF_CUR_2mA5);
    assert(s->cutoff_volt == CHARGE_CUTOFF_VOL_4V2 && s->mode == CHARGE_MODE_FULL_DISCONNECT);
    status = CHARGE_STA_OFF;
}
void charge_pwrup_charge_cur_sel(int setting) { assert(setting == CHARGE_PWRUP_CUR_5mA); }
void charge_cutoff_vol_to_stop_time_set(u16 ticks) { assert(ticks == 600); }
void charge_process(void)
{
    assert(dc == CHARGE_DC_STATUS_ONLINE);
    if (stalled) return;
    status = full ? CHARGE_STA_OFF_BUT_DC_IN : CHARGE_STA_ON_CON_CURR;
}
u8 charge_get_status(void) { return status; }
CHARGE_DC_STATUS_TYPEDEF charge_detect_dc(void) { return dc; }
void charge_status_update(u8 state) { status = state; }
void lowpwr_pwroff_delay_reset(void) {}
void lowpwr_sleep_delay_reset(void) {}

static void sample(u32 cell, u32 die, u32 ms)
{
    now += ms;
    ring_charge_sample(cell, die);
    bsp_charge_process();
}

static void dock(void)
{
    dc = CHARGE_DC_STATUS_OFF;
    sample(3700, 873, 100);
    sample(3700, 873, 1000);
    assert(!ring_charging() && light == LIGHT_OFF);
    dc = CHARGE_DC_STATUS_ONLINE;
    sample(3700, 873, 100);
    assert(ring_charging() && light == LIGHT_RED);
    u8 snapshot[9];
    ring_charge_snapshot(snapshot);
    assert(snapshot[0] == 23 && snapshot[1] * 256 + snapshot[2] == 3700);
    assert(snapshot[3] * 256 + snapshot[4] == 873 && snapshot[8]);
}

int main(void)
{
    now = UINT32_MAX - 2000;
    bsp_charge_init();
    dc = CHARGE_DC_STATUS_ONLINE;
    assert(!ring_charge_holds_power());
    ring_charge_sample(3400,873);
    assert(!ring_charge_holds_power());
    ring_charge_sample(3500,903);
    assert(!ring_charge_holds_power());
    stalled = true;
    for (int i = 0; i < 20; ++i) {
        ring_charge_sample(3500,873);
        assert(ring_charge_holds_power() && !ring_charging());
    }
    for (int i = 0; i < 30; ++i) {
        sample(3500,873,100);
        assert(ring_charge_holds_power() && !ring_charging());
    }
    sample(3500,873,100);
    assert(!ring_charge_holds_power());
    stalled = false;
    sample(3500,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    assert(ring_charge_holds_power());
    dc = CHARGE_DC_STATUS_OFF;
    u8 snapshot[9];
    ring_charge_snapshot(snapshot);
    assert(!(snapshot[0] & 3));
    assert(!ring_charge_holds_power());
    dock();
    struct ring r = {.started = true};
    u8 power[] = {0,4,0x81,0x40,0,0,0x39,1,0xb2,0x23};
    assert(ring_apply(&r,ring_decode(power,sizeof(power)),52,ring_charging()));
    assert(r.fifo[0].data[8] == 1 && r.fifo[0].data[9] == 52);
    r.ready = true;
    ring_power_changed(&r,53,true);
    assert(r.count == 1);
    sample(4000,873,100);
    ring_charge_snapshot(snapshot);
    assert((snapshot[0] & 0x0f) == 9);
    ring_power_changed(&r,100,ring_charging());
    assert(r.count == 2 && r.fifo[1].data[8] == 0 && r.fifo[1].data[9] == 100);
    assert(!ring_charging() && light == LIGHT_OFF);
    sample(3700,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    ring_charge_snapshot(snapshot);
    assert(snapshot[0] == 0x1d);
    dc = CHARGE_DC_STATUS_OFF;
    sample(3700,873,100);
    sample(3700,873,1000);
    dc = CHARGE_DC_STATUS_ONLINE_BUT_ERR;
    sample(3700,873,100);
    dc = CHARGE_DC_STATUS_ONLINE;
    sample(3700,873,100);
    ring_charge_snapshot(snapshot);
    assert(snapshot[0] == 0x0d && !ring_charging() && !ring_charge_holds_power());
    dock();
    sample(3400,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    sample(3050,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    sample(3700,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    sample(3401,873,100);
    assert(ring_charging());
    sample(2999,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    sample(3700,833,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    sample(3700,903,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    now += 1600;
    assert(!ring_charge_holds_power());
    bsp_charge_process();
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    dc = CHARGE_DC_STATUS_ONLINE_BUT_ERR;
    sample(3700,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    full = true;
    sample(3700,873,100);
    full = false;
    sample(3700,873,100);
    assert(!ring_charging() && light == LIGHT_GREEN);
    dock();
    sample(3989,873,500);
    sample(4001,873,500);
    assert(!ring_charging() && light == LIGHT_OFF);
    sample(3941,873,500);
    assert(!ring_charging() && light == LIGHT_GREEN);
    dc = CHARGE_DC_STATUS_OFF;
    sample(3923,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dc = CHARGE_DC_STATUS_ONLINE;
    sample(3923,873,600);
    assert(!ring_charging() && light == LIGHT_GREEN);
    sample(3941,903,500);
    assert(!ring_charging() && light == LIGHT_OFF);
    sample(3941,873,500);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    sample(3989,873,500);
    sample(4001,873,500);
    sample(3923,873,500);
    assert(light == LIGHT_GREEN);
    dc = CHARGE_DC_STATUS_ONLINE_BUT_ERR;
    sample(3923,873,100);
    dc = CHARGE_DC_STATUS_ONLINE;
    sample(3923,873,100);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    sample(3989,873,500);
    sample(4120,873,500);
    sample(3941,873,500);
    assert(!ring_charging() && light == LIGHT_OFF);
    dock();
    sample(3989,873,500);
    sample(4001,873,1600);
    sample(3941,873,500);
    assert(!ring_charging() && light == LIGHT_OFF);
    now = UINT32_MAX - 5000;
    dock();
    sample(3700,873,4u*60*60*1000);
    assert(!ring_charging() && light == LIGHT_OFF);
    now = UINT32_MAX - 500;
    bsp_charge_init();
    dc = CHARGE_DC_STATUS_OFF;
    sample(3900, 870, 100);
    assert(!ring_battery_ready(3800));
    sample(3900, 870, 999);
    assert(!ring_battery_ready(3800));
    sample(3800, 870, 100);
    assert(ring_battery_ready(3800) && !ring_battery_ready(3850));
    sample(3850, 870, 100);
    assert(ring_battery_ready(3850));
    now += 1501;
    assert(!ring_battery_ready(3800));
    sample(3900, 903, 100);
    assert(!ring_battery_ready(3800));
    sample(4000, 870, 100);
    assert(!ring_battery_ready(3800));
    sample(3900, 870, 100);
    dc = CHARGE_DC_STATUS_ONLINE_BUT_ERR;
    assert(!ring_battery_ready(3800));
    dc = CHARGE_DC_STATUS_ONLINE;
    assert(!ring_battery_ready(3800));
    puts("Charger state, BLE report, cutoff, sensor, DC and timer tests passed");
}
