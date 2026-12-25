#ifndef MM_PORTABLE_FLASH_STORE_H
#define MM_PORTABLE_FLASH_STORE_H
#include <stddef.h>
#include <stdint.h>
#define MM_FLASH_LOGICAL_BYTES UINT32_C(262144)
#define MM_FLASH_PHYSICAL_BYTES UINT32_C(1048576)
#define MM_FLASH_SECTOR_BYTES UINT32_C(4096)
#define MM_FLASH_PAGE_BYTES UINT32_C(256)
#define MM_FLASH_LOGICAL_SECTORS 64u
#define MM_FLASH_PHYSICAL_SECTORS 256u
#define MM_FLASH_UNAVAILABLE_BYTES 32u
#define MM_FLASH_MIN_USABLE_SECTORS 129u
#define MM_FLASH_UNMAPPED UINT16_MAX

enum { MM_FLASH_OK=0, MM_FLASH_ARGUMENT=-1, MM_FLASH_GEOMETRY=-2,
       MM_FLASH_STATE=-3, MM_FLASH_RANGE=-4, MM_FLASH_IO=-5,
       MM_FLASH_POISONED=-6, MM_FLASH_NO_SPACE=-7, MM_FLASH_ALIAS=-8 };
typedef struct {
    uint32_t physical_base,physical_bytes,logical_bytes,sector_bytes,page_bytes;
} mm_flash_geometry;
typedef struct {
    void *user;
    int (*read)(void *,uint32_t,void *,size_t);
    int (*erase)(void *,uint32_t,size_t);
    int (*program)(void *,uint32_t,const void *,size_t);
} mm_flash_callbacks;
typedef struct {
    mm_flash_callbacks io;
    uint8_t *workspace;
    uint32_t base,magic;
    uint16_t active[MM_FLASH_LOGICAL_SECTORS],staged[MM_FLASH_LOGICAL_SECTORS];
    uint8_t unavailable[MM_FLASH_UNAVAILABLE_BYTES];
    uint16_t next_sector;
    uint8_t transaction,poisoned;
} mm_flash_store;

int mm_flash_store_init(mm_flash_store *,const mm_flash_geometry *,
                        const mm_flash_callbacks *,const uint8_t unavailable[MM_FLASH_UNAVAILABLE_BYTES],
                        void *workspace,size_t workspace_bytes);
int mm_flash_store_begin(mm_flash_store *);
int mm_flash_store_read(mm_flash_store *,uint32_t offset,void *out,size_t length);
int mm_flash_store_write(mm_flash_store *,uint32_t offset,const void *data,size_t length);
int mm_flash_store_commit(mm_flash_store *);
int mm_flash_store_abort(mm_flash_store *);
int mm_flash_store_view(mm_flash_store *,uint32_t offset,size_t max_length,
                        const uint8_t **view,size_t *length);
#endif
