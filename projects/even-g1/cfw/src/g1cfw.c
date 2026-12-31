#include <stdint.h>
#include "fw_abi.h"

#define CFW_SID 0xF0u
#define CFW_COLD __attribute__((minsize))
#define CFW_PROTOCOL 63u

enum { CFW_PING = 0x00, CFW_BLIT = 0x01, CFW_FILL = 0x02, CFW_FLUSH = 0x03, CFW_INFO = 0x04,
       CFW_PANEL = 0x05, CFW_TEXT = 0x06, CFW_COPY = 0x07, CFW_ASSET_PUT = 0x08,
       CFW_ASSET_DRAW = 0x09, CFW_ASSET_TEXT = 0x0A, CFW_ASSET_CLEAR = 0x0B, CFW_ASSET_INFO = 0x0C,
       CFW_SHAPES = 0x0D, CFW_STREAM = 0x10, CFW_STATS = 0x11, CFW_PEEK = 0x12,
       CFW_OBJ_PUT = 0x20, CFW_OBJ_SHOW = 0x21, CFW_OBJ_HIDE = 0x22, CFW_OBJ_STATE = 0x23,
       CFW_OBJ_CONTROL = 0x24, CFW_OBJ_ANIM = 0x25, CFW_ANIM_STATE = 0x26,
       CFW_VIEW = 0x14,
       CFW_INPUT_CONTROL = 0x30, CFW_INPUT_STATE = 0x31, CFW_INPUT_EVENT = 0x32,
       CFW_IMU_CONTROL = 0x33, CFW_IMU_SAMPLE = 0x34, CFW_ANCS_CONTROL = 0x35, CFW_ANCS_RECORD = 0x36,
       CFW_MIC_CONTROL = 0x40 };
enum { CFW_OK = 0x00, CFW_BAD_LENGTH = 0x01, CFW_BAD_COMMAND = 0x02, CFW_BAD_RECT = 0x03,
       CFW_PANEL_OFF = 0x04, CFW_BAD_SEQ = 0x05, CFW_BAD_CRC = 0x06, CFW_TOO_BIG = 0x07,
       CFW_BAD_RECORD = 0x08, CFW_BAD_RLE = 0x09, CFW_BAD_FONT = 0x0A, CFW_NO_MEMORY = 0x0B,
       CFW_NO_ASSET = 0x0C, CFW_BAD_ASSET = 0x0D, CFW_NO_OBJECT = 0x0E };

#define STOCK_BMP_DATA 0x15u
#define STOCK_BMP_CRC  0x16u
#define STOCK_BMP_END  0x20u
// external(Even G1 firmware): these commands write RAM in 0x20010dbc..0x20017d2f, which holds the CFW's third region.
#define STOCK_DASHBOARD 0x06u
#define STOCK_TELEPROMPTER 0x09u
#define STOCK_NAVIGATION 0x0Au
#define STOCK_QUICK_NOTE 0x1Eu

static int cfw_stock_writes_our_ram(const uint8_t *data, uint32_t len)
{
    uint8_t cmd = data[0];
    if (cmd == STOCK_BMP_DATA || cmd == STOCK_BMP_CRC || cmd == STOCK_BMP_END || cmd == STOCK_TELEPROMPTER || cmd == STOCK_NAVIGATION) {
        return 1;
    }
    if (len < 5) {
        return 0;
    }
    return (cmd == STOCK_DASHBOARD && data[4] >= 3 && data[4] <= 7) || (cmd == STOCK_QUICK_NOTE && (data[4] == 3 || data[4] == 8));
}

#define CFW_CTX_MAGIC 0x31574643u
#define CFW_MSG_MAX   4096u

CFW_COLD __attribute__((noinline)) static int cfw_fresh(void *state, uint32_t size, uint32_t magic)
{
    uint32_t *marker = state;
    if (*marker == magic) {
        return 0;
    }
    for (uint8_t *p = state; size--;) {
        *p++ = 0;
    }
    *marker = magic;
    return 1;
}

typedef struct {
    uint32_t magic;
    uint16_t msg_len;
    uint16_t msg_total;
    uint16_t msg_crc;
    uint8_t  msg_active;
    uint8_t  msg_seq;
    uint16_t stream_msgs;
    uint16_t stream_errors;
    uint16_t stock_swallowed;
    uint8_t  last_status;
    uint8_t  asset_count;
    uint32_t arena;
    uint32_t arena_used;
    uint32_t arena_size;
    uint16_t done_total;
    uint16_t done_crc;
    uint8_t  done_records;
    uint8_t  done_valid;
    uint8_t  done_status;
    uint8_t  msg_lz4;
} cfw_ctx;

#define CFW_ARENA_MAX    (48u * 1024u)
#define CFW_ARENA_MIN    (8u * 1024u)
#define CFW_ASSET_MAX    56u
enum { CFW_ASSET_1BPP = 0, CFW_ASSET_4BPP = 1, CFW_ASSET_STRING = 2, CFW_ASSET_PATH = 3 };

typedef struct {
    uint16_t id;
    uint8_t  kind;
    uint8_t  open;
    uint16_t w, h;
    uint32_t bytes;
    uint32_t offset;
} cfw_asset;

static cfw_asset *cfw_assets(void)
{
    return (cfw_asset *)(FW_CFW_RAM + sizeof(cfw_ctx) + CFW_MSG_MAX);
}

#define CFW_JOURNAL_MAX 10u
enum { CFW_JOURNAL_OBJ_PUT = 1, CFW_JOURNAL_OBJ_DROP = 2, CFW_JOURNAL_OBJ_DROP_ALL = 3,
       CFW_JOURNAL_ASSET_PUT = 4, CFW_JOURNAL_ASSET_CLEAR = 5 };
typedef struct {
    uint16_t revision, id, version;
    uint8_t  kind, pad;
} cfw_journal_entry;
typedef struct {
    uint32_t magic;
    uint8_t  head, count;
    uint16_t revision;
    cfw_journal_entry items[CFW_JOURNAL_MAX];
} cfw_journal;
#define CFW_JOURNAL_MAGIC 0x314e524au
_Static_assert(sizeof(cfw_ctx) + CFW_MSG_MAX + CFW_ASSET_MAX * sizeof(cfw_asset) + sizeof(cfw_journal) <= FW_CFW_RAM_SIZE,
               "first CFW RAM region: context, message buffer, asset directory and the journal");

CFW_COLD static cfw_journal *cfw_journal_state(void)
{
    cfw_journal *j = (cfw_journal *)(FW_CFW_RAM + sizeof(cfw_ctx) + CFW_MSG_MAX + CFW_ASSET_MAX * sizeof(cfw_asset));
    cfw_fresh(j, sizeof *j, CFW_JOURNAL_MAGIC);
    return j;
}

CFW_COLD static void cfw_journal_note(uint8_t kind, uint16_t id, uint16_t version)
{
    cfw_journal *j = cfw_journal_state();
    cfw_journal_entry *e = &j->items[j->head];
    e->revision = ++j->revision;
    e->kind = kind;
    e->id = id;
    e->version = version;
    j->head = (uint8_t)((j->head + 1) % CFW_JOURNAL_MAX);
    if (j->count < CFW_JOURNAL_MAX) {
        j->count++;
    }
}

static cfw_asset *cfw_asset_find(cfw_ctx *c, uint16_t id)
{
    cfw_asset *a = cfw_assets();
    for (uint32_t i = 0; i < c->asset_count; i++) {
        if (a[i].id == id) {
            return &a[i];
        }
    }
    return 0;
}

static uint8_t *cfw_asset_bytes(cfw_ctx *c, const cfw_asset *a)
{
    return FW_PTR_OF(c->arena) + a->offset;
}

static uint32_t cfw_asset_expected(const cfw_asset *a)
{
    if (a->kind == CFW_ASSET_1BPP) {
        return ((a->w + 7u) / 8u) * a->h;
    }
    if (a->kind == CFW_ASSET_4BPP) {
        return (a->w / 2u) * a->h;
    }
    return a->bytes;
}

__attribute__((noinline)) static cfw_ctx *cfw_context(void)
{
    cfw_ctx *c = (cfw_ctx *)FW_CFW_RAM;
    cfw_fresh(c, sizeof *c, CFW_CTX_MAGIC);
    return c;
}

static uint8_t *cfw_msg_buf(void)
{
    return FW_CFW_RAM + sizeof(cfw_ctx);
}

static uint16_t cfw_crc16(const uint8_t *p, uint32_t n)
{
    static const uint16_t nibble[16] = { 0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50a5, 0x60c6, 0x70e7,
                                         0x8108, 0x9129, 0xa14a, 0xb16b, 0xc18c, 0xd1ad, 0xe1ce, 0xf1ef };
    uint32_t crc = 0xFFFF;
    for (uint32_t i = 0; i < n; i++) {
        crc = (crc << 4) ^ nibble[((crc >> 12) ^ (p[i] >> 4)) & 15u];
        crc = (crc << 4) ^ nibble[((crc >> 12) ^ p[i]) & 15u];
    }
    return (uint16_t)crc;
}

typedef struct {
    const uint8_t *p, *end;
    uint32_t run;
    uint8_t  repeat;
    uint8_t  value;
    uint8_t  error;
} cfw_rle;

CFW_COLD static void cfw_rle_init(cfw_rle *r, const uint8_t *p, uint32_t n)
{
    r->p = p;
    r->end = p + n;
    r->run = 0;
    r->repeat = 0;
    r->value = 0;
    r->error = 0;
}

CFW_COLD static uint8_t cfw_rle_next(cfw_rle *r)
{
    while (r->run == 0) {
        if (r->p >= r->end) {
            r->error = 1;
            return 0;
        }
        uint8_t n = *r->p++;
        if (n < 128) {
            r->run = n + 1u;
            r->repeat = 0;
        } else if (n > 128) {
            if (r->p >= r->end) {
                r->error = 1;
                return 0;
            }
            r->run = 257u - n;
            r->repeat = 1;
            r->value = *r->p++;
        }
    }
    r->run--;
    if (r->repeat) {
        return r->value;
    }
    if (r->p >= r->end) {
        r->error = 1;
        return 0;
    }
    return *r->p++;
}

#define CFW_BLIT_1BPP   0x01u
#define CFW_FLAG_FLUSH  0x02u
#define CFW_FLAG_DIRTY  0x04u
#define CFW_BLIT_RLE    0x04u
#define CFW_BLIT_LEVEL(f) (((f) >> 4) ? ((f) >> 4) : 0xFu)

typedef struct {
    uint32_t x0, y0, w, h;
} cfw_rect;

typedef uint32_t __attribute__((may_alias)) cfw_word;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

CFW_COLD static int cfw_parse_rect(const uint8_t *p, cfw_rect *r, uint32_t y_lo, uint32_t y_hi)
{
    r->x0 = rd16(p);
    r->y0 = rd16(p + 2);
    r->w = rd16(p + 4);
    r->h = rd16(p + 6);
    if ((r->x0 | r->w) & 1u || r->w == 0 || r->h == 0) {
        return 0;
    }
    if (r->x0 + r->w > FW_FRAME_WIDTH || r->y0 < y_lo || r->y0 + r->h > y_hi) {
        return 0;
    }
    return 1;
}

static uint8_t *cfw_panel(void)
{
    return FW_GET_STATE() + FW_PANEL_OFFSET;
}

#define CFW_CANVAS_H 380u
#define CFW_ANIM_MAX    20u
#define CFW_ANIM_VALUES 13u
#define CFW_ANIM_GLIDES 11u
#define CFW_ANIM_LEVEL_BIT 0x100u
#define CFW_ANIM_WIDTH_BIT 0x200u
#define CFW_ANIM_ROTATE_BITS 0x1C00u
#define CFW_EASE_CURVE 0x80u
typedef struct {
    uint16_t id, mask;
    uint32_t start;
    uint16_t dur;
    uint8_t  easing, pad;
    uint8_t  curve[4];
    int16_t  from[CFW_ANIM_GLIDES], to[CFW_ANIM_GLIDES];
} cfw_anim;

#define CFW_DIRTY_BANDS 8u
#define CFW_BAND_GAP 8u
typedef struct { uint16_t x0, y0, x1, y1; } cfw_span;

typedef struct {
    uint32_t magic;
    uint8_t  active;
    uint8_t  period_ms;
    uint8_t  count;
    uint8_t  ticking;
    uint32_t ticks;
    uint32_t full_pushes;
    uint16_t clip_y0, clip_y1;
    uint16_t band;
    uint8_t  window;
    uint8_t  repush;
    uint16_t render_errors;
    uint16_t frame_ms;
    uint32_t ticked;
    uint32_t dark_time;
    cfw_span dirty[CFW_DIRTY_BANDS];
    uint32_t dirty_whole;
    cfw_anim items[CFW_ANIM_MAX];
} cfw_anims;
#define CFW_ANIM_MAGIC 0x344d4e41u
static cfw_anims *cfw_animation(void);

static int32_t cfw_band(void)
{
    return cfw_animation()->band;
}

static uint32_t cfw_clock(void)
{
    return FW_TICKS32() >> 5;
}

static uint32_t cfw_clock_since(uint32_t now, uint32_t since)
{
    return (now - since) & 0x7FFFFFFu;
}

CFW_COLD static void cfw_tweens_wait(cfw_anims *a, uint32_t since)
{
    a->dark_time += cfw_clock_since(cfw_clock(), since);
}

static uint8_t *cfw_row(uint8_t *panel, uint32_t y, uint32_t x)
{
    uintptr_t frame = (uintptr_t)FW_FRAME_OF(panel);
    return (uint8_t *)(frame + (uintptr_t)(((int32_t)y - cfw_band()) * (int32_t)FW_FRAME_STRIDE) + x / 2);
}

typedef struct {
    uint32_t magic;
    int16_t  dx, dy;
    uint16_t flushes;
    uint16_t pad;
} cfw_view;
#define CFW_VIEW_MAGIC 0x32574556u
#define CFW_VIEW_DX_MAX 24
#define CFW_VIEW_DY_MAX 480
static cfw_view *cfw_view_state(void);

static void cfw_view_shift(uint8_t *frame, const cfw_rect *r, int dx, int *px0, int *px1, int undo)
{
    int shift = dx / 2;
    int a = shift < 0 ? -shift : shift;
    int x0 = (int)r->x0, x1 = (int)(r->x0 + r->w);
    int p0 = x0 == 0 ? 0 : x0 + dx, p1 = x1 == FW_FRAME_WIDTH ? FW_FRAME_WIDTH : x1 + dx;
    if (p0 < 0) p0 = 0;
    if (p1 > FW_FRAME_WIDTH) p1 = FW_FRAME_WIDTH;
    *px0 = p0;
    *px1 = p1;
    if (p1 <= p0) {
        return;
    }
    int b0 = p0 / 2, b1 = p1 / 2;
    int src_lo = b0 - shift, src_hi = b1 - shift;
    if (src_lo < 0) src_lo = 0;
    if (src_hi > FW_FRAME_STRIDE) src_hi = FW_FRAME_STRIDE;
    int n = src_hi - src_lo, d_lo = src_lo + shift;
    uint8_t *save = FW_CFW_RAM3;
    for (uint32_t y = 0; y < r->h; y++) {
        uint8_t *row = frame + (r->y0 + y) * FW_FRAME_STRIDE;
        uint8_t *keep = save + y * 2 * a;
        uint32_t k = 0;
        if (!undo) {
            for (int j = b0; j < b1; j++) {
                if (j < src_lo || j >= src_hi) keep[k++] = row[j];
            }
            if (n > 0) {
                if (shift > 0) { for (int i = n; i-- > 0;) row[d_lo + i] = row[src_lo + i]; }
                else           { for (int i = 0; i < n; i++) row[d_lo + i] = row[src_lo + i]; }
            }
            for (int j = b0; j < b1; j++) {
                if (j < d_lo || j >= d_lo + n) row[j] = 0;
            }
        } else {
            if (n > 0) {
                if (shift > 0) { for (int i = 0; i < n; i++) row[src_lo + i] = row[d_lo + i]; }
                else           { for (int i = n; i-- > 0;) row[src_lo + i] = row[d_lo + i]; }
            }
            for (int j = b0; j < b1; j++) {
                if (j < src_lo || j >= src_hi) row[j] = keep[k++];
            }
        }
    }
}

static uint8_t cfw_flush(uint8_t *panel, const cfw_rect *r)
{
    if (*(int *)(panel + FW_PANEL_POWERED) == 0) {
        return CFW_PANEL_OFF;
    }
    cfw_view *v = cfw_view_state();
    v->flushes++;
    int band = cfw_band();
    int col = *(int *)(panel + FW_PANEL_COL_OFFSET);
    int row = *(int *)(panel + FW_PANEL_ROW_OFFSET) + v->dy;
    // external(Even G1 firmware): the driver masks row addresses to nine bits, so an off-panel row wraps around.
    int y0 = (int)r->y0, y1 = (int)(r->y0 + r->h - 1);
    if (y0 < band) y0 = band;
    if (y1 >= band + FW_FRAME_HEIGHT) y1 = band + FW_FRAME_HEIGHT - 1;
    if (y0 + row < 0) y0 = -row;
    if (y1 + row >= FW_PANEL_MEM_ROWS) y1 = FW_PANEL_MEM_ROWS - 1 - row;
    if (y0 > y1) return CFW_OK;
    cfw_rect b = { r->x0, (uint32_t)(y0 - band), r->w, (uint32_t)(y1 - y0 + 1) };
    // external(Even G1 firmware): the push sends (x1 - x0) / 2 bytes per row, so x1 is exclusive while y1 is inclusive.
    uint8_t *frame = FW_FRAME_OF(panel);
    int px0 = (int)r->x0, px1 = (int)(r->x0 + r->w), rc = 0;
    FW_LCD_LOCK(-1);
    if (v->dx) {
        cfw_view_shift(frame, &b, v->dx, &px0, &px1, 0);
    }
    if (px1 > px0) {
        rc = FW_REFLASH_FB(col, row + band, px0, (int)b.y0, px1, (int)(b.y0 + b.h - 1));
    }
    if (v->dx) {
        cfw_view_shift(frame, &b, v->dx, &px0, &px1, 1);
    }
    FW_LCD_UNLOCK();
    return rc < 0 ? CFW_PANEL_OFF : CFW_OK;
}

static uint8_t cfw_blit_from(const uint8_t *hdr, const uint8_t *px, uint32_t px_len, uint32_t stride, uint32_t skip)
{
    cfw_rect r;
    cfw_rle rle;
    uint8_t flags = hdr[0];
    cfw_anims *an = cfw_animation();
    if (!cfw_parse_rect(hdr + 1, &r, an->clip_y0, an->clip_y1)) {
        return CFW_BAD_RECT;
    }
    if (!stride) {
        stride = (flags & CFW_BLIT_1BPP) ? (r.w + 7) / 8 : r.w / 2;
    }
    if (!(flags & CFW_BLIT_RLE) && px_len < stride * r.h) {
        return CFW_BAD_LENGTH;
    }
    cfw_rle_init(&rle, px, px_len);
    uint8_t *panel = cfw_panel();
    uint8_t level = (uint8_t)CFW_BLIT_LEVEL(flags);
    uint8_t row[FW_FRAME_STRIDE];
    for (uint32_t y = 0; y < r.h; y++) {
        const uint8_t *src = px + y * stride;
        if (flags & CFW_BLIT_RLE) {
            for (uint32_t i = 0; i < stride; i++) {
                row[i] = cfw_rle_next(&rle);
            }
            if (rle.error) {
                return CFW_BAD_RLE;
            }
            src = row;
        }
        uint8_t *dst = cfw_row(panel, r.y0 + y, r.x0);
        if (flags & CFW_BLIT_1BPP) {
            for (uint32_t x = 0; x < r.w; x += 2) {
                uint32_t sx = x + skip;
                uint8_t bits = src[sx / 8] >> (6 - (sx & 7));
                dst[x / 2] = (uint8_t)(((bits & 2) ? level << 4 : 0) | ((bits & 1) ? level : 0));
            }
        } else {
            for (uint32_t i = 0; i < r.w / 2; i++) {
                dst[i] = src[skip / 2 + i];
            }
        }
    }
    return (flags & CFW_FLAG_FLUSH) ? cfw_flush(panel, &r) : CFW_OK;
}

CFW_COLD static uint8_t cfw_blit(const uint8_t *p, uint32_t n)
{
    if (n < 9) {
        return CFW_BAD_LENGTH;
    }
    return cfw_blit_from(p, p + 9, n - 9, 0, 0);
}

CFW_COLD static uint8_t cfw_fill(const uint8_t *p, uint32_t n)
{
    cfw_rect r;
    if (n < 10) {
        return CFW_BAD_LENGTH;
    }
    if (!cfw_parse_rect(p + 1, &r, 0, FW_FRAME_HEIGHT)) {
        return CFW_BAD_RECT;
    }
    uint8_t *panel = cfw_panel();
    uint8_t value = (uint8_t)((p[9] & 0xF) * 0x11);
    for (uint32_t y = 0; y < r.h; y++) {
        uint8_t *dst = cfw_row(panel, r.y0 + y, r.x0);
        for (uint32_t i = 0; i < r.w / 2; i++) {
            dst[i] = value;
        }
    }
    return (p[0] & CFW_FLAG_FLUSH) ? cfw_flush(panel, &r) : CFW_OK;
}

static uint8_t cfw_push(const cfw_rect *r);

CFW_COLD static uint8_t cfw_flush_cmd(const uint8_t *p, uint32_t n)
{
    cfw_rect r;
    if (n < 8) {
        return CFW_BAD_LENGTH;
    }
    if (!cfw_parse_rect(p, &r, 0, CFW_CANVAS_H)) {
        return CFW_BAD_RECT;
    }
    return cfw_push(&r);
}

