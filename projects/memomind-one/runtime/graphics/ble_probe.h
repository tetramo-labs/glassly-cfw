/* MIT. Glassly BLE link on the stock app-side GATT server. */
#ifndef MM_BLE_PROBE_H
#define MM_BLE_PROBE_H
#include "graphics.h"
void glassly_ble_probe_command(uint32_t,void *,const uint8_t *,void **);
uint32_t glassly_ble_on_read(const uint8_t *,void *,uint8_t *,uint32_t);
void glassly_ble_on_write(const uint8_t *,void *,const uint8_t *,uint32_t);
void glassly_ble_on_cccd(const uint8_t *,void *,uint32_t);
void glassly_ble_on_link(const uint8_t *,uint32_t,uint32_t);
void glassly_ble_boot_register(void);
uint32_t glassly_gm_write(const uint8_t *,uint32_t);
uint32_t glassly_ota_ble_send(uint32_t,const uint8_t *,uint32_t);
void glassly_adv_stop(void);
#ifdef MM_BLE_MICROPHONE
/* Value handle of the recording characteristic, or 0 unless the accepted phone
 * subscribed to it. Also copies the phone's address and its largest notification. */
uint16_t glassly_ble_recording(uint8_t peer[6],uint16_t *limit);
int glassly_ble_recording_send(const uint8_t *,uint16_t);
#endif
#endif
