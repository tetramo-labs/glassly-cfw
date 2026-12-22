#include "include.h"
#include "ble_user_service.h"
#include "ring.h"
#include "bsp_charge.h"

enum { CONTROL = 9, EVENTS = 11, SUBSCRIPTION = 12, STATUS = 14 };
static struct ring session;
static att_service_handler_t service;
static volatile bool connected;
static volatile bool subscribed;
// The SDK updater also writes ble_cb.con_handle during disconnect.
static u16 active_conn;
static u8 prepared[MAX_WRITE];
static unsigned filled;
// Callbacks publish small validated commands. Only the foreground owns session
// and its packet storage, including while the SDK copies a notification.
enum { RX_CAPACITY = 8, OPEN_DELAY_MS = 80 };
static volatile u8 commands[RX_CAPACITY], first, queued;
static volatile bool opened;
static volatile u32 generation, open_time;
static u32 session_generation;
// The last send stage survives disconnects, but resets with the chip.
// Cache the voltage and charger flag together in the foreground.
enum { OPEN_QUEUED = 1, APPLYING, SENDING, BUSY, SENT };
static volatile u8 stage, tx_error;
static volatile u32 power_snapshot;
static u32 sampled_at;
extern u8 ring_pads(void);
extern u8 ring_touch_status(void);
extern void ring_touch_start(void);
extern void ring_touch_stop(void);
extern void ring_touch_process(void);
extern bool ring_touch_restoring(void);

static volatile bool update_armed;
static volatile u32 confirmed_at;
bool ring_take_update_permission(u16 conn)
{
    if (!connected || conn != active_conn || !subscribed || !update_armed ||
        tick_get() - confirmed_at >= 15000 || session.ready || ring_touch_restoring() ||
        queued || !ring_battery_ready(3850)) return false;
    update_armed = false;
    return true;
}

static void reset_link(void)
{
    update_armed = false;
    subscribed = false;
    filled = 0;
    first = queued = 0;
    opened = false;
    ++generation;
}