CFW_COLD static void cfw_reply(uint8_t sub, uint8_t status, const uint8_t *body, uint32_t n)
{
    uint8_t buf[28];
    uint32_t i;
    if (n > sizeof buf - 3) {
        n = sizeof buf - 3;
    }
    buf[0] = CFW_SID;
    buf[1] = sub;
    buf[2] = status;
    for (i = 0; i < n; i++) {
        buf[3 + i] = body[i];
    }
    fw_send_fn send = FW_SEND_OF(FW_GET_CTX());
    send(buf, 3 + n);
}

CFW_COLD static void cfw_info(void)
{
    uint8_t *panel = cfw_panel();
    uint8_t body[14];
    uint32_t frame = *(uint32_t *)(panel + FW_PANEL_FRAME);
    int col = *(int *)(panel + FW_PANEL_COL_OFFSET);
    int row = *(int *)(panel + FW_PANEL_ROW_OFFSET);
    body[0] = *(int *)(panel + FW_PANEL_POWERED) != 0;
    body[1] = FW_MAX_PACKET - 1;
    body[2] = (uint8_t)col;
    body[3] = (uint8_t)(col >> 8);
    body[4] = (uint8_t)row;
    body[5] = (uint8_t)(row >> 8);
    for (int i = 0; i < 4; i++) {
        body[6 + i] = (uint8_t)(frame >> (8 * i));
    }
    body[10] = (uint8_t)(FW_FRAME_WIDTH >> 2);
    body[11] = FW_FRAME_HEIGHT;
    body[12] = (uint8_t)CFW_CANVAS_H;
    body[13] = (uint8_t)(CFW_CANVAS_H >> 8);
    cfw_reply(CFW_INFO, CFW_OK, body, sizeof body);
}

static void cfw_panel_up(uint8_t *panel, int now);
static void cfw_panel_hold(int hold);

CFW_COLD static void cfw_panel_cmd(const uint8_t *p, uint32_t n)
{
    uint8_t *state = FW_GET_STATE();
    uint8_t body[2];
    if (n < 1) {
        cfw_reply(CFW_PANEL, CFW_BAD_LENGTH, 0, 0);
        return;
    }
    if (p[0] == 1) {
        FW_SYSTEM_RESUME(state);
    } else if (p[0] == 0) {
        FW_SYSTEM_SUSPEND(state);
    } else if (p[0] == 2) {
        FW_PANEL_CB_OF(state + FW_PANEL_OFFSET, FW_PANEL_CB_ON)(state + FW_PANEL_OFFSET);
    } else if (p[0] == 3) {
        FW_PANEL_CB_OF(state + FW_PANEL_OFFSET, FW_PANEL_CB_OFF)(state + FW_PANEL_OFFSET);
    } else if (p[0] == 4) {
        FW_PANEL_CB_OF(state + FW_PANEL_OFFSET, FW_PANEL_CB_SUSPEND)(state + FW_PANEL_OFFSET);
    } else if (p[0] == 5) {
        FW_PANEL_CB_OF(state + FW_PANEL_OFFSET, FW_PANEL_CB_RESUME)(state + FW_PANEL_OFFSET);
    } else if (p[0] == 6) {
        FW_JBD_PANEL_SUSPEND(state + FW_PANEL_OFFSET);
        *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 0;
    } else if (p[0] == 7) {
        FW_JBD_PANEL_RESUME(state + FW_PANEL_OFFSET);
        *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 1;
    } else if (p[0] == 8 || p[0] == 9) {
        cfw_panel_hold(p[0] == 8);
    } else {
        cfw_reply(CFW_PANEL, CFW_BAD_COMMAND, 0, 0);
        return;
    }
    if ((0xA6u >> p[0]) & 1) {
        cfw_panel_up(state + FW_PANEL_OFFSET, 1);
    }
    body[0] = state[FW_STATE_POWER_OFFSET];
    body[1] = *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) != 0;
    cfw_reply(CFW_PANEL, CFW_OK, body, sizeof body);
}

#define CFW_PATH_MAX_EDGES 128u
#define CFW_PATH_HDR       4u
#define CFW_ANGLE_TURN     (360 * 16)
typedef struct { int32_t x0, y0, x1, y1; } cfw_edge;
typedef struct {
    cfw_edge edges[CFW_PATH_MAX_EDGES];
    int32_t  xs[CFW_PATH_MAX_EDGES];
    int8_t   winds[CFW_PATH_MAX_EDGES];
} cfw_vwork;
_Static_assert(sizeof(cfw_vwork) <= FW_CFW_RAM3_SIZE, "third CFW RAM region: the path edge workspace");

static cfw_vwork *cfw_vector_work(void)
{
    return (cfw_vwork *)FW_CFW_RAM3;
}

#define CFW_TEXT_CLEAR 0x01u
#define CFW_TEXT_MAX   240u
#define CFW_TEXT_ROWS  (CFW_CANVAS_H + 40u)
#define CFW_TEXT_SPARE 336u
_Static_assert(sizeof(cfw_vwork) + CFW_TEXT_ROWS * 4u + CFW_TEXT_SPARE <= FW_CFW_RAM3_SIZE,
               "third CFW RAM region: the path workspace, then the text row table and its scratch row");
#ifndef CFW_TEXT_TABLE
#define CFW_TEXT_TABLE ((uint8_t **)(FW_CFW_RAM3 + sizeof(cfw_vwork)))
#endif

static uint8_t cfw_text(const uint8_t *p, uint32_t n)
{
    static const uint8_t cell_rows[3] = { 27, 32, 39 };
    char text[CFW_TEXT_MAX + 1];
    if (n < 12) {
        return CFW_BAD_LENGTH;
    }
    uint8_t font = p[0], flags = p[1];
    int32_t x0 = rd16(p + 2), y0 = (int16_t)rd16(p + 4), x1 = rd16(p + 6), y1 = (int16_t)rd16(p + 8);
    uint32_t lines = p[10];
    uint32_t len = n - 11;
    if (font > 2) {
        return CFW_BAD_FONT;
    }
    if (len == 0 || len > CFW_TEXT_MAX) {
        return CFW_BAD_LENGTH;
    }
    if ((x0 | x1) & 1 || x0 >= x1 || x1 > FW_FRAME_WIDTH || y0 >= y1 || lines == 0 || y1 - y0 > (int32_t)CFW_CANVAS_H ||
        ((flags & (CFW_TEXT_CLEAR | CFW_FLAG_FLUSH)) && (y0 < 0 || y1 + cell_rows[font] > FW_FRAME_HEIGHT))) {
        return CFW_BAD_RECT;
    }
    for (uint32_t i = 0; i < len; i++) {
        text[i] = (char)p[11 + i];
    }
    text[len] = 0;
    uint8_t *panel = cfw_panel();
    cfw_rect box = { (uint32_t)x0, (uint32_t)y0, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0 + 1) };
    if (flags & CFW_TEXT_CLEAR) {
        for (uint32_t y = 0; y < box.h; y++) {
            uint8_t *dst = cfw_row(panel, box.y0 + y, box.x0);
            for (uint32_t i = 0; i < box.w / 2; i++) {
                dst[i] = 0;
            }
        }
    }
    cfw_anims *an = cfw_animation();
    uint8_t **rows = CFW_TEXT_TABLE;
    uint8_t *spare = (uint8_t *)(rows + CFW_TEXT_ROWS);
    uint8_t *base = cfw_row(panel, 0, 0);
    for (uint32_t e = 0; e < CFW_TEXT_ROWS; e++) {
        int32_t c = y0 + (int32_t)e;
        rows[e] = (c >= an->clip_y0 && c < an->clip_y1) ? base + c * (int32_t)FW_FRAME_STRIDE : spare;
    }
    FW_GUI_SET_ROWS(rows);
    FW_GUI_MANUAL_FLUSH();
    FW_GUI_UTF_DRAW(0, text, font, (int)x0, 0, (int)x1, (int)(y1 - y0), lines, 0, 0, 0, 0);
    FW_GUI_SET_ROWS(panel + FW_PANEL_ROWS);
    return (flags & CFW_FLAG_FLUSH) ? cfw_flush(panel, &box) : CFW_OK;
}

static int cv_compile(cfw_vwork *w, const uint8_t *src, uint32_t len);

CFW_COLD static uint8_t cfw_asset_put(const uint8_t *p, uint32_t n)
{
    cfw_ctx *c = cfw_context();
    if (n < 8) {
        return CFW_BAD_LENGTH;
    }
    uint16_t id = rd16(p);
    uint8_t kind = p[2], flags = p[3];
    uint32_t w = rd16(p + 4), h = rd16(p + 6);
    const uint8_t *data = p + 8;
    uint32_t len = n - 8;
    if (kind > CFW_ASSET_PATH || (kind == CFW_ASSET_PATH && ((flags & 1u) || w > 1))) {
        return CFW_BAD_ASSET;
    }
    if (kind <= CFW_ASSET_4BPP && (w == 0 || h == 0 || (w & 1u) || w > FW_FRAME_WIDTH || h > CFW_CANVAS_H)) {
        return CFW_BAD_RECT;
    }
    int edges = 0;
    if (kind == CFW_ASSET_PATH) {
        edges = cv_compile(cfw_vector_work(), data, len);
        if (edges < 0) {
            return CFW_BAD_ASSET;
        }
        len = CFW_PATH_HDR + 16u * (uint32_t)edges;
    }
    if (!c->arena) {
        // external(Even G1 firmware): the 64 KB frame buffer and the upload queue share this heap.
        void *arena = 0;
        uint32_t size = CFW_ARENA_MAX;
        while (!arena && size >= CFW_ARENA_MIN) {
            arena = FW_MALLOC(size);
            if (!arena) {
                size -= 8u * 1024u;
            }
        }
        if (!arena) {
            return CFW_NO_MEMORY;
        }
        c->arena = FW_ADDR_OF(arena);
        c->arena_size = size;
        c->arena_used = 0;
        c->asset_count = 0;
    }
    cfw_asset *a = cfw_asset_find(c, id);
    if (flags & 1u) {
        if (!a || !a->open || a->kind != kind || a->w != w || a->h != h) {
            return CFW_BAD_ASSET;
        }
    } else {
        if (a) {
            cfw_asset *last = &cfw_assets()[c->asset_count - 1];
            if (a == last) {
                c->arena_used = a->offset;
            }
            for (cfw_asset *q = a; q < last; q++) {
                *q = q[1];
            }
            c->asset_count--;
        }
        if (c->asset_count >= CFW_ASSET_MAX) {
            return CFW_NO_MEMORY;
        }
        if (c->asset_count) {
            cfw_assets()[c->asset_count - 1].open = 0;
        }
        a = &cfw_assets()[c->asset_count++];
        a->id = id;
        a->kind = kind;
        a->open = 1;
        a->w = (uint16_t)w;
        a->h = (uint16_t)h;
        a->bytes = 0;
        a->offset = c->arena_used;
    }
    uint32_t limit = (kind == CFW_ASSET_STRING) ? CFW_TEXT_MAX : cfw_asset_expected(a);
    if (kind != CFW_ASSET_PATH && a->bytes + len > limit) {
        return CFW_BAD_ASSET;
    }
    if (c->arena_used + len > c->arena_size) {
        return CFW_NO_MEMORY;
    }
    uint8_t *dst = cfw_asset_bytes(c, a) + a->bytes;
    if (kind == CFW_ASSET_PATH) {
        const cfw_vwork *vw = cfw_vector_work();
        dst[0] = (uint8_t)edges; dst[1] = (uint8_t)(edges >> 8); dst[2] = (uint8_t)w; dst[3] = 0;
        for (int i = 0; i < edges; i++) {
            const int32_t *c4 = &vw->edges[i].x0;
            for (int k = 0; k < 4; k++) {
                uint32_t v = (uint32_t)c4[k];
                dst[CFW_PATH_HDR + 16 * i + 4 * k] = (uint8_t)v;
                dst[CFW_PATH_HDR + 16 * i + 4 * k + 1] = (uint8_t)(v >> 8);
                dst[CFW_PATH_HDR + 16 * i + 4 * k + 2] = (uint8_t)(v >> 16);
                dst[CFW_PATH_HDR + 16 * i + 4 * k + 3] = (uint8_t)(v >> 24);
            }
        }
        a->open = 0;
    } else {
        for (uint32_t i = 0; i < len; i++) {
            dst[i] = data[i];
        }
    }
    a->bytes += len;
    c->arena_used += len;
    if (kind <= CFW_ASSET_4BPP && a->bytes == limit) {
        a->open = 0;
    }
    if (!(flags & 1u)) {
        cfw_journal_note(CFW_JOURNAL_ASSET_PUT, id, (uint16_t)kind);
    }
    return CFW_OK;
}

CFW_COLD static uint8_t cfw_asset_draw(const uint8_t *p, uint32_t n)
{
    cfw_ctx *c = cfw_context();
    uint8_t hdr[9];
    if (n < 7) {
        return CFW_BAD_LENGTH;
    }
    cfw_asset *a = c->arena ? cfw_asset_find(c, rd16(p)) : 0;
    if (!a) {
        return CFW_NO_ASSET;
    }
    if (a->kind == CFW_ASSET_STRING || a->bytes != cfw_asset_expected(a)) {
        return CFW_BAD_ASSET;
    }
    hdr[0] = (uint8_t)((p[2] & 0xF2u) | (a->kind == CFW_ASSET_1BPP ? CFW_BLIT_1BPP : 0));
    hdr[1] = p[3]; hdr[2] = p[4]; hdr[3] = p[5]; hdr[4] = p[6];
    hdr[5] = (uint8_t)a->w; hdr[6] = (uint8_t)(a->w >> 8);
    hdr[7] = (uint8_t)a->h; hdr[8] = (uint8_t)(a->h >> 8);
    return cfw_blit_from(hdr, cfw_asset_bytes(c, a), a->bytes, 0, 0);
}

CFW_COLD static uint8_t cfw_asset_text(const uint8_t *p, uint32_t n)
{
    cfw_ctx *c = cfw_context();
    uint8_t packet[11 + CFW_TEXT_MAX];
    if (n < 13) {
        return CFW_BAD_LENGTH;
    }
    cfw_asset *a = c->arena ? cfw_asset_find(c, rd16(p)) : 0;
    if (!a) {
        return CFW_NO_ASSET;
    }
    if (a->kind != CFW_ASSET_STRING || a->bytes == 0) {
        return CFW_BAD_ASSET;
    }
    for (uint32_t i = 0; i < 11; i++) {
        packet[i] = p[2 + i];
    }
    const uint8_t *str = cfw_asset_bytes(c, a);
    for (uint32_t i = 0; i < a->bytes; i++) {
        packet[11 + i] = str[i];
    }
    return cfw_text(packet, 11 + a->bytes);
}

CFW_COLD static uint8_t cfw_asset_clear(void)
{
    cfw_ctx *c = cfw_context();
    c->asset_count = 0;
    c->arena_used = 0;
    cfw_journal_note(CFW_JOURNAL_ASSET_CLEAR, 0, 0);
    return CFW_OK;
}

CFW_COLD static void cfw_asset_info(void)
{
    cfw_ctx *c = cfw_context();
    uint8_t body[10];
    body[0] = c->asset_count;
    body[1] = CFW_ASSET_MAX;
    body[2] = (uint8_t)c->arena_used; body[3] = (uint8_t)(c->arena_used >> 8); body[4] = (uint8_t)(c->arena_used >> 16);
    body[5] = (uint8_t)(c->arena_size >> 10);
    body[6] = c->arena != 0;
    body[7] = (uint8_t)(c->arena >> 8); body[8] = (uint8_t)(c->arena >> 16); body[9] = (uint8_t)(c->arena >> 24);
    cfw_reply(CFW_ASSET_INFO, CFW_OK, body, sizeof body);
}

#define CFW_SHAPE_RECORD 20u
#define CFW_SHAPE_PARAMS 8u
enum { CFW_SHAPE_LINE = 1, CFW_SHAPE_RECT = 2, CFW_SHAPE_RECT_FILL = 3, CFW_SHAPE_CIRCLE = 4,
       CFW_SHAPE_CIRCLE_FILL = 5, CFW_SHAPE_TRI = 6, CFW_SHAPE_TRI_FILL = 7, CFW_SHAPE_QUAD = 8,
       CFW_SHAPE_QUAD_FILL = 9, CFW_SHAPE_BEZIER2 = 10, CFW_SHAPE_BEZIER3 = 11, CFW_SHAPE_ARC = 12,
       CFW_SHAPE_PIE = 13, CFW_SHAPE_IMAGE = 14, CFW_SHAPE_TEXT = 15 };
#define CFW_Q4           16
#define CFW_COORD_MAX    1023
#define CFW_COORD_MIN    (-1024)
#define CFW_DIM_MAX      2047
#define CFW_POLY_MAX     8u
#define CFW_BEZIER_SEGS  16u
#define CFW_ARC_MAX_SEGS 72u

typedef struct {
    uint8_t *frame;
    int32_t  y0, y1;
} cfw_raster;

typedef struct {
    uint8_t type, color, width;
    int16_t p[CFW_SHAPE_PARAMS];
} cfw_shape;

static int16_t rd16s(const uint8_t *p)
{
    return (int16_t)rd16(p);
}

static uint32_t cfw_shape_mask(uint8_t type)
{
    switch (type) {
    case CFW_SHAPE_LINE: return 0x0Fu;
    case CFW_SHAPE_RECT: case CFW_SHAPE_RECT_FILL: case CFW_SHAPE_ARC: case CFW_SHAPE_PIE: return 0x1Fu;
    case CFW_SHAPE_CIRCLE: case CFW_SHAPE_CIRCLE_FILL: return 0x07u;
    case CFW_SHAPE_TRI: case CFW_SHAPE_TRI_FILL: case CFW_SHAPE_BEZIER2: return 0x3Fu;
    case CFW_SHAPE_QUAD: case CFW_SHAPE_QUAD_FILL: case CFW_SHAPE_BEZIER3: return 0xFFu;
    case CFW_SHAPE_IMAGE: return 0x03u;
    case CFW_SHAPE_TEXT:  return 0x0Fu;
    default: return 0;
    }
}

static uint8_t *cfw_asset_bytes(cfw_ctx *c, const cfw_asset *a);
static uint32_t cfw_asset_expected(const cfw_asset *a);
static uint8_t cfw_blit_from(const uint8_t *hdr, const uint8_t *px, uint32_t px_len, uint32_t stride, uint32_t skip);
static uint8_t cfw_asset_text(const uint8_t *p, uint32_t n);

static uint8_t cfw_draw_image(cfw_ctx *c, const cfw_asset *a, int32_t x, int32_t y, uint8_t level)
{
    cfw_anims *an = cfw_animation();
    uint8_t buf[9];
    if (a->kind > CFW_ASSET_4BPP || a->bytes != cfw_asset_expected(a)) {
        return CFW_BAD_ASSET;
    }
    x &= ~1;
    int32_t r0 = an->clip_y0 > y ? an->clip_y0 - y : 0;
    int32_t r1 = an->clip_y1 < y + a->h ? an->clip_y1 - y : a->h;
    int32_t c0 = x < 0 ? -x : 0;
    int32_t c1 = x + a->w > FW_FRAME_WIDTH ? FW_FRAME_WIDTH - x : a->w;
    if (r0 >= r1 || c0 >= c1) {
        return CFW_OK;
    }
    uint32_t stride = a->kind == CFW_ASSET_1BPP ? (a->w + 7u) / 8u : a->w / 2u;
    int32_t left = x + c0, top = y + r0, cols = c1 - c0, rows = r1 - r0;
    buf[0] = (uint8_t)(((level & 0xF) << 4) | (a->kind == CFW_ASSET_1BPP ? CFW_BLIT_1BPP : 0));
    buf[1] = (uint8_t)left; buf[2] = (uint8_t)(left >> 8);
    buf[3] = (uint8_t)top; buf[4] = (uint8_t)(top >> 8);
    buf[5] = (uint8_t)cols; buf[6] = (uint8_t)(cols >> 8);
    buf[7] = (uint8_t)rows; buf[8] = (uint8_t)(rows >> 8);
    return cfw_blit_from(buf, cfw_asset_bytes(c, a) + (uint32_t)r0 * stride, (uint32_t)rows * stride, stride, (uint32_t)c0);
}

static void cfw_shape_draw_asset(const cfw_shape *s)
{
    cfw_ctx *c = cfw_context();
    uint8_t buf[13];
    if (s->type == CFW_SHAPE_IMAGE) {
        cfw_asset *a = c->arena ? cfw_asset_find(c, (uint16_t)s->p[2]) : 0;
        if (a) {
            cfw_draw_image(c, a, s->p[0], s->p[1], s->color);
        }
        return;
    }
    int x0 = s->p[0] & ~1, x1 = (s->p[0] + s->p[2]) & ~1, y1 = s->p[1] + s->p[3] - 1;
    buf[0] = (uint8_t)s->p[4]; buf[1] = (uint8_t)(s->p[4] >> 8);
    buf[2] = s->width; buf[3] = 0;
    buf[4] = (uint8_t)x0; buf[5] = (uint8_t)(x0 >> 8);
    buf[6] = (uint8_t)s->p[1]; buf[7] = (uint8_t)(s->p[1] >> 8);
    buf[8] = (uint8_t)x1; buf[9] = (uint8_t)(x1 >> 8);
    buf[10] = (uint8_t)y1; buf[11] = (uint8_t)(y1 >> 8);
    buf[12] = s->p[5] > 0 ? (uint8_t)s->p[5] : 1;
    cfw_asset_text(buf, 13);
}

