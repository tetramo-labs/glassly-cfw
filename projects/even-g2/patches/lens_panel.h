#pragma once
#include <stdint.h>
#include "cfw_context.h"

static void lens_timer_init(customCfwContext *ctx);
static int lens_idle_end(customCfwContext *ctx);
static int lens_prepare(customCfwContext *ctx, int blank);
static void lens_copied(customCfwContext *ctx);
static int lens_black_keyframe(const uint8_t *buf);
static void cfw_lens_dark_copy(customCfwContext *ctx);
static void cfw_lens_rows(customCfwContext *ctx, uint16_t *top, uint16_t *bot);
void lens_panel_apply_control(const uint8_t *data, uint32_t len);
