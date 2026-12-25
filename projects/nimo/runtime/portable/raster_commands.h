#ifndef MM_RASTER_COMMANDS_H
#define MM_RASTER_COMMANDS_H
#include "geometry.h"
int mm_raster_command_validate(const mm_raster *,const uint8_t *,size_t);
int mm_raster_command_draw(const mm_raster *,const uint8_t *,size_t);
#endif