static void cfw_shape_decode(const uint8_t *rec, cfw_shape *s)
{
    s->type = rec[0];
    s->color = (uint8_t)(rec[2] & 0xF);
    s->width = rec[3];
    for (uint32_t k = 0; k < CFW_SHAPE_PARAMS; k++) {
        s->p[k] = rd16s(rec + 4 + 2 * k);
    }
}

static uint32_t cfw_isqrt(uint32_t v)
{
    uint32_t res = 0;
    uint32_t bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= res + bit) {
            v -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

static int32_t cfw_div_floor(int32_t num, int32_t den)
{
    int32_t q = num / den;
    if ((num % den) != 0 && num < 0) q--;
    return q;
}

static int32_t cfw_clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void rs_pixel(const cfw_raster *r, int32_t x, int32_t y, uint8_t c)
{
    if (x < 0 || x >= FW_FRAME_WIDTH || y < r->y0 || y >= r->y1) return;
    uint8_t *b = r->frame + y * FW_FRAME_STRIDE + (x >> 1);
    *b = (x & 1) ? (uint8_t)((*b & 0xF0) | c) : (uint8_t)((*b & 0x0F) | (c << 4));
}

static void rs_hspan(const cfw_raster *r, int32_t x0, int32_t x1, int32_t y, uint8_t c)
{
    if (y < r->y0 || y >= r->y1 || x0 > x1 || x1 < 0 || x0 >= FW_FRAME_WIDTH) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= FW_FRAME_WIDTH) x1 = FW_FRAME_WIDTH - 1;
    uint8_t *row = r->frame + y * FW_FRAME_STRIDE;
    if (x0 & 1) {
        row[x0 >> 1] = (uint8_t)((row[x0 >> 1] & 0xF0) | c);
        x0++;
    }
    if (x0 > x1) return;
    if (!(x1 & 1)) {
        row[x1 >> 1] = (uint8_t)((row[x1 >> 1] & 0x0F) | (c << 4));
        x1--;
    }
    if (x0 > x1) return;
    uint8_t v = (uint8_t)(c * 0x11);
    for (int32_t i = x0 >> 1; i <= (x1 >> 1); i++) row[i] = v;
}

static void rs_fill_rect(const cfw_raster *r, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t c)
{
    if (w <= 0 || h <= 0) return;
    int32_t row0 = y < r->y0 ? r->y0 : y;
    int32_t row1 = y + h;
    if (row1 > r->y1) row1 = r->y1;
    for (int32_t row = row0; row < row1; row++) rs_hspan(r, x, x + w - 1, row, c);
}

static int32_t rs_chord_half(int32_t rad16, int32_t dy16)
{
    if (dy16 < 0) dy16 = -dy16;
    if (dy16 >= rad16) return -1;
    uint32_t rr = (uint32_t)rad16 * (uint32_t)rad16;
    uint32_t dd = (uint32_t)dy16 * (uint32_t)dy16;
    return (int32_t)cfw_isqrt(rr - dd);
}

static int rs_span_pixels(int32_t a16, int32_t b16, int32_t *first, int32_t *last)
{
    *first = cfw_div_floor(a16 + 7, CFW_Q4);
    *last = cfw_div_floor(b16 + 7, CFW_Q4) - 1;
    return *first <= *last;
}

static int rs_rrect_row(int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad,
                        int32_t row, int32_t *l, int32_t *rt)
{
    if (w <= 0 || h <= 0 || row < y || row >= y + h) return 0;
    int32_t maxr = (w < h ? w : h) / 2;
    if (rad > maxr) rad = maxr;
    if (rad < 0) rad = 0;
    *l = x;
    *rt = x + w - 1;
    if (rad == 0) return 1;
    int32_t dy16 = -1;
    if (row < y + rad)              dy16 = (y + rad - row) * CFW_Q4 - 8;
    else if (row >= y + h - rad)    dy16 = (row - (y + h - rad)) * CFW_Q4 + 8;
    if (dy16 < 0) return 1;
    int32_t half = rs_chord_half(rad * CFW_Q4, dy16);
    if (half < 0) return 0;
    int32_t first, last;
    int32_t a16 = x * CFW_Q4 + rad * CFW_Q4 - half;
    int32_t b16 = (x + w) * CFW_Q4 - rad * CFW_Q4 + half;
    if (!rs_span_pixels(a16, b16, &first, &last)) return 0;
    *l = first;
    *rt = last;
    return 1;
}

static void rs_rrect(const cfw_raster *r, int32_t x, int32_t y, int32_t w, int32_t h,
                     int32_t rad, int32_t wd, uint8_t c)
{
    if (w <= 0 || h <= 0) return;
    int inner = wd > 0 && w > 2 * wd && h > 2 * wd;
    int32_t row0 = y < r->y0 ? r->y0 : y;
    int32_t row1 = y + h;
    if (row1 > r->y1) row1 = r->y1;
    for (int32_t row = row0; row < row1; row++) {
        int32_t ol, orr, il, ir;
        if (!rs_rrect_row(x, y, w, h, rad, row, &ol, &orr)) continue;
        if (inner && rs_rrect_row(x + wd, y + wd, w - 2 * wd, h - 2 * wd, rad - wd, row, &il, &ir)) {
            rs_hspan(r, ol, il - 1, row, c);
            rs_hspan(r, ir + 1, orr, row, c);
        } else {
            rs_hspan(r, ol, orr, row, c);
        }
    }
}

static void rs_circle(const cfw_raster *r, int32_t cx, int32_t cy, int32_t rad, int32_t wd, uint8_t c)
{
    if (rad < 0) return;
    int32_t rad16 = rad * CFW_Q4 + 8;
    int32_t in16 = wd > 0 && rad > wd ? (rad - wd) * CFW_Q4 + 8 : -1;
    int32_t cx16 = cx * CFW_Q4 + 8;
    for (int32_t row = cy - rad; row <= cy + rad; row++) {
        if (row < r->y0 || row >= r->y1) continue;
        int32_t dy16 = (cy - row) * CFW_Q4;
        int32_t ho = rs_chord_half(rad16, dy16);
        if (ho < 0) continue;
        int32_t of, ol;
        if (!rs_span_pixels(cx16 - ho, cx16 + ho, &of, &ol)) continue;
        int32_t hi = in16 > 0 ? rs_chord_half(in16, dy16) : -1;
        int32_t inf, inl;
        if (hi > 0 && rs_span_pixels(cx16 - hi, cx16 + hi, &inf, &inl)) {
            rs_hspan(r, of, inf - 1, row, c);
            rs_hspan(r, inl + 1, ol, row, c);
        } else {
            rs_hspan(r, of, ol, row, c);
        }
    }
}

static void rs_fill_poly_q4(const cfw_raster *r, const int32_t *px, const int32_t *py, uint32_t n, uint8_t c)
{
    if (n < 3 || n > CFW_POLY_MAX) return;
    int32_t ymin = py[0], ymax = py[0];
    for (uint32_t i = 1; i < n; i++) {
        if (py[i] < ymin) ymin = py[i];
        if (py[i] > ymax) ymax = py[i];
    }
    int32_t row0 = cfw_div_floor(ymin, CFW_Q4);
    int32_t row1 = cfw_div_floor(ymax, CFW_Q4);
    if (row0 < r->y0) row0 = r->y0;
    if (row1 >= r->y1) row1 = r->y1 - 1;
    for (int32_t row = row0; row <= row1; row++) {
        int32_t yc = row * CFW_Q4 + 8;
        int32_t xs[CFW_POLY_MAX];
        uint32_t k = 0;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t j = (i + 1 == n) ? 0 : i + 1;
            int32_t ax = px[i], ay = py[i], bx = px[j], by = py[j];
            if (ay == by) continue;
            if (ay > by) {
                int32_t t = ax; ax = bx; bx = t;
                t = ay; ay = by; by = t;
            }
            if (yc < ay || yc >= by) continue;
            xs[k++] = ax + cfw_div_floor((yc - ay) * (bx - ax), by - ay);
        }
        for (uint32_t i = 1; i < k; i++) {
            int32_t v = xs[i];
            uint32_t j = i;
            while (j > 0 && xs[j - 1] > v) { xs[j] = xs[j - 1]; j--; }
            xs[j] = v;
        }
        for (uint32_t i = 0; i + 1 < k; i += 2) {
            int32_t first, last;
            if (rs_span_pixels(xs[i], xs[i + 1], &first, &last)) rs_hspan(r, first, last, row, c);
        }
    }
}

static void rs_hairline(const cfw_raster *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t c)
{
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int32_t dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int32_t sx = x0 < x1 ? 1 : -1;
    int32_t sy = y0 < y1 ? 1 : -1;
    int32_t err = dx - dy;
    for (;;) {
        rs_pixel(r, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int32_t e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

static void rs_line_q4(const cfw_raster *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t wd, uint8_t c)
{
    if (wd <= 1) {
        rs_hairline(r, cfw_div_floor(x0, CFW_Q4), cfw_div_floor(y0, CFW_Q4),
                    cfw_div_floor(x1, CFW_Q4), cfw_div_floor(y1, CFW_Q4), c);
        return;
    }
    int32_t dx = x1 - x0, dy = y1 - y0;
    uint32_t len = cfw_isqrt((uint32_t)(dx * dx) + (uint32_t)(dy * dy));
    int32_t hw = wd * 8;
    if (len == 0) {
        int32_t px[4] = { x0 - hw, x0 + hw, x0 + hw, x0 - hw };
        int32_t py[4] = { y0 - hw, y0 - hw, y0 + hw, y0 + hw };
        rs_fill_poly_q4(r, px, py, 4, c);
        return;
    }
    int32_t ex = dx * hw / (int32_t)len, ey = dy * hw / (int32_t)len;
    int32_t nx = -ey, ny = ex;
    int32_t px[4] = { x0 - ex + nx, x1 + ex + nx, x1 + ex - nx, x0 - ex - nx };
    int32_t py[4] = { y0 - ey + ny, y1 + ey + ny, y1 + ey - ny, y0 - ey - ny };
    rs_fill_poly_q4(r, px, py, 4, c);
}

static int32_t cfw_pix_q4(int32_t v)
{
    return v * CFW_Q4 + 8;
}

static void rs_line(const cfw_raster *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t wd, uint8_t c)
{
    rs_line_q4(r, cfw_pix_q4(x0), cfw_pix_q4(y0), cfw_pix_q4(x1), cfw_pix_q4(y1), wd, c);
}

static void rs_stroke_poly(const cfw_raster *r, const int32_t *px, const int32_t *py, uint32_t n, int32_t wd, uint8_t c)
{
    for (uint32_t i = 0; i < n; i++) {
        uint32_t j = (i + 1 == n) ? 0 : i + 1;
        rs_line(r, px[i], py[i], px[j], py[j], wd, c);
    }
}

static void rs_bezier2(const cfw_raster *r, int32_t x0, int32_t y0, int32_t cx, int32_t cy,
                       int32_t x1, int32_t y1, int32_t wd, uint8_t c)
{
    int32_t px = cfw_pix_q4(x0), py = cfw_pix_q4(y0);
    for (uint32_t i = 1; i <= CFW_BEZIER_SEGS; i++) {
        int32_t u = (int32_t)(CFW_BEZIER_SEGS - i), t = (int32_t)i;
        int32_t nx = (u * u * x0 + 2 * u * t * cx + t * t * x1) * CFW_Q4 / 256 + 8;
        int32_t ny = (u * u * y0 + 2 * u * t * cy + t * t * y1) * CFW_Q4 / 256 + 8;
        rs_line_q4(r, px, py, nx, ny, wd, c);
        px = nx; py = ny;
    }
}

static void rs_bezier3(const cfw_raster *r, int32_t x0, int32_t y0, int32_t ax, int32_t ay,
                       int32_t bx, int32_t by, int32_t x1, int32_t y1, int32_t wd, uint8_t c)
{
    int32_t px = cfw_pix_q4(x0), py = cfw_pix_q4(y0);
    for (uint32_t i = 1; i <= CFW_BEZIER_SEGS; i++) {
        int32_t u = (int32_t)(CFW_BEZIER_SEGS - i), t = (int32_t)i;
        int32_t uu = u * u, tt = t * t;
        int32_t nx = (uu * u * x0 + 3 * uu * t * ax + 3 * u * tt * bx + tt * t * x1) * CFW_Q4 / 4096 + 8;
        int32_t ny = (uu * u * y0 + 3 * uu * t * ay + 3 * u * tt * by + tt * t * y1) * CFW_Q4 / 4096 + 8;
        rs_line_q4(r, px, py, nx, ny, wd, c);
        px = nx; py = ny;
    }
}

static const uint16_t cfw_sin_q15[91] = {
    0, 572, 1144, 1715, 2286, 2856, 3425, 3993, 4560, 5126, 5690, 6252, 6813,
    7371, 7927, 8481, 9032, 9580, 10126, 10668, 11207, 11743, 12275, 12803, 13328, 13848,
    14365, 14876, 15384, 15886, 16384, 16877, 17364, 17847, 18324, 18795, 19261, 19720, 20174,
    20622, 21063, 21498, 21926, 22348, 22763, 23170, 23571, 23965, 24351, 24730, 25102, 25466,
    25822, 26170, 26510, 26842, 27166, 27482, 27789, 28088, 28378, 28660, 28932, 29197, 29452,
    29698, 29935, 30163, 30382, 30592, 30792, 30983, 31164, 31336, 31499, 31651, 31795, 31928,
    32052, 32166, 32270, 32365, 32449, 32524, 32588, 32643, 32688, 32723, 32748, 32763, 32767,
};

static int32_t cfw_sin_deg(int32_t a)
{
    a %= 360;
    if (a < 0) a += 360;
    int32_t sign = 1;
    if (a >= 180) { a -= 180; sign = -1; }
    if (a > 90) a = 180 - a;
    return sign * (int32_t)cfw_sin_q15[a];
}

static int32_t cfw_cos_deg(int32_t a)
{
    return cfw_sin_deg(a + 90);
}

static void rs_arc_point(int32_t cx, int32_t cy, int32_t rad, int32_t deg, int32_t *x, int32_t *y)
{
    int32_t r16 = rad * CFW_Q4;
    *x = cfw_pix_q4(cx) + ((r16 * cfw_cos_deg(deg) + 16384) >> 15);
    *y = cfw_pix_q4(cy) + ((r16 * cfw_sin_deg(deg) + 16384) >> 15);
}

static uint32_t rs_arc_segments(int32_t span)
{
    uint32_t n = (uint32_t)(span < 0 ? -span : span) / 6u + 1u;
    return n > CFW_ARC_MAX_SEGS ? CFW_ARC_MAX_SEGS : n;
}

static void rs_arc(const cfw_raster *r, int32_t cx, int32_t cy, int32_t rad, int32_t a0, int32_t a1, int32_t wd, uint8_t c)
{
    if (rad <= 0) return;
    int32_t span = cfw_clamp(a1 - a0, -360, 360);
    uint32_t n = rs_arc_segments(span);
    int32_t px, py;
    rs_arc_point(cx, cy, rad, a0, &px, &py);
    for (uint32_t i = 1; i <= n; i++) {
        int32_t nx, ny;
        rs_arc_point(cx, cy, rad, a0 + span * (int32_t)i / (int32_t)n, &nx, &ny);
        rs_line_q4(r, px, py, nx, ny, wd, c);
        px = nx; py = ny;
    }
}

static void rs_pie(const cfw_raster *r, int32_t cx, int32_t cy, int32_t rad, int32_t a0, int32_t a1, uint8_t c)
{
    if (rad <= 0) return;
    int32_t span = cfw_clamp(a1 - a0, -360, 360);
    if (span == 0) return;
    uint32_t n = rs_arc_segments(span);
    int32_t px[3], py[3];
    px[0] = cfw_pix_q4(cx);
    py[0] = cfw_pix_q4(cy);
    rs_arc_point(cx, cy, rad, a0, &px[1], &py[1]);
    for (uint32_t i = 1; i <= n; i++) {
        rs_arc_point(cx, cy, rad, a0 + span * (int32_t)i / (int32_t)n, &px[2], &py[2]);
        rs_fill_poly_q4(r, px, py, 3, c);
        px[1] = px[2];
        py[1] = py[2];
    }
}

static void cfw_shape_draw(const cfw_raster *r, const cfw_shape *s)
{
    int32_t p[CFW_SHAPE_PARAMS];
    for (uint32_t i = 0; i < CFW_SHAPE_PARAMS; i++) {
        p[i] = cfw_clamp(s->p[i], CFW_COORD_MIN, CFW_COORD_MAX);
    }
    uint8_t c = s->color;
    int32_t wd = s->width < 1 ? 1 : s->width;
    switch (s->type) {
    case CFW_SHAPE_IMAGE:
    case CFW_SHAPE_TEXT:
        cfw_shape_draw_asset(s);
        break;
    case CFW_SHAPE_LINE:
        rs_line(r, p[0], p[1], p[2], p[3], wd, c);
        break;
    case CFW_SHAPE_RECT:
    case CFW_SHAPE_RECT_FILL:
        rs_rrect(r, p[0], p[1], cfw_clamp(s->p[2], 0, CFW_DIM_MAX), cfw_clamp(s->p[3], 0, CFW_DIM_MAX),
                 cfw_clamp(s->p[4], 0, CFW_DIM_MAX), s->type == CFW_SHAPE_RECT ? wd : 0, c);
        break;
    case CFW_SHAPE_CIRCLE:
    case CFW_SHAPE_CIRCLE_FILL:
        rs_circle(r, p[0], p[1], cfw_clamp(p[2], 0, CFW_COORD_MAX), s->type == CFW_SHAPE_CIRCLE ? wd : 0, c);
        break;
    case CFW_SHAPE_TRI:
    case CFW_SHAPE_QUAD: {
        int32_t px[4] = { p[0], p[2], p[4], p[6] };
        int32_t py[4] = { p[1], p[3], p[5], p[7] };
        rs_stroke_poly(r, px, py, s->type == CFW_SHAPE_TRI ? 3u : 4u, wd, c);
        break;
    }
    case CFW_SHAPE_TRI_FILL:
    case CFW_SHAPE_QUAD_FILL: {
        uint32_t n = s->type == CFW_SHAPE_TRI_FILL ? 3u : 4u;
        int32_t px[4], py[4];
        for (uint32_t i = 0; i < n; i++) {
            px[i] = cfw_pix_q4(p[2 * i]);
            py[i] = cfw_pix_q4(p[2 * i + 1]);
        }
        rs_fill_poly_q4(r, px, py, n, c);
        break;
    }
    case CFW_SHAPE_BEZIER2:
        rs_bezier2(r, p[0], p[1], p[2], p[3], p[4], p[5], wd, c);
        break;
    case CFW_SHAPE_BEZIER3:
        rs_bezier3(r, p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], wd, c);
        break;
    case CFW_SHAPE_ARC:
        rs_arc(r, p[0], p[1], cfw_clamp(p[2], 0, CFW_COORD_MAX), p[3], p[4], wd, c);
        break;
    case CFW_SHAPE_PIE:
        rs_pie(r, p[0], p[1], cfw_clamp(p[2], 0, CFW_COORD_MAX), p[3], p[4], c);
        break;
    default:
        break;
    }
}

CFW_COLD __attribute__((noinline)) static int cfw_box_set(cfw_rect *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > FW_FRAME_WIDTH) x1 = FW_FRAME_WIDTH;
    if (y1 > (int32_t)CFW_CANVAS_H) y1 = CFW_CANVAS_H;
    r->w = 0;
    if (x0 < x1 && y0 < y1) {
        x0 &= ~1;
        x1 = (x1 + 1) & ~1;
        r->x0 = (uint32_t)x0; r->y0 = (uint32_t)y0; r->w = (uint32_t)(x1 - x0); r->h = (uint32_t)(y1 - y0);
    }
    return 1;
}

static int32_t cfw_stroke_margin(int32_t width)
{
    return width + 2;
}

static int cfw_shape_box(const cfw_shape *s, cfw_rect *r)
{
    uint32_t mask = cfw_shape_mask(s->type);
    int32_t x0, y0, x1, y1;
    int32_t m = cfw_stroke_margin(s->width);
    if (!mask) {
        return 0;
    }
    if (s->type == CFW_SHAPE_RECT || s->type == CFW_SHAPE_RECT_FILL || s->type == CFW_SHAPE_TEXT) {
        x0 = s->p[0]; y0 = s->p[1]; x1 = x0 + s->p[2]; y1 = y0 + s->p[3];
        m = 1;
    } else if (s->type == CFW_SHAPE_IMAGE) {
        cfw_ctx *c = cfw_context();
        cfw_asset *a = c->arena ? cfw_asset_find(c, (uint16_t)s->p[2]) : 0;
        if (!a) {
            return 0;
        }
        x0 = s->p[0]; y0 = s->p[1]; x1 = x0 + a->w; y1 = y0 + a->h;
        m = 0;
    } else if (s->type == CFW_SHAPE_CIRCLE || s->type == CFW_SHAPE_CIRCLE_FILL ||
               s->type == CFW_SHAPE_ARC || s->type == CFW_SHAPE_PIE) {
        int32_t rad = s->p[2] < 0 ? 0 : s->p[2];
        x0 = s->p[0] - rad; y0 = s->p[1] - rad; x1 = s->p[0] + rad + 1; y1 = s->p[1] + rad + 1;
    } else {
        x0 = y0 = 0x7FFF; x1 = y1 = -0x7FFF;
        for (uint32_t i = 0; i < CFW_SHAPE_PARAMS; i += 2) {
            if (!(mask & (1u << i))) continue;
            if (s->p[i] < x0) x0 = s->p[i];
            if (s->p[i] + 1 > x1) x1 = s->p[i] + 1;
            if (s->p[i + 1] < y0) y0 = s->p[i + 1];
            if (s->p[i + 1] + 1 > y1) y1 = s->p[i + 1] + 1;
        }
    }
    return cfw_box_set(r, x0 - m, y0 - m, x1 + m, y1 + m);
}

CFW_COLD static uint8_t cfw_shapes(const uint8_t *p, uint32_t n)
{
    if (n < 2) {
        return CFW_BAD_LENGTH;
    }
    uint8_t flags = p[0];
    uint32_t count = p[1];
    if (n - 2 < count * CFW_SHAPE_RECORD) {
        return CFW_BAD_LENGTH;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!cfw_shape_mask(p[2 + i * CFW_SHAPE_RECORD])) {
            return CFW_BAD_RECORD;
        }
    }
    uint8_t *panel = cfw_panel();
    cfw_anims *an = cfw_animation();
    cfw_raster r = { cfw_row(panel, 0, 0), an->clip_y0, an->clip_y1 };
    for (uint32_t i = 0; i < count; i++) {
        cfw_shape s;
        cfw_shape_decode(p + 2 + i * CFW_SHAPE_RECORD, &s);
        cfw_shape_draw(&r, &s);
    }
    if (flags & CFW_FLAG_FLUSH) {
        cfw_rect all = { 0, 0, FW_FRAME_WIDTH, FW_FRAME_HEIGHT };
        return cfw_flush(panel, &all);
    }
    return CFW_OK;
}

