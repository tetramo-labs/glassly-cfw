#ifndef MM_RECT_COPY_COMMANDS_H
#define MM_RECT_COPY_COMMANDS_H
#include "geometry.h"
int mm_rect_copy_validate(const mm_raster *,const uint8_t *,size_t);
int mm_rect_copy_draw(const mm_raster *,const uint8_t *,size_t);
#endif
