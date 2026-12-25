#ifndef MM_STORAGE_DIAG_H
#define MM_STORAGE_DIAG_H
#include <stddef.h>
#include <stdint.h>
typedef struct { uint32_t v[22]; } mm_storage_snapshot;
void glassly_storage_snapshot(mm_storage_snapshot *owned);
int mm_storage_topology_json(char *out, size_t capacity);
int glassly_storage_badmap_read(uint8_t *owned116, uint32_t *actual_length);
uint32_t glassly_storage_badmap_crc(const uint8_t *record116);
int glassly_storage_badmap_valid(const uint8_t *bitmap96);
int mm_storage_badmap_json(char *out,size_t capacity,uint8_t *owned116);
#endif
