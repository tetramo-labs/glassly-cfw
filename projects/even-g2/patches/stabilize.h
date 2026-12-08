#pragma once
#include <stdint.h>
#include "cfw_context.h"

static void cfw_stab_job(customCfwContext *ctx, uint16_t *top, uint16_t *bot);
static int cfw_stab_shifted(const customCfwContext *ctx);
static void cfw_stab_copy_rows(const customCfwContext *ctx, uint8_t *fb, const uint8_t *shadow,
                               uint32_t top, uint32_t bot);
static void cfw_stab_copied(customCfwContext *ctx, const uint8_t *shadow);
static int cfw_compass_release(customCfwContext *ctx);
static void cfw_stab_cleanup(customCfwContext *ctx);
static void cfw_stab_wear_changed(customCfwContext *ctx);
static uint32_t cfw_stab_bridge_received(const uint8_t *data, uint32_t length);
void stabilizer_apply_control(const uint8_t *data, uint32_t len);
