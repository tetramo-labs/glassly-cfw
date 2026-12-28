#include "glassly.h"

#if GLASSLY_CFW_REVISION >= 21
#define POWER_OFF_WATCH_MS 50u
#define POWER_OFF_RETRY_MS 10000u
#define POWER_OFF_LIMIT_MS 30000u

static const uint8_t confirmation[] = { 'O', 'F', 'F' };

int glassly_power_off_confirmed(const uint8_t *payload, uint32_t len)
{
    if (payload == 0 || len != sizeof confirmation) return 0;
    for (uint32_t i = 0; i < sizeof confirmation; i++)
        if (payload[i] != confirmation[i]) return 0;
    return 1;
}

int glassly_powering_off(void)
{
    return NIMO_RAM->power_off_timer != 0;
}

static void request_power_off(nimo_ram *ram, uint32_t now)
{
    ram->power_off_retry_at = now + POWER_OFF_RETRY_MS;
    nimo_app_event(NIMO_EVENT_POWER_OFF);
}

static void give_up(void *unused)
{
    (void)unused;
    nimo_ram *ram = NIMO_RAM;
    if (ram->power_off_timer == 0) return;
    nimo_lv_timer_delete(ram->power_off_timer);
    ram->power_off_timer = 0;
    nimo_app_post(NIMO_APP_GROUP, NIMO_APP_ARMS_OPENED, 0, 0);
}

static void watch_power_off(void *timer)
{
    (void)timer;
    nimo_ram *ram = NIMO_RAM;
    uint32_t now = nimo_now_ms();
    if (NIMO_DISPLAY_ON) nimo_display_off();
    if ((int32_t)(now - ram->power_off_limit) >= 0) nimo_gui_post_async(give_up, 0);
    else if (NIMO_POWER_STATE == NIMO_POWER_STATE_ON && (int32_t)(now - ram->power_off_retry_at) >= 0)
        request_power_off(ram, now);
}

static void power_off(void)
{
    nimo_ram *ram = NIMO_RAM;
    uint32_t now = nimo_now_ms();
    ram->power_off_limit = now + POWER_OFF_LIMIT_MS;
    ram->power_off_timer = nimo_lv_timer_create(watch_power_off, POWER_OFF_WATCH_MS, 0);
    nimo_app_post(NIMO_APP_GROUP, NIMO_APP_ARMS_CLOSED, 0, 0);
    request_power_off(ram, now);
}

void nimo_ui_power_off(void *arg)
{
    NIMO_RAM->lane = NIMO_LANE_UI;
    nimo_crumb_start(NIMO_LANE_UI, NIMO_STAGE_DISPATCH, NIMO_JOB_SEQ(arg), KEY_POWER_OFF, 0, sizeof confirmation);
    uint8_t out[1] = { STATUS_OK };
    nimo_send_response(GLASSLY_CMD, KEY_POWER_OFF, out, sizeof out);
    if (nimo_is_master()) nimo_peer_ui(NIMO_MSG_POWER_OFF_RELAY, confirmation, sizeof confirmation);
    if (!glassly_powering_off()) power_off();
    nimo_crumb_stage(NIMO_LANE_UI, NIMO_STAGE_DONE);
}

int glassly_power_off_forwarded(const uint8_t *data, uint32_t len)
{
    if (glassly_power_off_confirmed(data, len) && !glassly_powering_off()) power_off();
    return 1;
}
#endif
