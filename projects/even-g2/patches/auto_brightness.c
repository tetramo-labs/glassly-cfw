#include <stdint.h>
#include "cfw_context.h"

#ifndef AUTO_BRIGHTNESS_HOST_TEST
#define ALS_FW_DARK_TARGET ((void (*)(uint32_t peak))0x004c1ea5U)
#define ALS_FW_SET_AUTO    ((int (*)(uint32_t enabled))0x00470189U)
#define ALS_MANUAL_TICK    (*(volatile uint32_t *)(ALS_SETTINGS + 4))
#endif

#define ALS_SCALE_NEUTRAL  1024u
#define ALS_LEVEL_MIN      2
#define ALS_LEVEL_MAX      100

#define SETTINGS_DEVICE_RECEIVE 3u
#define SETTINGS_BRIGHTNESS     1u
#define BRIGHTNESS_AUTO         1u
#define BRIGHTNESS_LEVEL        2u

typedef struct {
    uint32_t command, magic;
    uint16_t payload, payload_pad;
    uint16_t info, info_pad;
    uint16_t brightness, brightness_pad;
    uint32_t value;
} als_settings_message;

CFW_CAVE void als_target_hook(uint32_t peak) {
    ALS_SCALE_Q10 = ALS_SCALE_NEUTRAL;
    ALS_FW_DARK_TARGET(peak);
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx == 0) return;
    int level = (int)ALS_TARGET + ctx->als_offset;
    if (level < ALS_LEVEL_MIN) level = ALS_LEVEL_MIN;
    if (level > ALS_LEVEL_MAX) level = ALS_LEVEL_MAX;
    ALS_TARGET = (uint32_t)level;
}

CFW_CAVE static void als_set_offset(customCfwContext *ctx, int offset) {
    ctx->als_offset = (int8_t)offset;
    ALS_MANUAL_TICK = 0;
}

CFW_CAVE static const uint8_t *settings_field(const uint8_t *p, const uint8_t *end, uint32_t field, uint32_t *value) {
    uint32_t key;
    while (p < end && faceclaw_read_varint(&p, end, &key) && faceclaw_read_varint(&p, end, value)) {
        uint32_t wire = key & 7u;
        if (wire != 0u && (wire != 2u || *value > (uint32_t)(end - p))) return 0;
        if (key >> 3 == field) return p;
        if (wire == 2u) p += *value;
    }
    return 0;
}

CFW_CAVE static void als_apply_auto_setting(const uint8_t *buf, uint32_t len, void *decoded) {
    als_settings_message *msg = (als_settings_message *)decoded;
    if (msg->payload != SETTINGS_DEVICE_RECEIVE || msg->info != SETTINGS_BRIGHTNESS) return;
    if (msg->brightness == BRIGHTNESS_LEVEL) {
        uint32_t value = len;
        const uint8_t *p = settings_field(buf, buf + value, SETTINGS_DEVICE_RECEIVE, &value);
        if (p) p = settings_field(p, p + value, SETTINGS_BRIGHTNESS, &value);
        if (p) p = settings_field(p, p + value, BRIGHTNESS_AUTO, &value);
        if (p == 0) return;
        if (value == 0) {
            ALS_FW_SET_AUTO(0);
            return;
        }
        msg->brightness = BRIGHTNESS_AUTO;
        msg->value = 1u;
    }
    if (msg->brightness == BRIGHTNESS_AUTO && msg->value) ALS_MANUAL_TICK = 0;
}
