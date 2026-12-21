// Host stand-in for the SDK radio, ADC and millisecond clock.
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define AT(section)
#define GLOBAL_INT_DISABLE()
#define GLOBAL_INT_RESTORE()
enum { BLE_EVT_CONNECT, BLE_EVT_DISCONNECT };
enum { ATT_TRANSACTION_WRITE, ATT_TRANSACTION_PREPARE_WRITE,
       ATT_TRANSACTION_WRITE_EXECUTE, ATT_TRANSACTION_WRITE_CANCEL };
enum { ATT_ERR_NO_ERR, ATT_ERR_INVALID_HANDLE, ATT_ERR_VALUE_NOT_ALLOWED,
       ATT_ERR_INVALID_OFFSET, ATT_ERR_INVALID_ATTRIBUTE_VALUE_LENGTH,
       ATT_ERR_REQUEST_NOT_SUPPORTED, ATT_ERR_WRITE_NOT_PERMITTED };
typedef struct {
    u16 start_handle, end_handle;
    u16 (*read_callback)(u16,u16,u16,u8 *,u16);
    int (*write_callback)(u16,u16,u16,u16,u8 *,u16);
    void (*event_handler)(u8,u8 *,u16);
} att_service_handler_t;
struct ble_control { u16 con_handle; };
extern struct ble_control ble_cb;
void att_server_register_service_handler(att_service_handler_t *s);
int ble_notify_for_handle(u16 conn,u16 handle,u8 *data,u16 size);
u32 tick_get(void);
u16 get_random(u16 max);
u8 bsp_get_vbat_level(int mode);
void ble_service_init(void);
const u8 *ble_get_profile_data(void);
u32 ble_get_adv_data(u8 *, u32);

#define BSP_CHARGE_EN 1
#define BSP_SARADC_EN 1
#define BSP_VBAT_DETECT_EN 1
#define LP_PWROFF_EN 1
#define LP_PWROFF_VAL 3600
#define SYS_SLEEP_EN 1
void lowpwr_sleep_delay_reset(void);
