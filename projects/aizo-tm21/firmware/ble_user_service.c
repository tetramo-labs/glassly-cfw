#include "include.h"
#include "ble_user_service.h"
#include "ring.h"
#include "bsp_charge.h"

enum { CONTROL = 9, EVENTS = 11, SUBSCRIPTION = 12 };
static struct ring session;
static att_service_handler_t service;
static bool connected, subscribed;
// The SDK updater also writes ble_cb.con_handle during disconnect.
static u16 active_conn;
static u8 prepared[MAX_WRITE];
static unsigned filled;
static u32 generation;
extern u8 ring_pads(void);
extern void ring_touch_start(void);

static void reset_link(void)
{
    subscribed = false;
    filled = 0;
    ++generation;
    ring_reset(&session);
}

static void event(u8 type, u8 *data, u16 size)
{
    if (type == BLE_EVT_CONNECT && data && size >= 11 && data[10] == 0) {
        reset_link();
        connected = true;
        active_conn = data[7] | data[8] << 8;
    } else if (type == BLE_EVT_DISCONNECT) {
        if (data && size >= 2 && (data[0] | data[1] << 8) != active_conn) return;
        connected = false;
        active_conn = 0;
        reset_link();
    }
}

static u16 read_attr(u16 conn, u16 attr, u16 offset, u8 *buf, u16 size)
{
    if (!connected || attr != SUBSCRIPTION || offset >= 2 || conn != active_conn) return 0;
    u8 cccd[2] = {subscribed, 0};
    if (!buf) return 2;
    if (size > 2 - offset) size = 2 - offset;
    memcpy(buf, cccd + offset, size);
    return size;
}

static int write_attr(u16 conn, u16 attr, u16 mode, u16 offset, u8 *buf, u16 size)
{
    if (!connected || conn != active_conn) return ATT_ERR_INVALID_HANDLE;
    if (mode == ATT_TRANSACTION_WRITE_CANCEL) {
        filled = 0;
        return ATT_ERR_NO_ERR;
    }
    if (attr == SUBSCRIPTION && mode == ATT_TRANSACTION_WRITE) {
        if (offset || size != 2 || !buf || buf[1] || buf[0] > 1) return ATT_ERR_VALUE_NOT_ALLOWED;
        if (!buf[0]) reset_link();
        else subscribed = true;
        return ATT_ERR_NO_ERR;
    }
    if (!subscribed) return ATT_ERR_WRITE_NOT_PERMITTED;
    if (mode == ATT_TRANSACTION_WRITE_EXECUTE && filled) {
        buf = prepared;
        size = filled;
        filled = 0;
    } else {
        if (attr != CONTROL) return ATT_ERR_INVALID_HANDLE;
        if (!buf || !size || size > sizeof(prepared)) return ATT_ERR_INVALID_ATTRIBUTE_VALUE_LENGTH;
        if (mode == ATT_TRANSACTION_PREPARE_WRITE) {
            if (!offset) filled = 0;
            if (offset != filled || offset + size > sizeof(prepared)) {
                filled = 0;
                return ATT_ERR_INVALID_OFFSET;
            }
            memcpy(prepared + offset, buf, size);
            filled += size;
            return ATT_ERR_NO_ERR;
        }
        if (mode != ATT_TRANSACTION_WRITE || offset) return ATT_ERR_REQUEST_NOT_SUPPORTED;
        filled = 0;
    }
    return ring_write(&session, buf, size, bsp_get_vbat_level(0), ring_charging())
        ? ATT_ERR_NO_ERR : ATT_ERR_VALUE_NOT_ALLOWED;
}

void ble_user_service_init(void)
{
    session.boot = get_random(0xffff);
    service.start_handle = 7;
    service.end_handle = SUBSCRIPTION;
    service.read_callback = read_attr;
    service.write_callback = write_attr;
    service.event_handler = event;
    att_server_register_service_handler(&service);
}

AT(.com_sleep.ble.sleep)
bool ble_user_service_pending(void)
{
    return session.count || session.touch.raw || session.touch.stable || session.touch.pending;
}

AT(.text.app.proc.ble)
void ble_user_service_proc(void)
{
    struct packet next;
    u16 conn;
    u32 link;
    if (!subscribed) return;
    if (session.ready) ring_touch_start();
    {
        GLOBAL_INT_DISABLE();
        if (session.ready) {
            ring_sample(&session, ring_pads(), tick_get());
            if (session.power_reported && session.charging != ring_charging())
                ring_power_changed(&session, bsp_get_vbat_level(0), ring_charging());
        }
        if (ble_user_service_pending()) {
            lowpwr_sleep_delay_reset();
        }
        if (!session.count) {
            GLOBAL_INT_RESTORE();
            return;
        }
        next = session.fifo[session.head];
        conn = active_conn;
        link = generation;
        GLOBAL_INT_RESTORE();
    }
    // Keep the packet queued while the SDK's TX pool is busy.
    if (ble_notify_for_handle(conn, EVENTS, next.data, next.size) == 0) {
        GLOBAL_INT_DISABLE();
        if (link == generation && session.count &&
            !memcmp(session.fifo[session.head].data, next.data, next.size))
            ring_pop(&session);
        GLOBAL_INT_RESTORE();
    }
}
