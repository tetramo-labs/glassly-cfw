#ifndef NIMO_TEXT_H
#define NIMO_TEXT_H
#include <stddef.h>
#include <stdint.h>
#include "scene.h"

#define NIMO_TEXT_MAX_BYTES 255u

int nimo_builtin_text(void *user, const mm_raster *target, const uint8_t *src, size_t len, mm_scene_dirty *dirty);
#endif
