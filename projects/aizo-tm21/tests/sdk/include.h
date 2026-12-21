// Host stand-ins for AB202x registers and platform hooks. Keep the SDK
// charger, its enums and the built board/ADC sources intact.
#pragma once
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define _DRIVER_COM_H
#define AT(section)
typedef uint8_t u8;
typedef int8_t s8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef void (*isr_t)(void);
typedef enum {DISABLE, ENABLE} FUNCTIONAL_STATE;
typedef enum {RESET, SET} FLAG_STATE;
static u32 RTCCON, RTCCON7, RTCCON8, PWRCON0, PWRCON1;
static u32 now;
static u32 tick_get(void) { return now; }
static u32 pmu_get_vrtc24_mv(void) { return 2400; }
static u32 charge_cutoff_curr_trim(u32 setting) { return setting; }
static u32 charge_const_curr_trim(u32 setting) { return setting; }
static void lowpwr_pwroff_delay_reset(void) {}
static void lowpwr_sleep_delay_reset(void) {}
enum { FUNC_PWROFF = 1 };
static struct { int sta; } func_cb;
