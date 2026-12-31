#pragma once
#include <stdint.h>
#include "cfw_context.h"
#include "debug.h"
#include "texture_cache.h"
#include "shapes.h"
#include "vector.h"

#define CFW_CACHE_MAGIC          0x43414348u
#define CFW_CACHE_OBJECTS        256u
#define CFW_CACHE_ASSETS         256u
#define CFW_CACHE_STORE_BYTES    CFW_TEXTURE_CACHE_SIZE
#define CFW_CACHE_GRANULE        16u
#define CFW_CACHE_GRANULES       (CFW_CACHE_STORE_BYTES / CFW_CACHE_GRANULE)
#define CFW_CACHE_JOURNAL        64u
#define CFW_CACHE_TXN_CHUNKS     32u
#define CFW_CACHE_TXN_REASSERTS  64u
#define CFW_CACHE_ALL_OBJECTS    0xffffffffu
#define CFW_SCENE_START_MAX_MS 1000u
#define CFW_SCENE_WAKE_MAX_MS 1000u
#define CFW_SCENE_DEFAULT_PERIOD 33u
#define CFW_SCENE_MIN_PERIOD     10u
#define CFW_SCENE_MAX_PERIOD     250u

#define CFW_ASSET_IMAGE   0u
#define CFW_ASSET_FONT    1u
#define CFW_ASSET_STRING  2u
#define CFW_ASSET_EDGES   3u

#define CFW_CACHE_ST_COMPLETE 0x01u
#define CFW_CACHE_ST_STAGED   0x02u
#define CFW_CACHE_ST_PRIVATE  0x04u
#define CFW_CACHE_ST_ACTIVE   0x08u
#define CFW_CACHE_ST_PINNED   0x10u
#define CFW_DRAW_VALID        0x01u
#define CFW_DRAW_DIRTY        0x02u

typedef struct {
    uint32_t id;
    uint32_t version;
    uint32_t offset;
    uint32_t length;
    uint32_t filled;
    uint32_t last_use;
    uint16_t refs;
    uint16_t replaces;
    uint8_t  kind;
    uint8_t  state;
    uint8_t  pad[2];
} cfw_asset;

typedef struct {
    uint32_t id;
    uint32_t version;
    uint32_t last_use;
    uint16_t asset;
    uint16_t font;
    uint16_t replaces;
    uint8_t  type;
    uint8_t  flags;
    uint8_t  color;
    uint8_t  width;
    uint8_t  state;
    uint8_t  frames;
    uint8_t  curve[4];
    uint8_t  color_from, color_to;
    uint8_t  width_from, width_to;
    uint32_t started;
    uint16_t duration;
    uint8_t  draw;
    uint8_t  pad[1];
    int16_t  p[8];
    int16_t  from[8];
    int16_t  to[8];
    cfw_rotation rotation;
    int16_t  drawn[4];
} cfw_object;

typedef struct {
    uint32_t id;
    uint32_t version;
    uint32_t revision;
} cfw_journal_entry;

typedef struct {
    struct cfw_cache_s *sc;
    uint8_t *store;
    uint32_t evicted;
    uint32_t undo_count;
    uint8_t undo_active;
    uint8_t status;
    uint8_t reason;
    uint8_t missing_count, missing_more;
    uint32_t missing[16];
    uint16_t staged_assets[CFW_CACHE_ASSETS];
    uint16_t staged_objects[CFW_CACHE_OBJECTS];
    uint16_t staged_asset_count, staged_object_count;
    uint32_t chunk_count;
    struct { uint16_t asset; uint16_t len; } chunks[CFW_CACHE_TXN_CHUNKS];
    uint16_t reassert_count;
    uint16_t reasserts[CFW_CACHE_TXN_REASSERTS];
    const uint8_t *reassert_records[CFW_CACHE_TXN_REASSERTS];
} cfw_txn;

typedef struct cfw_cache_s {
    uint32_t magic;
    uint8_t *fb;
    uint8_t  bg;
    uint8_t  anim_active;
    volatile uint8_t render_due;
    uint8_t  settle_pending;
    uint8_t  last_show_valid;
    uint8_t  full_redraw;
    uint8_t  drawn_bg;
    uint8_t  keepsake;
    uint8_t  pad1[1];
    int16_t  stale[4];
    int16_t  due[4];
    uint8_t *drawn_fb;
    uint16_t tag;
    uint16_t last_show_request;
    uint16_t active_count;
    uint32_t store_bytes;
    uint32_t revision;
    uint32_t use_clock;
    uint32_t journal_lost_rev;
    uint8_t  journal_head, journal_count, pad0[2];
    cfw_vector_work *vector_work;
    struct cfw_undo_s *undo;
    uint32_t undo_capacity;
    cfw_txn txn;
    uint16_t next[CFW_CACHE_OBJECTS];
    uint32_t bitmap[CFW_CACHE_GRANULES / 32u];
    uint16_t active[CFW_CACHE_OBJECTS];
    cfw_journal_entry journal[CFW_CACHE_JOURNAL];
    cfw_asset assets[CFW_CACHE_ASSETS];
    cfw_object objects[CFW_CACHE_OBJECTS];
} cfw_cache;

static int  cfw_scene_dispatch(customCfwContext *ctx, uint8_t mode,
                               const uint8_t *src, uint32_t srclen,
                               int present, cfw_rectlist *rl);
static int  cfw_cache_immediate(customCfwContext *ctx, uint8_t mode, uint8_t *shadow,
                                uint32_t stride, uint32_t panel_w, uint32_t panel_h,
                                const uint8_t *src, uint32_t srclen, cfw_rectlist *rl);
static void cfw_scene_stop(customCfwContext *ctx);
static void cfw_scene_takeover(customCfwContext *ctx);
static int  cfw_scene_resync_shadow(customCfwContext *ctx, uint8_t *shadow);
static void cfw_scene_notify_settled(customCfwContext *ctx, uint16_t tag);
static void cfw_scene_release(customCfwContext *ctx);
static void cfw_scene_render_if_due(customCfwContext *ctx, uint8_t *fb);
static void cfw_scene_restart_clock(customCfwContext *ctx);
static void cfw_offline_settled(customCfwContext *ctx, const uint8_t *shadow);
static void cfw_cache_lose(customCfwContext *ctx);
static void cfw_cache_prepare(customCfwContext *ctx, uint8_t mode,
                              const uint8_t *src, uint32_t srclen);
static void cfw_message_reply_capacity_hint(uint8_t capacity);
static void cfw_cache_reap(customCfwContext *ctx);
void scene_tick(void *arg);
