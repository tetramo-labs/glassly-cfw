/* NIMO 1.1.6.4 Hangul face. Only its two callback pointers change. Lookup
 * still uses the original cmaps and pixel unpacking uses the stock decoder.
 * No shared scratch: LVGL may request another glyph while drawing one. */
#include "stock.h"

typedef struct {
    uint32_t base;
    struct { uint8_t delta, metric; } item[8];
} glyph_group;

typedef struct {
    nimo_glyph_record metrics[39];
    glyph_group groups[1443];
} compact_table;

_Static_assert(sizeof(glyph_group) == 20, "packed font group");

static nimo_glyph_record expand(uint32_t gid)
{
    const compact_table *table = (const compact_table *)0x0443ea88;
    const glyph_group *g = &table->groups[gid / 8];
    nimo_glyph_record r = table->metrics[g->item[gid % 8].metric];
    r.index_adv |= g->base + g->item[gid % 8].delta;
    return r;
}

int compact_metrics(const nimo_font *font, nimo_glyph_dsc *out, uint32_t cp, uint32_t next)
{
    (void)next; /* no kerning table */
    typedef uint32_t (*lookup_fn)(const nimo_font_dsc *, uint32_t);
    uint32_t gid = ((lookup_fn)0x04264dee)(font->dsc, cp == 9 ? 32 : cp);
    if (!gid || gid >= 11537) return 0;
    nimo_glyph_record r = expand(gid);
    unsigned scale = cp == 9 ? 2 : 1;
    out->adv_w = ((r.index_adv >> 20) * scale + 8) >> 4;
    out->box_w = r.box_w * scale;
    out->box_h = r.box_h;
    out->ofs_x = r.ofs_x;
    out->ofs_y = r.ofs_y;
    out->stride = 0;
    out->format = 1;
    out->flags &= ~1u;
    out->gid = gid;
    return 1;
}

const void *compact_bitmap(const nimo_glyph_dsc *glyph, void *draw_buf)
{
    if (!glyph->gid || glyph->gid >= 11537) return 0;
    /* The decoder indexes glyph_dsc[gid] and reserves zero for missing
     * glyphs. Give it a local two-entry table and the original bitmap. */
    nimo_glyph_record records[2];
    records[1] = expand(glyph->gid);
    nimo_font font = *(const nimo_font *)glyph->resolved_font;
    struct {
        nimo_font_dsc tables;
        uint32_t rest[4];
    } face;
    __builtin_memcpy(&face, font.dsc, sizeof(face));
    face.tables.glyph_dsc = records;
    font.dsc = &face.tables;
    nimo_glyph_dsc local = { .resolved_font = &font, .gid = 1, .flags = glyph->flags, .stride = glyph->stride };
    typedef const void *(*bitmap_fn)(const nimo_glyph_dsc *, void *);
    return ((bitmap_fn)0x04264ede)(&local, draw_buf);
}
