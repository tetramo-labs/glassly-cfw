#pragma once
#include <stdint.h>
#include "debug.h"
#include "vector.h"

#define CFW_SHAPE_RECORD_BYTES 20u
#define CFW_SHAPE_PARAMS       8u

#define CFW_SHAPE_NONE          0u
#define CFW_SHAPE_LINE          1u
#define CFW_SHAPE_RECT          2u
#define CFW_SHAPE_RECT_FILL     3u
#define CFW_SHAPE_CIRCLE        4u
#define CFW_SHAPE_CIRCLE_FILL   5u
#define CFW_SHAPE_TRI           6u
#define CFW_SHAPE_TRI_FILL      7u
#define CFW_SHAPE_QUAD          8u
#define CFW_SHAPE_QUAD_FILL     9u
#define CFW_SHAPE_BEZIER2      10u
#define CFW_SHAPE_BEZIER3      11u
#define CFW_SHAPE_ARC          12u
#define CFW_SHAPE_PIE          13u
#define CFW_SHAPE_IMAGE        14u
#define CFW_SHAPE_TEXT         15u
#define CFW_SHAPE_TEXT_CACHED  16u
#define CFW_SHAPE_TEXT_INLINE  17u
#define CFW_SHAPE_TYPE_MAX     18u
#define CFW_SHAPE_ASSET_BYTES  12u
#define CFW_SHAPE_FONT_BYTES   16u
#define CFW_SHAPE_INLINE_HDR   13u
#define CFW_SHAPE_PATH_HDR     12u
#define CFW_SHAPE_INLINE_MAX   128u

#define CFW_SHAPE_FLAG_VISIBLE 0x01u
#define CFW_SHAPE_FLAG_SHIFT   0xfeu
#define CFW_SHAPE_TEXT_MAX     CFW_SHAPE_INLINE_MAX

typedef struct {
    uint8_t *buf;
    uint32_t stride;
    int32_t  w;
    int32_t  h;
} cfw_raster;

typedef struct {
    uint8_t type;
    uint8_t flags;
    uint8_t color;
    uint8_t width;
    int16_t p[CFW_SHAPE_PARAMS];
    const uint8_t *text;
    uint32_t asset_id;
    uint32_t font_id;
    const uint8_t *asset;
    uint32_t asset_len;
    const uint8_t *font;
    uint32_t font_len;
} cfw_shape;

static uint32_t cfw_shape_record_len(const uint8_t *rec, uint32_t avail);
static void cfw_shape_decode(const uint8_t *rec, cfw_shape *out);
static int16_t cfw_lens_x(int32_t x, uint8_t flags);
static int  cfw_shape_valid(const cfw_shape *s, int allow_path);
static uint32_t cfw_shape_tween_mask(uint8_t type);
static int  cfw_shape_resolve(customCfwContext *ctx, cfw_shape *s);
static void cfw_shape_draw(const cfw_raster *r, const cfw_shape *s, cfw_rectlist *rl);
static void cfw_shape_masks(uint8_t type, uint8_t *xmask, uint8_t *ymask);
static void cfw_raster_clear(const cfw_raster *r, uint8_t color);
static int  cfw_shapes_immediate(uint8_t *shadow, uint32_t stride,
                                 uint32_t panel_w, uint32_t panel_h,
                                 const uint8_t *src, uint32_t len,
                                 cfw_rectlist *rl);
