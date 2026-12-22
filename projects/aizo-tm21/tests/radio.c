#include "include.h"
#include "ble_user_service.h"
#include <stdio.h>
#include <assert.h>

struct ble_control ble_cb;
static att_service_handler_t *service;
static u32 now = UINT32_MAX - 79;
static unsigned attempts, battery_reads;
static bool drop_during_notify;
static u8 pads;
static bool busy, fota_ready, touch_started, charging;
void ring_touch_start(void) { touch_started = true; }
void ring_touch_stop(void) { touch_started = false; }
void ring_touch_process(void) {}
bool ring_touch_restoring(void) { return false; }
void lowpwr_sleep_delay_reset(void) {}
void ble_fota_service_init(void) { fota_ready = true; }

u32 tick_get(void) { return now; }
u16 get_random(u16 max) { return max; }
u16 bsp_get_vbat_level(int mode) {
    if (mode == 1) return 3852;
    assert(!mode);
    ++battery_reads;
    return 63;
}
u8 ring_touch_status(void) { return 0; }
void ring_charge_snapshot(u8 *out) { memset(out, 0, 9); }
bool ring_charging(void) { return charging; }
u8 ring_pads(void) { return pads; }
void ring_pad_snapshot(u8 channel, u8 *out)
{
    assert(channel < 2);
    memcpy(out, (u8[]){7, 0, 20, 4, channel, 4, 0, 6, 1}, 9);
}
void att_server_register_service_handler(att_service_handler_t *s) { service = s; }
int ble_notify_for_handle_kick(u16 conn, u16 handle, u8 *data, u16 size, u8 kick)
{
    assert(kick == TXPKT_KICK_ENABLE);
    assert(conn == 42 && handle == 11 && size <= 20);
    assert((uintptr_t)data % 4 == 0);
    ++attempts;
    if (drop_during_notify) {
        drop_during_notify = false;
        service->event_handler(BLE_EVT_DISCONNECT,NULL,0);
        return 0;
    }
    if (busy) return 1;
    for (int i = 0; i < size; ++i) printf("%02x", data[i]);
    puts("");
    return 0;
}

static void connect_ring(void)
{
    u8 event[11] = {[7] = 42};
    service->event_handler(BLE_EVT_CONNECT, event, sizeof(event));
    u8 cccd[2] = {1,0};
    assert(service->write_callback(42,12,0,0,cccd,2) == 0);
}

static void check_open(u8 *data)
{
    u8 off[] = {0,0}, on[] = {1,0}, power[] = {0,4,0x81,0x40,0,0,0x39,1,0xb2,0x23};
    assert(!service->write_callback(42,12,0,0,off,2));
    assert(service->write_callback(42,9,0,0,data,76) == ATT_ERR_WRITE_NOT_PERMITTED);
    assert(!service->write_callback(42,12,0,0,on,2));
    data[75] ^= 1;
    assert(service->write_callback(42,9,0,0,data,76) == ATT_ERR_VALUE_NOT_ALLOWED);
    data[75] ^= 1;
    assert(!ble_user_service_pending());
    assert(!service->write_callback(42,9,0,0,data,76));
    assert(ble_user_service_pending());
    assert(service->write_callback(42,9,0,0,power,10) == ATT_ERR_VALUE_NOT_ALLOWED);
    assert(!service->write_callback(42,12,0,0,off,2));
    assert(!service->write_callback(42,12,0,0,on,2));
    now += 80;
    ble_user_service_proc();
    assert(!attempts && !ble_user_service_pending());
    assert(!service->write_callback(42,9,0,0,data,76));
    now += 80;
    drop_during_notify = true;
    ble_user_service_proc();
    assert(attempts == 1 && !ble_user_service_pending());
    connect_ring();
    ble_user_service_proc();
    assert(attempts == 1 && !battery_reads);
    now = UINT32_MAX - 79;
}

