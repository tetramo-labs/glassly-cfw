#include "cfw_context.h"

#ifndef CFW_CONTEXT_POINTER_VALID
#define CFW_CONTEXT_POINTER_VALID(ctx) \
    (((uintptr_t)(ctx) & 3) == 0 && (uintptr_t)(ctx) - 0x20000000u < 0x00800000u)
#endif

static customCfwContext *peekCustomCfwContext(void) {
    customCfwContext *ctx = __atomic_load_n((customCfwContext **)CFW_CTX_SLOT, __ATOMIC_ACQUIRE);
    if (CFW_CONTEXT_POINTER_VALID(ctx) && ctx->magic == CFW_CTX_MAGIC &&
        ctx->ctx_size == (uint32_t)sizeof(customCfwContext))
        return ctx;
    return 0;
}

static customCfwContext *getCustomCfwContext(void) {
    for (;;) {
        customCfwContext *expected = __atomic_load_n((customCfwContext **)CFW_CTX_SLOT, __ATOMIC_ACQUIRE);
        customCfwContext *ctx = peekCustomCfwContext();
        if (ctx) return ctx;
        ctx = (customCfwContext *)cfw_malloc(sizeof(customCfwContext));
        if (!ctx) return 0;
        #pragma clang loop unroll(disable)
        for (uint32_t i = 0; i < sizeof(customCfwContext); i++) ((volatile uint8_t *)ctx)[i] = 0;
        ctx->magic = CFW_CTX_MAGIC;
        ctx->ctx_size = (uint32_t)sizeof(customCfwContext);   /* 2.2.10.38 */
        ctx->diag_hide = 1;
        for (uint32_t i = 0; i < CFW_FID_RING; i++) ctx->recent_fids[i] = 0xffff;
        if (__atomic_compare_exchange_n((customCfwContext **)CFW_CTX_SLOT, &expected,
                                         ctx, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
            return ctx;
        FW_FREE(ctx);
    }
}
