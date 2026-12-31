#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "cfw_context.h"

static customCfwContext ctx;
static int have_ctx = 1;
static customCfwContext *peekCustomCfwContext(void) { return have_ctx ? &ctx : 0; }

static uint32_t target, scale, manual_tick, auto_calls, auto_value, table_level;
#define AUTO_BRIGHTNESS_HOST_TEST
#define ALS_TARGET target
#define ALS_SCALE_Q10 scale
#define ALS_MANUAL_TICK manual_tick
#define ALS_FW_SET_AUTO(on) (auto_calls++, auto_value = (on), manual_tick = 0)
#define ALS_FW_DARK_TARGET(peak) (assert(scale == 1024 && (peak) == 321), target = table_level)

static int faceclaw_read_varint(const uint8_t **cursor, const uint8_t *end, uint32_t *value) {
    uint32_t out = 0;
    for (unsigned shift = 0; *cursor < end && shift < 32; shift += 7) {
        uint8_t byte = *(*cursor)++;
        out |= (uint32_t)(byte & 0x7fu) << shift;
        if (!(byte & 0x80u)) { *value = out; return 1; }
    }
    return 0;
}

#include "auto_brightness.c"

static uint32_t level_for(uint32_t table, int offset) {
    table_level = table;
    scale = 0x266;
    als_set_offset(&ctx, offset);
    als_target_hook(321);
    return target;
}

static void offsets(void) {
    assert(level_for(50, 0) == 50);
    assert(level_for(50, -20) == 30);
    assert(level_for(50, 25) == 75);
    assert(level_for(35, -50) == 2);
    assert(level_for(15, -13) == 2);
    assert(level_for(100, 5) == 100);
    manual_tick = 7;
    als_set_offset(&ctx, 10);
    assert(manual_tick == 0);
    have_ctx = 0;
    table_level = 70;
    als_target_hook(321);
    assert(target == 70);
    have_ctx = 1;
}

static als_settings_message decoded(uint16_t brightness, uint32_t value) {
    als_settings_message msg = {.command = 1, .payload = 3, .info = 1, .brightness = brightness, .value = value};
    auto_calls = 0;
    manual_tick = 99;
    return msg;
}

static void messages(void) {
    assert(offsetof(als_settings_message, payload) == 8 && offsetof(als_settings_message, info) == 12 &&
           offsetof(als_settings_message, brightness) == 16 && offsetof(als_settings_message, value) == 20);

    const uint8_t old_app_auto[] = {0x08, 1, 0x10, 0x96, 1, 0x1a, 6, 0x0a, 4, 0x08, 1, 0x10, 50};
    als_settings_message msg = decoded(2, 50);
    als_apply_auto_setting(old_app_auto, sizeof old_app_auto, &msg);
    assert(msg.brightness == 1 && msg.value == 1 && manual_tick == 0 && auto_calls == 0);

    const uint8_t old_app_manual[] = {0x08, 1, 0x10, 5, 0x1a, 6, 0x0a, 4, 0x08, 0, 0x10, 80};
    msg = decoded(2, 80);
    als_apply_auto_setting(old_app_manual, sizeof old_app_manual, &msg);
    assert(msg.brightness == 2 && msg.value == 80 && auto_calls == 1 && auto_value == 0);

    const uint8_t only_level[] = {0x08, 1, 0x10, 5, 0x1a, 4, 0x0a, 2, 0x10, 80};
    msg = decoded(2, 80);
    als_apply_auto_setting(only_level, sizeof only_level, &msg);
    assert(msg.brightness == 2 && msg.value == 80 && auto_calls == 0 && manual_tick == 99);

    const uint8_t only_auto[] = {0x08, 1, 0x10, 5, 0x1a, 4, 0x0a, 2, 0x08, 1};
    msg = decoded(1, 1);
    als_apply_auto_setting(only_auto, sizeof only_auto, &msg);
    assert(msg.brightness == 1 && msg.value == 1 && manual_tick == 0);

    msg = decoded(1, 0);
    als_apply_auto_setting(only_auto, sizeof only_auto, &msg);
    assert(manual_tick == 99);

    msg = decoded(2, 50);
    msg.info = 2;
    als_apply_auto_setting(old_app_auto, sizeof old_app_auto, &msg);
    assert(msg.brightness == 2 && manual_tick == 99);
    msg = decoded(2, 50);
    msg.payload = 4;
    als_apply_auto_setting(old_app_auto, sizeof old_app_auto, &msg);
    assert(msg.brightness == 2 && manual_tick == 99);

    for (uint32_t cut = 0; cut < sizeof old_app_auto - 2; cut++) {
        uint8_t exact[sizeof old_app_auto];
        memcpy(exact, old_app_auto, cut);
        msg = decoded(2, 50);
        als_apply_auto_setting(exact, cut, &msg);
        assert(msg.brightness == 2 && auto_calls == 0);
    }
}

int main(void) {
    offsets();
    messages();
    puts("ambient light: offset, limits, brightness messages with auto and level");
}
