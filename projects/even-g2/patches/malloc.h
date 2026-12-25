#pragma once

typedef void *(*malloc_fn)(uint32_t);
typedef void (*free_fn)(void *);
typedef void *(*heap_malloc_fn)(uint32_t descriptor, uint32_t size);
typedef void (*heap_free_fn)(uint32_t descriptor, void *ptr);

#define FW_MALLOC  ((malloc_fn)0x0045855fU)
#define FW_FREE    ((free_fn)0x004585a3U)
#define FW_HEAP_MALLOC ((heap_malloc_fn)0x0048d981U)
#define FW_HEAP_FREE   ((heap_free_fn)0x0048da9fU)
#define FW_HEAP_13_DESCRIPTOR 0x20000358U

static void *cfw_malloc(uint32_t size);
static void *cfw_heap13_malloc(uint32_t size);
static void cfw_heap13_free(void *ptr);
typedef struct {
    uint32_t free_bytes;
    uint32_t max_alloc;
} cfw_heap_stats;
static cfw_heap_stats tlsf_arena_stats(uint32_t arena, uint32_t arena_size);
static cfw_heap_stats heap_object_stats(uint32_t descriptor, uint32_t arena, uint32_t arena_size);

#define TLSF_CONTROL_BYTES 0x0c74U
#define TLSF_BLOCK_MIN     12U
#define TLSF_FREE_INVALID  0xffffffffU
