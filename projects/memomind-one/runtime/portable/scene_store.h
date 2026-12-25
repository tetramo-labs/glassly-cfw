#ifndef MM_SCENE_STORE_H
#define MM_SCENE_STORE_H
#include <stddef.h>
#include <stdint.h>
typedef struct {
    void *user;
    uint32_t capacity;
    int (*read)(void *,uint32_t,void *,size_t);
    int (*begin)(void *);
    int (*write)(void *,uint32_t,const void *,size_t);
    int (*commit)(void *);
    void (*abort)(void *);
    void (*reset)(void *);
    int (*aliases)(void *,const void *,size_t);
} mm_scene_store;
typedef struct {
    const uint8_t *ram;
    const mm_scene_store *store;
    uint32_t offset,length;
} mm_scene_bytes;
int mm_scene_bytes_read(const mm_scene_bytes *,uint32_t,void *,size_t);
int mm_scene_bytes_sub(const mm_scene_bytes *,uint32_t,uint32_t,mm_scene_bytes *);
typedef struct {
    mm_scene_bytes bytes;
    uint32_t start,used;
    uint8_t data[256];
} mm_scene_cursor;
int mm_scene_cursor_init(mm_scene_cursor *,const mm_scene_bytes *);
int mm_scene_cursor_read(mm_scene_cursor *,uint32_t,void *,size_t);
struct mm_flash_store_adapter;
#endif
