// Dock-only wiring survey. Each survey request advances one position.
// Timing and pull strengths are fixed. Leave active buses,
// TK0/TK1, the UART, VUSB and the entire flash port alone.
#include "driver_gpio.h"

static u8 input_trace(volatile u32 *port, u32 bit)
{
    u8 trace = 0;
    for (unsigned i = 0; i < 7; ++i) {
        delay_us(1u << i);
        trace = (trace << 1) | !!(*port & bit);
    }
    return trace;
}

#ifdef TM21_INDICATOR_PROBE
// Only pins that stayed low in both passes on this board. PA0/PA1
// implement only 10k pulls (AB202X FAQ, general questions 5 and 6).
static const u8 pins[] = {0,1,2,16,20};
enum { PULL_UP = GPIO_PUPD_PU10K - 1, PULL_DOWN = GPIO_PUPD_PD10K - 1 };
static u8 responded[sizeof(pins)], pulses[sizeof(pins)];
static gpio_typedef *pulse_port;
static u32 pulse_bit, pulse_at;
static bool pulse_used;

static void pulse_process(bool cancel)
{
    if (!pulse_port) return;
    u8 power[9];
    ring_charge_snapshot(power);
    if (!cancel && (power[0] & 15) == 13 && power[1]*256u + power[2] >= 3650 &&
        tick_get() - pulse_at < 240) return;
    pulse_port->pupd[PULL_UP] &= ~pulse_bit;
    // Discharge the initially low input after a pulse, even on link loss.
    pulse_port->pupd[PULL_DOWN] |= pulse_bit;
    delay_us(100);
    pulse_port->pupd[PULL_DOWN] &= ~pulse_bit;
    pulse_port = 0;
}
#else
enum { PULL_UP = GPIO_PUPD_PU200K - 1, PULL_DOWN = GPIO_PUPD_PD200K - 1 };
static const u8 pins[] = {0,1,2,4,5,8,9,10,11,12,13,14,15,16,17,18,20,21,22,23,24};
#endif

static void input_probe(bool busy, unsigned pulse, u8 *out)
{
    static unsigned step;
    u8 power[9];
    ring_charge_snapshot(power);
    if ((power[0] & 5) != 5 || power[1]*256u + power[2] < 3650) { out[0] = 1; return; }
    if (busy) { out[0] = 2; return; }
    unsigned index;
#ifdef TM21_INDICATOR_PROBE
    if (pulse_port) { out[0] = 8; return; }
    if (pulse) {
        index = pulse - 1;
        if (index >= sizeof(pins) || step != 2 * sizeof(pins) || responded[index] != 2 ||
            (power[0] & 15) != 13 || pulses[index] >= 10 ||
            (pulse_used && tick_get() - pulse_at < 600)) { out[0] = 9; return; }
    } else
#endif
    {
        if (step >= 2 * sizeof(pins)) { out[0] = 3; return; }
        index = step % sizeof(pins);
        out[1] = step++;
    }
    unsigned pin = pins[index];
    out[2] = pin;
    gpio_typedef *port = pin < 16 ? GPIOA_REG : GPIOB_REG;
    u32 bit = 1u << (pin & 15);
    u32 route;
    switch (pin >> 2) {
    case 0: route = FUNCOMCON0; break;
    case 1: route = FUNCOMCON1; break;
    case 2: route = FUNCOMCON2; break;
    case 3: route = FUNCOMCON3; break;
    case 4: route = FUNCOMCON4; break;
    case 5: route = FUNCOMCON5; break;
    default: route = FUNCOMCON6; break;
    }
    out[3] = route >> (8 * (pin & 3));
    if (out[3] || (PORTINTEN & (1u << pin)) ||
        !(port->dir & port->de & port->fen & port->fdir & bit)) { out[0] = 4; return; }
    for (unsigned i = 0; i < 6; ++i)
        if (port->pupd[i] & bit) { out[0] = 5; return; }
    if (port->data & bit) { out[0] = 6; return; }

#ifdef TM21_INDICATOR_PROBE
    if (pulse) {
        pulse_at = tick_get();
        pulse_used = true;
        pulse_bit = bit;
        pulse_port = port;
        port->pupd[PULL_UP] |= bit;
        out[1] = ++pulses[index];
        out[4] = input_trace(&port->data, bit);
        if (!(out[4] & 1)) { pulse_process(true); out[0] = 7; }
        return;
    }
#endif
    // Remain an input. Sample after nominal delays of 1,3,7,15,31,63,127 us.
    // No scheduler, disconnect or client action is needed to release the pulls.
    port->pupd[PULL_UP] |= bit;
    out[4] = input_trace(&port->data, bit);
    port->pupd[PULL_UP] &= ~bit;
    out[5] = input_trace(&port->data, bit);
    port->pupd[PULL_DOWN] |= bit;
    out[6] = input_trace(&port->data, bit);
    port->pupd[PULL_DOWN] &= ~bit;
    out[7] = input_trace(&port->data, bit);
    if ((out[6] | out[7]) & 1) {
        step = 2 * sizeof(pins);
        out[0] = 7;
#ifdef TM21_INDICATOR_PROBE
        for (unsigned i = 0; i < sizeof(pins); ++i) responded[i] = 0;
    } else if (out[4] & 1) {
        ++responded[index];
#endif
    }
}
