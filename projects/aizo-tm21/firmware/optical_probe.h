// The 1.1.9 bench test received an ACK at 0x33 with PA6 clock and PA7 data.
// Use only input pull-downs. Never drive high, remap pins or touch port B.
enum { PA6_MASK = 1u << 6, PA7_MASK = 1u << 7, PAIR_MASK = PA6_MASK | PA7_MASK };
enum probe_result {
    PROBE_OK, POWER_UNAVAILABLE, TOUCH_BUSY, PINS_BUSY, FLOATING, BUS_ERROR,
    NO_ACK, ACK_CLOCK_PA6, ACK_CLOCK_PA7, LIMIT_REACHED
};

static u32 optical_lines(u32 low)
{
    GPIOAPD300 = (GPIOAPD300 & ~PAIR_MASK) | low;
    delay_us(10);
    return GPIOA & PAIR_MASK;
}

static enum probe_result check_optical_pins(void)
{
    if ((GPIOA & GPIOADIR & GPIOADE & GPIOAFEN & GPIOAFDIREN & PAIR_MASK) != PAIR_MASK ||
        (FUNCOMCON1 >> 16) ||
        ((GPIOAPU | GPIOAPD | GPIOAPU200K | GPIOAPD200K | GPIOAPU300 | GPIOAPD300) & PAIR_MASK))
        return PINS_BUSY;

    // Reject floating inputs before applying the shorter 300-ohm pulses.
    GPIOAPD200K |= PAIR_MASK;
    delay_us(50);
    u32 level = GPIOA & PAIR_MASK;
    GPIOAPD200K &= ~PAIR_MASK;
    delay_us(10);
    if (level != PAIR_MASK || (GPIOA & PAIR_MASK) != PAIR_MASK) return FLOATING;

    return PROBE_OK;
}

#ifdef TM21_OPTICAL_PROBE
// START, fixed 7-bit address with W, ACK slot, STOP. No register or
// payload byte. Verify every level and stop on unexpected drive or stretch.
static enum probe_result optical_address(u32 clock, u32 data)
{
    enum probe_result result = BUS_ERROR;
    if (optical_lines(data) != clock) goto release;
    if (optical_lines(PAIR_MASK) != 0) goto release;
    for (unsigned bit = 0x80; bit; bit >>= 1) {
        u32 low = (0x66 & bit) ? 0 : data;
        u32 expected = data ^ low;
        if (optical_lines(clock | low) != expected) goto release;
        if (optical_lines(low) != (expected | clock)) goto release;
        if (optical_lines(clock | low) != expected) goto release;
    }
    // After bit eight a responder may already be holding SDA low.
    if (optical_lines(clock) & clock) goto release;
    u32 ack = optical_lines(0);
    if (!(ack & clock)) goto release;
    if (optical_lines(clock) & clock) goto release;
    result = (ack & data) ? NO_ACK : (clock == PA6_MASK ? ACK_CLOCK_PA6 : ACK_CLOCK_PA7);
release:
    // Bounded STOP attempt, always leaving both resistors disconnected.
    if (optical_lines(PAIR_MASK) != 0) result = BUS_ERROR;
    if (optical_lines(data) != clock) result = BUS_ERROR;
    if (optical_lines(0) != PAIR_MASK) result = BUS_ERROR;
    return result;
}

static enum probe_result optical_probe(bool touch_busy)
{
    static enum probe_result cached;
    if (cached != PROBE_OK) return cached;
    if (touch_busy) return TOUCH_BUSY;
    u8 power[9];
    ring_charge_snapshot(power);
    if ((power[0] & 5) != 5) return POWER_UNAVAILABLE; // DC present and fresh valid ADC
    enum probe_result check = check_optical_pins();
    if (check == FLOATING) cached = check;
    if (check != PROBE_OK) return check;
    cached = optical_address(PA6_MASK, PA7_MASK);
    if (cached == NO_ACK) cached = optical_address(PA7_MASK, PA6_MASK);
    return cached;
}
#elif defined(TM21_OPTICAL_READ)
// Every transfer is a combined I2C read. Only the address and register
// pointer precede the repeated START. Never accept a pointer from BLE.
enum { SCL_MASK = PA6_MASK, SDA_MASK = PA7_MASK };