static int cv_edge(cfw_vwork *w, uint32_t *n, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (x0 == x1 && y0 == y1) return 1;
    if (*n >= CFW_PATH_MAX_EDGES) return 0;
    w->edges[*n].x0 = x0; w->edges[*n].y0 = y0; w->edges[*n].x1 = x1; w->edges[*n].y1 = y1;
    ++*n;
    return 1;
}

CFW_COLD static int cv_curve(cfw_vwork *w, uint32_t *n, const int32_t *p, uint32_t depth)
{
    int32_t ux = 3 * p[2] - 2 * p[0] - p[6], uy = 3 * p[3] - 2 * p[1] - p[7];
    int32_t vx = 3 * p[4] - 2 * p[6] - p[0], vy = 3 * p[5] - 2 * p[7] - p[1];
    if (ux >= -16 && ux <= 16 && uy >= -16 && uy <= 16 && vx >= -16 && vx <= 16 && vy >= -16 && vy <= 16) {
        return cv_edge(w, n, p[0], p[1], p[6], p[7]);
    }
    if (depth == 8) return 0;
    int32_t a[8], b[8];
    for (uint32_t k = 0; k < 2; k++) {
        int32_t ab = (p[k] + p[k + 2]) / 2, bc = (p[k + 2] + p[k + 4]) / 2, cd = (p[k + 4] + p[k + 6]) / 2;
        int32_t abc = (ab + bc) / 2, bcd = (bc + cd) / 2, mid = (abc + bcd) / 2;
        a[k] = p[k]; a[k + 2] = ab; a[k + 4] = abc; a[k + 6] = mid;
        b[k] = mid; b[k + 2] = bcd; b[k + 4] = cd; b[k + 6] = p[k + 6];
    }
    return cv_curve(w, n, a, depth + 1) && cv_curve(w, n, b, depth + 1);
}

static void cv_quad_to_cubic(int32_t *p)
{
    p[6] = p[4]; p[7] = p[5];
    for (uint32_t k = 0; k < 2; k++) {
        p[k + 4] = (p[k + 6] + 2 * p[k + 2]) / 3;
        p[k + 2] = (p[k] + 2 * p[k + 2]) / 3;
    }
}

CFW_COLD static int cv_compile(cfw_vwork *w, const uint8_t *src, uint32_t len)
{
    uint32_t pos = 0, n = 0;
    int open = 0;
    int32_t x = 0, y = 0, sx = 0, sy = 0;
    if (!len) return -1;
    while (pos < len) {
        uint8_t op = src[pos++];
        if (op > 4) return -1;
        uint32_t pairs = op == 4 ? 0 : (op == 2 ? 2 : (op == 3 ? 3 : 1));
        if (len - pos < pairs * 4) return -1;
        int32_t p[8];
        p[0] = x; p[1] = y;
        for (uint32_t k = 2; k < 8; k++) p[k] = k - 2 < pairs * 2 ? rd16s(src + pos + 2 * (k - 2)) : 0;
        pos += pairs * 4;
        if (op == 0) {
            if (open) return -1;
            x = sx = p[2]; y = sy = p[3]; open = 1;
        } else {
            if (!open) return -1;
            if (op == 4) {
                if (!cv_edge(w, &n, x, y, sx, sy)) return -1;
                x = sx; y = sy; open = 0;
            } else if (op == 1) {
                if (!cv_edge(w, &n, x, y, p[2], p[3])) return -1;
                x = p[2]; y = p[3];
            } else {
                if (op == 2) cv_quad_to_cubic(p);
                if (!cv_curve(w, &n, p, 0)) return -1;
                x = p[6]; y = p[7];
            }
        }
    }
    return open ? -1 : (int)n;
}

static int32_t cv_sin(int32_t a)
{
    a %= CFW_ANGLE_TURN;
    if (a < 0) a += CFW_ANGLE_TURN;
    int32_t deg = a / 16, f = a % 16;
    int32_t v = deg == 90 ? 32768 : (deg == 270 ? -32768 : cfw_sin_deg(deg));
    int32_t next = deg + 1 == 90 ? 32768 : (deg + 1 == 270 ? -32768 : cfw_sin_deg(deg + 1));
    return v + ((next - v) * f) / 16;
}

static void cv_transform(cfw_vwork *w, uint32_t n, int32_t angle, int32_t px, int32_t py)
{
    if (angle % CFW_ANGLE_TURN == 0) return;
    int32_t sn = cv_sin(angle), cs = cv_sin(angle + 90 * 16);
    for (uint32_t i = 0; i < n; i++) {
        int32_t *c = &w->edges[i].x0;
        for (int e = 0; e < 4; e += 2) {
            int32_t dx = cfw_clamp(c[e] - px, -16384, 16384), dy = cfw_clamp(c[e + 1] - py, -16384, 16384);
            c[e] = px + ((dx * cs - dy * sn + 16384) >> 15);
            c[e + 1] = py + ((dx * sn + dy * cs + 16384) >> 15);
        }
    }
}

static void cv_swap(cfw_vwork *w, uint32_t a, uint32_t b)
{
    int32_t x = w->xs[a]; w->xs[a] = w->xs[b]; w->xs[b] = x;
    int8_t k = w->winds[a]; w->winds[a] = w->winds[b]; w->winds[b] = k;
}

static void cv_sift(cfw_vwork *w, uint32_t root, uint32_t count)
{
    while (root * 2 + 1 < count) {
        uint32_t child = root * 2 + 1;
        if (child + 1 < count && w->xs[child + 1] > w->xs[child]) child++;
        if (w->xs[root] >= w->xs[child]) break;
        cv_swap(w, root, child);
        root = child;
    }
}

static void cv_fill(const cfw_raster *r, cfw_vwork *w, uint32_t n, uint8_t rule, uint8_t color)
{
    int32_t ymin = CFW_CANVAS_H * 16, ymax = 0;
    for (uint32_t i = 0; i < n; i++) {
        cfw_edge *e = &w->edges[i];
        for (int k = 0; k < 4; k++) {
            int32_t *c = &e->x0 + k;
            *c = cfw_clamp(*c, -16384, 16384);
        }
        if (e->y0 < ymin) ymin = e->y0;
        if (e->y1 < ymin) ymin = e->y1;
        if (e->y0 > ymax) ymax = e->y0;
        if (e->y1 > ymax) ymax = e->y1;
    }
    int32_t first = cfw_clamp(cfw_div_floor(ymin, 16), r->y0, r->y1);
    int32_t last = cfw_clamp(cfw_div_floor(ymax, 16), r->y0 - 1, r->y1 - 1);
    for (int32_t row = first; row <= last; row++) {
        int32_t yc = row * 16 + 8;
        uint32_t k = 0;
        for (uint32_t i = 0; i < n; i++) {
            cfw_edge e = w->edges[i];
            int8_t winding = 1;
            if (e.y0 == e.y1) continue;
            if (e.y0 > e.y1) {
                int32_t v = e.x0; e.x0 = e.x1; e.x1 = v;
                v = e.y0; e.y0 = e.y1; e.y1 = v;
                winding = -1;
            }
            if (yc < e.y0 || yc >= e.y1) continue;
            w->xs[k] = e.x0 + cfw_div_floor((yc - e.y0) * (e.x1 - e.x0), e.y1 - e.y0);
            w->winds[k++] = winding;
        }
        for (uint32_t i = k / 2; i > 0; i--) cv_sift(w, i - 1, k);
        for (uint32_t i = k; i > 1; i--) { cv_swap(w, 0, i - 1); cv_sift(w, 0, i - 1); }
        int32_t winding = 0, start = 0;
        for (uint32_t i = 0; i < k;) {
            int32_t x = w->xs[i], delta = 0;
            uint32_t hits = 0;
            do { delta += w->winds[i++]; hits++; } while (i < k && w->xs[i] == x);
            int before = rule ? (winding & 1) : (winding != 0);
            winding = rule ? (winding ^ (int32_t)(hits & 1)) : (winding + delta);
            int after = rule ? (winding & 1) : (winding != 0);
            if (!before && after) start = x;
            if (before && !after) {
                int32_t a, b;
                if (rs_span_pixels(start, x, &a, &b)) rs_hspan(r, a, b, row, color);
            }
        }
    }
}

CFW_COLD static void cv_box(const cfw_vwork *w, int n, int32_t m, cfw_rect *r)
{
    int32_t lo[2] = { 0x7FFFFFFF, 0x7FFFFFFF }, hi[2] = { -0x7FFFFFFF, -0x7FFFFFFF };
    const int32_t *c = (const int32_t *)w->edges;
    for (int i = 0; i < 4 * n; i++) {
        if (c[i] < lo[i & 1]) lo[i & 1] = c[i];
        if (c[i] > hi[i & 1]) hi[i & 1] = c[i];
    }
    cfw_box_set(r, (lo[0] >> 4) - m, (lo[1] >> 4) - m, (hi[0] >> 4) + 1 + m, (hi[1] >> 4) + 1 + m);
}

static void cv_path_draw(const cfw_raster *r, cfw_vwork *w, const uint8_t *asset, const int16_t *p,
                         int32_t angle, int32_t px, int32_t py, uint8_t color, cfw_rect *box)
{
    uint32_t count = rd16(asset);
    int32_t scale = cfw_clamp(p[2], 0, 2048);
    if (count > CFW_PATH_MAX_EDGES) count = CFW_PATH_MAX_EDGES;
    const uint8_t *src = asset + CFW_PATH_HDR;
    for (uint32_t i = 0; i < count; i++) {
        int32_t *c = &w->edges[i].x0;
        for (int k = 0; k < 4; k++) {
            int32_t v = (int32_t)((uint32_t)src[4 * k] | (uint32_t)src[4 * k + 1] << 8 | (uint32_t)src[4 * k + 2] << 16 | (uint32_t)src[4 * k + 3] << 24);
            c[k] = v * scale / 256 + (int32_t)p[k & 1] * 16;
        }
        src += 16;
    }
    cv_transform(w, count, angle, px, py);
    if (box) {
        cv_box(w, (int)count, 0, box);
    } else {
        cv_fill(r, w, count, asset[2], color);
    }
}

CFW_COLD static int cv_ellipse(cfw_vwork *w, uint32_t *n, int32_t cx, int32_t cy, int32_t rad, int32_t a0, int32_t span, int pie)
{
    int32_t px = cx + ((rad * cv_sin((a0 + 90) * 16)) >> 15);
    int32_t py = cy + ((rad * cv_sin(a0 * 16)) >> 15);
    int32_t sx = px, sy = py;
    int ok = 1;
    if (pie) ok &= cv_edge(w, n, cx, cy, px, py);
    uint32_t seg = (uint32_t)(span < 0 ? -span : span) / 8 + 1;
    for (uint32_t i = 1; i <= seg; i++) {
        int32_t a = a0 * 16 + span * 16 * (int32_t)i / (int32_t)seg;
        int32_t nx = cx + ((rad * cv_sin(a + 90 * 16)) >> 15);
        int32_t ny = cy + ((rad * cv_sin(a)) >> 15);
        ok &= cv_edge(w, n, px, py, nx, ny);
        px = nx; py = ny;
    }
    if (pie) ok &= cv_edge(w, n, px, py, cx, cy);
    else if (span == 360 || span == -360) ok &= cv_edge(w, n, px, py, sx, sy);
    return ok;
}

CFW_COLD static int cv_roundrect(cfw_vwork *w, uint32_t *n, int32_t x, int32_t y, int32_t ww, int32_t hh, int32_t rad)
{
    if (ww <= 0 || hh <= 0) return 1;
    rad = cfw_clamp(rad, 0, (ww < hh ? ww : hh) / 2);
    int32_t cx[4] = { x + ww - rad, x + ww - rad, x + rad, x + rad };
    int32_t cy[4] = { y + rad, y + hh - rad, y + hh - rad, y + rad };
    int32_t px = x + ww - rad, py = y, sx = px, sy = py;
    int ok = 1;
    for (int k = 0; k < 4; k++) {
        for (int j = 1; j <= 8; j++) {
            int32_t a = (-90 + k * 90 + j * 90 / 8) * 16;
            int32_t nx = cx[k] + ((rad * cv_sin(a + 90 * 16)) >> 15);
            int32_t ny = cy[k] + ((rad * cv_sin(a)) >> 15);
            ok &= cv_edge(w, n, px, py, nx, ny);
            px = nx; py = ny;
        }
    }
    return ok & cv_edge(w, n, px, py, sx, sy);
}

static void cv_shape_draw(const cfw_raster *r, cfw_vwork *w, const cfw_shape *s, int32_t angle, int32_t px, int32_t py,
                          cfw_rect *box)
{
    uint32_t n = 0;
    int fill = 0, ok = 1;
    int32_t p[8];
    for (uint32_t i = 0; i < 8; i++) p[i] = (int32_t)cfw_clamp(s->p[i], CFW_COORD_MIN, CFW_COORD_MAX) * 16 + 8;
    int32_t wd = s->width ? s->width : 1;
    switch (s->type) {
    case CFW_SHAPE_RECT:
    case CFW_SHAPE_RECT_FILL: {
        int32_t x = p[0] - 8, y = p[1] - 8;
        int32_t ww = cfw_clamp(s->p[2], 0, CFW_DIM_MAX) * 16, hh = cfw_clamp(s->p[3], 0, CFW_DIM_MAX) * 16;
        int32_t rad = cfw_clamp(s->p[4], 0, CFW_DIM_MAX) * 16;
        ok &= cv_roundrect(w, &n, x, y, ww, hh, rad);
        if (s->type == CFW_SHAPE_RECT) ok &= cv_roundrect(w, &n, x + wd * 16, y + wd * 16, ww - wd * 32, hh - wd * 32, rad - wd * 16);
        fill = 1;
        break;
    }
    case CFW_SHAPE_CIRCLE:
    case CFW_SHAPE_CIRCLE_FILL: {
        int32_t rad = cfw_clamp(s->p[2], 0, CFW_COORD_MAX) * 16 + 8;
        ok &= cv_ellipse(w, &n, p[0], p[1], rad, 0, 360, 0);
        if (s->type == CFW_SHAPE_CIRCLE && rad > wd * 16) ok &= cv_ellipse(w, &n, p[0], p[1], rad - wd * 16, 0, 360, 0);
        fill = 1;
        break;
    }
    case CFW_SHAPE_ARC:
    case CFW_SHAPE_PIE: {
        int32_t span = cfw_clamp((int32_t)s->p[4] - s->p[3], -360, 360);
        ok &= cv_ellipse(w, &n, p[0], p[1], cfw_clamp(s->p[2], 0, CFW_COORD_MAX) * 16, s->p[3] % 360, span, s->type == CFW_SHAPE_PIE);
        fill = s->type == CFW_SHAPE_PIE;
        break;
    }
    case CFW_SHAPE_BEZIER2:
        cv_quad_to_cubic(p);
        /* fall through */
    case CFW_SHAPE_BEZIER3:
        ok = cv_curve(w, &n, p, 0);
        break;
    default: {
        uint32_t vertices = s->type == CFW_SHAPE_LINE ? 2 : ((s->type == CFW_SHAPE_TRI || s->type == CFW_SHAPE_TRI_FILL) ? 3 : 4);
        for (uint32_t i = 1; i < vertices; i++) cv_edge(w, &n, p[2 * i - 2], p[2 * i - 1], p[2 * i], p[2 * i + 1]);
        if (vertices > 2) cv_edge(w, &n, p[2 * vertices - 2], p[2 * vertices - 1], p[0], p[1]);
        fill = s->type == CFW_SHAPE_TRI_FILL || s->type == CFW_SHAPE_QUAD_FILL;
        break;
    }
    }
    if (!ok) n = 0;
    cv_transform(w, n, angle, px, py);
    if (box) {
        cv_box(w, (int)n, fill ? 0 : cfw_stroke_margin(s->width), box);
        return;
    }
    if (fill) {
        cv_fill(r, w, n, 1, s->color);
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        const cfw_edge *e = &w->edges[i];
        rs_line_q4(r, cfw_clamp(e->x0, -16384, 16384), cfw_clamp(e->y0, -16384, 16384),
                   cfw_clamp(e->x1, -16384, 16384), cfw_clamp(e->y1, -16384, 16384), wd, s->color);
    }
}


#define CFW_OBJ_MAX    96u
#define CFW_OBJ_MAGIC  0x354a424fu
enum { CFW_OBJ_IMAGE = 0, CFW_OBJ_TEXT = 1, CFW_OBJ_RECT = 2, CFW_OBJ_SHAPES = 3, CFW_OBJ_SHAPE = 4, CFW_OBJ_PATH = 5 };

typedef struct {
    uint16_t id, version;
    uint8_t  kind, flags;
    int16_t  p[CFW_SHAPE_PARAMS];
    uint16_t asset;
    uint8_t  level, font;
    uint8_t  lines, type;
    uint8_t  width, pad;
    int16_t  angle, px, py;
} cfw_obj;

typedef struct {
    uint32_t magic;
    uint16_t count;
    uint16_t revision;
    uint16_t shown[CFW_OBJ_MAX];
    uint16_t shown_count;
    uint8_t  direct;
    uint8_t  dirty_full;
    cfw_rect dirty;
} cfw_objs;

__attribute__((noinline)) static cfw_objs *cfw_objects(void)
{
    cfw_objs *o = (cfw_objs *)FW_CFW_RAM2;
    cfw_fresh(o, sizeof *o, CFW_OBJ_MAGIC);
    return o;
}

static cfw_obj *cfw_obj_table(void)
{
    return (cfw_obj *)(FW_CFW_RAM2 + sizeof(cfw_objs));
}

static cfw_obj *cfw_obj_find(cfw_objs *o, uint16_t id)
{
    cfw_obj *t = cfw_obj_table();
    for (uint32_t i = 0; i < o->count; i++) {
        if (t[i].id == id) {
            return &t[i];
        }
    }
    return 0;
}

static cfw_anims *cfw_animation(void)
{
    cfw_anims *a = (cfw_anims *)(FW_CFW_RAM2 + sizeof(cfw_objs) + CFW_OBJ_MAX * sizeof(cfw_obj));
    if (cfw_fresh(a, sizeof *a, CFW_ANIM_MAGIC)) {
        a->period_ms = 33;
        a->clip_y1 = FW_FRAME_HEIGHT;
        a->window = 1;
    }
    return a;
}

static cfw_anim *cfw_anim_find(cfw_anims *a, uint16_t id)
{
    for (uint32_t i = 0; i < a->count; i++) {
        if (a->items[i].dur && a->items[i].id == id) {
            return &a->items[i];
        }
    }
    return 0;
}

CFW_COLD static void cfw_anim_cancel(uint16_t id)
{
    cfw_anim *g = cfw_anim_find(cfw_animation(), id);
    if (g) {
        g->dur = 0;
    }
}

CFW_COLD static void cfw_anim_clear(void)
{
    cfw_anims *a = cfw_animation();
    a->count = 0;
    a->active = 0;
}

static int16_t cfw_obj_value(const cfw_obj *obj, uint32_t k)
{
    switch (k) {
    case 8:  return obj->level;
    case 9:  return obj->width;
    case 10: return obj->angle;
    case 11: return obj->px;
    case 12: return obj->py;
    default: return obj->p[k];
    }
}

static void cfw_obj_set_value(cfw_obj *obj, uint32_t k, int32_t v)
{
    switch (k) {
    case 8:  obj->level = (uint8_t)(v & 0xF); break;
    case 9:  obj->width = (uint8_t)cfw_clamp(v, 0, 255); break;
    case 10: obj->angle = (int16_t)v; break;
    case 11: obj->px = (int16_t)v; break;
    case 12: obj->py = (int16_t)v; break;
    default: obj->p[k] = (int16_t)v; break;
    }
}

