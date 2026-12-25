#ifndef ZERO2_BUTTON_INPUT_H
#define ZERO2_BUTTON_INPUT_H

#include <stdint.h>

#define Z2_INPUT_MASK UINT32_C(0x3ff9)
#define Z2_INPUT_COUNT 12u
#define Z2_DEBOUNCE_MS 8u

struct z2_input {
    uint32_t changed_at[Z2_INPUT_COUNT];
    uint16_t candidate, stable;
};

void z2_input_reset(struct z2_input *input);

uint32_t z2_input_poll(struct z2_input *input, uint32_t raw, uint32_t now_ms);

#endif
