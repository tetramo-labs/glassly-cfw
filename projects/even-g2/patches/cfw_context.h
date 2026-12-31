#pragma once
#include <stdint.h>
#include "volume_gate_core.h"
#include "stabilize_core.h"
#include "message_transport.h"

// external(clang): the Thumb assembler rejects a PC-relative movw/movt pair more than 64 KB from its target; a 32-bit literal has no such limit.
#if defined(__thumb__)
#define CFW_FN_ADDR(fn) __extension__({                                       \
    void *cfw_fn_p_;                                                          \
    __asm volatile(                                                           \
        "ldr %0, 1f\n\t"                                                      \
        "2: add %0, pc\n\t"                                                   \
        "b 3f\n\t"                                                            \
        ".p2align 2\n\t"                                                      \
        "1: .word " #fn " - (2b + 4)\n\t"                                     \
        "3:"                                                                  \
        : "=r"(cfw_fn_p_));                                                   \
    cfw_fn_p_; })
#else
#define CFW_FN_ADDR(fn) ((void *)&(fn))
#endif

#define CFW_FID_RING  16
#define CFW_SEQ_MAX   48

typedef struct {
    uint32_t samples, microwatts, deep, normal;
    uint32_t milliamps, high_current, deep_entries, normal_entries;
    uint8_t gauge_type;
    volatile uint32_t deadline;
    volatile uint8_t options;
    volatile uint8_t blank;
    uint8_t als, head;
    volatile uint8_t slow;
    volatile uint32_t slow_tick, input_tick;
    volatile uint8_t input;
} cfw_power;

typedef struct {
    uint32_t timestamp;
    uint8_t accuracy, anomalies, source, flags;
} cfw_compass_sample;

typedef struct {
    stab_state core;
    uint32_t timer;
    uint32_t last_sample_tick;
    uint32_t imu_check_tick;
    uint32_t kick_tick;
    uint32_t offset_tick;
    uint32_t saved_batch[2];
    uint16_t presents, skipped, bridge_tx, bridge_rx, waited;
    int16_t  want_dx, want_dy, job_dx, job_dy, fb_dx, fb_dy;
    uint16_t ext_top, ext_bot;
    uint8_t  saved_flags[2];
    volatile uint8_t sampling;
    volatile uint8_t ticking;
    uint8_t  imu_on, imu_owned, rows_patched, imu_starts, table_fault, resend, job_full, reapplies;
    uint8_t  offset_timed, latency_last, latency_max;
    uint8_t  notify_buf[72];
} cfw_stabilizer;

typedef struct {
    uint32_t timer;
    uint32_t lease_deadline;
    uint32_t down_tick;
    volatile uint8_t dark;
    volatile uint8_t full;
    uint8_t  mask, blank, powered_down, ticking, downs, ups;
    uint8_t  notify_buf[16];
    uint32_t idle_since;
    volatile uint8_t idle, pending_blank, sleep_disabled, linked, waking;
} cfw_lens_panel;

typedef struct {
    volatile uint8_t active, covered, stated, connected;
    volatile uint8_t hour, minute, battery, repaint;
    uint8_t  opened_unlinked, closing, shared, poll;
    uint32_t ticks_left;
    const char *volatile label;
} cfw_offline;

typedef union {
    struct { uint16_t size, checksum; } fields;
    uint32_t snapshot;
} cfw_message_probe;

