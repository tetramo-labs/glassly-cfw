#pragma once
#include <stdint.h>

#define CFW_SHAPE_PATH 18u
#define CFW_PATH_MAX_EDGES 512u
#define CFW_PATH_MAX_BYTES 8192u
#define CFW_PATH_SCENE_EDGES 4096u
#define CFW_PATH_MAX_COMMANDS 1024u
typedef struct { int32_t x0, y0, x1, y1; } cfw_edge;
typedef struct {
    uint16_t count;
    uint8_t rule;
    uint8_t pad;
    cfw_edge edges[];
} cfw_path;
typedef struct {
    int32_t angle, from, to;
    int16_t px, py;
    uint32_t started;
    uint16_t duration;
    uint8_t curve[4];
} cfw_rotation;

typedef struct {
    cfw_edge edges[CFW_PATH_MAX_EDGES];
    int32_t xs[CFW_PATH_MAX_EDGES];
    int8_t winds[CFW_PATH_MAX_EDGES];
} cfw_vector_work;
