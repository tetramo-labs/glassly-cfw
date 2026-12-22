// 1.2.6 bench only. Run in the same foreground loop that owns the battery
// ADC, between completed scans. Leave its setup, timing and results alone.
#include "driver_gpio.h"
#include "driver_saradc.h"

static bool line_conversion(unsigned channel, u8 *out)
{
    // Discard the first reading after switching the sampling capacitor.
    for (unsigned i = 0; i < 2; ++i) {
        if (SADCCH & 0xffff) return false;
        SADCCH = 1u << channel;
        for (unsigned poll = 0; poll < 32 && (SADCCH & 0xffff); ++poll) delay_us(8);
        if (SADCCH & 0xffff) return false;
    }
    u32 reading = SARADC->dat[channel];
    if (reading > 1023) return false;
    out[0] = reading >> 8;
    out[1] = reading;
    return true;
}

static void line_voltage(bool busy, u8 *out)
{
    // PA2, PB0 and PB4 read low on both surveys. PA5 is the reference
    // input that followed both weak pulls on 1.2.4.
    static const u8 pins[4] = {2, 16, 20, 5};
    static const u8 channels[4] = {0, 6, 9, 3};
    static unsigned step;
    u8 power[9];
    ring_charge_snapshot(power);
    if ((power[0] & 15) != 13 || power[1]*256u + power[2] < 3650) { out[0] = 1; return; }
    if (busy) { out[0] = 2; return; }
    if (step >= 12) { out[0] = 3; return; }
    unsigned index = step & 3;
    unsigned pin = pins[index], channel = channels[index];
    u32 bit = 1u << (pin & 15);
    out[1] = step;
    out[2] = pin;
    gpio_typedef *port = pin < 16 ? GPIOA_REG : GPIOB_REG;
    u32 route = pin == 2 ? FUNCOMCON0 : pin == 5 ? FUNCOMCON1 :
                pin == 16 ? FUNCOMCON4 : FUNCOMCON5;
    if ((route & (0xffu << (8 * (pin & 3)))) || (PORTINTEN & (1u << pin)) ||
        !(port->dir & port->de & port->fen & port->fdir & bit) ||
        (port->data & bit)) { out[0] = 4; return; }
    for (unsigned i = 0; i < 6; ++i)
        if (port->pupd[i] & bit) { out[0] = 5; return; }
    if ((SADCCH & 0xffff) || !(SADCCON & SADCCON_ADCEN) ||
        (SADCCON & (SADCCON_ADCIE | (1u << channel))) || (SADCCHIE & (1u << channel))) {
        out[0] = 6;
        return;
    }
    ++step;
    u32 battery = SADCDAT14, reference = SADCDAT11, die = SADCDAT15;
    port->de &= ~bit;
    delay_us(20);
    bool ok = line_conversion(channel, out + 3);
    if (ok) {
        port->pupd[GPIO_PUPD_PU200K - 1] |= bit;
        delay_us(60);
        ok = line_conversion(channel, out + 5);
        port->pupd[GPIO_PUPD_PU200K - 1] &= ~bit;
    }
    if (ok) {
        port->pupd[GPIO_PUPD_PU10K - 1] |= bit;
        delay_us(40);
        ok = line_conversion(channel, out + 7);
        port->pupd[GPIO_PUPD_PU10K - 1] &= ~bit;
    }
    port->pupd[GPIO_PUPD_PD200K - 1] |= bit;
    delay_us(100);
    port->pupd[GPIO_PUPD_PD200K - 1] &= ~bit;
    port->de |= bit;
    delay_us(10);
    if (!ok || (port->data & bit) || battery != SADCDAT14 ||
        reference != SADCDAT11 || die != SADCDAT15) {
        out[0] = 7;
        step = 12;
    }
}
