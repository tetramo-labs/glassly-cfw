#include "include.h"
#include "ble_user_service.h"
#include "ring.h"
#include "bsp_charge.h"
#ifdef TM21_LINE_VOLTAGE
#include "line_voltage.h"
#endif
#ifdef TM21_INPUT_PROBE
#include "input_probe.h"
#endif
#if defined(TM21_OPTICAL_PROBE) || defined(TM21_OPTICAL_READ)
#include "optical_probe.h"
#endif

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
#ifndef TM21_LEGACY_STOP
extern u8 ring_touch_status(void);
#endif
extern void ring_pad_snapshot(u8 channel, u8 *out);
extern void ring_touch_start(void);
extern void ring_touch_stop(void);
extern void ring_touch_process(void);
extern bool ring_touch_restoring(void);

static void reset_link(void)
{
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
#ifdef TM21_INDICATOR_PROBE
    if (pulse_port) return true;
#endif
    if (ring_touch_restoring()) return true;
    return subscribed && (queued || (session_generation == generation &&
           (session.count || session.touch.raw || session.touch.stable || session.touch.pending)));
}

// Read only fixed port registers. Never change pin direction, mux or pulls
// on an unidentified board. Neither the flash port nor arbitrary addresses
// are accessible through this diagnostic.
static void board_snapshot(enum ring_command cmd, u8 *out)
{
#ifndef TM21_LEGACY_STOP
    if (cmd == CMD_TOUCH_STATUS) {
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
        return;
    }
#endif
    if (cmd == CMD_RESET_INFO) {
        u32 cause = sys_cb.rst_reason;
        u16 base = TKBCNT & 0xfff;
        u16 threshold = TKPTHD & 0xfff;
        out[0] = ((RTCCON1 >> 8) & 1) | ((RTCCON12 & 15) << 4);
        out[1] = cause >> 24;
        out[2] = cause >> 16;
        out[3] = cause >> 8;
        out[4] = cause;
        out[5] = base >> 8;
        out[6] = base;
        out[7] = threshold >> 8;
        out[8] = threshold;
        return;
    }
    if (cmd == CMD_CHARGER) {
        ring_charge_snapshot(out);
        return;
    }
    out[0] = ring_charging();
    if (cmd == CMD_ROUTES_A || cmd == CMD_ROUTES_B) {
        // One byte per pin, in ascending order. PB9 is reserved for VUSB.
        u32 lo = cmd == CMD_ROUTES_A ? FUNCOMCON0 : FUNCOMCON4;
        u32 hi = cmd == CMD_ROUTES_A ? FUNCOMCON1 : FUNCOMCON5;
        for (unsigned i = 0; i < 4; ++i) {
            out[1 + i] = lo >> (8 * i);
            out[5 + i] = hi >> (8 * i);
        }
        return;
    }
    u16 a, b, c, d;
    if (cmd == CMD_PORT_A || cmd == CMD_PORT_B) {
        bool pa = cmd == CMD_PORT_A;
        a = pa ? GPIOA : GPIOB;
        b = pa ? GPIOADIR : GPIOBDIR;
        c = pa ? GPIOADE : GPIOBDE;
        d = pa ? GPIOAFEN : GPIOBFEN;
    } else if (cmd == CMD_PULL_A || cmd == CMD_PULL_B) {
        bool pa = cmd == CMD_PULL_A;
        a = pa ? GPIOAPU : GPIOBPU;
        b = pa ? GPIOAPD : GPIOBPD;
        c = pa ? GPIOAPU300 : GPIOBPU300;
        d = pa ? GPIOAPD300 : GPIOBPD300;
    } else {
        bool pa = cmd == CMD_WEAK_A;
        a = pa ? GPIOAPU200K : GPIOBPU200K;
        b = pa ? GPIOAPD200K : GPIOBPD200K;
        c = pa ? GPIOAFDIREN : GPIOBFDIREN;
        d = pa ? GPIOADRV : GPIOBDRV;
    }
    out[1] = a >> 8;
    out[2] = a;
    out[3] = b >> 8;
    out[4] = b;
    out[5] = c >> 8;
    out[6] = c;
    out[7] = d >> 8;
    out[8] = d;
}

AT(.text.app.proc.ble)
void ble_user_service_proc(void)
{
#ifdef TM21_INDICATOR_PROBE
    pulse_process(!connected || !subscribed || generation != session_generation || queued);
#endif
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
    if (cmd >= CMD_PAD0 && cmd <= CMD_BOARD_LAST) {
        u8 snapshot[9];
        if (cmd < CMD_PORT_A) ring_pad_snapshot(cmd - CMD_PAD0, snapshot);
        else board_snapshot(cmd, snapshot);
        ring_diagnostic_reply(&session, cmd, snapshot);
#ifdef TM21_LINE_VOLTAGE
    } else if (cmd == CMD_LINE_VOLTAGE && session.started) {
        u8 snapshot[9] = {0};
        line_voltage(session.enabled || session.stream || session.ready || ring_touch_restoring(), snapshot);
        ring_diagnostic_reply(&session, cmd, snapshot);
#elif defined(TM21_INPUT_PROBE)
    } else if (cmd >= CMD_INPUT_PROBE && session.started) {
        u8 snapshot[9] = {0};
        input_probe(session.enabled || session.stream || session.ready || ring_touch_restoring(),
                    cmd - CMD_INPUT_PROBE, snapshot);
        ring_diagnostic_reply(&session, cmd, snapshot);
#elif defined(TM21_OPTICAL_PROBE)
    } else if (cmd == CMD_OPTICAL_PROBE) {
        ring_probe_reply(&session, optical_probe(session.enabled || session.stream ||
                                                session.ready || ring_touch_restoring()));
#elif defined(TM21_OPTICAL_READ)
    } else if (cmd >= CMD_SENSOR_ID && cmd <= CMD_SENSOR_LAST) {
        u8 snapshot[9] = {0};
        snapshot[0] = optical_read(cmd, session.enabled || session.stream || session.ready ||
                                   ring_touch_restoring(), snapshot + 1);
        ring_diagnostic_reply(&session, cmd, snapshot);
#endif
    } else if (cmd != CMD_INVALID)
        ring_apply(&session, cmd, cmd == CMD_POWER ? bsp_get_vbat_level(0) : 0,
                   cmd == CMD_POWER && ring_charging());

    if (!session.ready) ring_touch_stop();
    if (session.ready) {
        // Calibration may block. Send the setup response first.
        if (!session.count) ring_touch_start();
        ring_sample(&session, ring_pads(), now);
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