static enum probe_result send_sensor_byte(u8 value)
{
    for (unsigned bit = 0x80; bit; bit >>= 1) {
        u32 low = (value & bit) ? 0 : SDA_MASK;
        if (optical_lines(SCL_MASK | low) != (SDA_MASK ^ low) ||
            optical_lines(low) != (PAIR_MASK ^ low)) return BUS_ERROR;
        // On the last falling edge the slave may start driving ACK.
        if (optical_lines(SCL_MASK | low) & SCL_MASK) return BUS_ERROR;
    }
    if (optical_lines(SCL_MASK) & SCL_MASK) return BUS_ERROR;
    u32 ack = optical_lines(0);
    if (!(ack & SCL_MASK) || (optical_lines(SCL_MASK) & SCL_MASK)) return BUS_ERROR;
    return (ack & SDA_MASK) ? NO_ACK : PROBE_OK;
}

static enum probe_result read_sensor_bytes(u8 reg, u8 *out, unsigned count)
{
    enum probe_result result = BUS_ERROR;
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
        u32 low = (i + 1 == count) ? 0 : SDA_MASK; // NACK the final byte
        if (optical_lines(SCL_MASK | low) != (SDA_MASK ^ low) ||
            optical_lines(low) != (PAIR_MASK ^ low) ||
            (optical_lines(SCL_MASK | low) & SCL_MASK)) goto stop;
        out[i] = byte;
    }
    result = PROBE_OK;
stop:
    if (optical_lines(PAIR_MASK) != 0) result = BUS_ERROR;
    if (optical_lines(SDA_MASK) != SCL_MASK) result = BUS_ERROR;
    if (optical_lines(0) != PAIR_MASK) result = BUS_ERROR;
    return result;
}

static enum probe_result optical_read(enum ring_command cmd, bool touch_busy, u8 *out)
{
#ifdef TM21_OPTICAL_MAP
    enum { MAX_ATTEMPTS = 60 };
    static bool identified[2];
#else
    enum { MAX_ATTEMPTS = 24 };
#endif
    static u8 attempts[2];
    if (touch_busy) return TOUCH_BUSY;
    u8 power[9];
    ring_charge_snapshot(power);
    if (!(power[0] & 4) || (power[1] * 256u + power[2]) < 3650) return POWER_UNAVAILABLE;
    u8 *used = &attempts[power[0] & 1];
    if (*used >= MAX_ATTEMPTS) return LIMIT_REACHED;
#ifdef TM21_OPTICAL_MAP
    if (cmd >= CMD_SENSOR_EXTRA && !identified[power[0] & 1]) return NO_ACK;
#endif
    ++*used;
    enum probe_result result = check_optical_pins();
    if (result) return result;
    // No interrupt-clear or sample FIFO data reads. Limit each request
    // to one transfer, with the pointer and length fixed by the firmware.
    switch (cmd) {
    case CMD_SENSOR_ID: result = read_sensor_bytes(0x00, out, 1); break;
    case CMD_SENSOR_FIFO_POS: result = read_sensor_bytes(0x03, out, 1); break;
    case CMD_SENSOR_CLOCK: result = read_sensor_bytes(0x07, out, 4); break;
    case CMD_SENSOR_CTRL: result = read_sensor_bytes(0x10, out, 8); break;
    case CMD_SENSOR_SLOTS: result = read_sensor_bytes(0x18, out, 8); break;
    case CMD_SENSOR_TIMING: result = read_sensor_bytes(0x20, out, 1); break;
#ifdef TM21_OPTICAL_MAP
    default: {
        // Fixed windows only. Omit IRQ flags, the reset register and FIFO.
        static const u8 windows[][2] = {
            {0x0b,5}, {0x21,8}, {0x29,8}, {0x31,8}, {0x39,2},
            {0x40,8}, {0x48,8}, {0x50,8}, {0x58,8},
            {0x60,8}, {0x68,8}, {0x70,8}, {0x78,8}
        };
        unsigned i = cmd - CMD_SENSOR_EXTRA;
        if (i >= sizeof(windows)/sizeof(windows[0])) return BUS_ERROR;
        result = read_sensor_bytes(windows[i][0], out, windows[i][1]);
        break;
    }
    }
    if (cmd == CMD_SENSOR_ID) identified[power[0] & 1] = !result && out[0] == 0x25;
#else
    default: return BUS_ERROR;
    }
#endif
    if (result) {
        volatile u8 *bytes = out;  // avoid an SDK ROM call for this short clear
        for (unsigned i = 0; i < 8; ++i) bytes[i] = 0;
        if (result == BUS_ERROR) *used = MAX_ATTEMPTS;
    }
    return result;
}
#endif