static uint32_t cfw_obj_tween_mask(const cfw_obj *obj)
{
    switch (obj->kind) {
    case CFW_OBJ_IMAGE: return 0x003u | CFW_ANIM_LEVEL_BIT;
    case CFW_OBJ_TEXT:  return 0x00Fu | CFW_ANIM_LEVEL_BIT;
    case CFW_OBJ_RECT:  return 0x00Fu | CFW_ANIM_LEVEL_BIT;
    case CFW_OBJ_SHAPE: return obj->type >= CFW_SHAPE_IMAGE ? cfw_shape_mask(obj->type) | CFW_ANIM_LEVEL_BIT
                                                          : cfw_shape_mask(obj->type) | CFW_ANIM_LEVEL_BIT | CFW_ANIM_WIDTH_BIT | CFW_ANIM_ROTATE_BITS;
    case CFW_OBJ_PATH:  return 0x007u | CFW_ANIM_LEVEL_BIT | CFW_ANIM_ROTATE_BITS;
    default:            return 0;
    }
}

static void cfw_obj_shape(const cfw_obj *obj, cfw_shape *s)
{
    s->type = obj->type;
    s->color = (uint8_t)(obj->level & 0xF);
    s->width = obj->width;
    for (uint32_t k = 0; k < CFW_SHAPE_PARAMS; k++) {
        s->p[k] = obj->p[k];
    }
}

static void cfw_scene_touch(cfw_objs *o, const cfw_obj *obj);

CFW_COLD static int cfw_obj_shown(const cfw_objs *o, uint16_t id)
{
    for (uint32_t i = 0; i < o->shown_count; i++) {
        if (o->shown[i] == id) {
            return 1;
        }
    }
    return 0;
}

CFW_COLD static uint8_t cfw_obj_put(const uint8_t *p, uint32_t n)
{
    cfw_objs *o = cfw_objects();
    if (n < 6) {
        return CFW_BAD_LENGTH;
    }
    uint16_t id = rd16(p);
    uint8_t kind = p[4];
    if (kind > CFW_OBJ_PATH) {
        return CFW_BAD_RECORD;
    }
    if (n < (kind == CFW_OBJ_SHAPE ? 6u + CFW_SHAPE_RECORD : 19u)) {
        return CFW_BAD_LENGTH;
    }
    if (kind == CFW_OBJ_SHAPE && !cfw_shape_mask(p[6])) {
        return CFW_BAD_RECORD;
    }
    cfw_obj *obj = cfw_obj_find(o, id);
    int shown = obj && cfw_obj_shown(o, id);
    if (shown) {
        cfw_scene_touch(o, obj);
    } else if (!obj) {
        if (o->count >= CFW_OBJ_MAX) {
            return CFW_NO_MEMORY;
        }
        obj = &cfw_obj_table()[o->count++];
    }
    obj->id = id;
    obj->version = rd16(p + 2);
    obj->kind = kind;
    obj->flags = p[5];
    for (uint32_t k = 0; k < CFW_SHAPE_PARAMS; k++) {
        obj->p[k] = 0;
    }
    obj->asset = 0;
    obj->font = obj->lines = obj->type = obj->width = obj->pad = 0;
    obj->angle = obj->px = obj->py = 0;
    if (kind == CFW_OBJ_SHAPE) {
        cfw_shape s;
        cfw_shape_decode(p + 6, &s);
        obj->type = s.type;
        obj->level = s.color;
        obj->width = s.width;
        for (uint32_t k = 0; k < CFW_SHAPE_PARAMS; k++) {
            obj->p[k] = s.p[k];
        }
    } else {
        obj->p[0] = rd16s(p + 6);
        obj->p[1] = rd16s(p + 8);
        obj->p[2] = rd16s(p + 10);
        obj->p[3] = rd16s(p + 12);
        obj->asset = rd16(p + 14);
        obj->level = p[16];
        obj->font = p[17];
        obj->lines = p[18];
    }
    cfw_anim_cancel(id);
    if (shown) {
        cfw_scene_touch(o, obj);
    }
    o->revision++;
    cfw_journal_note(CFW_JOURNAL_OBJ_PUT, id, obj->version);
    return CFW_OK;
}

static int cfw_obj_bbox(const cfw_obj *obj, cfw_rect *r)
{
    int x0 = obj->p[0], y0 = obj->p[1], w = obj->p[2], h = obj->p[3];
    cfw_ctx *c = cfw_context();
    cfw_asset *a = c->arena ? cfw_asset_find(c, obj->asset) : 0;
    int32_t px = obj->px * 16 + 8, py = obj->py * 16 + 8;
    if (obj->kind == CFW_OBJ_SHAPE) {
        cfw_shape s;
        cfw_obj_shape(obj, &s);
        if (!(obj->angle % CFW_ANGLE_TURN)) {
            return cfw_shape_box(&s, r);
        }
        cv_shape_draw(0, cfw_vector_work(), &s, obj->angle, px, py, r);
        return 1;
    }
    if (obj->kind == CFW_OBJ_PATH) {
        if (!a || a->kind != CFW_ASSET_PATH || a->bytes < CFW_PATH_HDR) {
            return 0;
        }
        cv_path_draw(0, cfw_vector_work(), cfw_asset_bytes(c, a), obj->p, obj->angle, px, py, 0, r);
        return 1;
    }
    if (obj->kind == CFW_OBJ_IMAGE) {
        if (!a) {
            return 0;
        }
        w = a->w;
        h = a->h;
    } else if (obj->kind == CFW_OBJ_SHAPES) {
        return 0;
    }
    if (w <= 0 || h <= 0) {
        return 0;
    }
    return cfw_box_set(r, x0, y0, x0 + w, y0 + h);
}

static void cfw_rect_union(cfw_rect *acc, const cfw_rect *r)
{
    if (r->w == 0) {
        return;
    }
    if (acc->w == 0) {
        *acc = *r;
        return;
    }
    uint32_t x1 = acc->x0 + acc->w > r->x0 + r->w ? acc->x0 + acc->w : r->x0 + r->w;
    uint32_t y1 = acc->y0 + acc->h > r->y0 + r->h ? acc->y0 + acc->h : r->y0 + r->h;
    if (r->x0 < acc->x0) acc->x0 = r->x0;
    if (r->y0 < acc->y0) acc->y0 = r->y0;
    acc->w = x1 - acc->x0;
    acc->h = y1 - acc->y0;
}

CFW_COLD static void cfw_scene_touch(cfw_objs *o, const cfw_obj *obj)
{
    cfw_rect box;
    if (obj && cfw_obj_bbox(obj, &box)) {
        cfw_rect_union(&o->dirty, &box);
    } else {
        o->dirty_full = 1;
    }
}


static uint8_t cfw_obj_render(const cfw_obj *obj)
{
    uint8_t buf[16];
    cfw_anims *an = cfw_animation();
    int cy0 = an->clip_y0, cy1 = an->clip_y1;
    if (!(obj->flags & 1u)) {
        return CFW_OK;
    }
    switch (obj->kind) {
    case CFW_OBJ_IMAGE: {
        cfw_ctx *c = cfw_context();
        cfw_asset *a = c->arena ? cfw_asset_find(c, obj->asset) : 0;
        if (!a) {
            return CFW_NO_ASSET;
        }
        return cfw_draw_image(c, a, obj->p[0], obj->p[1], obj->level);
    }
    case CFW_OBJ_TEXT: {
        int x0 = obj->p[0] & ~1, y0 = obj->p[1];
        int x1 = (obj->p[0] + obj->p[2] + 1) & ~1, y1 = y0 + obj->p[3] - 1;
        if (x0 < 0) x0 = 0;
        if (x1 > FW_FRAME_WIDTH) x1 = FW_FRAME_WIDTH;
        if (y1 > y0 + (int)CFW_CANVAS_H) y1 = y0 + (int)CFW_CANVAS_H;
        if (x1 <= x0 || y1 <= y0 || y1 < cy0 || y0 >= cy1) {
            return CFW_OK;
        }
        buf[0] = (uint8_t)obj->asset; buf[1] = (uint8_t)(obj->asset >> 8);
        buf[2] = obj->font; buf[3] = 0;
        buf[4] = (uint8_t)x0; buf[5] = (uint8_t)(x0 >> 8);
        buf[6] = (uint8_t)y0; buf[7] = (uint8_t)(y0 >> 8);
        buf[8] = (uint8_t)x1; buf[9] = (uint8_t)(x1 >> 8);
        buf[10] = (uint8_t)y1; buf[11] = (uint8_t)(y1 >> 8);
        buf[12] = obj->lines ? obj->lines : 1;
        uint8_t status = cfw_asset_text(buf, 13);
        if (status == CFW_OK && (obj->level & 0xF) < 15) {
            uint32_t level = obj->level & 0xF;
            int r0 = y0 > cy0 ? y0 : cy0, r1 = y1 + 1 < cy1 ? y1 + 1 : cy1;
            for (int row = r0; row < r1; row++) {
                uint8_t *b = cfw_row(cfw_panel(), (uint32_t)row, (uint32_t)x0);
                for (int i = 0; i < (x1 - x0) / 2; i++) {
                    b[i] = (uint8_t)((((b[i] >> 4) * level / 15) << 4) | ((b[i] & 0xF) * level / 15));
                }
            }
        }
        return status;
    }
    case CFW_OBJ_RECT: {
        cfw_raster r = { cfw_row(cfw_panel(), 0, 0), cy0, cy1 };
        rs_fill_rect(&r, obj->p[0], obj->p[1], obj->p[2], obj->p[3], (uint8_t)(obj->level & 0xF));
        return CFW_OK;
    }
    case CFW_OBJ_SHAPE: {
        cfw_raster r = { cfw_row(cfw_panel(), 0, 0), cy0, cy1 };
        cfw_shape s;
        cfw_obj_shape(obj, &s);
        if (obj->angle % CFW_ANGLE_TURN) {
            cv_shape_draw(&r, cfw_vector_work(), &s, obj->angle, obj->px * 16 + 8, obj->py * 16 + 8, 0);
        } else {
            cfw_shape_draw(&r, &s);
        }
        return CFW_OK;
    }
    case CFW_OBJ_PATH: {
        cfw_ctx *c = cfw_context();
        cfw_asset *a = c->arena ? cfw_asset_find(c, obj->asset) : 0;
        if (!a) {
            return CFW_NO_ASSET;
        }
        if (a->kind != CFW_ASSET_PATH || a->bytes < CFW_PATH_HDR) {
            return CFW_BAD_ASSET;
        }
        cfw_raster r = { cfw_row(cfw_panel(), 0, 0), cy0, cy1 };
        cv_path_draw(&r, cfw_vector_work(), cfw_asset_bytes(c, a), obj->p, obj->angle, obj->px * 16 + 8, obj->py * 16 + 8,
                     (uint8_t)(obj->level & 0xF), 0);
        return CFW_OK;
    }
    case CFW_OBJ_SHAPES: {
        cfw_ctx *c = cfw_context();
        cfw_asset *a = c->arena ? cfw_asset_find(c, obj->asset) : 0;
        if (!a || a->kind != CFW_ASSET_STRING || a->bytes < 1) {
            return CFW_NO_ASSET;
        }
        uint8_t hdr_and_body[2 + CFW_TEXT_MAX];
        hdr_and_body[0] = 0;
        const uint8_t *src = cfw_asset_bytes(c, a);
        for (uint32_t i = 0; i < a->bytes; i++) {
            hdr_and_body[1 + i] = src[i];
        }
        return cfw_shapes(hdr_and_body, 1 + a->bytes);
    }
    default:
        return CFW_BAD_RECORD;
    }
}

static uint8_t cfw_obj_present(const cfw_rect *dirty);

static uint8_t cfw_compose(int32_t base, int32_t y0, int32_t y1, const cfw_rect *cols)
{
    cfw_objs *o = cfw_objects();
    cfw_anims *an = cfw_animation();
    uint8_t *panel = cfw_panel();
    uint8_t status = CFW_OK;
    an->band = (uint16_t)base;
    an->clip_y0 = (uint16_t)y0;
    an->clip_y1 = (uint16_t)y1;
    uint8_t *rows = cfw_row(panel, (uint32_t)y0, 0), *end = rows + (uint32_t)(y1 - y0) * FW_FRAME_STRIDE;
    while (((uintptr_t)rows & 3u) && rows < end) *rows++ = 0;
    for (; end - rows >= 4; rows += 4) *(cfw_word *)rows = 0;
    while (rows < end) *rows++ = 0;
    for (uint32_t i = 0; i < o->shown_count; i++) {
        cfw_obj *obj = cfw_obj_find(o, o->shown[i]);
        uint8_t s = obj ? cfw_obj_render(obj) : CFW_OK;
        if (s != CFW_OK) {
            an->render_errors++;
            if (status == CFW_OK) status = s;
        }
    }
    if (cols) {
        cfw_rect r = { cols->x0, (uint32_t)y0, cols->w, (uint32_t)(y1 - y0) };
        uint8_t s = cfw_flush(panel, &r);
        if (status == CFW_OK) status = s;
    }
    if (base != 0) {
        an->window = 0;
    } else if (y0 == 0 && y1 == FW_FRAME_HEIGHT) {
        an->window = 1;
    }
    an->band = 0;
    an->clip_y0 = 0;
    an->clip_y1 = FW_FRAME_HEIGHT;
    return status;
}

CFW_COLD static void cfw_window(void)
{
    if (!cfw_animation()->window) {
        cfw_compose(0, 0, FW_FRAME_HEIGHT, 0);
    }
}

CFW_COLD static uint8_t cfw_push(const cfw_rect *r)
{
    uint8_t status = CFW_OK;
    if (r->y0 < FW_FRAME_HEIGHT) {
        status = cfw_flush(cfw_panel(), r);
    }
    if (r->y0 + r->h > FW_FRAME_HEIGHT) {
        cfw_rect low = *r;
        if (low.y0 < FW_FRAME_HEIGHT) {
            low.h -= FW_FRAME_HEIGHT - low.y0;
            low.y0 = FW_FRAME_HEIGHT;
        }
        uint8_t s = cfw_obj_present(&low);
        if (status == CFW_OK) status = s;
    }
    return status;
}

CFW_COLD static uint8_t cfw_scene_present(cfw_objs *o, uint8_t flags)
{
    cfw_rect r = o->dirty;
    int part = (flags & CFW_FLAG_DIRTY) && !o->dirty_full && !o->direct;
    o->dirty.w = 0;
    o->dirty_full = 0;
    o->direct = 0;
    if (!(flags & CFW_FLAG_FLUSH)) {
        return cfw_compose(0, 0, FW_FRAME_HEIGHT, 0);
    }
    return cfw_obj_present(part ? &r : 0);
}

CFW_COLD static uint8_t cfw_obj_show(const uint8_t *p, uint32_t n)
{
    cfw_objs *o = cfw_objects();
    if (n < 2) {
        return CFW_BAD_LENGTH;
    }
    uint8_t flags = p[0];
    uint32_t count = p[1];
    if (count > CFW_OBJ_MAX || n - 2 < count * 2) {
        return CFW_BAD_LENGTH;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!cfw_obj_find(o, rd16(p + 2 + 2 * i))) {
            return CFW_NO_OBJECT;
        }
    }
    for (uint32_t i = 0; i < count || i < o->shown_count; i++) {
        uint16_t id = i < count ? rd16(p + 2 + 2 * i) : 0;
        if (i < o->shown_count && (i >= count || o->shown[i] != id)) {
            cfw_scene_touch(o, cfw_obj_find(o, o->shown[i]));
            if (i < count) {
                cfw_scene_touch(o, cfw_obj_find(o, id));
            }
        } else if (i >= o->shown_count) {
            cfw_scene_touch(o, cfw_obj_find(o, id));
        }
    }
    for (uint32_t i = 0; i < count; i++) {
        o->shown[i] = rd16(p + 2 + 2 * i);
    }
    o->shown_count = (uint16_t)count;
    o->revision++;
    return cfw_scene_present(o, flags);
}

CFW_COLD static uint8_t cfw_obj_hide(const uint8_t *p, uint32_t n)
{
    cfw_objs *o = cfw_objects();
    uint8_t flags = n ? p[0] : CFW_FLAG_FLUSH;
    for (uint32_t i = 0; i < o->shown_count; i++) {
        cfw_scene_touch(o, cfw_obj_find(o, o->shown[i]));
    }
    o->shown_count = 0;
    o->revision++;
    cfw_anim_clear();
    return cfw_scene_present(o, flags);
}

CFW_COLD static void cfw_obj_state(const uint8_t *p, uint32_t n_in)
{
    cfw_objs *o = cfw_objects();
    uint8_t body[4 + 4 * 4];
    uint32_t n = 4;
    if (n_in >= 3 && p[0] == 0xFF) {
        cfw_journal *j = cfw_journal_state();
        uint16_t since = rd16(p + 1);
        body[0] = (uint8_t)j->revision; body[1] = (uint8_t)(j->revision >> 8);
        body[2] = 0;
        n = 3;
        if (since != j->revision) {
            uint32_t oldest = (j->head + CFW_JOURNAL_MAX - j->count) % CFW_JOURNAL_MAX;
            if (j->count == 0 || (uint16_t)(j->items[oldest].revision - 1) != since) {
                int covered = 0;
                for (uint32_t i = 0; i < j->count; i++) {
                    if (j->items[(oldest + i) % CFW_JOURNAL_MAX].revision == since) covered = 1;
                }
                if (!covered) {
                    body[2] = 0xFF;
                    cfw_reply(CFW_OBJ_STATE, CFW_OK, body, n);
                    return;
                }
            }
            for (uint32_t i = 0; i < j->count && body[2] < 2; i++) {
                const cfw_journal_entry *e = &j->items[(oldest + i) % CFW_JOURNAL_MAX];
                if ((int16_t)(e->revision - since) <= 0) continue;
                body[n++] = e->kind;
                body[n++] = (uint8_t)e->id; body[n++] = (uint8_t)(e->id >> 8);
                body[n++] = (uint8_t)e->version; body[n++] = (uint8_t)(e->version >> 8);
                body[2]++;
            }
        }
        cfw_reply(CFW_OBJ_STATE, CFW_OK, body, n);
        return;
    }
    if (n_in >= 1) {
        uint32_t page = p[0];
        n = 1;
        body[0] = (uint8_t)page;
        for (uint32_t i = page * 4; i < o->count && i < page * 4 + 4; i++) {
            cfw_obj *obj = &cfw_obj_table()[i];
            body[n++] = (uint8_t)obj->id; body[n++] = (uint8_t)(obj->id >> 8);
            body[n++] = (uint8_t)obj->version; body[n++] = (uint8_t)(obj->version >> 8);
        }
        cfw_reply(CFW_OBJ_STATE, CFW_OK, body, n);
        return;
    }
    body[0] = (uint8_t)o->revision; body[1] = (uint8_t)(o->revision >> 8);
    body[2] = (uint8_t)o->count;
    body[3] = (uint8_t)o->shown_count;
    for (uint32_t i = 0; i < o->shown_count && i < 4; i++) {
        cfw_obj *obj = cfw_obj_find(o, o->shown[i]);
        body[n++] = (uint8_t)obj->id; body[n++] = (uint8_t)(obj->id >> 8);
        body[n++] = (uint8_t)obj->version; body[n++] = (uint8_t)(obj->version >> 8);
    }
    cfw_reply(CFW_OBJ_STATE, CFW_OK, body, n);
}

static uint8_t cfw_obj_present(const cfw_rect *dirty);

CFW_COLD static uint8_t cfw_obj_control(const uint8_t *p, uint32_t n)
{
    cfw_objs *o = cfw_objects();
    if (n < 1) {
        return CFW_BAD_LENGTH;
    }
    if (p[0] == 2 || p[0] == 3) {
        cfw_anims *a = cfw_animation();
        uint16_t id = n >= 3 ? rd16(p + 1) : 0xFFFF;
        int finished = 0;
        for (uint32_t i = 0; i < a->count; i++) {
            cfw_anim *g = &a->items[i];
            if (!g->dur || (id != 0xFFFF && g->id != id)) {
                continue;
            }
            cfw_obj *obj = cfw_obj_find(o, g->id);
            if (p[0] == 3 && obj) {
                for (uint32_t k = 0; k < CFW_ANIM_GLIDES; k++) {
                    if (g->mask & (1u << k)) {
                        cfw_obj_set_value(obj, k, g->to[k]);
                    }
                }
                finished = 1;
            }
            g->dur = 0;
        }
        o->revision++;
        if (finished) {
            cfw_obj_present(0);
        }
        return CFW_OK;
    }
    if (p[0] == 0) {
        o->dirty_full = 1;
        o->count = 0;
        o->shown_count = 0;
        o->revision++;
        cfw_journal_note(CFW_JOURNAL_OBJ_DROP_ALL, 0, 0);
        cfw_anim_clear();
        return CFW_OK;
    }
    if (p[0] == 1 && n >= 3) {
        uint16_t id = rd16(p + 1);
        cfw_obj *obj = cfw_obj_find(o, id);
        if (!obj) {
            return CFW_NO_OBJECT;
        }
        if (cfw_obj_shown(o, id)) {
            cfw_scene_touch(o, obj);
        }
        cfw_anim_cancel(id);
        uint32_t kept = 0;
        for (uint32_t i = 0; i < o->shown_count; i++) {
            if (o->shown[i] != id) {
                o->shown[kept++] = o->shown[i];
            }
        }
        o->shown_count = (uint16_t)kept;
        cfw_obj *last = &cfw_obj_table()[o->count - 1];
        for (cfw_obj *q = obj; q < last; q++) {
            uint8_t *d = (uint8_t *)q;
            const uint8_t *src = (const uint8_t *)(q + 1);
            for (uint32_t i = 0; i < sizeof *q; i++) {
                d[i] = src[i];
            }
        }
        o->count--;
        o->revision++;
        cfw_journal_note(CFW_JOURNAL_OBJ_DROP, id, 0);
        return CFW_OK;
    }
    return CFW_BAD_COMMAND;
}