int main(void)
{
    u8 ad[31] = {0}, data[128];
    assert(ble_get_adv_data(ad, 31) == 21 && ad[5] == 2 && ad[6] == 0xfe);
    const u8 *p = ble_get_profile_data();
    assert(p[8] == 0x12 && p[9] == 0xff && p[29] == 0x15 && p[50] == 0x14);
    p += 62;
    assert(p[8] == 2 && p[9] == 0xfe && p[18] == 8 && p[29] == 1 && p[30] == 1);
    assert(p[39] == 16 && p[50] == 10 && p[51] == 1 && p[58] == 2 && p[59] == 0x29);
    ble_service_init();
    assert(fota_ready && service->start_handle == 7 && service->end_handle == 14);
    assert(p[62] == 13 && p[70] == 2 && p[71] == 14 && p[73] == 11 && p[74] == 1);
    assert(p[75] == 8 && p[77] == 2 && p[78] == 1 && p[79] == 14 && p[81] == 11 && p[82] == 1);
    u8 event[11] = {[7] = 42};
    service->event_handler(BLE_EVT_CONNECT, event, sizeof(event));
    ble_user_service_proc();
    assert(!service->read_callback(41,14,0,data,12));
    assert(service->read_callback(42,14,0,NULL,0) == 12);
    assert(service->read_callback(42,14,0,data,20) == 12);
    assert(!memcmp(data,(u8[]){1,0,0,2,15,12,255,255},8));
    assert(service->read_callback(42,14,4,data,2) == 2 && data[0] == 15 && data[1] == 12);
    assert(!service->read_callback(42,14,12,data,1));
    assert(!service->read_callback(42,13,0,data,20));
    assert(!ble_user_service_pending() && !attempts && !battery_reads);
    for (int i = 0; i < 100; ++i) {
        connect_ring();
        u8 old[] = {41,0,19}, current[] = {42,0,19};
        service->event_handler(BLE_EVT_DISCONNECT,old,sizeof(old));
        assert(service->read_callback(42,12,0,data,2) == 2 && data[0] == 1);
        ble_user_service_proc();
        assert(!touch_started);
        service->event_handler(BLE_EVT_DISCONNECT,current,sizeof(current));
        assert(!service->read_callback(42,12,0,data,2));
        assert(!ble_user_service_pending());
    }
    connect_ring();
    assert(service->write_callback(42,9,1,8,ad,2) == ATT_ERR_INVALID_OFFSET);
    assert(service->write_callback(42,9,1,0,ad,2) == 0);
    assert(service->write_callback(42,9,3,0,NULL,0) == 0);
    assert(service->write_callback(42,9,2,0,NULL,0) != 0);
    bool prepare = true;
    char line[300];
    while (fgets(line,sizeof(line),stdin)) {
        unsigned mask, delta;
        if (sscanf(line, "sample %u %u", &mask, &delta) == 2) {
            pads = mask;
            now += delta;
        } else if (line[0] == '+') {
            assert(touch_started);
            charging = !charging;
        } else if (line[0] == '!') {
            busy = !busy;
        } else if (line[0] == '#') {
            service->event_handler(BLE_EVT_DISCONNECT,NULL,0);
            assert(!ble_user_service_pending());
            connect_ring();
        } else {
            unsigned n = strcspn(line, "\n") / 2;
            assert(n <= sizeof(data));
            for (unsigned i = 0; i < n; ++i) assert(sscanf(line+i*2,"%2hhx",data+i)==1);
            if (n == 76 && prepare) {
                check_open(data);
                prepare = false;
                for (unsigned i = 0; i < n; i += 18)
                    assert(!service->write_callback(42,9,1,i,data+i,n-i > 18 ? 18 : n-i));
                assert(!service->write_callback(42,9,2,0,NULL,0));
            } else if (service->write_callback(42,9,0,0,data,n)) {
                puts("refused");
                n = 0;
            }
            if (n == 76) {
                unsigned before = attempts;
                assert(ble_user_service_pending());
                ble_user_service_proc();
                now += 79;
                ble_user_service_proc();
                assert(attempts == before && ble_user_service_pending());
                ++now;
                busy = true;
                ble_user_service_proc();
                assert(attempts == before + 1 && ble_user_service_pending());
                busy = false;
            }
        }
        for (unsigned i = 0; i < 16; ++i) ble_user_service_proc();
        puts(".");
        fflush(stdout);
    }
}
