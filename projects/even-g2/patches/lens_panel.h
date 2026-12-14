#pragma once
#include <stdint.h>
#include "cfw_context.h"

static void cfw_lens_dark_copy(customCfwContext *ctx);
static void cfw_lens_rows(customCfwContext *ctx, uint16_t *top, uint16_t *bot);
void lens_panel_apply_control(const uint8_t *data, uint32_t len);