static int32_t cfw_ease_axis(int32_t t, int32_t p1, int32_t p2)
{
    int32_t mt = 1024 - t;
    int32_t a = (((3 * mt * mt) >> 10) * t) >> 10;
    int32_t b = (((3 * mt * t) >> 10) * t) >> 10;
    int32_t c = (((t * t) >> 10) * t) >> 10;
    return (a * p1 + b * p2 + (c << 10)) >> 10;
}

static int32_t cfw_ease_curve(int32_t u, const uint8_t *curve)
{
    int32_t lo = 0, hi = 1024;
    for (int i = 0; i < 10; i++) {
        int32_t mid = (lo + hi) >> 1;
        if (cfw_ease_axis(mid, curve[0] * 1024 / 255, curve[2] * 1024 / 255) < u) lo = mid; else hi = mid;
    }
    return cfw_clamp(cfw_ease_axis((lo + hi) >> 1, curve[1] * 1024 / 255, curve[3] * 1024 / 255), 0, 1024);
}

static int32_t cfw_ease(const cfw_anim *g, int32_t u)
{
    uint8_t easing = g->easing;
    if (u >= 1024) {
        return 1024;
    }
    if (easing == CFW_EASE_CURVE) {
        return cfw_ease_curve(u, g->curve);
    }
    if (easing == 1) {
        return (3 * u * u - 2 * u * u / 1024 * u) / 1024;
    }
    if (easing == 2) {
        int32_t v = 1024 - u;
        return 1024 - v * v / 1024;
    }
    if (easing == 3) {
        return u * u / 1024;
    }
    return u;
}

_Static_assert(CFW_CANVAS_H > FW_FRAME_HEIGHT && CFW_CANVAS_H <= 2 * FW_FRAME_HEIGHT, "the canvas is at most two bands");
static uint8_t cfw_obj_present(const cfw_rect *dirty)
{
    cfw_rect all = { 0, 0, FW_FRAME_WIDTH, CFW_CANVAS_H };
    const cfw_rect *r = dirty ? dirty : &all;
    int32_t y0 = (int32_t)r->y0, y1 = (int32_t)(r->y0 + r->h);
    if (y1 > (int32_t)CFW_CANVAS_H) y1 = CFW_CANVAS_H;
    if (r->w == 0 || y0 >= y1) {
        return CFW_OK;
    }
    uint8_t status;
    FW_LCD_LOCK(-1);
    if (y1 <= (int32_t)FW_FRAME_HEIGHT) {
        status = cfw_compose(0, y0, y1, r);
    } else if (y1 - y0 <= (int32_t)FW_FRAME_HEIGHT) {
        status = cfw_compose(y0, y0, y1, r);
    } else {
        status = cfw_compose(FW_FRAME_HEIGHT, FW_FRAME_HEIGHT, y1, r);
        uint8_t s = cfw_compose(0, y0, FW_FRAME_HEIGHT, r);
        if (status == CFW_OK) status = s;
    }
    FW_LCD_UNLOCK();
    return status;
}

CFW_COLD static void cfw_dirty_none(cfw_anims *a)
{
    for (uint32_t i = 0; i < CFW_DIRTY_BANDS; i++) {
        a->dirty[i].x1 = 0;
    }
    a->dirty_whole = 0;
}

CFW_COLD static void cfw_span_join(cfw_span *s, const cfw_span *b)
{
    if (!b->x1) {
        return;
    }
    if (b->x0 < s->x0) s->x0 = b->x0;
    if (b->y0 < s->y0) s->y0 = b->y0;
    if (b->x1 > s->x1) s->x1 = b->x1;
    if (b->y1 > s->y1) s->y1 = b->y1;
}

CFW_COLD static void cfw_dirty_add(cfw_anims *a, const cfw_obj *obj)
{
    cfw_rect box;
    if (!cfw_obj_bbox(obj, &box)) {
        a->dirty_whole = 1;
        return;
    }
    if (!box.w) {
        return;
    }
    cfw_span s = { (uint16_t)box.x0, (uint16_t)box.y0, (uint16_t)(box.x0 + box.w), (uint16_t)(box.y0 + box.h) };
    cfw_span *into = 0;
    uint32_t nearest = ~0u;
    for (uint32_t i = CFW_DIRTY_BANDS; i-- > 0;) {
        cfw_span *b = &a->dirty[i];
        uint32_t gap = 0;
        if (b->x1) {
            gap = s.y0 > b->y1 ? (uint32_t)(s.y0 - b->y1) : b->y0 > s.y1 ? (uint32_t)(b->y0 - s.y1) : 0;
            if (gap <= CFW_BAND_GAP) {
                cfw_span_join(&s, b);
                b->x1 = 0;
                gap = 0;
            }
        }
        if (gap <= nearest) {
            nearest = gap;
            into = b;
        }
    }
    cfw_span_join(&s, into);
    *into = s;
}

CFW_COLD static void cfw_dirty_present(cfw_anims *a)
{
    if (a->dirty_whole) {
        cfw_obj_present(0);
        return;
    }
    for (uint32_t i = 0; i < CFW_DIRTY_BANDS; i++) {
        const cfw_span *b = &a->dirty[i];
        cfw_rect r = { b->x0, b->y0, (uint32_t)(b->x1 - b->x0), (uint32_t)(b->y1 - b->y0) };
        if (b->x1) {
            cfw_obj_present(&r);
        }
    }
}

static uint32_t cfw_anim_step(cfw_anims *a, uint32_t now)
{
    cfw_objs *o = cfw_objects();
    uint32_t left = 0;
    cfw_dirty_none(a);
    for (uint32_t i = 0; i < a->count; i++) {
        cfw_anim *g = &a->items[i];
        if (!g->dur) {
            continue;
        }
        int32_t el = (int32_t)cfw_clock_since(now, g->start);
        int32_t k = el >= g->dur ? 1024 : cfw_ease(g, el * 1024 / g->dur);
        cfw_obj *obj = cfw_obj_find(o, g->id);
        if (obj) {
            cfw_dirty_add(a, obj);
            for (uint32_t v = 0; v < CFW_ANIM_GLIDES; v++) {
                if (g->mask & (1u << v)) {
                    cfw_obj_set_value(obj, v, g->from[v] + ((int32_t)(g->to[v] - g->from[v]) * k) / 1024);
                }
            }
            cfw_dirty_add(a, obj);
        }
        if (el >= g->dur) {
            g->dur = 0;
        } else {
            left++;
        }
    }
    o->revision++;
    return left;
}

typedef struct {
    uint32_t magic;
    uint8_t  flags;
    uint8_t  last_code;
    uint16_t count;
    uint16_t stock_passed;
    uint8_t  last_event;
    uint8_t  panel_autos;
    uint16_t events;
    uint16_t events_sent;
    uint8_t  last_mode;
    uint8_t  wear_on;
    uint16_t mode_changes;
    uint16_t checks;
    uint16_t suspends_skipped;
    uint8_t  wear_off;
    uint8_t  push_ticks;
    uint8_t  off_ticks;
    uint8_t  idle_ticks;
    uint8_t  blanked;
    uint8_t  held;
} cfw_input;
#define CFW_PUSH_TICKS 6u
#define CFW_OFF_TICKS 100u
#define CFW_BLANK_TICKS 8u
#define CFW_LINK_TICKS 150u
#define CFW_INPUT_MAGIC 0x38504e49u
// external(Even G1 firmware): the stock thresholds leave glasses lying open on a table (47-50) in their dead band; on a head the value is 62-74, folded in the case 25.
#define CFW_WEAR_ON_DEFAULT  56u
#define CFW_WEAR_OFF_DEFAULT 53u
#define CFW_INPUT_NOTIFY        0x01u
#define CFW_INPUT_SWALLOW       0x02u
#define CFW_INPUT_NOTIFY_EVENT  0x04u
#define CFW_INPUT_SWALLOW_EVENT 0x08u
#define CFW_INPUT_NO_AUTO_PANEL 0x10u
#define CFW_INPUT_BLANK_OFF     0x20u
#define CFW_INPUT_WAKE_ONCE     0x40u
#define CFW_INPUT_NO_WEAR       0x80u
#define CFW_INPUT_FLAGS (CFW_INPUT_NOTIFY | CFW_INPUT_SWALLOW | CFW_INPUT_NOTIFY_EVENT | CFW_INPUT_SWALLOW_EVENT | \
                         CFW_INPUT_NO_AUTO_PANEL | CFW_INPUT_BLANK_OFF | CFW_INPUT_WAKE_ONCE | CFW_INPUT_NO_WEAR)
enum { CFW_EVENT_TOUCH = 0, CFW_EVENT_STOCK = 1 };
enum { CFW_STOCK_WORN = 6, CFW_STOCK_TAKEN_OFF = 7, CFW_STOCK_IN_CASE_OPEN = 8, CFW_STOCK_IN_CASE_CLOSED = 0x0b };

// external(Even G1 firmware): the resume path refuses while docked, and the panel comes up blank after a power cycle.
static cfw_input *cfw_input_state(void);

#define CFW_CLEAR_ROWS 8u
#define CFW_CLEAR_BYTES (5u + CFW_CLEAR_ROWS * FW_FRAME_STRIDE + 1u)
_Static_assert(CFW_CLEAR_BYTES <= FW_CFW_RAM3_SIZE, "panel clear packet must fit scratch RAM");
CFW_COLD static void cfw_clear_panel_memory(void)
{
    uint8_t *packet = FW_CFW_RAM3;
    for (uint32_t i = 0; i < CFW_CLEAR_BYTES; i++) packet[i] = 0;
    packet[0] = 2;
    packet[4] = 0xff;
    for (uint32_t y = 0; y < FW_PANEL_MEM_ROWS; y += CFW_CLEAR_ROWS) {
        uint32_t address = y << 10;
        packet[1] = (uint8_t)(address >> 16);
        packet[2] = (uint8_t)(address >> 8);
        FW_PANEL_WRITE_DATA(packet, CFW_CLEAR_BYTES);
    }
}

CFW_COLD static void cfw_panel_sync(void)
{
    FW_PANEL_COMMAND(0x97);
    FW_PANEL_WAIT_MS(1);
}

CFW_COLD int cfw_panel_init_clear(void)
{
    FW_LCD_LOCK(-1);
    FW_PANEL_COMMAND(0xa9);
    cfw_clear_panel_memory();
    cfw_panel_sync();
    FW_LCD_UNLOCK();
    return 0;
}

// external(Even G1 firmware): panel memory is uninitialized after power-on, so the LEDs stay off until it has been cleared and redrawn.
CFW_COLD static uint8_t cfw_repush(uint8_t *panel)
{
    FW_LCD_LOCK(-1);
    if (*(int *)(panel + FW_PANEL_POWERED) == 0) {
        FW_LCD_UNLOCK();
        return CFW_PANEL_OFF;
    }
    FW_PANEL_COMMAND(0xa9);
    cfw_clear_panel_memory();
    uint8_t status = cfw_obj_present(0);
    cfw_panel_sync();
    if (status != CFW_PANEL_OFF) {
        FW_PANEL_COMMAND(0xa3);
        cfw_panel_sync();
    }
    FW_LCD_UNLOCK();
    return status;
}

// external(Even G1 firmware): the message queue drops when full, so a tick that has not run for a second is restarted.
CFW_COLD static void cfw_kick(cfw_anims *a)
{
    uint32_t now = cfw_clock();
    if (!a->ticking || cfw_clock_since(now, a->ticked) > 1024u) {
        a->ticking = 1;
        a->ticked = now;
        FW_DISPLAY_POST(FW_SCREEN_CFW, 0, 0);
    }
}

CFW_COLD static void cfw_repush_later(void)
{
    cfw_anims *a = cfw_animation();
    FW_LCD_LOCK(-1);
    a->repush = 1;
    cfw_kick(a);
    FW_LCD_UNLOCK();
}

CFW_COLD static void cfw_panel_up(uint8_t *panel, int now)
{
    if (now) {
        cfw_repush(panel);
    } else {
        cfw_repush_later();
    }
    cfw_input *in = cfw_input_state();
    in->push_ticks = (in->flags & CFW_INPUT_WAKE_ONCE) ? 0 : CFW_PUSH_TICKS;
}

CFW_COLD static void cfw_auto_panel(cfw_input *in, int on)
{
    uint8_t *panel = cfw_panel();
    int *powered = (int *)(panel + FW_PANEL_POWERED);
    on = on && !in->held;
    if (on == (*powered != 0)) {
        return;
    }
    FW_LCD_LOCK(-1);
    if (on && !*powered) {
        uint32_t since = cfw_clock();
        // external(Even G1 firmware): the resume callback refuses on these units, so the power-on path follows it.
        FW_PANEL_CB_OF(panel, FW_PANEL_CB_RESUME)(panel);
        if (!*powered) {
            FW_PANEL_CB_OF(panel, FW_PANEL_CB_ON)(panel);
            FW_PANEL_WRITE_BRIGHTNESS(panel[FW_PANEL_BRIGHTNESS_LEVEL]);
        }
        in->panel_autos++;
        cfw_panel_up(panel, 0);
        cfw_tweens_wait(cfw_animation(), since);
    } else if (!on && *powered) {
        FW_PANEL_CB_OF(panel, FW_PANEL_CB_SUSPEND)(panel);
        if (*powered) {
            FW_PANEL_CB_OF(panel, FW_PANEL_CB_OFF)(panel);
        }
        in->panel_autos++;
        in->push_ticks = 0;
    }
    FW_LCD_UNLOCK();
}


CFW_COLD static cfw_input *cfw_input_state(void)
{
    cfw_input *in = (cfw_input *)(FW_CFW_RAM2 + sizeof(cfw_objs) + CFW_OBJ_MAX * sizeof(cfw_obj) + sizeof(cfw_anims));
    if (cfw_fresh(in, sizeof *in, CFW_INPUT_MAGIC)) {
        in->wear_on = CFW_WEAR_ON_DEFAULT;
        in->wear_off = CFW_WEAR_OFF_DEFAULT;
    }
    return in;
}

CFW_COLD int cfw_touch_event(void)
{
    cfw_input *in = cfw_input_state();
    uint8_t code = (uint8_t)*FW_TOUCH_EVENT;
    in->count++;
    in->last_code = code;
    if ((in->flags & CFW_INPUT_NOTIFY) || FW_ANCS_CONN() != 0) {
        uint8_t body[4] = { CFW_EVENT_TOUCH, code, (uint8_t)in->count, (uint8_t)(in->count >> 8) };
        cfw_reply(CFW_INPUT_EVENT, CFW_OK, body, sizeof body);
    }
    if (!(in->flags & CFW_INPUT_SWALLOW) && *FW_KEY_EVENT_SEM_READY) {
        in->stock_passed++;
        FW_K_SEM_GIVE(FW_KEY_EVENT_SEM);
    }
    return 0;
}

static int cfw_idle(cfw_input *in);

CFW_COLD int cfw_stock_event(uint32_t code, uint32_t p2, uint32_t p3)
{
    (void)p2; (void)p3;
    cfw_input *in = cfw_input_state();
    in->events++;
    in->last_event = (uint8_t)code;
    if (!(in->flags & CFW_INPUT_NO_AUTO_PANEL)) {
        if (code == CFW_STOCK_WORN) {
            in->off_ticks = 0;
            if (!cfw_idle(in)) cfw_auto_panel(in, 1);
        } else if (code == CFW_STOCK_IN_CASE_OPEN || code == CFW_STOCK_IN_CASE_CLOSED) {
            cfw_auto_panel(in, 0);
        }
    }
    if (in->flags & CFW_INPUT_NOTIFY_EVENT) {
        uint8_t body[4] = { CFW_EVENT_STOCK, (uint8_t)code, (uint8_t)in->events, (uint8_t)(in->events >> 8) };
        cfw_reply(CFW_INPUT_EVENT, CFW_OK, body, sizeof body);
    }
    if (in->flags & CFW_INPUT_SWALLOW_EVENT) {
        return 0;
    }
    uint8_t *ctx = FW_GET_CTX();
    if (code - 0xF0u <= 2u && *FW_EVENT_PENDING != 0xFF) {
        return 0;
    }
    *FW_EVENT_PENDING = (uint8_t)code;
    in->events_sent++;
    if (ctx[FW_CTX_EVENT_DIRECT] != 0 || *(uint32_t *)(ctx + FW_CTX_EVENT_READY) != 0) {
        uint8_t packet[3] = { 0xF5, (uint8_t)code, 0xCB };
        FW_ENQUEUE_BT_DATA(packet, sizeof packet);
        *FW_EVENT_PENDING = 0xFF;
        return 0;
    }
    FW_K_SEM_GIVE(ctx + FW_CTX_EVENT_SEM);
    FW_K_MSLEEP(1);
    return 0;
}

CFW_COLD static void cfw_input_control(const uint8_t *p, uint32_t n)
{
    cfw_input *in = cfw_input_state();
    if ((n != 1 && n != 3) || (p[0] & ~CFW_INPUT_FLAGS) || (n == 3 && p[1] <= p[2])) {
        cfw_reply(CFW_INPUT_CONTROL, (n != 1 && n != 3) ? CFW_BAD_LENGTH : CFW_BAD_RECORD, 0, 0);
        return;
    }
    in->flags = p[0];
    if (n == 3) {
        in->wear_on = p[1];
        in->wear_off = p[2];
    }
    uint8_t body[3] = { in->flags, in->wear_on, in->wear_off };
    cfw_reply(CFW_INPUT_CONTROL, CFW_OK, body, sizeof body);
}

CFW_COLD static void cfw_input_report(void)
{
    cfw_input *in = cfw_input_state();
    uint8_t *state = FW_GET_STATE();
    uint8_t body[17] = { in->flags, in->last_code, (uint8_t)in->count, (uint8_t)(in->count >> 8),
                         (uint8_t)in->stock_passed, (uint8_t)(in->stock_passed >> 8), in->last_event,
                         (uint8_t)in->events, (uint8_t)(in->events >> 8),
                         (uint8_t)in->events_sent, (uint8_t)(in->events_sent >> 8), in->panel_autos,
                         state[FW_STATE_WORK_MODE], in->last_mode,
                         (uint8_t)in->mode_changes, (uint8_t)in->checks, (uint8_t)in->suspends_skipped };
    cfw_reply(CFW_INPUT_STATE, CFW_OK, body, sizeof body);
}

CFW_COLD static int cfw_blank(cfw_input *in)
{
    cfw_objs *o = cfw_objects();
    return (in->flags & CFW_INPUT_BLANK_OFF) && !o->shown_count && !o->direct;
}

CFW_COLD static int cfw_idle(cfw_input *in)
{
    return in->idle_ticks >= (cfw_blank(in) ? CFW_BLANK_TICKS : CFW_LINK_TICKS);
}

CFW_COLD static void cfw_panel_for_mode(cfw_input *in, uint32_t mode, int tick)
{
    if (in->flags & CFW_INPUT_NO_AUTO_PANEL) {
        in->off_ticks = 0;
        return;
    }
    if (in->held) {
        cfw_auto_panel(in, 0);
        return;
    }
    if (mode == 4 && cfw_idle(in)) {
        cfw_auto_panel(in, 0);
    }
    int off = mode == 4;
    if (mode == 2 || mode == 3) {
        uint32_t word = FW_WEAR_WORD();
        off = word != 0 && word <= in->wear_off;
        if (cfw_idle(in)) {
            if (*(int *)(cfw_panel() + FW_PANEL_POWERED)) {
                in->blanked = 1;
                cfw_auto_panel(in, 0);
            }
        } else if (word == 0 || word >= in->wear_on || (in->blanked && !off)) {
            in->blanked = 0;
            cfw_auto_panel(in, 1);
        }
    } else if (mode == 5 || mode == 6 || mode == 8) {
        in->blanked = 0;
        cfw_auto_panel(in, 0);
    }
    if (!off) {
        in->off_ticks = 0;
    } else if (tick && ++in->off_ticks >= CFW_OFF_TICKS) {
        in->off_ticks = CFW_OFF_TICKS;
        in->blanked = 0;
        cfw_auto_panel(in, 0);
    }
}

CFW_COLD static void cfw_panel_for_content(void)
{
    cfw_input *in = cfw_input_state();
    if (*(int *)(cfw_panel() + FW_PANEL_POWERED) == 0 && !cfw_blank(in)) {
        if (FW_ANCS_CONN() != 0) {
            in->idle_ticks = 0;
        }
        cfw_panel_for_mode(in, FW_GET_STATE()[FW_STATE_WORK_MODE], 0);
    }
}

CFW_COLD static void cfw_panel_hold(int hold)
{
    cfw_input *in = cfw_input_state();
    in->held = (uint8_t)hold;
    in->blanked = 1;
    if (hold) {
        cfw_auto_panel(in, 0);
    }
}

CFW_COLD int cfw_work_mode(uint32_t mode)
{
    cfw_input *in = cfw_input_state();
    in->mode_changes++;
    in->last_mode = (uint8_t)mode;
    cfw_panel_for_mode(in, mode, 0);
    return 0;
}

static void cfw_link_tick(cfw_input *in);

