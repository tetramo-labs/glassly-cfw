#include "include.h"
#include "ble_user_service.h"
#include "ble_fota_service.h"

// FE02 / 0101 (write with response), 010A (notify), 2902 (subscription).
static const u8 profile[] = {
    // The SDK's FF12 update handler owns handles 1 through 6.
    10,0, 2,0, 1,0, 0,0x28, 0x12,0xff,
    13,0, 2,0, 2,0, 3,0x28, 6,3,0, 0x15,0xff,
     8,0, 6,1, 3,0, 0x15,0xff,
    13,0, 2,0, 4,0, 3,0x28, 0x10,5,0, 0x14,0xff,
     8,0, 0,0, 5,0, 0x14,0xff,
    10,0, 10,1, 6,0, 2,0x29, 0,0,

    10,0, 2,0, 7,0, 0,0x28, 2,0xfe,
    13,0, 2,0, 8,0, 3,0x28, 8,9,0, 1,1,
     8,0, 8,1, 9,0, 1,1,
    13,0, 2,0, 10,0, 3,0x28, 0x10,11,0, 10,1,
     8,0, 0,0, 11,0, 10,1,
    10,0, 10,1, 12,0, 2,0x29, 0,0,
    // 010B is read-only. Preserve all existing handles, including the CCCD.
    13,0, 2,0, 13,0, 3,0x28, 2,14,0, 11,1,
     8,0, 2,1, 14,0, 11,1,
    0,0
};

const u8 *ble_get_profile_data(void) { return profile; }
void ble_service_init(void) { ble_user_service_init(); ble_fota_service_init(); }

u32 ble_get_adv_data(u8 *buf, u32 capacity)
{
    static const u8 ad[] = {
        2, 1, 6, 3, 3, 2, 0xfe,
        13, 9, 'G','l','a','s','s','l','y',' ','T','M','2','1'
    };
    if (capacity < sizeof(ad)) return 0;
    memcpy(buf, ad, sizeof(ad));
    return sizeof(ad);
}

u32 ble_get_scan_data(u8 *buf, u32 capacity)
{
    (void)buf;
    (void)capacity;
    return 0;
}
