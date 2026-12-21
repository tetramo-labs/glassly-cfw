#include "cfw.h"

#define RN_ENTRIES 24u
#if CFW_BASE_LEGACY
#define RN_CELL_BUSINESS BIZ_GLASSLY
#define RN_CELL_CALLBACK ((uint32_t)(uintptr_t)cfw_rn_cbs.slot[0])
#else
#define RN_CELL_BUSINESS 0x12u
#define RN_CELL_CALLBACK FWA_launcher_file_callback
#endif

void cfw_zero(void *p, uint32_t n) {
    memset(p, 0, n);
}

/* The registry entry whose `sub` word holds the context pointer. Only the
 * duplicate check and unregister read `sub`. On 1.0.4.12 it is the module's own
 * entry. 1.0.8.13 registers up to 26 callbacks for 24 entries, so the module
 * takes none there and uses the launcher's file entry, which is never
 * unregistered. */
uint8_t *cfw_rn_entry(void) {
    uint8_t *e = (uint8_t *)(uintptr_t)FWA_rnlink_registry, *found = 0;
    for (uint32_t i = 0; i < RN_ENTRIES; i++, e += CFW_BASE_RN_STRIDE) {
        if (*(const uint8_t volatile *)(e + CFW_BASE_RN_USED) == 0) continue;
        if (*(const uint8_t volatile *)(e + CFW_BASE_RN_BUSINESS) != RN_CELL_BUSINESS) continue;
        if (*(const uint32_t volatile *)e != RN_CELL_CALLBACK) continue;
        if (*(const uint32_t volatile *)(e + CFW_BASE_RN_SUB)) return e;
        if (!found) found = e;
    }
    return found;
}

static customCfwContext **cfw_ctx_cell(void) {
    uint8_t *e = cfw_rn_entry();
    return e ? (customCfwContext **)(e + CFW_BASE_RN_SUB) : 0;
}

customCfwContext *cfw_ctx_peek(void) {
    customCfwContext **cell = cfw_ctx_cell();
    if (!cell) return 0;
    customCfwContext *c = *cell;
    if (!c || c->magic != CFW_CTX_MAGIC || c->ctx_size != (uint32_t)sizeof(*c)) return 0;
    return c;
}

customCfwContext *cfw_ctx(void) {
    customCfwContext *c = cfw_ctx_peek();
    if (c) return c;
    customCfwContext **cell = cfw_ctx_cell();
    if (!cell) return 0;
    c = (customCfwContext *)fw_memalign(8, (uint32_t)sizeof(*c));
    if (!c) return 0;
    cfw_zero(c, (uint32_t)sizeof(*c));
    c->magic = CFW_CTX_MAGIC;
    c->ctx_size = (uint32_t)sizeof(*c);
    /* the largest store the heap grants; IDENT reports the size obtained */
    static const uint32_t sizes[] = { 256u * 1024u, 192u * 1024u, 128u * 1024u, 96u * 1024u, STORE_KIB_MIN * 1024u };
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]) && !c->store; i++) {
        c->store = (uint8_t *)fw_memalign(16, sizes[i]);
        if (c->store) { c->store_bytes = sizes[i]; c->store_granules = sizes[i] / STORE_GRANULE; }
    }
    if (!c->store) { fw_free(c); return 0; }
    *cell = c;   /* publish last: readers validate magic + size */
    return c;
}
