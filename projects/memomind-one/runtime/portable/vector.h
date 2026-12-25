#ifndef MEMOMIND_PORTABLE_VECTOR_H
#define MEMOMIND_PORTABLE_VECTOR_H
#include "geometry.h"
#define MM_VECTOR_MAX_EDGES 512u
#define MM_VECTOR_MAX_BYTES 8192u
#define MM_VECTOR_MAX_COMMANDS 1024u
#define MM_VECTOR_MAX_DIMENSION 1024u
#define MM_VECTOR_MAX_ANGLE (360*256*100)
typedef struct { int32_t x0,y0,x1,y1; } mm_vector_edge;
typedef struct {
    mm_vector_edge edges[MM_VECTOR_MAX_EDGES];
    int32_t xs[MM_VECTOR_MAX_EDGES];
    int8_t winds[MM_VECTOR_MAX_EDGES];
} mm_vector_work;
typedef struct { uint16_t count; uint8_t rule,pad; mm_vector_edge edges[]; } mm_vector_path;
typedef struct { int32_t angle; int16_t px,py; } mm_vector_rotation;
typedef struct { int16_t x,y; uint16_t scale; mm_vector_rotation rotation; } mm_vector_transform;
enum { MM_VECTOR_MESSAGE=-1, MM_VECTOR_CAPACITY=-2, MM_VECTOR_TARGET=-3,
       MM_VECTOR_ALIAS=-4, MM_VECTOR_TRANSFORM=-5 };
size_t mm_vector_path_bytes(unsigned count);
int mm_vector_compile(mm_vector_work *work,size_t work_bytes,const uint8_t *commands,
                      size_t length,uint8_t rule,mm_vector_path *path,size_t capacity);
int mm_vector_draw_path(const mm_raster *target,mm_vector_work *work,size_t work_bytes,
                        const mm_vector_path *path,size_t path_bytes,
                        const mm_vector_transform *transform,uint8_t color);
int mm_vector_draw_shape(const mm_raster *target,mm_vector_work *work,size_t work_bytes,
                         const uint8_t *record,size_t length,const mm_vector_rotation *rotation);
#ifdef MM_SCENE_EXTERNAL_STORE
#include "scene_store.h"
int mm_vector_draw_path_reader(const mm_raster *,mm_vector_work *,size_t,
                               const mm_scene_bytes *,const mm_vector_transform *,uint8_t);
#endif
#endif