CFW_COLD int cfw_work_mode_tick(void)
{
    cfw_input *in = cfw_input_state();
    uint8_t *state = FW_GET_STATE();
    in->checks++;
    cfw_link_tick(in);
    if (!(in->flags & CFW_INPUT_NO_AUTO_PANEL)) {
        state[FW_STATE_WEAR_DETECT] = !(in->flags & CFW_INPUT_NO_WEAR);
    }
    cfw_panel_for_mode(in, state[FW_STATE_WORK_MODE], 1);
    if (in->push_ticks) {
        in->push_ticks--;
        if (in->push_ticks == CFW_PUSH_TICKS / 2 || in->push_ticks == 0) {
            cfw_repush_later();
        }
    }
    return 0;
}

// external(Even G1 firmware): the display-off path suspends the panel in normal standby, and the paired resume is a no-op when nothing was suspended.
CFW_COLD int cfw_suspend_gate(uint8_t *state)
{
    (void)state;
    cfw_input *in = cfw_input_state();
    if (in->flags & CFW_INPUT_NO_AUTO_PANEL) {
        return 0;
    }
    in->suspends_skipped++;
    return 1;
}

#ifdef __thumb__
#define CFW_STR_(x) #x
#define CFW_STR(x) CFW_STR_(x)
__attribute__((naked)) void cfw_work_mode_entry(void)
{
    __asm__ volatile(
        "push {r4, r5, r6, lr}\n\t"
        "mov r4, r0\n\t"
        "bl cfw_work_mode\n\t"
        "mov r0, r4\n\t"
        "movw r12, #" CFW_STR(FW_CHANGE_WORK_MODE_RESUME_LO) "\n\t"
        "movt r12, #" CFW_STR(FW_CHANGE_WORK_MODE_RESUME_HI) "\n\t"
        "bx r12\n\t");
}

__attribute__((naked)) void cfw_work_mode_tick_entry(void)
{
    __asm__ volatile(
        "push.w {r4, r5, r6, r7, r8, lr}\n\t"
        "push {r0, r1, r2, r3}\n\t"
        "bl cfw_work_mode_tick\n\t"
        "pop {r0, r1, r2, r3}\n\t"
        "movw r12, #" CFW_STR(FW_CHECK_WORK_MODE_RESUME_LO) "\n\t"
        "movt r12, #" CFW_STR(FW_CHECK_WORK_MODE_RESUME_HI) "\n\t"
        "bx r12\n\t");
}

__attribute__((naked)) void cfw_suspend_entry(void)
{
    __asm__ volatile(
        "push {r3, r4, r5, lr}\n\t"
        "mov r4, r0\n\t"
        "bl cfw_suspend_gate\n\t"
        "cbz r0, 1f\n\t"
        "movs r0, #0\n\t"
        "pop {r3, r4, r5, pc}\n\t"
        "1:\n\t"
        "mov r0, r4\n\t"
        "ldrb.w r3, [r0, #" CFW_STR(FW_STATE_POWER_OFFSET) "]\n\t"
        "movw r12, #" CFW_STR(FW_SYSTEM_SUSPEND_RESUME_LO) "\n\t"
        "movt r12, #" CFW_STR(FW_SYSTEM_SUSPEND_RESUME_HI) "\n\t"
        "bx r12\n\t");
}
#endif

CFW_COLD static cfw_view *cfw_view_state(void)
{
    cfw_view *v = (cfw_view *)((uint8_t *)cfw_input_state() + sizeof(cfw_input));
    cfw_fresh(v, sizeof *v, CFW_VIEW_MAGIC);
    return v;
}

CFW_COLD static void cfw_view_cmd(const uint8_t *p, uint32_t n)
{
    cfw_view *v = cfw_view_state();
    uint8_t *panel = cfw_panel();
    uint8_t status = CFW_OK;
    uint32_t want = (n >= 1 && (p[0] & 1)) ? 1u : 5u;
    if (n != want) {
        cfw_reply(CFW_VIEW, CFW_BAD_LENGTH, 0, 0);
        return;
    }
    if ((p[0] & 1) == 0) {
        int dx = rd16s(p + 1), dy = rd16s(p + 3);
        if ((dx & 1) || dx < -CFW_VIEW_DX_MAX || dx > CFW_VIEW_DX_MAX || dy < -CFW_VIEW_DY_MAX || dy > CFW_VIEW_DY_MAX) {
            cfw_reply(CFW_VIEW, CFW_BAD_RECT, 0, 0);
            return;
        }
        v->dx = (int16_t)dx;
        v->dy = (int16_t)dy;
        if (*(int *)(panel + FW_PANEL_POWERED) != 0) {
            status = cfw_repush(panel);
        }
    }
    int col = *(int *)(panel + FW_PANEL_COL_OFFSET), row = *(int *)(panel + FW_PANEL_ROW_OFFSET);
    uint8_t body[10] = { (uint8_t)v->dx, (uint8_t)(v->dx >> 8), (uint8_t)v->dy, (uint8_t)(v->dy >> 8),
                         (uint8_t)col, (uint8_t)(col >> 8), (uint8_t)row, (uint8_t)(row >> 8),
                         panel[FW_PANEL_HEIGHT_GEAR], panel[FW_PANEL_DEPTH_GEAR] };
    cfw_reply(CFW_VIEW, status, body, sizeof body);
}

typedef struct {
    uint32_t magic;
    uint8_t  active;
    uint8_t  period_ms;
    uint16_t remaining;
    uint16_t seq;
    uint16_t pad;
    uint32_t sent;
} cfw_imu;
#define CFW_IMU_MAGIC 0x31554d49u

CFW_COLD static cfw_imu *cfw_imu_state(void)
{
    cfw_imu *m = (cfw_imu *)((uint8_t *)cfw_view_state() + sizeof(cfw_view));
    if (cfw_fresh(m, sizeof *m, CFW_IMU_MAGIC)) {
        m->period_ms = 50;
    }
    return m;
}

CFW_COLD static void cfw_imu_sample(cfw_imu *m)
{
    uint8_t body[14];
    body[0] = (uint8_t)m->seq;
    body[1] = (uint8_t)(m->seq >> 8);
    for (uint32_t w = 0; w < 3; w++) {
        uint32_t x = (uint32_t)FW_IMU_ATTITUDE[w];
        body[2 + 4 * w] = (uint8_t)x;
        body[3 + 4 * w] = (uint8_t)(x >> 8);
        body[4 + 4 * w] = (uint8_t)(x >> 16);
        body[5 + 4 * w] = (uint8_t)(x >> 24);
    }
    cfw_reply(CFW_IMU_SAMPLE, CFW_OK, body, sizeof body);
    m->seq++;
    m->sent++;
    if (m->remaining != 0xFFFF && --m->remaining == 0) {
        m->active = 0;
    }
}

CFW_COLD static void cfw_imu_control(const uint8_t *p, uint32_t n)
{
    cfw_imu *m = cfw_imu_state();
    if (n != 3) {
        cfw_reply(CFW_IMU_CONTROL, CFW_BAD_LENGTH, 0, 0);
        return;
    }
    uint16_t count = rd16(p + 1);
    if (count == 0) {
        m->active = 0;
        m->remaining = 0;
    } else {
        if (p[0] < 10 || p[0] > 250) {
            cfw_reply(CFW_IMU_CONTROL, CFW_BAD_RECORD, 0, 0);
            return;
        }
        m->period_ms = p[0];
        m->remaining = count;
        m->active = 1;
        FW_LCD_LOCK(-1);
        cfw_kick(cfw_animation());
        FW_LCD_UNLOCK();
    }
    uint8_t body[8] = { m->active, m->period_ms, (uint8_t)m->remaining, (uint8_t)(m->remaining >> 8),
                        (uint8_t)m->sent, (uint8_t)(m->sent >> 8), (uint8_t)(m->sent >> 16), (uint8_t)(m->sent >> 24) };
    cfw_reply(CFW_IMU_CONTROL, CFW_OK, body, sizeof body);
}

typedef struct {
    uint32_t magic;
    volatile uint8_t recording;
    uint8_t  pad0;
    uint16_t starts;
    uint16_t stops;
    uint16_t pad;
} cfw_mic;
#define CFW_MIC_MAGIC 0x3243494du

typedef struct {
    uint32_t magic;
    uint32_t lease_until;
    struct {
        uint16_t drops;
        uint16_t sent;
        uint8_t  send_errors;
    } relay;
    uint8_t  kicks;
    uint16_t notifications;
    struct {
        uint16_t seen;
        uint16_t queued;
    } source;
} cfw_ancs;
#define CFW_ANCS_MAGIC 0x32434e41u
#define CFW_ANCS_LEASE_TICKS (90u * 32768u)
#define CFW_ANCS_MSG_MAX 150u
#define CFW_ANCS_HEAD 7u
#define CFW_ANCS_ATTR_FIXED 9u
#define CFW_ANCS_CHUNK (CFW_ANCS_MSG_MAX - CFW_ANCS_HEAD - CFW_ANCS_ATTR_FIXED)
#define CFW_ANCS_APP_FIXED 5u
enum { CFW_ANCS_OP_ENABLE = 1, CFW_ANCS_OP_DISABLE = 2, CFW_ANCS_OP_QUERY = 3, CFW_ANCS_OP_ACTION = 4,
       CFW_ANCS_OP_RENEW = 5, CFW_ANCS_OP_RESUBSCRIBE = 7 };
enum { CFW_ANCS_SOURCE = 1, CFW_ANCS_ATTR = 2, CFW_ANCS_APP = 3, CFW_ANCS_STATUS = 4 };
_Static_assert(CFW_ANCS_APP_FIXED + 2u * FW_ANCS_SHORT_FIELD <= CFW_ANCS_MSG_MAX - CFW_ANCS_HEAD,
               "an APP record fits one notification");

_Static_assert(sizeof(cfw_objs) + CFW_OBJ_MAX * sizeof(cfw_obj) + sizeof(cfw_anims) + sizeof(cfw_input) + sizeof(cfw_view)
               + sizeof(cfw_imu) + sizeof(cfw_mic) + sizeof(cfw_ancs) <= FW_CFW_RAM2_SIZE,
               "second CFW RAM region: objects, animations, input, view, IMU, mic and ANCS relay state");

CFW_COLD static cfw_mic *cfw_mic_state(void)
{
    cfw_mic *m = (cfw_mic *)((uint8_t *)cfw_imu_state() + sizeof(cfw_imu));
    cfw_fresh(m, sizeof *m, CFW_MIC_MAGIC);
    return m;
}

CFW_COLD static void cfw_mic_stop(cfw_mic *m)
{
    m->recording = 0;
    *FW_MIC_MODE = 1;
    m->stops++;
}

CFW_COLD static void cfw_mic_arm(void)
{
    uint8_t *state = FW_GET_STATE();
    *FW_MIC_TO_FLASH = 0;
    *FW_MIC_MODE = 0;
    if (!(state[FW_STATE_MIC_ARM] & FW_MIC_ARMED)) {
        state[FW_STATE_MIC_ARM] |= FW_MIC_ARMED;
        FW_K_SEM_GIVE(state + FW_STATE_MAIN_SEM);
    }
}

CFW_COLD static int cfw_mic_held(const cfw_mic *m)
{
    uint8_t mode = FW_GET_STATE()[FW_STATE_WORK_MODE];
    int docked_or_asleep = mode == 1 || mode > 4;
    return m->recording && !docked_or_asleep;
}

CFW_COLD static void cfw_mic_keep(cfw_mic *m)
{
    int streaming = *FW_MIC_MODE == 0 && (FW_GET_STATE()[FW_STATE_MIC_ARM] & FW_MIC_ARMED);
    if (streaming || !cfw_mic_held(m)) {
        return;
    }
    cfw_mic_arm();
    int stopped_meanwhile = !m->recording;
    if (stopped_meanwhile) {
        *FW_MIC_MODE = 1;
    }
}

CFW_COLD int cfw_stock_mic_stop(void)
{
    if (!cfw_mic_held(cfw_mic_state()) && (FW_GET_STATE()[FW_STATE_SIDE] == FW_SIDE_RIGHT || FW_TEST_MODE() == 1)) {
        *FW_MIC_MODE = 1;
    }
    return 0;
}

CFW_COLD static void cfw_note_stock_mic_command(const uint8_t *data, uint32_t len)
{
    if (len >= 2 && data[0] == FW_CMD_MIC) {
        cfw_mic_state()->recording = data[1] == 1;
    }
}

CFW_COLD static void cfw_link_tick(cfw_input *in)
{
    cfw_mic *m = cfw_mic_state();
    int link = FW_ANCS_CONN() != 0;
    if (!link) {
        if (m->recording) cfw_mic_stop(m);
        cfw_imu *imu = cfw_imu_state();
        imu->active = 0;
        imu->remaining = 0;
    } else {
        cfw_mic_keep(m);
    }
    if (link && !cfw_blank(in)) {
        in->idle_ticks = 0;
        return;
    }
    if (in->idle_ticks < 255) {
        in->idle_ticks++;
    }
    if (!link && in->idle_ticks == CFW_LINK_TICKS) {
        cfw_objs *o = cfw_objects();
        FW_LCD_LOCK(-1);
        o->shown_count = 0;
        o->direct = 0;
        o->revision++;
        cfw_anim_clear();
        FW_LCD_UNLOCK();
    }
}

CFW_COLD static void cfw_mic_control(const uint8_t *p, uint32_t n)
{
    cfw_mic *m = cfw_mic_state();
    uint8_t *state = FW_GET_STATE();
    if (n != 1 || p[0] > 2) {
        cfw_reply(CFW_MIC_CONTROL, n != 1 ? CFW_BAD_LENGTH : CFW_BAD_RECORD, 0, 0);
        return;
    }
    if (p[0] == 1) {
        cfw_mic_arm();
        m->starts++;
        m->recording = 1;
    } else if (p[0] == 0) {
        cfw_mic_stop(m);
    }
    uint8_t body[7] = { m->recording, (uint8_t)m->starts, (uint8_t)(m->starts >> 8),
                        (uint8_t)m->stops, (uint8_t)(m->stops >> 8), *FW_MIC_MODE,
                        (uint8_t)(state[FW_STATE_MIC_ARM] & FW_MIC_ARMED) };
    cfw_reply(CFW_MIC_CONTROL, CFW_OK, body, sizeof body);
}

CFW_COLD static cfw_ancs *cfw_ancs_state(void)
{
    cfw_ancs *a = (cfw_ancs *)((uint8_t *)cfw_mic_state() + sizeof(cfw_mic));
    cfw_fresh(a, sizeof *a, CFW_ANCS_MAGIC);
    return a;
}

