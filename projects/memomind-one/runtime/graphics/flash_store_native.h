#ifndef MM_GRAPHICS_FLASH_STORE_NATIVE_H
#define MM_GRAPHICS_FLASH_STORE_NATIVE_H
#include "flash_store.h"
#define MM_FLASH_NATIVE_BASE UINT32_C(0x00700000)
#define MM_FLASH_NATIVE_END UINT32_C(0x00800000)
#define MM_FLASH_NATIVE_SRAM_BASE UINT32_C(0x02000000)
#define MM_FLASH_NATIVE_SRAM_END UINT32_C(0x02100000)
enum { MM_FLASH_NATIVE_ARGUMENT=-19713, MM_FLASH_NATIVE_STATE=-19714,
       MM_FLASH_NATIVE_RANGE=-19715, MM_FLASH_NATIVE_BAD_SECTOR=-19716,
       MM_FLASH_NATIVE_ALIAS=-19717, MM_FLASH_NATIVE_VERIFY=-19718,
       MM_FLASH_NATIVE_BUSY=-19719 };
enum { MM_FLASH_NATIVE_NONE=0, MM_FLASH_NATIVE_READ=1,
       MM_FLASH_NATIVE_PROGRAM=2, MM_FLASH_NATIVE_ERASE=3,
       MM_FLASH_NATIVE_READBACK=4 };
typedef struct {
    uint32_t magic;
    int32_t last_native_status;
    uint8_t real_unavailable[32];
    uint8_t verification[256];
    uint8_t busy,phase;
} mm_flash_native;
int mm_flash_native_init(mm_flash_native *,const uint8_t acquired_real_map[32]);
int mm_flash_native_callbacks(mm_flash_native *,mm_flash_callbacks *);
int mm_flash_native_read(void *,uint32_t,void *,size_t);
int mm_flash_native_erase(void *,uint32_t,size_t);
int mm_flash_native_program(void *,uint32_t,const void *,size_t);
#ifdef MM_FLASH_NATIVE_HOST_TEST
int mm_flash_test_read(uint32_t,uint32_t,void *,uint32_t);
int mm_flash_test_program(uint32_t,uint32_t,const void *,uint32_t);
int mm_flash_test_erase(uint32_t,uint32_t,uint32_t);
void mm_flash_test_cache(uint32_t,uint32_t,uint32_t);
#endif
#endif
