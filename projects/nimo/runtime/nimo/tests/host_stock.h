#ifndef NIMO_HOST_STOCK_H
#define NIMO_HOST_STOCK_H
#include <setjmp.h>
#include <stdint.h>
#include "glassly.h"

#define HOST_POWER_TIMER_MS 50u

typedef struct { uint32_t cmd, key, len; uint8_t data[640]; } host_reply;
typedef struct { uint32_t row0, nrows, at; } host_flush;

typedef struct {
    host_reply replies[256];
    unsigned reply_count;
    host_reply peer[256];
    unsigned peer_count;
    int peer_error;
    struct { nimo_ui_fn fn; void *arg; } queue[48];
    unsigned queue_count, queue_fail;
    size_t heap_capacity, heap_used, heap_peak;
    unsigned allocations, alloc_attempts, alloc_fail_at;
    uint32_t now;
    int master;
    unsigned lock_depth, locks;
    host_flush flushes[512];
    unsigned flush_count;
    int flush_rc;
    uint32_t flush_ms;
    uint8_t panel[NIMO_FRAME_BYTES];
    unsigned brightness_calls;
    uint32_t brightness;
    unsigned repaints, invalidates, cancels, wakes;
    int refuse_wake, drop_panel_in_flush;
    nimo_timer_fn timer_fn;
    unsigned timers_created, timers_deleted, timer_live, timer_period;
    unsigned critical, criticals;
    unsigned still_resets;
    nimo_timer_fn light_timer_fn;
    uint32_t light_timer_period;
    unsigned light_timers_created, light_timers_deleted, light_timer_live;
    uint16_t light_lux;
    int light_read_rc, light_power_rc;
    unsigned light_reads, light_power_on, light_power_off;
    nimo_timer_fn power_timer_fn;
    unsigned power_timer_live, display_offs;
    struct { uint32_t group, id; } app_posts[16];
    unsigned app_post_count;
    uint32_t app_events[16];
    unsigned app_event_count;
    unsigned glyph_lookups;
    jmp_buf *reset_in_flush;
} host_state;

extern host_state host;
void host_reset(int left);
void host_reboot(int left);
unsigned host_run_ui(void);
void host_timer_tick(void);
void host_light_tick(void);
void host_power_tick(void);
#endif
