#include "include.h"
#include "bsp_charge.h"
#include "ble_fota_service.h"
#include "driver_charge.h"

enum { BUS_OK, PINS_BUSY, FLOATING, BUS_ERROR, NO_ACK, LIGHT_CONFIG };
enum { PA6_MASK = 1u << 6, PA7_MASK = 1u << 7, PAIR_MASK = PA6_MASK | PA7_MASK };
static u32 optical_lines(u32 low)
{
    GPIOAPD300 = (GPIOAPD300 & ~PAIR_MASK) | low;
    delay_us(10);
    return GPIOA & PAIR_MASK;
}

static u8 check_optical_pins(void)
{
    if ((GPIOA & GPIOADIR & GPIOADE & GPIOAFEN & GPIOAFDIREN & PAIR_MASK) != PAIR_MASK ||
        (FUNCOMCON1 >> 16) ||
        ((GPIOAPU | GPIOAPD | GPIOAPU200K | GPIOAPD200K | GPIOAPU300 | GPIOAPD300) & PAIR_MASK))
        return PINS_BUSY;

    GPIOAPD200K |= PAIR_MASK;
    delay_us(50);
    u32 level = GPIOA & PAIR_MASK;
    GPIOAPD200K &= ~PAIR_MASK;
    delay_us(10);
    if (level != PAIR_MASK || (GPIOA & PAIR_MASK) != PAIR_MASK) return FLOATING;

    return BUS_OK;
}

enum { SCL_MASK = PA6_MASK, SDA_MASK = PA7_MASK };

static u8 send_sensor_byte(u8 value)
{
    for (unsigned bit = 0x80; bit; bit >>= 1) {
        u32 low = (value & bit) ? 0 : SDA_MASK;
        if (optical_lines(SCL_MASK | low) != (SDA_MASK ^ low) ||
            optical_lines(low) != (PAIR_MASK ^ low)) return BUS_ERROR;

        if (optical_lines(SCL_MASK | low) & SCL_MASK) return BUS_ERROR;
    }
    if (optical_lines(SCL_MASK) & SCL_MASK) return BUS_ERROR;
    u32 ack = optical_lines(0);
    if (!(ack & SCL_MASK) || (optical_lines(SCL_MASK) & SCL_MASK)) return BUS_ERROR;
    return (ack & SDA_MASK) ? NO_ACK : BUS_OK;
}

static u8 read_sensor_bytes(u8 reg, u8 *out, unsigned count)
{
    u8 result = BUS_ERROR;
    if (optical_lines(SDA_MASK) != SCL_MASK || optical_lines(PAIR_MASK)) goto stop;
    result = send_sensor_byte(0x66);
    if (result) goto stop;
    result = send_sensor_byte(reg);
    if (result) goto stop;
    result = BUS_ERROR;
    if (optical_lines(SCL_MASK) != SDA_MASK || optical_lines(0) != PAIR_MASK ||
        optical_lines(SDA_MASK) != SCL_MASK || optical_lines(PAIR_MASK)) goto stop;
    result = send_sensor_byte(0x67);
    if (result) goto stop;
    result = BUS_ERROR;
    for (unsigned i = 0; i < count; ++i) {
        u8 byte = 0;
        for (unsigned bit = 0; bit < 8; ++bit) {
            if (optical_lines(SCL_MASK) & SCL_MASK) goto stop;
            u32 level = optical_lines(0);
            if (!(level & SCL_MASK)) goto stop;
            byte = (byte << 1) | !!(level & SDA_MASK);
            if (optical_lines(SCL_MASK) & SCL_MASK) goto stop;
        }
        u32 low = (i + 1 == count) ? 0 : SDA_MASK;
        if (optical_lines(SCL_MASK | low) != (SDA_MASK ^ low) ||
            optical_lines(low) != (PAIR_MASK ^ low) ||
            (optical_lines(SCL_MASK | low) & SCL_MASK)) goto stop;
        out[i] = byte;
    }
    result = BUS_OK;
stop:
    if (optical_lines(PAIR_MASK) != 0) result = BUS_ERROR;
    if (optical_lines(SDA_MASK) != SCL_MASK) result = BUS_ERROR;
    if (optical_lines(0) != PAIR_MASK) result = BUS_ERROR;
    return result;
}

static const u8 red_config[24] = {
    0,0,0,0, 0x80,0x55,0x0f,0xb5, 0,0,0,0,
    0,0,0xc8,0, 0,0,0x20,0, 0,0,0x7c,0
};