CFW_COLD __attribute__((noinline)) static int cfw_ancs_enabled(cfw_ancs *a, uint32_t now)
{
    uint32_t until = a->lease_until;
    if (until != 0 && (int32_t)(until - now) > 0) {
        return 1;
    }
    __atomic_compare_exchange_n(&a->lease_until, &until, 0u, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    return 0;
}

CFW_COLD __attribute__((noinline)) static uint8_t *cfw_append(uint8_t *to, const volatile uint8_t *from, uint32_t n)
{
    while (n--) {
        *to++ = *from++;
    }
    return to;
}

CFW_COLD static void cfw_ancs_send(cfw_ancs *a, uint8_t kind, const uint8_t *body, uint32_t n)
{
    uint8_t buf[CFW_ANCS_MSG_MAX];
    buf[0] = CFW_SID;
    buf[1] = CFW_ANCS_RECORD;
    buf[2] = CFW_OK;
    buf[3] = 'A';
    buf[4] = 'N';
    buf[5] = 1;
    buf[6] = kind;
    cfw_append(buf + CFW_ANCS_HEAD, body, n);
    if (FW_ENQUEUE_BT_DATA(buf, CFW_ANCS_HEAD + n) == 0) {
        a->relay.sent++;
    } else {
        a->relay.send_errors++;
    }
}

CFW_COLD static uint32_t cfw_ancs_strlen(const uint8_t *s, uint32_t max)
{
    uint32_t n = 0;
    while (n < max && s[n]) {
        n++;
    }
    return n;
}

CFW_COLD static void cfw_ancs_attr(cfw_ancs *a, const uint8_t *uid, uint8_t id, const uint8_t *text, uint32_t max)
{
    uint32_t total = cfw_ancs_strlen(text, max), offset = 0;
    do {
        uint8_t body[CFW_ANCS_ATTR_FIXED + CFW_ANCS_CHUNK];
        uint32_t chunk = total - offset;
        if (chunk > CFW_ANCS_CHUNK) {
            chunk = CFW_ANCS_CHUNK;
        }
        cfw_append(body, uid, 4);
        body[4] = id;
        body[5] = (uint8_t)total;
        body[6] = (uint8_t)(total >> 8);
        body[7] = (uint8_t)offset;
        body[8] = (uint8_t)(offset >> 8);
        cfw_append(body + CFW_ANCS_ATTR_FIXED, text + offset, chunk);
        cfw_ancs_send(a, CFW_ANCS_ATTR, body, CFW_ANCS_ATTR_FIXED + chunk);
        offset += chunk;
    } while (offset < total);
}

CFW_COLD int cfw_ancs_recv(uint8_t *client)
{
    (void)client;
    uint8_t rec[FW_ANCS_RECORD_BYTES];
    if (FW_DEQUEUE_ANCS(rec) != 0) {
        return 0;
    }
    cfw_ancs *a = cfw_ancs_state();
    a->notifications++;
    if (!cfw_ancs_enabled(a, FW_TICKS32())) {
        a->relay.drops++;
        return 0;
    }
    const volatile uint8_t *entry = FW_ANCS_UID_ENTRY;
    uint8_t event = rec[FW_ANCS_REC_EVENT];
    const volatile uint8_t *uid = event < 2 ? entry : rec + FW_ANCS_REC_UID;
    uint8_t source[8] = { event, 0, 0, 0, uid[0], uid[1], uid[2], uid[3] };
    if (entry[0] == source[4] && entry[1] == source[5] && entry[2] == source[6] && entry[3] == source[7]) {
        source[1] = entry[5];
        source[2] = entry[6];
        source[3] = entry[7];
    }
    cfw_ancs_send(a, CFW_ANCS_SOURCE, source, sizeof source);
    if (event >= 2) {
        return 0;
    }
    const uint8_t *id = rec + FW_ANCS_REC_APP_ID, *name = rec + FW_ANCS_REC_APP_NAME;
    uint32_t id_len = cfw_ancs_strlen(id, FW_ANCS_SHORT_FIELD), name_len = cfw_ancs_strlen(name, FW_ANCS_SHORT_FIELD);
    if (name_len) {
        uint8_t body[CFW_ANCS_APP_FIXED + 2 * FW_ANCS_SHORT_FIELD];
        cfw_append(body, (const uint8_t *)&name_len, 4);
        body[4] = (uint8_t)id_len;
        cfw_append(cfw_append(body + CFW_ANCS_APP_FIXED, id, id_len), name, name_len);
        cfw_ancs_send(a, CFW_ANCS_APP, body, CFW_ANCS_APP_FIXED + id_len + name_len);
    }
    cfw_ancs_attr(a, source + 4, 0, id, FW_ANCS_SHORT_FIELD);
    cfw_ancs_attr(a, source + 4, 1, rec + FW_ANCS_REC_TITLE, FW_ANCS_SHORT_FIELD);
    cfw_ancs_attr(a, source + 4, 2, rec + FW_ANCS_REC_SUBTITLE, FW_ANCS_SHORT_FIELD);
    cfw_ancs_attr(a, source + 4, 3, rec + FW_ANCS_REC_MESSAGE, FW_ANCS_MESSAGE_FIELD);
    cfw_ancs_attr(a, source + 4, 5, rec + FW_ANCS_REC_DATE, FW_ANCS_SHORT_FIELD);
    return 0;
}

CFW_COLD uint8_t *cfw_ancs_source(void)
{
    cfw_ancs_state()->source.seen++;
    return FW_GET_CTX();
}

CFW_COLD int cfw_ancs_queue(const uint8_t *notification)
{
    int removed = notification[4] >= 2;
    if (!removed && (notification[5] & FW_ANCS_PRE_EXISTING)) {
        return 1;
    }
    cfw_ancs_state()->source.queued++;
    return FW_ENQUEUE_UID(notification);
}

CFW_COLD int cfw_gatt_subscribe(void *conn, fw_gatt_subscription *subscription)
{
    int result = FW_GATT_SUBSCRIBE(conn, subscription);
    return result == FW_ALREADY_SUBSCRIBED ? FW_GATT_WRITE_CCC(conn, subscription) : result;
}

CFW_COLD static void cfw_ancs_unsubscribe(void *conn)
{
    fw_gatt_subscription *source = FW_ANCS_SOURCE_SUBSCRIPTION;
    if (conn && (*FW_ANCS_DISCOVERY_FLAGS & (FW_ANCS_DISCOVERING | FW_ANCS_DISCOVERED)) == FW_ANCS_DISCOVERED) {
        source->value = 0;
        FW_GATT_WRITE_CCC(conn, source);
        source->value = 1;
        *FW_ANCS_DISCOVERY_FLAGS = 0;
    }
}

CFW_COLD static void cfw_ancs_kick(cfw_ancs *a)
{
    void *conn = FW_ANCS_CONN();
    if (!conn || FW_GET_STATE()[FW_STATE_SIDE] != 2) {
        return;
    }
    if (FW_CONN_GET_SECURITY(conn) < 2) {
        // external(Even G1 firmware): ancs_security_changed re-requests after each failure and reboots after ten in a row, so no request may be added to that run.
        if (!*FW_ANCS_SECURITY_FAILS) {
            a->kicks |= 1;
            FW_CONN_SET_SECURITY(conn, 2);
        }
    } else if (!(*FW_ANCS_DISCOVERY_FLAGS & 3u)) {
        a->kicks |= 2;
        FW_DISCOVER_GATTP(conn, 0, 0);
    }
}

CFW_COLD static void cfw_ancs_control(const uint8_t *p, uint32_t n)
{
    cfw_ancs *a = cfw_ancs_state();
    uint32_t now = FW_TICKS32();
    if (n != 1) {
        cfw_reply(CFW_ANCS_CONTROL, CFW_BAD_LENGTH, 0, 0);
        return;
    }
    if (p[0] > CFW_ANCS_OP_RESUBSCRIBE || !((0xAEu >> p[0]) & 1)) {
        cfw_reply(CFW_ANCS_CONTROL, CFW_BAD_RECORD, 0, 0);
        return;
    }
    if (p[0] == CFW_ANCS_OP_RESUBSCRIBE) {
        cfw_ancs_unsubscribe(FW_ANCS_CONN());
        cfw_ancs_kick(a);
    } else if (p[0] == CFW_ANCS_OP_ENABLE || (p[0] == CFW_ANCS_OP_RENEW && cfw_ancs_enabled(a, now))) {
        a->lease_until = (now + CFW_ANCS_LEASE_TICKS) | 1;
        cfw_ancs_kick(a);
    } else if (p[0] == CFW_ANCS_OP_DISABLE) {
        a->lease_until = 0;
    }
    const uint8_t *state = FW_GET_STATE();
    void *conn = FW_ANCS_CONN();
    uint8_t body[23];
    body[0] = 'A';
    body[1] = 'N';
    body[2] = 1;
    body[3] = CFW_ANCS_STATUS;
    body[4] = (uint8_t)cfw_ancs_enabled(a, now);
    body[5] = state[FW_STATE_SIDE];
    cfw_append(body + 6, (const uint8_t *)&a->relay, 5);
    body[11] = conn ? (uint8_t)FW_CONN_GET_SECURITY(conn) : 0xff;
    body[12] = (uint8_t)*FW_ANCS_DISCOVERY_FLAGS;
    cfw_append(body + 13, state + FW_STATE_NOTIFY_ENABLED, 2);
    body[15] = conn != 0;
    cfw_append(body + 16, (const uint8_t *)&a->notifications, 2);
    body[18] = a->kicks;
    cfw_append(body + 19, (const uint8_t *)&a->source, sizeof a->source);
    cfw_reply(CFW_ANCS_CONTROL, CFW_OK, body, sizeof body);
}

#define CFW_TICK_REST 2u
CFW_COLD int cfw_display_tick(uint8_t *state, uint32_t screen, uint32_t p3, uint32_t mode)
{
    (void)state; (void)p3; (void)mode;
    if (screen != FW_SCREEN_CFW) {
        return 0;
    }
    cfw_anims *a = cfw_animation();
    cfw_imu *m = cfw_imu_state();
    if (m->active) {
        cfw_imu_sample(m);
    }
    FW_LCD_LOCK(-1);
    uint32_t t0 = cfw_clock();
    a->ticked = t0;
    uint32_t tween_now = t0 - a->dark_time;
    if (a->repush) {
        a->repush = 0;
        cfw_repush(cfw_panel());
        cfw_tweens_wait(a, t0);
    }
    uint32_t period = m->period_ms;
    if (a->active) {
        uint32_t left = cfw_anim_step(a, tween_now);
        a->full_pushes += a->dirty_whole;
        cfw_dirty_present(a);
        a->ticks++;
        a->frame_ms = (uint16_t)(cfw_clock_since(cfw_clock(), t0) * 125u / 128u);
        if (left == 0) {
            a->active = 0;
        }
        period = a->period_ms;
    }
    uint32_t spent = cfw_clock_since(cfw_clock(), t0) * 125u / 128u;
    int more = a->active || m->active || a->repush;
    if (!more) {
        a->ticking = 0;
    }
    FW_LCD_UNLOCK();
    if (!more) {
        return 0;
    }
    FW_K_MSLEEP((int)(spent + CFW_TICK_REST < period ? period - spent : CFW_TICK_REST));
    FW_DISPLAY_POST(FW_SCREEN_CFW, 0, 0);
    return 0;
}

CFW_COLD static void cfw_anim_state(void)
{
    cfw_anims *a = cfw_animation();
    uint8_t body[12];
    body[0] = a->active;
    body[1] = a->period_ms;
    for (int i = 0; i < 4; i++) {
        body[2 + i] = (uint8_t)(a->ticks >> (8 * i));
        body[6 + i] = (uint8_t)(a->full_pushes >> (8 * i));
    }
    body[10] = (uint8_t)a->frame_ms;
    body[11] = (uint8_t)(a->frame_ms >> 8);
    cfw_reply(CFW_ANIM_STATE, CFW_OK, body, sizeof body);
}

CFW_COLD static uint32_t cfw_popcount(uint32_t v)
{
    uint32_t n = 0;
    while (v) {
        n += v & 1u;
        v >>= 1;
    }
    return n;
}

CFW_COLD static uint32_t cfw_anim_entry_len(const uint8_t *e)
{
    return 6 + 2 * cfw_popcount(rd16(e + 2)) + (e[5] == CFW_EASE_CURVE ? 4u : 0u);
}

CFW_COLD static uint8_t cfw_obj_anim(const uint8_t *p, uint32_t n)
{
    cfw_anims *a = cfw_animation();
    cfw_objs *o = cfw_objects();
    if (n < 2) {
        return CFW_BAD_LENGTH;
    }
    uint32_t count = p[1], pos = 2, fresh = 0, slots = CFW_ANIM_MAX - a->count;
    for (uint32_t i = 0; i < a->count; i++) {
        if (!a->items[i].dur) {
            slots++;
        }
    }
    for (uint32_t i = 0; i < count; i++) {
        if (n - pos < 6) {
            return CFW_BAD_LENGTH;
        }
        cfw_obj *obj = cfw_obj_find(o, rd16(p + pos));
        if (!obj) {
            return CFW_NO_OBJECT;
        }
        uint32_t mask = rd16(p + pos + 2);
        if (mask == 0 || (mask & ~cfw_obj_tween_mask(obj)) || (p[pos + 5] > 3 && p[pos + 5] != CFW_EASE_CURVE)) {
            return CFW_BAD_RECORD;
        }
        if (p[pos + 4] && !cfw_anim_find(a, obj->id)) {
            fresh++;
        }
        pos += cfw_anim_entry_len(p + pos);
        if (pos > n) {
            return CFW_BAD_LENGTH;
        }
    }
    if (fresh > slots) {
        return CFW_NO_MEMORY;
    }
    if (p[0] >= 1) {
        a->period_ms = p[0];
    }
    uint32_t unit = a->period_ms * 128u / 125u, now = cfw_clock() - a->dark_time;
    if (!unit) unit = 1;
    int started = 0;
    cfw_dirty_none(a);
    pos = 2;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *e = p + pos;
        cfw_obj *obj = cfw_obj_find(o, rd16(e));
        uint32_t mask = rd16(e + 2);
        uint8_t frames = e[4];
        const uint8_t *v = e + 6;
        cfw_anim *g = cfw_anim_find(a, obj->id);
        if (frames == 0) {
            cfw_dirty_add(a, obj);
            for (uint32_t k = 0; k < CFW_ANIM_VALUES; k++) {
                if (mask & (1u << k)) {
                    cfw_obj_set_value(obj, k, rd16s(v));
                    v += 2;
                }
            }
            cfw_dirty_add(a, obj);
            if (g) {
                g->dur = 0;
            }
        } else {
            if (!g) {
                for (uint32_t j = 0; j < a->count && !g; j++) {
                    if (!a->items[j].dur) {
                        g = &a->items[j];
                    }
                }
                if (!g) {
                    g = &a->items[a->count++];
                }
            }
            for (uint32_t k = 0; k < CFW_ANIM_VALUES; k++) {
                if (mask & (1u << k)) {
                    int16_t to = rd16s(v);
                    v += 2;
                    if (k >= CFW_ANIM_GLIDES) {
                        cfw_obj_set_value(obj, k, to);
                    } else {
                        g->to[k] = to;
                        g->from[k] = cfw_obj_value(obj, k);
                    }
                }
            }
            g->id = obj->id;
            g->mask = (uint16_t)mask;
            g->start = now - unit;
            g->dur = (uint16_t)(frames * unit);
            g->easing = e[5];
            if (e[5] == CFW_EASE_CURVE) {
                for (int k = 0; k < 4; k++) g->curve[k] = v[k];
            }
            started = 1;
        }
        pos += cfw_anim_entry_len(e);
    }
    o->revision++;
    cfw_dirty_present(a);
    if (started) {
        a->active = 1;
        cfw_kick(a);
    }
    return CFW_OK;
}

#define CFW_DIRECT_CMDS ((1u << CFW_BLIT) | (1u << CFW_FILL) | (1u << CFW_FLUSH) | (1u << CFW_TEXT) | \
                         (1u << CFW_ASSET_DRAW) | (1u << CFW_ASSET_TEXT) | (1u << CFW_SHAPES))

CFW_COLD static void cfw_scene_touch_asset(cfw_objs *o, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; n >= 2 && i < o->shown_count; i++) {
        cfw_obj *obj = cfw_obj_find(o, o->shown[i]);
        if (obj && obj->kind != CFW_OBJ_SHAPE && obj->asset == rd16(p)) {
            cfw_scene_touch(o, obj);
        }
    }
}

CFW_COLD static uint8_t cfw_run_record(uint8_t cmd, const uint8_t *p, uint32_t n)
{
    cfw_objs *o = cfw_objects();
    if (cmd < 32 && ((CFW_DIRECT_CMDS >> cmd) & 1u)) {
        cfw_window();
        o->direct = 1;
    }
    if (cmd == CFW_ASSET_PUT) {
        cfw_scene_touch_asset(o, p, n);
        uint8_t status = cfw_asset_put(p, n);
        cfw_scene_touch_asset(o, p, n);
        return status;
    }
    if (cmd == CFW_ASSET_CLEAR) {
        o->dirty_full = 1;
    }
    switch (cmd) {
    case CFW_BLIT:  return cfw_blit(p, n);
    case CFW_FILL:  return cfw_fill(p, n);
    case CFW_FLUSH: return cfw_flush_cmd(p, n);
    case CFW_TEXT:  return cfw_text(p, n);
    case CFW_ASSET_DRAW:  return cfw_asset_draw(p, n);
    case CFW_ASSET_TEXT:  return cfw_asset_text(p, n);
    case CFW_ASSET_CLEAR: return cfw_asset_clear();
    case CFW_SHAPES: return cfw_shapes(p, n);
    case CFW_OBJ_PUT:     return cfw_obj_put(p, n);
    case CFW_OBJ_SHOW:    return cfw_obj_show(p, n);
    case CFW_OBJ_HIDE:    return cfw_obj_hide(p, n);
    case CFW_OBJ_CONTROL: return cfw_obj_control(p, n);
    case CFW_OBJ_ANIM:    return cfw_obj_anim(p, n);
    default:        return CFW_BAD_COMMAND;
    }
}

CFW_COLD static uint8_t cfw_run_message(const uint8_t *m, uint32_t n, uint8_t *done)
{
    uint32_t pos = 0;
    uint8_t deferred = 0;
    *done = 0;
    while (pos < n) {
        if (n - pos < 3) {
            return CFW_BAD_RECORD;
        }
        uint8_t cmd = m[pos];
        uint32_t len = rd16(m + pos + 1);
        pos += 3;
        if (len > n - pos) {
            return CFW_BAD_RECORD;
        }
        uint8_t status = cfw_run_record(cmd, m + pos, len);
        if (status == CFW_PANEL_OFF) {
            deferred = 1;
        } else if (status != CFW_OK) {
            return status;
        }
        pos += len;
        (*done)++;
    }
    return deferred ? CFW_PANEL_OFF : CFW_OK;
}

#define CFW_STREAM_FIRST 0x01u
#define CFW_STREAM_LAST  0x02u
#define CFW_STREAM_ONCE  0x04u
#define CFW_STREAM_LZ4   0x08u

static int32_t cfw_lz4(const uint8_t *ip, const uint8_t *iend, uint8_t *out, uint32_t cap)
{
    uint8_t *op = out, *oend = out + cap;
    for (;;) {
        if (ip >= iend) return -1;
        uint32_t token = *ip++, lit = token >> 4, b;
        if (lit == 15) {
            do {
                if (ip >= iend) return -1;
                b = *ip++;
                lit += b;
            } while (b == 255);
        }
        if (lit > (uint32_t)(iend - ip) || lit > (uint32_t)(oend - op)) return -1;
        while (lit--) *op++ = *ip++;
        if (ip == iend) return (int32_t)(op - out);
        if (iend - ip < 2) return -1;
        uint32_t off = ip[0] | (uint32_t)ip[1] << 8, len = (token & 15u) + 4u;
        ip += 2;
        if (off == 0 || off > (uint32_t)(op - out)) return -1;
        if ((token & 15u) == 15u) {
            do {
                if (ip >= iend) return -1;
                b = *ip++;
                len += b;
            } while (b == 255);
        }
        if (len > (uint32_t)(oend - op)) return -1;
        const uint8_t *m = op - off;
        while (len--) *op++ = *m++;
    }
}

CFW_COLD static void cfw_stream(const uint8_t *p, uint32_t n)
{
    cfw_ctx *c = cfw_context();
    uint8_t *buf = cfw_msg_buf();
    uint8_t body[2] = { 0, 0 };
    uint8_t status = CFW_OK;
    if (n < 2) {
        cfw_reply(CFW_STREAM, CFW_BAD_LENGTH, body, sizeof body);
        return;
    }
    uint8_t seq = p[0], flags = p[1];
    const uint8_t *data = p + 2;
    uint32_t len = n - 2;
    body[0] = seq;
    if (flags & CFW_STREAM_FIRST) {
        if (len < 4) {
            status = CFW_BAD_LENGTH;
        } else {
            c->msg_total = rd16(data);
            c->msg_crc = rd16(data + 2);
            c->msg_len = 0;
            c->msg_active = 1;
            c->msg_lz4 = (flags & CFW_STREAM_LZ4) != 0;
            data += 4;
            len -= 4;
            if (c->msg_total > CFW_MSG_MAX) {
                status = CFW_TOO_BIG;
            }
        }
    } else if (!c->msg_active) {
        status = CFW_BAD_SEQ;
    } else if ((uint8_t)(c->msg_seq + 1) != seq) {
        status = CFW_BAD_SEQ;
    }
    if (status == CFW_OK) {
        if (len > (uint32_t)(c->msg_total - c->msg_len)) {
            status = CFW_TOO_BIG;
        } else {
            uint8_t *dst = buf + (c->msg_lz4 ? CFW_MSG_MAX - c->msg_total : 0) + c->msg_len;
            for (uint32_t i = 0; i < len; i++) {
                dst[i] = data[i];
            }
            c->msg_len = (uint16_t)(c->msg_len + len);
            c->msg_seq = seq;
        }
    }
    if (status == CFW_OK && !(flags & CFW_STREAM_LAST)) {
        return;
    }
    if (status == CFW_OK) {
        c->msg_active = 0;
        if (c->msg_len != c->msg_total) {
            status = CFW_BAD_LENGTH;
        } else if (cfw_crc16(buf + (c->msg_lz4 ? CFW_MSG_MAX - c->msg_total : 0), c->msg_len) != c->msg_crc) {
            status = CFW_BAD_CRC;
        } else if ((flags & CFW_STREAM_ONCE) && c->done_valid && c->done_total == c->msg_total && c->done_crc == c->msg_crc) {
            status = c->done_status;
            body[1] = c->done_records;
        } else {
            uint32_t run = c->msg_len;
            if (c->msg_lz4) {
                const uint8_t *m = buf + CFW_MSG_MAX - c->msg_total;
                uint32_t block = c->msg_total >= 2 ? c->msg_total - 2u : 0u;
                run = c->msg_total >= 3 ? rd16(m) : 0u;
                if (!run || run + (block >> 8) + 32u > CFW_MSG_MAX ||
                    cfw_lz4(m + 2, buf + CFW_MSG_MAX, buf, run) != (int32_t)run) {
                    status = CFW_BAD_RLE;
                    run = 0;
                }
            }
            if (status == CFW_OK) {
                FW_LCD_LOCK(-1);
                status = cfw_run_message(buf, run, &body[1]);
                FW_LCD_UNLOCK();
            }
            c->stream_msgs++;
            c->done_total = c->msg_total;
            c->done_crc = c->msg_crc;
            c->done_records = body[1];
            c->done_status = status;
            c->done_valid = 1;
        }
    }
    if (status != CFW_OK) {
        c->msg_active = 0;
        if (status != CFW_PANEL_OFF) {
            c->stream_errors++;
        }
    }
    c->last_status = status;
    cfw_reply(CFW_STREAM, status, body, sizeof body);
}

CFW_COLD static void cfw_stats(void)
{
    cfw_ctx *c = cfw_context();
    uint8_t body[12];
    body[0] = (uint8_t)c->stream_msgs;
    body[1] = (uint8_t)(c->stream_msgs >> 8);
    body[2] = (uint8_t)c->stream_errors;
    body[3] = (uint8_t)(c->stream_errors >> 8);
    body[4] = (uint8_t)c->stock_swallowed;
    body[5] = (uint8_t)(c->stock_swallowed >> 8);
    body[6] = c->last_status;
    body[7] = c->msg_active;
    body[8] = (uint8_t)c->msg_len;
    body[9] = (uint8_t)(c->msg_len >> 8);
    body[10] = (uint8_t)(CFW_MSG_MAX >> 8);
    body[11] = (uint8_t)(FW_CFW_RAM_SIZE >> 8);
    cfw_reply(CFW_STATS, CFW_OK, body, sizeof body);
}

CFW_COLD static void cfw_peek(const uint8_t *p, uint32_t n)
{
    if (n < 5) {
        cfw_reply(CFW_PEEK, CFW_BAD_LENGTH, 0, 0);
        return;
    }
    uint32_t addr = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    uint32_t len = p[4] > 16 ? 16 : p[4];
    cfw_reply(CFW_PEEK, CFW_OK, FW_PEEK_PTR(addr), len);
}

CFW_COLD static void cfw_ping(void)
{
    uint8_t id[16];
    uint32_t n = 0, rev = CFW_PROTOCOL;
    const char *prefix = "G1CFW/";
    while (*prefix) {
        id[n++] = (uint8_t)*prefix++;
    }
    if (rev >= 10) {
        id[n++] = (uint8_t)('0' + rev / 10);
    }
    id[n++] = (uint8_t)('0' + rev % 10);
    id[n++] = 0;
    id[n++] = FW_BASE_MAJOR;
    id[n++] = FW_BASE_MINOR;
    id[n++] = FW_BASE_PATCH;
    cfw_reply(CFW_PING, CFW_OK, id, n);
}

CFW_COLD int cfw_rx(const uint8_t *data, uint32_t len)
{
    if (len >= 1 && cfw_stock_writes_our_ram(data, len)) {
        cfw_context()->stock_swallowed++;
        return 0;
    }
    if (len < 1 || data[0] != CFW_SID) {
        cfw_note_stock_mic_command(data, len);
        return FW_SPEC_BLE_COMMAND_HOOK(data, len);
    }
    if (len < 2) {
        cfw_reply(0xFF, CFW_BAD_LENGTH, 0, 0);
        return 0;
    }
    switch (data[1]) {
    case CFW_PING:
        cfw_ping();
        break;
    case CFW_INFO:
        cfw_info();
        break;
    case CFW_BLIT:
    case CFW_FILL:
    case CFW_FLUSH:
    case CFW_TEXT:
    case CFW_ASSET_PUT:
    case CFW_ASSET_DRAW:
    case CFW_ASSET_TEXT:
    case CFW_ASSET_CLEAR:
    case CFW_SHAPES:
    case CFW_OBJ_PUT:
    case CFW_OBJ_SHOW:
    case CFW_OBJ_HIDE:
    case CFW_OBJ_CONTROL:
    case CFW_OBJ_ANIM: {
        FW_LCD_LOCK(-1);
        uint8_t status = cfw_run_record(data[1], data + 2, len - 2);
        FW_LCD_UNLOCK();
        cfw_reply(data[1], status, 0, 0);
        cfw_panel_for_content();
        break;
    }
    case CFW_OBJ_STATE:
        cfw_obj_state(data + 2, len - 2);
        break;
    case CFW_ANIM_STATE:
        cfw_anim_state();
        break;
    case CFW_ASSET_INFO:
        cfw_asset_info();
        break;
    case CFW_PANEL:
        cfw_panel_cmd(data + 2, len - 2);
        break;
    case CFW_STREAM:
        cfw_stream(data + 2, len - 2);
        cfw_panel_for_content();
        break;
    case CFW_STATS:
        cfw_stats();
        break;
    case CFW_PEEK:
        cfw_peek(data + 2, len - 2);
        break;
    case CFW_INPUT_CONTROL:
        cfw_input_control(data + 2, len - 2);
        break;
    case CFW_INPUT_STATE:
        cfw_input_report();
        break;
    case CFW_VIEW:
        cfw_view_cmd(data + 2, len - 2);
        break;
    case CFW_IMU_CONTROL:
        cfw_imu_control(data + 2, len - 2);
        break;
    case CFW_MIC_CONTROL:
        cfw_mic_control(data + 2, len - 2);
        break;
    case CFW_ANCS_CONTROL:
        cfw_ancs_control(data + 2, len - 2);
        break;
    case CFW_ANCS_RECORD: {
        fw_send_fn send = FW_SEND_OF(FW_GET_CTX());
        send(data, len);
        break;
    }
    default:
        cfw_reply(data[1], CFW_BAD_COMMAND, 0, 0);
        break;
    }
    return 0;
}