typedef struct {
    uint32_t magic;
    uint16_t last_fid;
    uint16_t high_fid;
    uint8_t  diag_seen;
    uint8_t  fid_resync;
    uint8_t  diag_hide;
    uint32_t last_worker_us;
    uint32_t last_present_us;
    uint32_t cyc_per_ms;
    uint8_t  f_reorder;
    uint8_t  f_skip;
    uint8_t  f_dup;
    uint16_t recent_fids[CFW_FID_RING];
    uint8_t  recent_pos;
    uint32_t seq_timer;
    uint8_t  seq_count;
    uint8_t  seq_cursor;
    uint8_t  seq_steps[CFW_SEQ_MAX * 5];
    uint32_t wake_lease_deadline;
    uint32_t wake_fallback_timer;
    uint16_t wake_nonce;
    uint8_t  wake_dashboard_pending;
    volatile uint8_t compass_forward;
    uint8_t  wake_notify_buf[16];
    uint8_t  wear_notify_buf[12];
    const uint8_t *direct_shadow;
    volatile uint8_t direct_pending;
    uint8_t direct_failed;
    uint8_t direct_active;
    uint32_t direct_lease_deadline;
    uint8_t *texture_cache;
    uint8_t  mic_active;
    uint8_t  mic_source;
    uint8_t  mic_channels;
    uint8_t  mic_chan_mask;
    uint8_t  mic_codec;
    uint8_t  mic_format;
    uint8_t  mic_flags;
    uint8_t  mic_hw_armed;
    uint16_t mic_rate_hz_div;
    uint16_t mic_bitrate_100;
    uint32_t mic_frames;
    uint32_t mic_lease_deadline;
    uint32_t mic_watchdog_timer;
    uint32_t mic_settle_timer;
    uint32_t mic_codec_ready_tick;
    uint8_t  mic_settle_stage;
    uint8_t  mic_notify_buf[32];
    struct cfw_cache_s *scene;
    uint32_t scene_timer;
    uint8_t  *ancs_ring;
    volatile uint16_t ancs_head;
    volatile uint16_t ancs_tail;
    volatile uint8_t  ancs_idle;
    uint8_t  ancs_epoch;
    uint16_t ancs_seq;
    uint16_t ancs_drops;
    uint8_t  ancs_send_errs;
    uint8_t  ancs_pad0[3];
    uint32_t ancs_lease_deadline;
    uint32_t ancs_timer;
    uint8_t  ancs_notify_buf[168];
    uint32_t ancs_sub_timer;
    uint32_t ancs_sub_started;
    uint32_t ancs_quiet_since;
    uint16_t ancs_seen;
    uint16_t ancs_blocked;
    uint16_t ancs_preexisting;
    uint16_t ancs_sub_handle;
    uint16_t ancs_sub_ticks;
    uint8_t  ancs_last_block;
    uint8_t  ancs_resubscribes;
    volatile uint8_t ancs_sub_step;
    volatile uint8_t ancs_sub_waiting;
    volatile uint8_t ancs_sub_status;
    volatile uint8_t ancs_sub_value;
    uint8_t  ancs_sub_state;
    uint8_t  ancs_sub_error;
    uint8_t  ancs_sub_sent;
    uint8_t  ancs_sub_tries;
    uint8_t  ancs_sub_conn;
    uint8_t  ancs_sub_pad0[3];
    uint8_t  als_hooked;
    uint8_t  als_opened_by_cfw;
    uint8_t  als_flags;
    uint8_t  als_read_ok;
    uint16_t als_interval_ms;
    uint16_t als_min_delta;
    uint16_t als_heartbeat_ms;
    uint16_t mic_codec_cycled;
    uint32_t als_orig_handler;
    uint32_t als_last_reported;
    uint32_t als_last_report_tick;
    cfw_compass_sample compass_samples[20];
    uint8_t  gesture_notify_buf[16];
    // external(Even G2 firmware): this SRAM survives warm resets and re-flashes, so a context with another layout can still be there.
    uint32_t ctx_size;
    // external(Even G2 firmware): the GX8002 codec boots noisy and needs a power cycle once per host boot, but this context survives warm resets.
    uint32_t mic_last_seen_tick;
    uint32_t mic_layout_rev;
    uint32_t mic_layout_rev2;
    uint32_t mic_layout_rev3;
    uint16_t direct_dirty_top;
    uint16_t direct_dirty_bot;
    uint32_t mic_layout_rev4;
    uint32_t mic_peer_sync_ignored;
    uint32_t mic_layout_rev5;
    uint32_t mic_layout_rev6;
    uint32_t mic_last_tap_tick;
    uint32_t mic_stage_deadline_tick;
    uint32_t mic_armed_tick;
    uint32_t mic_recoveries;
    uint32_t mic_layout_rev7;
    uint32_t mic_layout_rev8;
    uint32_t mic_layout_rev9;
    uint32_t mic_layout_rev11;
    uint32_t mic_layout_rev13;
    uint32_t mic_stock_releases;
    uint32_t mic_layout_rev14;
    uint32_t mic_layout_rev15;
    void    *relay_enc[2];
    uint8_t *relay_ring;
    uint8_t *relay_out;
    uint32_t relay_start_tick;
    int32_t  relay_offset_ticks;
    uint16_t relay_seq;
    uint8_t  relay_started;
    uint8_t  relay_fbytes;
    uint16_t relay_tx_pkts, relay_rx_pkts, relay_paired, relay_missing, relay_enc_fail, relay_bad_len;
    int16_t  relay_last_offset_ms;
    uint32_t relay_ctl_rx;
    uint32_t relay_hook_calls;
    uint32_t relay_stat_ctr;
    uint32_t relay_tx_ctl;
    uint32_t relay_tx_ctl_ok;
    uint8_t  relay_last_rx[4];
    uint16_t relay_last_rx_len;
    uint32_t mic_layout_rev18;
    uint32_t mic_layout_rev19;
    uint32_t mic_layout_rev20;
    uint32_t mic_layout_rev21;
    uint32_t mic_layout_rev22;
    uint8_t  gate_held;
    uint8_t  gate_pad0[3];
    uint32_t gate_timeouts;
    uint32_t mic_dle_requests;
    uint32_t mic_layout_rev23;
    uint32_t mic_layout_rev24;
    uint32_t mic_layout_rev25;
    uint16_t relay_notify_skipped;
    uint16_t relay_notify_pad;
    uint32_t mic_layout_rev26;
    void *keyboard;
    uint8_t  ble_fast;
    uint8_t  ble_saver;
    uint8_t  ble_pad0[2];
    uint8_t  ble_fast_profile[16];
    uint8_t  ble_slow_profile[16];
    uint8_t  shadow_stale;
    uint8_t  scene_pad0[3];
    uint8_t  scene_notify_buf[12];
    volatile cfw_message_probe message_probe;
    uint32_t image_mutex;
    uint8_t *framebuffer_shadow;
    cfw_message_stream message_streams[2];
    uint8_t  transport_pad0[4];
    uint16_t nack_count;
    uint8_t  nack_reason;
    uint8_t  worker_fail_mode;
    uint16_t worker_fail_count;
    uint8_t  alloc_fail_heap;
    uint8_t  diag_pad0;
    uint32_t alloc_fail_count;
    uint32_t alloc_fail_bytes;
    uint8_t  shape_text_buf[136];
    uint32_t shape_tokens[128];
    uint8_t  ring_notify_buf[25];
    uint8_t  ring_pad0[3];
    uint16_t cache_epoch;
    volatile uint8_t cache_lost;
    uint8_t  cache_reply_len;
    uint8_t  cache_reply_cap;
    uint8_t  scene_period;
    volatile uint8_t cache_preparing;
    uint8_t  cache_pad0[1];
    uint32_t texture_cache_size;
    uint8_t  cache_reply[256];
    vg_state volume_gate;
    uint32_t vg_lease_deadline;
    uint8_t  vg_notify_buf[32];
    uint32_t compass_watchdog_timer;
    uint8_t  compass_unlinked;
    uint8_t  perf_timing;
    uint8_t  dwt_owned;
    uint8_t  dwt_prior;
    cfw_stabilizer stab;
    cfw_lens_panel lens;
    uint32_t wake_input_timer;
    volatile uint32_t wake_input_deadline;
    volatile uint8_t wake_input_closed;
    volatile uint8_t mic_open_flags;
    cfw_power power;
    cfw_lens_clock lens_clock;
    uint32_t op_start;
    uint32_t scene_phase;
    cfw_offline offline;
    volatile int8_t als_offset;
} customCfwContext;


#define CFW_NACK_FLAGS    1u
#define CFW_NACK_CONTEXT  2u
#define CFW_NACK_INFLATE  3u
#define CFW_NACK_CRC      4u
#define CFW_NACK_HANDLER  5u

#define CFW_CTX_SLOT  0x2029f59cU
#define CFW_ALLOC_DIAG_SLOT 0x2029f5a0U
#define CFW_ALLOC_DIAG_MAGIC 0xA110CA7EU

#define CFW_CTX_MAGIC 0xC0FFEE72U

#define FW_MS_TICK  (*(volatile uint32_t *)0x20077e4cU)

#define CFW_DISPLAY_LEASE_MS 90000u

static inline int cfw_display_lease_live(uint32_t deadline, uint32_t now) {
    uint32_t remaining = deadline - now;
    return deadline != 0u && remaining != 0u && remaining <= CFW_DISPLAY_LEASE_MS;
}

#if defined(__thumb__)
#define CFW_CAVE __attribute__((section(".cave"), noinline, minsize))
#else
#define CFW_CAVE
#endif

static customCfwContext *peekCustomCfwContext(void);
static customCfwContext *getCustomCfwContext(void);
int cfw_fb_lease_active(void);
