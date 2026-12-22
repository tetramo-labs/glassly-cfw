#include "include.h"
#include "driver_charge.h"
#include "bsp_charge.h"

// Bench profile. Use the lowest SDK settings and stop early on the ADC.
// Never inherit the demo's 100 mA, 4.35 V or automatic top-up.
// Allow time for the driver's DC and current-mode debouncers at boot.
#define STARTUP_MS 3000u
#define MAX_SAMPLE_AGE_MS 1500u
#if !BSP_CHARGE_EN || !BSP_SARADC_EN || !BSP_VBAT_DETECT_EN || !LP_PWROFF_EN || !SYS_SLEEP_EN
#error "TM21 requires charge control, voltage monitoring, low-voltage shutdown and sleep"
#endif
#if LP_PWROFF_VAL < RING_MIN_CHARGE_MV + 200 || LP_PWROFF_VAL >= RING_STOP_CHARGE_MV
#error "Reserve voltage between shutdown and the minimum allowed charge voltage"
#endif
#define MAX_SESSION_MS (4u * 60u * 60u * 1000u)

static u32 last_poll, started, removed, sampled;
static bool sample_ok;
static u16 last_cell, last_die;
static bool session, stopped, unplugged, complete;

void bsp_charge_init(void)
{
    charge_init_typedef settings = {
        .const_curr = CHARGE_CUR_5mA,
        .trick_curr = CHARGE_CUR_5mA,
        .trick_curr_en = ENABLE,
        .cutoff_curr = CHARGE_CUTOFF_CUR_2mA5,
        .cutoff_volt = CHARGE_CUTOFF_VOL_4V2,
        .dcin_reset = CHARGE_DCIN_RESET_DIS,
        .mode = CHARGE_MODE_FULL_DISCONNECT
    };
    // SDK charge_init only initializes its software state. A warm reset
    // must also clear any enabled output until the ADC gates pass.
    charge_deinit();
    charge_pwrup_charge_cur_sel(CHARGE_PWRUP_CUR_5mA);
    charge_init(&settings);
    charge_cutoff_vol_to_stop_time_set(600); // 60 s at a 100 ms poll interval
    sample_ok = false;
    session = stopped = unplugged = complete = false;
    last_poll = started = tick_get();
}

bool ring_charging(void)
{
    u8 state = charge_get_status();
    return state == CHARGE_STA_ON_TRICKLE || state == CHARGE_STA_ON_CON_CURR ||
           state == CHARGE_STA_ON_CON_VOL;
}

// Read the charger only from the foreground. DC can be present while the
// driver is idle or a safety cutoff is latched. Only bit 1 calls for red.
void ring_charge_snapshot(u8 *out)
{
    bool dock = charge_detect_dc() == CHARGE_DC_STATUS_ONLINE;
    u32 age = tick_get() - sampled;
    bool fresh = sample_ok && age <= MAX_SAMPLE_AGE_MS;
    bool red = dock && fresh && !stopped && ring_charging();
    out[0] = dock | (red << 1) | (fresh << 2) | (stopped << 3) | (session << 4);
    out[1] = last_cell >> 8;
    out[2] = last_cell;
    out[3] = last_die >> 8;
    out[4] = last_die;
    if (age > 65535) age = 65535;
    out[5] = age >> 8;
    out[6] = age;
    out[7] = charge_get_status();
    out[8] = sample_ok;
}

bool ring_battery_ready(u16 minimum_mv)
{
    u32 now = tick_get();
    return unplugged && now - removed >= 1000 && !session && !stopped &&
           sample_ok && now - sampled <= MAX_SAMPLE_AGE_MS && last_cell >= minimum_mv &&
           charge_get_status() == CHARGE_STA_OFF && charge_detect_dc() == CHARGE_DC_STATUS_OFF;
}

// The SDK checks 20 battery samples before the first charger poll.
// Bridge that interval only on a valid dock with a fresh in-range sample.
// Report actual driver state separately over BLE, even during this grace.
bool ring_charge_holds_power(void)
{
    u32 now = tick_get();
    return !stopped && sample_ok && now - sampled <= MAX_SAMPLE_AGE_MS &&
           charge_detect_dc() == CHARGE_DC_STATUS_ONLINE &&
           now - started < MAX_SESSION_MS && (ring_charging() || now - started < STARTUP_MS);
}

static void stop_charge(void)
{
    if (ring_charging() || charge_get_status() == CHARGE_STA_OFF_BUT_DC_IN)
        charge_status_update(CHARGE_STA_OFF);
    stopped = true;
}

// Called with fresh unfiltered ADC readings. The SDK die sensor table
// maps 834 and 902 mV to about 10 and 35 C. This is not cell telemetry.
void ring_charge_sample(u32 cell_mv, u32 die_sensor_mv)
{
    bool valid_die = die_sensor_mv >= 834 && die_sensor_mv <= 902;
    if (!valid_die || cell_mv <= RING_MIN_CHARGE_MV || cell_mv > RING_STOP_CHARGE_MV + 50)
        complete = false;
    else if (session && !stopped && ring_charging() && sample_ok &&
             tick_get() - sampled <= MAX_SAMPLE_AGE_MS && tick_get() - started < MAX_SESSION_MS &&
             last_cell >= RING_STOP_CHARGE_MV - 100 && cell_mv >= RING_STOP_CHARGE_MV &&
             charge_detect_dc() == CHARGE_DC_STATUS_ONLINE)
        complete = true;
    last_cell = cell_mv;
    last_die = die_sensor_mv;
    sampled = tick_get();
    sample_ok = cell_mv > RING_MIN_CHARGE_MV && cell_mv < RING_STOP_CHARGE_MV && valid_die;
    if (!sample_ok && session) stop_charge();
}

static void poll_charger(u32 now)
{
    CHARGE_DC_STATUS_TYPEDEF dc = charge_detect_dc();
    if (dc != CHARGE_DC_STATUS_ONLINE) {
        if (session) stop_charge();
        if (dc == CHARGE_DC_STATUS_OFF) {
            if (!unplugged) removed = now;
            unplugged = true;
            if (now - removed >= 1000) session = stopped = complete = false;
            else if (session || stopped) lowpwr_sleep_delay_reset();
        } else {
            complete = false;
            unplugged = false;
            stopped = true;
        }
        return;
    }
    unplugged = false;
    if (stopped) return;
    if (!session) {
        started = now;
        session = true;
    }
    if (!sample_ok || now - sampled > MAX_SAMPLE_AGE_MS ||
        now - started >= MAX_SESSION_MS || (!ring_charging() && now - started >= STARTUP_MS)) {
        stop_charge();
        return;
    }
    bool active = ring_charging();
    charge_process();
    if (charge_get_status() == CHARGE_STA_OFF_BUT_DC_IN) {
        complete = active;
        stop_charge();
        return;
    }
    lowpwr_pwroff_delay_reset();
    lowpwr_sleep_delay_reset();
}

void bsp_charge_process(void)
{
    u32 now = tick_get();
    if (now - last_poll < 100) return;
    last_poll = now;
    poll_charger(now);
    enum charge_light color = LIGHT_OFF;
    if (session && sample_ok && now - sampled <= MAX_SAMPLE_AGE_MS &&
        charge_detect_dc() == CHARGE_DC_STATUS_ONLINE) {
        if (!stopped && ring_charging()) color = LIGHT_RED;
        else if (stopped && complete) color = LIGHT_GREEN;
    }
    ring_indicator(color);
}
