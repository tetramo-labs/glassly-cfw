#ifndef MM_FLASH_BROKER_H
#define MM_FLASH_BROKER_H
#include "flash_store.h"
int glassly_flash_broker_bind(mm_flash_callbacks *,uint8_t unavailable[32]);
void glassly_flash_broker_worker(void *);
void glassly_flash_broker_entry(void *);
#endif