static void event(u8 type, u8 *data, u16 size)
{
    if (type == BLE_EVT_CONNECT && data && size >= 11 && data[10] == 0) {
        reset_link();
        power_snapshot = 0;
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
    if (!connected || conn != active_conn) return 0;
    unsigned length = attr == STATUS ? 12 : attr == SUBSCRIPTION ? 2 : 0;
    if (offset >= length) return 0;
    if (!buf) return length;
    if (size > length - offset) size = length - offset;
    u32 power = power_snapshot, now = tick_get();
    u8 status[] = {1, stage, tx_error, power >> 16, power >> 8, power,
                   session.boot >> 8, session.boot, now >> 24, now >> 16, now >> 8, now};
    u8 cccd[] = {subscribed, 0};
    const u8 *value = attr == STATUS ? status : cccd;
    // The stack can supply a byte-aligned slice. Keep these as byte stores.
    volatile u8 *out = buf;
    for (unsigned i = 0; i < size; ++i) out[i] = value[offset + i];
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
        else {
            subscribed = true;
            lowpwr_sleep_delay_reset();
        }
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
    enum ring_command cmd = ring_decode(buf, size);
    if (cmd == CMD_INVALID) return ATT_ERR_VALUE_NOT_ALLOWED;
    if (cmd == CMD_OPEN) {
        // A new handshake supersedes all work, even on the same connection.
        ++generation;
        first = queued = 0;
        opened = false;
        open_time = tick_get();
        stage = OPEN_QUEUED;
        tx_error = 0;
    } else if (!opened) return ATT_ERR_VALUE_NOT_ALLOWED;
    if (queued == RX_CAPACITY) return ATT_ERR_INSUFFICIENT_RESOURCES;
    commands[(first + queued) % RX_CAPACITY] = cmd;
    ++queued;
    lowpwr_sleep_delay_reset();
    return ATT_ERR_NO_ERR;
}

void ble_user_service_init(void)
{
    session.boot = get_random(0xffff);
    service.start_handle = 7;
    service.end_handle = STATUS;
    service.read_callback = read_attr;
    service.write_callback = write_attr;
    service.event_handler = event;
    att_server_register_service_handler(&service);
}

AT(.com_sleep.ble.sleep)
bool ble_user_service_pending(void)
{
    if (connected && subscribed && session_generation == generation && session.ready) return true;
    if (ring_touch_restoring()) return true;
    return subscribed && (queued || (session_generation == generation &&
           (session.count || session.touch.raw || session.touch.stable || session.touch.pending)));
}

static void reply_status(enum ring_command cmd)
{
    u8 out[9];
    if (cmd == CMD_CHARGER) {
        ring_charge_snapshot(out);
    } else {
        u32 now = tick_get();
        u16 enables = INPCON & 0xffff;
        out[0] = ring_touch_status();
        out[1] = session.boot >> 8;
        out[2] = session.boot;
        out[3] = now >> 24;
        out[4] = now >> 16;
        out[5] = now >> 8;
        out[6] = now;
        out[7] = enables >> 8;
        out[8] = enables;
    }
    ring_status_reply(&session, cmd, out);
}

AT(.text.app.proc.ble)
void ble_user_service_proc(void)
{
    ring_touch_process();
    // Perform sensor teardown in foreground, never in a radio callback.
    if (!connected || !subscribed || generation != session_generation) ring_touch_stop();
    if (!connected) return;
    u32 now = tick_get();
    if (!power_snapshot || now - sampled_at >= 250) {
        sampled_at = now;
        power_snapshot = (2u | (unsigned)ring_charging()) << 16 | bsp_get_vbat_level(1);
    }
    if (!subscribed) return;
    u32 link = generation;
    u16 conn = active_conn;
    enum ring_command cmd = CMD_INVALID;
    // The stack may preempt the foreground. Mask only the queue operation,
    // never the idle loop, a function call, or a wait for the opening delay.
    if (queued) {
        now = tick_get();
        GLOBAL_INT_DISABLE();
        if (link == generation && queued) {
            enum ring_command next = commands[first];
            if (next == CMD_OPEN ? now - open_time >= OPEN_DELAY_MS : session.count < FIFO_SIZE) {
                cmd = next;
                first = (first + 1) % RX_CAPACITY;
                --queued;
                if (cmd == CMD_OPEN || cmd == CMD_POWER || cmd == CMD_STATUS)
                    stage = APPLYING;
            }
        }
        GLOBAL_INT_RESTORE();
    }
    if (!subscribed || link != generation) return;
    if (session_generation != link) {
        ring_reset(&session);
        session_generation = link;
    }
    if (update_armed && (now - confirmed_at >= 15000 || cmd == CMD_OPEN ||
                         cmd == CMD_STREAM_ON || !ring_battery_ready(3850)))
        update_armed = false;
    if (cmd == CMD_CHARGER || cmd == CMD_TOUCH_STATUS) {
        reply_status(cmd);
    } else if (cmd != CMD_INVALID)
        ring_apply(&session, cmd, cmd == CMD_POWER ? bsp_get_vbat_level(0) : 0,
                   cmd == CMD_POWER && ring_charging());

    if (!session.ready) ring_touch_stop();
    if (session.ready) {
        // Calibration may block. Send the setup response first.
        if (!session.count) ring_touch_start();
        ring_sample(&session, ring_pads(), now);
        if (session.touch.held && session.touch.stable == 3 && session.touch.raw == 3 &&
            now - session.touch.pressed >= 3000 && ring_battery_ready(3850)) {
            GLOBAL_INT_DISABLE();
            if (link == generation && subscribed) {
                confirmed_at = now;
                update_armed = true;
            }
            GLOBAL_INT_RESTORE();
        }
        if (session.power_reported && session.charging != ring_charging())
            ring_power_changed(&session, bsp_get_vbat_level(0), ring_charging());
    }
    if (ble_user_service_pending()) {
        lowpwr_sleep_delay_reset();
    }
    if (!session.count || !subscribed || link != generation) return;
    struct packet *next = &session.fifo[session.head];
    // Busy leaves the same aligned packet at the head until the next pass.
    stage = SENDING;
    int result = ble_notify_for_handle_kick(conn, EVENTS, next->data, next->size, TXPKT_KICK_ENABLE);
    // Only the foreground mutates the FIFO. A callback can invalidate it, but
    // cannot replace the current packet until the next pass resets the session.
    if (!result) ring_pop(&session);
    {
        GLOBAL_INT_DISABLE();
        if (link == generation) {
            tx_error = result;
            stage = result ? BUSY : SENT;
            if (!result) opened = true;
        }
        GLOBAL_INT_RESTORE();
    }
}
