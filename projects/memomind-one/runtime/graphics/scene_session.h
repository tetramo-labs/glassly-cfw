#ifndef MM_SCENE_SESSION_H
#define MM_SCENE_SESSION_H
#include "scene.h"
#ifdef MM_FLASH_SCENE
#include "scene_flash_store.h"
#endif

#define MM_SCENE_SESSION_BUDGET (170u * 1024u)
#define MM_SCENE_SESSION_HEADROOM (48u * 1024u)

typedef struct {
    void *user;
    void *(*allocate)(void *, size_t);
    void (*deallocate)(void *, void *);
    uint32_t (*free_bytes)(void *);
    uint32_t (*now_ms)(void *);
    int (*active)(void *);
    void (*present)(void *, const mm_raster *, const mm_scene_dirty *);
    void (*settled)(void *, uint16_t);
    int (*builtin_text)(void *,const mm_raster *,const uint8_t *,size_t,
                        mm_scene_dirty *,uint32_t *,size_t);
#ifdef MM_DIAGNOSTIC_COMMANDS
    void (*frame)(void *,const uint8_t *,size_t);
#endif
} mm_scene_session_hooks;

typedef struct {
#ifdef MM_FLASH_SCENE
    mm_flash_store flash;
    uint8_t *flash_workspace;
#endif
    mm_scene_context core;
    mm_scene_session_hooks hooks;
    mm_raster raster;
    size_t budget, headroom, live_bytes, peak_bytes;
    uint32_t timer_started, timer_period;
    uint32_t denied_allocations;
    uint8_t initialized, timer_armed;
#ifdef MM_RAW_PRESENT
    mm_scene_dirty bundle_dirty;
    uint8_t bundle_full;
    uint8_t lens;
#endif
} mm_scene_session;

int mm_scene_session_init(mm_scene_session *, const mm_scene_session_hooks *,
                          const mm_raster *, size_t budget, size_t headroom,
                          uint32_t store_limit);
int mm_scene_session_dispatch(mm_scene_session *, const uint8_t *, size_t);
void mm_scene_session_pump(mm_scene_session *);
void mm_scene_session_dispose(mm_scene_session *);
#endif
