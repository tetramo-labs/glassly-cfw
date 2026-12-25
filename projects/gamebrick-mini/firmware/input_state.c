#include "input_state.h"
gb_u32 gb_raw_keys(gb_u32 high) {
  gb_u32 keys = 0;
  if (!(high & (1u << 19))) keys |= 1u;
  if (!(high & (1u << 7)))  keys |= 2u;
  if (!(high & (1u << 22))) keys |= 0x80401000u;
  if (!(high & (1u << 23))) keys |= 1u << 16;
  if (!(high & (1u << 0)))  keys |= 1u << 17;
  if (!(high & (1u << 24))) keys |= 1u << 18;
  if (!(high & (1u << 25))) keys |= 1u << 19;
  return keys;
}
void gb_scan_step(struct gb_debounce *s, gb_u32 tick, gb_u32 high) {
  gb_u32 sample;
  if ((gb_u32)(tick - s->last_tick) < 100u) return;
  s->last_tick = tick;
  sample = gb_raw_keys(high);
  if (s->candidate == sample) s->stable = sample;
  else s->candidate = sample;
  if (s->keys != s->stable) s->keys = s->stable;
}
gb_u8 gb_compact_keys(gb_u32 keys) {
  return (gb_u8)(((keys >> 16) & 15u) | ((keys & 3u) << 4));
}
