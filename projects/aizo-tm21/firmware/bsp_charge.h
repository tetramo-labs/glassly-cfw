#ifndef GLASSLY_TM21_CHARGE_H
#define GLASSLY_TM21_CHARGE_H

#define RING_MIN_CHARGE_MV 3400u
#define RING_STOP_CHARGE_MV 4000u

void bsp_charge_init(void);
void bsp_charge_process(void);
void ring_charge_sample(u32 cell_mv, u32 die_sensor_mv);
bool ring_charging(void);
void ring_charge_snapshot(u8 *out);
bool ring_charge_holds_power(void);
bool ring_battery_ready(u16 minimum_mv);
bool ring_take_update_permission(u16 conn);
enum charge_light { LIGHT_OFF, LIGHT_RED, LIGHT_GREEN };
void ring_indicator(enum charge_light color);

#endif