static const u8 green_config[24] = {
    0x80,0x15,0x0f,0xb5, 0,0,0,0, 0,0,0,0,
    0,0,0xc8,0, 0,0,0x20,0, 0,0,0x7c,0
};
static u8 light_write(u8 reg, const u8 *data, unsigned size)
{
    u8 result = BUS_ERROR;
    if (optical_lines(SDA_MASK) != SCL_MASK || optical_lines(PAIR_MASK)) goto stop;
    result = send_sensor_byte(0x66);
    if (!result) result = send_sensor_byte(reg);
    while (!result && size--) result = send_sensor_byte(*data++);
stop:
    if (optical_lines(PAIR_MASK) != 0) result = BUS_ERROR;
    if (optical_lines(SDA_MASK) != SCL_MASK) result = BUS_ERROR;
    if (optical_lines(0) != PAIR_MASK) result = BUS_ERROR;
    return result;
}

static u8 light_byte(u8 reg, u8 value)
{
    return light_write(reg, &value, 1);
}

static u8 light_match(const u8 *expected)
{
    u8 bytes[8];
    for (unsigned page = 0; page < 24; page += 8) {
        u8 error = read_sensor_bytes(0x40 + page, bytes, 8);
        if (error) return error;
        for (unsigned i = 0; i < 8; ++i)
            if (bytes[i] != (expected ? expected[page + i] : 0)) return LIGHT_CONFIG;
    }
    return 0;
}

static bool sensor_identified(void)
{
    u8 id, revision;
    return !check_optical_pins() &&
           !read_sensor_bytes(0, &id, 1) && id == 0x25 &&
           !read_sensor_bytes(1, &revision, 1) && revision == 0x30;
}

static bool shutdown_light(void)
{
    return !light_byte(0x7b, 0xa5) && !light_byte(0x7b, 0);
}

static bool start_light(enum charge_light color)
{
    bool red = color == LIGHT_RED;
    u8 base = red ? 0x44 : 0x40;
    const u8 *expected = red ? red_config : green_config;
    u8 slot[4] = {0, red ? 0x55 : 0x15, 0x0f, 0xb5};
    static const u8 divider[] = {0, 0xc8};
    return !light_byte(0x7b, 0) && !light_byte(0x7b, 0xa5) &&
           !light_byte(0x56, 0x7c) && !light_write(0x4d, divider, 2) &&
           !light_byte(0x52, 0x20) && !light_byte(base + 2, 0x0f) &&
           !(red ? light_byte(0x46, 0x0f) : light_byte(0x4a, 0)) &&
           !light_byte(base, 0x10) && !light_byte(base + 3, 0xb0) &&
           !light_write(base, slot, 4) && !light_byte(base, 0x80) &&
           !light_match(expected) && charge_detect_dc() == CHARGE_DC_STATUS_ONLINE &&
           !light_byte(0x7b, 0x5a);
}

void ring_indicator(enum charge_light color)
{
    static enum charge_light mode, active;
    static bool initialized, needs_stop, blocked;
    static u32 changed, failed_at;
    static u8 failures;
    u32 now = tick_get();
    if (color != mode) {
        mode = color;
        changed = now;
        if (color == LIGHT_OFF) blocked = false;
    }
    if (color == LIGHT_RED) {
        if (now - changed >= 1400) changed = now;
        if (now - changed >= 700) color = LIGHT_OFF;
    }
    if (ble_fota_is_start() || blocked) color = LIGHT_OFF;
    if (initialized && !needs_stop && active == color) return;
    if (failures && now - failed_at < (failures < 3 ? 250u : 5000u)) return;
    if (!sensor_identified()) goto failed;
    if (!initialized) {
        u8 error = light_match(0);
        if (error) {
            if (error != LIGHT_CONFIG || (light_match(red_config) && light_match(green_config)))
                goto failed;
            needs_stop = true;
        }
        initialized = true;
    }
    if (needs_stop || active != LIGHT_OFF) {
        if (!shutdown_light()) goto failed;
        needs_stop = false;
        active = LIGHT_OFF;
    }
    if (color != LIGHT_OFF) {
        if (light_match(0)) goto failed;
        if (!start_light(color)) {
            needs_stop = true;
            blocked = true;
            if (sensor_identified() && shutdown_light()) needs_stop = false;
            goto failed;
        }
        active = color;
    }
    failures = 0;
    return;
failed:
    if (failures < 3) ++failures;
    failed_at = now;
}
