#ifndef GLASSLY_CFW_H
#define GLASSLY_CFW_H

#include <stdint.h>
#include <stddef.h>

#include "fw_syms.h"

static inline void cfw_put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void cfw_put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

#define FW(sig, addr) ((sig)(uintptr_t)(addr))

static inline void *fw_memalign(uint32_t a, uint32_t n) {
    return FW(void *(*)(uint32_t, uint32_t), FWA_memalign)(a, n);
}
static inline void fw_free(void *p) { FW(void (*)(void *), FWA_free)(p); }
typedef struct { int32_t arena, ordblks, aordblks, mxordblk, uordblks, fordblks, usmblks; int32_t spare[9]; } cfw_mallinfo;
static inline void fw_mallinfo(cfw_mallinfo *m) { FW(void (*)(cfw_mallinfo *), FWA_mallinfo)(m); }
static inline uint32_t fw_tick(void) { return FW(uint32_t (*)(void), FWA_os_get_tick_count)(); }
static inline int fw_send(uint32_t biz, const void *b, uint32_t n, void *cb) {
    return FW(int (*)(uint32_t, const void *, uint32_t, void *), FWA_rnlink_if_send_payload)(biz, b, n, cb);
}
static inline int fw_msg_send(uint32_t module, const void *msg) {
    return FW(int (*)(uint32_t, const void *), FWA_message_processor_send)(module, msg);
}
static inline int fw_msg_register(uint32_t module, void *handler, void *user) {
    return FW(int (*)(uint32_t, void *, void *), FWA_message_processor_register_c_handler)(module, handler, user);
}
static inline int fw_rnlink_register(const void *cbs, uint32_t sub, uint32_t business) {
    return FW(int (*)(const void *, uint32_t, uint32_t), FWA_rnlink_if_register_callback)(cbs, sub, business);
}
static inline int fw_business_idle(void) { return FW(int (*)(void), FWA_launcher_is_business_idle)(); }
static inline int fw_paired(void) { return FW(int (*)(void), FWA_rnlink_paired_status)(); }
static inline void *fw_input_monitor(void) {
    void *mm = FW(void *(*)(void), FWA_monitor_manager_instance)();
    return mm ? FW(void *(*)(void *), FWA_monitor_manager_input)(mm) : 0;
}
static inline void *fw_sysstate_monitor(void) {
    void *mm = FW(void *(*)(void), FWA_monitor_manager_instance)();
    return mm ? FW(void *(*)(void *), FWA_monitor_manager_sysstate)(mm) : 0;
}
#define LINK_MONITOR_CONNECTED 6u
static inline void *fw_link_monitor(void) {
    void *mm = FW(void *(*)(void), FWA_monitor_manager_instance)();
    return mm ? FW(void *(*)(void *), FWA_monitor_manager_link)(mm) : 0;
}
static inline void fw_applist_show(void *view) {
    FW(void (*)(void *), FWA_applist_show)(view);
}
static inline void fw_board_show(void *view) {
    FW(void (*)(void *), FWA_board_show)(view);
}
static inline void fw_handle_head(void *handler, const void *message) {
    FW(void (*)(void *, const void *), FWA_launcher_handle_head)(handler, message);
}
static inline int fw_pref_read(uint32_t key, int32_t *value) {
    return FW(int (*)(uint32_t, int32_t *), FWA_preference_read)(key, value);
}
static inline int fw_pref_write(uint32_t key, int32_t value) {
    return FW(int (*)(uint32_t, int32_t), FWA_preference_write)(key, value);
}
static inline void fw_apply_wakeup(void *monitor) {
    FW(void (*)(void *), FWA_sysstate_apply_wakeup)(monitor);
}
static inline void fw_headup_screen_on(void *monitor) {
    FW(void (*)(void *), FWA_sysstate_headup_screen_on)(monitor);
}
#if defined(__arm__)
typedef void (__attribute__((pcs("aapcs-vfp"))) *cfw_neck_debug_fn)(float, float);
#else
typedef void (*cfw_neck_debug_fn)(float, float);
#endif
static inline void fw_neck_debug_head_up(void) { FW(cfw_neck_debug_fn, FWA_neck_debug_head_up)(0.0f, 0.0f); }
static inline void fw_neck_debug_head_down(void) { FW(cfw_neck_debug_fn, FWA_neck_debug_head_down)(0.0f, 0.0f); }
#define INPUT_MONITOR_FOLDED 0x0eu
static inline int fw_hall_folded(void) {
    const volatile uint8_t *monitor = (const volatile uint8_t *)fw_input_monitor();
    return monitor && monitor[INPUT_MONITOR_FOLDED];
}
static inline int fw_focus_mode(void) {
    void *fm = FW(void *(*)(void), FWA_focus_mode_instance)();
    return fm ? FW(int (*)(void *), FWA_focus_mode_enabled)(fm) == 1 : 0;
}
static inline int fw_wheel_register(void *monitor, void *fn, void *user) {
    return FW(int (*)(void *, void *, void *), FWA_input_register_wheel)(monitor, fn, user);
}
static inline int fw_wheel_unregister(void *monitor, void *fn, void *user) {
    return FW(int (*)(void *, void *, void *), FWA_input_unregister_wheel)(monitor, fn, user);
}
static inline void fw_btn_register(const char *name, void *cb) {
    FW(void (*)(const char *, void *), FWA_btn_register)(name, cb);
}
static inline void fw_report_activity(void) { FW(void (*)(void), FWA_display_report_activity)(); }

static inline void *fw_obj_create(void *parent) { return FW(void *(*)(void *, uint32_t), FWA_lv_obj_create_ex)(parent, 0); }
static inline void fw_obj_delete(void *o) { FW(void (*)(void *), FWA_lv_obj_delete)(o); }
static inline void fw_obj_set_size(void *o, int32_t w, int32_t h) { FW(void (*)(void *, int32_t, int32_t), FWA_lv_obj_set_size)(o, w, h); }
static inline void fw_obj_set_pos(void *o, int32_t x, int32_t y) { FW(void (*)(void *, int32_t, int32_t), FWA_lv_obj_set_pos)(o, x, y); }
static inline void fw_obj_add_flag(void *o, uint32_t f) { FW(void (*)(void *, uint32_t), FWA_lv_obj_add_flag)(o, f); }
static inline void fw_obj_remove_flag(void *o, uint32_t f) { FW(void (*)(void *, uint32_t), FWA_lv_obj_remove_flag)(o, f); }
static inline void fw_obj_remove_style_all(void *o) { FW(void (*)(void *), FWA_lv_obj_remove_style_all)(o); }
static inline void fw_obj_set_scrollbar_mode(void *o, uint8_t m) { FW(void (*)(void *, uint8_t), FWA_lv_obj_set_scrollbar_mode)(o, m); }
static inline void fw_obj_invalidate(void *o) { FW(void (*)(void *), FWA_lv_obj_invalidate)(o); }
static inline void fw_obj_align(void *o, uint8_t a, int32_t x, int32_t y) { FW(void (*)(void *, uint8_t, int32_t, int32_t), FWA_lv_obj_align)(o, a, x, y); }
static inline void *fw_canvas_create(void *parent) { return FW(void *(*)(void *), FWA_lv_canvas_create)(parent); }
static inline void fw_canvas_set_buffer(void *c, void *buf, int32_t w, int32_t h, uint8_t cf) {
    FW(void (*)(void *, void *, int32_t, int32_t, uint8_t), FWA_lv_canvas_set_buffer)(c, buf, w, h, cf);
}
static inline uint32_t fw_stride(uint32_t w, uint8_t cf) { return FW(uint32_t (*)(uint32_t, uint8_t), FWA_lv_draw_buf_width_to_stride)(w, cf); }
static inline void *fw_label_create(void *parent) { return FW(void *(*)(void *), FWA_lv_label_create)(parent); }
static inline void fw_label_set_text(void *l, const char *s) { FW(void (*)(void *, const char *), FWA_lv_label_set_text)(l, s); }
static inline void fw_obj_set_style_text_color(void *o, uint32_t bgr, uint32_t selector) {
    FW(void (*)(void *, uint32_t, uint32_t), FWA_lv_obj_set_style_text_color)(o, bgr, selector);
}
static inline void *fw_add_event_cb(void *o, void *cb, uint32_t filter, void *user) {
    return FW(void *(*)(void *, void *, uint32_t, void *), FWA_lv_obj_add_event_cb)(o, cb, filter, user);
}
static inline uint32_t fw_event_code(void *e) { return FW(uint32_t (*)(void *), FWA_lv_event_get_code)(e); }
static inline uint32_t fw_event_key(void *e) { return FW(uint32_t (*)(void *), FWA_lv_event_get_key)(e); }
static inline void *fw_event_user(void *e) { return FW(void *(*)(void *), FWA_lv_event_get_user_data)(e); }
static inline void fw_screen_force_off(void) { FW(void (*)(void), FWA_screen_power_force_off)(); }
static inline int fw_display_is_screen_on(void) { return FW(int (*)(void), FWA_display_is_screen_on)(); }
static inline void fw_display_screen_on(void) { FW(void (*)(int), FWA_display_screen_on)(1); }
#if CFW_BASE_LEGACY
static inline int fw_sensor_register_sync_imu_mag(void *cb, uint64_t *handle) {
    FW(void (*)(void *), FWA_sensor_register_sync_imu_mag)(cb);
    *handle = 0;
    return 0;
}
static inline int fw_sensor_start_sync_imu_mag(uint64_t handle) {
    (void)handle;
    return FW(int (*)(void), FWA_sensor_start_sync_imu_mag)();
}
static inline int fw_sensor_unregister_sync_imu_mag(uint64_t handle) {
    (void)handle;
    return FW(int (*)(void), FWA_sensor_stop_sync_imu_mag)();
}
#else
static inline int fw_sensor_register_sync_imu_mag(void *cb, uint64_t *handle) {
    return FW(int (*)(void *, uint64_t *), FWA_sensor_register_sync_imu_mag)(cb, handle);
}
static inline int fw_sensor_start_sync_imu_mag(uint64_t handle) {
    return FW(int (*)(uint64_t), FWA_sensor_start_sync_imu_mag)(handle);
}
static inline int fw_sensor_unregister_sync_imu_mag(uint64_t handle) {
    return FW(int (*)(uint64_t), FWA_sensor_unregister_sync_imu_mag)(handle);
}
#endif

static inline int fw_screen_state_register(void *cb, const char *name, int priority, void *user) {
    return FW(int (*)(void *, const char *, int, void *), FWA_display_reg_screen_cb)(cb, name, priority, user);
}
static inline void *fw_timer_create(void *cb, uint32_t period, void *user) {
    return FW(void *(*)(void *, uint32_t, void *), FWA_lv_timer_create)(cb, period, user);
}
static inline void fw_timer_delete(void *t) { FW(void (*)(void *), FWA_lv_timer_delete)(t); }
static inline void *fw_display_default(void) { return FW(void *(*)(void), FWA_lv_display_get_default)(); }
static inline void *fw_screen_active(void *disp) { return FW(void *(*)(void *), FWA_lv_display_get_screen_active)(disp); }
static inline void *fw_display_driver_data(void *disp) { return FW(void *(*)(void *), FWA_lv_display_get_driver_data)(disp); }
static inline int fw_ioctl(int fd, int req, void *arg) { return FW(int (*)(int, int, void *), FWA_ioctl)(fd, req, arg); }
static inline void fw_lcdc_dual_update_full(void *left) { FW(void (*)(void *), FWA_lcdc_dual_update_full)(left); }
static inline void fw_lcdc_cache_sync(void *buf, uint32_t len) { FW(void (*)(void *, uint32_t), FWA_lcdc_cache_sync)(buf, len); }
static inline int fw_lcdc_trywaitforirq_timeout(int which, int ms) { return FW(int (*)(int, int), FWA_lcdc_trywaitforirq_timeout)(which, ms); }
static inline void fw_lcdc_update_self(void) { FW(void (*)(void), FWA_lcdc_update_self)(); }
static inline int fw_panel_power(void) { return FW(int (*)(void), FWA_panel_power)(); }
static inline int fw_fb_get_power(void) { return FW(int (*)(void), FWA_fb_get_power)(); }
static inline void fw_fb_power_done(int power, int rc) { FW(void (*)(int, int), FWA_fb_power_done)(power, rc); }
static inline void fw_lcdc_layer_update(void *src, void *area, uint32_t c, uint32_t flag, void *depth) {
    FW(void (*)(void *, void *, uint32_t, uint32_t, void *), FWA_lcdc_layer_update)(src, area, c, flag, depth);
}
static inline int fw_fb_left_parallax(void) { return FW(int (*)(void), FWA_fb_left_parallax)(); }
static inline int fw_fb_right_parallax(void) { return FW(int (*)(void), FWA_fb_right_parallax)(); }
static inline int fw_fb_depth_mode(void) { return FW(int (*)(void), FWA_fb_depth_mode)(); }
static inline int fw_fb_disp_mode(void) { return FW(int (*)(void), FWA_fb_disp_mode)(); }
static inline int fw_fb_pan_yoffset(void) { return FW(int (*)(void), FWA_fb_pan_yoffset)(); }
static inline void fw_lcdc_clear_display(void) { FW(void (*)(void), FWA_lcdc_clear_display)(); }
static inline void fw_lcdc_update_depth_col_offset(int force) { FW(void (*)(int), FWA_lcdc_update_depth_col_offset)(force); }

typedef struct {
    const uint8_t *next_in;
    uint32_t avail_in, total_in;
    uint8_t *next_out;
    uint32_t avail_out, total_out;
    const char *msg;
    void *state;
    void *(*zalloc)(void *, uint32_t, uint32_t);
    void (*zfree)(void *, void *);
    void *opaque;
    int32_t data_type;
    uint32_t adler, reserved;
} cfw_zstream;

static inline int fw_inflate_init(cfw_zstream *z) {
    static const char ver[2] = {'1', 0};
    return FW(int (*)(void *, int, const char *, int), FWA_inflateInit2_)(z, 15, ver, (int)sizeof(cfw_zstream));
}
static inline int fw_inflate(cfw_zstream *z) { return FW(int (*)(void *, int), FWA_inflate)(z, 0 ); }
static inline int fw_inflate_end(cfw_zstream *z) { return FW(int (*)(void *), FWA_inflateEnd)(z); }

#define LV_CF_L8          6u
#define LV_FLAG_HIDDEN    (1u << 0)
#define LV_FLAG_SCROLLABLE (1u << 4)
#define LV_SCROLLBAR_OFF  0u
#define LV_EVENT_KEY_CODE 0x0eu
#define KEY_CLICK         0x3au
#define KEY_LONG          0x3bu
#define LV_ALIGN_TOP_LEFT 1u

#define CFW_W 540
#define CFW_H 220
#define CFW_PANEL_ON 255u
#define CFW_GRAY_ON  8u

#define BIZ_GLASSLY 0xF0u
#define REV_MAJOR 27u
#define REV_TEXT  "27"
#define REV_STRING "GLASSLYCFW-IO/27"
#define MAX_CHUNK 240u
#define STORE_KIB_MAX 256u
#define STORE_KIB_MIN 64u
#define IDENT_FLAG_ZLIB     0x01u
#define IDENT_FLAG_RAW_0XF0 0x02u
#define IDENT_FLAG_CONTEXT  0x04u
#define IDENT_FLAG_STEREO   0x08u
#define IDENT_FLAG_RASTER   0x10u
#define IDENT_FLAG_MIC      0x20u
#define IDENT_FLAG_HEAD     0x40u
#define IDENT_FLAG_IMU      0x80u
#define IDENT_FLAGS         (IDENT_FLAG_ZLIB | IDENT_FLAG_RAW_0XF0 | IDENT_FLAG_STEREO | IDENT_FLAG_RASTER | IDENT_FLAG_MIC | IDENT_FLAG_HEAD | IDENT_FLAG_IMU)
#define RAW_MAX_BYTES 4096u
#define CFW_STORE_MAX_BYTES (STORE_KIB_MAX * 1024u)

#define PKT_LENS    0x01u
#define PKT_CONTROL 0x10u
#define PKT_END     0x40u
#define PKT_RESET   0x80u
#define CTRL_QUERY      1u
#define CTRL_PAGE_OPEN  2u
#define CTRL_PAGE_CLOSE 3u
#define CTRL_KEEPALIVE  4u
#define CTRL_DISPLAY_PROBE 5u
#define CTRL_COMPASS    6u
#define CTRL_HEAD_ANGLE 7u
#define CTRL_IMU        8u
#define CTRL_EYES       9u
#define CTRL_CROWN      10u
#define EYES_LEFT       0x01u
#define EYES_RIGHT      0x02u
#define EYES_BOTH       0x03u
#define DISP_REPORT       0u
#define DISP_FB_PATTERN   1u
#define DISP_DUAL_PATTERN 2u
#define DISP_PASS_ON      3u
#define DISP_PASS_OFF     4u
#define DISP_FB_KEEP_BOUNDS 5u
#define DISP_OWN          6u
#define DISP_RELEASE      7u
#define DISP_SCREEN_OFF   8u
#define REC_LENS        0x01u
#define LENS_LEFT       0x01u
#define LENS_RIGHT      0x02u
#define LENS_BOTH       0x03u
#define REC_LENS_MASK   0x03u
#define REC_COMPRESSED  0x04u
#define REC_RESET_CTX   0x08u
#define MSG_RESET 41u
#define MSG_PUT   37u
#define MSG_HIDE  39u
#define MSG_SHOW  38u
#define MSG_STATE 40u
#define MSG_RASTER_BOX   3u
#define MSG_RASTER_FULL  6u
#define MSG_BUNDLE       8u
#define MSG_COPY         9u
#define MSG_CLEANUP     11u
#define MSG_TEXT_BUILTIN 15u
#define MSG_DRAW_IMAGE  19u
#define MSG_DRAW_STRING 20u
#define MSG_SHAPES      36u
#define MSG_LENSES_DIFFER 0x80u
#define CTL_RESET  0u
#define CTL_DROP   1u
#define CTL_PERIOD 2u
#define CTL_TUNING 3u
#define TUNE_PRESENT_GATED 0x01u
#define TUNE_NO_WAKE       0x02u
#define TUNE_RENDER_ALWAYS 0x04u
#define PUT_ASSET  0x00u
#define PUT_OBJECT 0x01u
#define ASSET_IMAGE  0u
#define ASSET_FONT   1u
#define ASSET_STRING 2u
#define SH_LINE        1u
#define SH_RECT        2u
#define SH_RECT_FILL   3u
#define SH_CIRCLE      4u
#define SH_CIRCLE_FILL 5u
#define SH_TRI         6u
#define SH_TRI_FILL    7u
#define SH_QUAD        8u
#define SH_QUAD_FILL   9u
#define SH_BEZIER2    10u
#define SH_BEZIER3    11u
#define SH_ARC        12u
#define SH_PIE        13u
#define SH_IMAGE      14u
#define SH_PATH       18u
#define SHOW_FLAG_PRESENT 0x01u
#define SHOW_FLAG_KEEP    0x02u
#define SHOW_FLAG_TAG     0x04u
#define SHOW_FLAG_FREEZE  0x08u
#define OP_VISIBLE 2u
#define OP_MOVE    3u
#define OP_GLIDE   4u
#define OP_TWEEN   5u
#define OP_FREEZE  6u
#define OP_FINISH  7u
#define OP_ROTATE  9u
#define OP_ALL_OBJECTS 0xffffffffu
#define TWEEN_COLOR_BIT  0x100u
#define TWEEN_WIDTH_BIT  0x200u
#define TWEEN_MASK_VALID 0x3ffu
#define REFUSE_ASSET  2u
#define REFUSE_TARGET 3u
#define REFUSE_MASK   4u
#define REFUSE_ACTIVE 5u
#define REFUSE_EDGES  6u
#define OBJ_VISIBLE   0x01u
#define CFW_ANIM_PERIOD_MS 33u
#define PATH_MAX_EDGES    512u
#define PATH_MAX_BYTES    8192u
#define PATH_MAX_COMMANDS 1024u
#define PATH_SCENE_EDGES  2048u
typedef struct { int32_t x0, y0, x1, y1; } cfw_edge;
typedef struct {
    uint16_t count;
    uint8_t rule;
    uint8_t pad;
    cfw_edge edges[];
} cfw_path;
typedef struct {
    int32_t angle, from, to;
    int16_t px, py;
    uint32_t started;
    uint16_t duration;
    uint8_t curve[4];
} cfw_rotation;
typedef struct {
    cfw_edge edges[PATH_MAX_EDGES];
    int32_t xs[PATH_MAX_EDGES];
    int8_t winds[PATH_MAX_EDGES];
    int8_t edge_winds[PATH_MAX_EDGES];
    uint16_t order[PATH_MAX_EDGES];
    uint16_t active[PATH_MAX_EDGES];
} cfw_vector_work;
#define SH_TEXT        15u
#define SH_TEXT_CACHED 16u
#define SH_TEXT_INLINE 17u
#define RPL_ACK     0x01u
#define RPL_NACK    0x03u
#define RPL_REPLY   0x05u
#define RPL_GESTURE 0x07u
#define RPL_SETTLED 0x09u
#define RPL_IDENT   0x11u
#define RPL_PAGE    0x13u
#define RPL_DIAG    0x15u
#define RPL_ANCS    0x17u
#define RPL_DISP    0x19u
#define RPL_COMPASS 0x1bu
#define RPL_COMPASS_RAW 0x1du
#define RPL_IMU     0x1fu
#define DIAG_SRC_RX 1u
#define DIAG_SRC_UI 2u
#define ST_APPLIED   0u
#define ST_STALE     1u
#define ST_MISSING   2u
#define ST_CAPACITY  3u
#define ST_REFUSED   4u
#define ST_UNCHANGED 5u
#define ST_DELTA     6u
#define ST_SNAPSHOT  7u
#define ST_RESET     8u
#define CACHE_JOURNAL 64u
#define JOURNAL_OBJECT 0u
#define JOURNAL_ASSET  1u
typedef struct {
    uint32_t id;
    uint32_t version;
    uint32_t revision;
} cfw_journal_entry;
#define GEST_SINGLE 0u
#define GEST_SWIPE_UP 1u
#define GEST_SWIPE_DOWN 2u
#define GEST_DOUBLE 3u
#define GEST_TAP_HOLD 11u
#define GEST_HEAD_UP 12u
#define GEST_HEAD_DOWN 15u
#define HEAD_SRC_STOCK 2u
#define HEAD_SRC_CFW 3u
#define HEAD_DOWN 1u
#define HEAD_UP 2u
#define SENSOR_COMPASS 1u
#define SENSOR_HEAD 2u
#define SENSOR_IMU 4u
#define IMU_RING 16u
#define PAGE_OK 0u
#define PAGE_BUSY 1u
#define PAGE_UNPAIRED 2u
#define PAGE_LEASE 3u
#define PAGE_USER 4u
#define PAGE_LINK 5u

#define PAGE_LEASE_MS 120000u
#define UI_MODULE_FIRST  5u
#define UI_MODULE_SECOND 3u
#define UPLINK_MAX 192u
#define CROWN_PER_DETENT 600
#define CROWN_ARG_UNITS 10
#define CROWN_STEP_MIN 100
#define BTN_EV_FIRST_PRESS  1
#define BTN_EV_PRESS        2
#define BTN_EV_CLICK        3
#define BTN_EV_DOUBLE_CLICK 4
#define BTN_EV_TRIPLE_CLICK 5
#define BTN_EV_FIVE_CLICK   6
#define BTN_EV_HOLD_1S      7
#define BTN_EV_HOLD_3S      8
#define BTN_EV_HOLD_5S      9
#define BTN_EV_HOLD_8S      10
#define BTN_EV_FAC_RESET    11
#define BTN_EV_RELEASED     12
#define BTN_LIST_HEAD FWA_BTN_LIST_HEAD
#define NECK_MANAGER_FLAGS FWA_NECK_MANAGER_FLAGS
#define NECK_HEAD_UP_HANDLER FWA_NECK_HEAD_UP_HANDLER
#define NECK_HEAD_DOWN_HANDLER FWA_NECK_HEAD_DOWN_HANDLER
#define NECK_THRESHOLD FWA_NECK_THRESHOLD
#define NECK_THRESHOLD_PENDING FWA_NECK_THRESHOLD_PENDING
#define NECK_BOUND FWA_NECK_BOUND
#define SM_STATE FWA_SM_STATE
#define HEAD_PROBE_MS 1500u
static inline uint8_t cfw_ram8(uint32_t a) { return *(volatile const uint8_t *)(uintptr_t)a; }
static inline uint32_t cfw_ram32(uint32_t a) { return *(volatile const uint32_t *)(uintptr_t)a; }
typedef struct cfw_btn_node { const char *name; int (*cb)(int); uint32_t result; struct cfw_btn_node *next; } cfw_btn_node;
#define KEYQ_SIZE 16u

#define CROWN_PER_DETENT_U 600u

#define CACHE_OBJECTS 256u
#define CACHE_ASSETS  128u
#define CACHE_LABELS  8u

typedef struct {
    uint32_t id, version, offset, length, filled;
    uint32_t last_use;
    uint8_t kind, state;
    uint8_t pinned;
} cfw_asset;
#define STORE_GRANULE 64u
#define STORE_GRANULES_MAX (CFW_STORE_MAX_BYTES / STORE_GRANULE)

typedef struct {
    uint32_t id, version, asset_id, font_id;
    uint32_t text_off;
    uint16_t text_len;
    int16_t x, y, w, h, r;
    int16_t p[8];
    int16_t from[8], to[8];
    uint32_t last_use;
    uint8_t type, options, color, active;
    uint8_t width;
    uint8_t flags;
    uint8_t pinned;
    uint8_t frame, frames;
    uint8_t curve[4];
    uint8_t color_from, color_to, width_from, width_to;
    uint32_t path_off;
    uint16_t path_bytes;
    cfw_rotation rotation;
} cfw_object;

#define CFW_MESSAGE_CAP 65536u
#define CFW_REC_BUF     65540u
#define CFW_NACK_FLAGS   1u
#define CFW_NACK_INFLATE 2u
#define CFW_NACK_CRC     3u

typedef struct {
    uint8_t *buffer;
    cfw_zstream *inflater;
    uint32_t size, used;
    uint16_t checksum;
    uint8_t length_bytes, flags, context_valid;
    uint8_t active, stream_id, next_seq, in_stream;
    uint16_t epoch;
    uint16_t ordinal;
} cfw_stream;

#define UPLINK_QUEUE 16u
typedef struct { uint8_t len; uint8_t data[UPLINK_MAX]; } cfw_uplink;

typedef struct {
    uint8_t bit;
    uint8_t *canvas;
    uint8_t *base;
    uint8_t base_valid;
    uint8_t canvas_valid;
    uint32_t canvas_serial;
    uint16_t base_count;
    uint32_t base_serial;
    uint32_t scene_serial;
    cfw_object objects[CACHE_OBJECTS];
    uint16_t active_list[CACHE_OBJECTS];
    uint16_t active_count;
    uint8_t bg;
    uint8_t raster;
    uint8_t last_show_valid;
    uint8_t settle_pending;
    uint16_t settle_tag;
    uint16_t last_show_request;
    uint32_t revision;
    uint32_t journal_lost_rev;
    uint8_t journal_head, journal_count;
    uint8_t mutated;
    cfw_journal_entry journal[CACHE_JOURNAL];
} cfw_lens;

typedef struct {
    uint32_t magic;
    uint32_t ctx_size;

    uint8_t queried;
    uint8_t link_seen;
    volatile uint8_t disp_own;
    volatile uint8_t disp_dirty;
    volatile uint8_t disp_clear;
    volatile uint8_t disp_pattern;
    volatile uint8_t disp_pan_pending;
    volatile uint8_t disp_hold;
    volatile uint8_t eyes;
    volatile uint8_t eyes_blank;
    uint32_t disp_pan_tick;
    uint32_t disp_wake_tick;
    uint32_t disp_power_tick;
    uint8_t page_open;
    uint8_t screen_cb_registered;
    volatile uint8_t wake_pending;
    uint8_t wake_takeover;
    uint8_t page_by_takeover;
    uint8_t ui_module;
    uint8_t pending_wakeup;
    int8_t ui_reg_rc;
    int8_t ui_send_rc;
    uint8_t ancs_seq;
    uint8_t ancs_drops;

    void *page_root;
    uint8_t *canvas_buf;
    uint32_t scene_renders, scene_copies;
    uint16_t scene_last_ms, scene_max_ms;
    uint8_t draw_gray;
    void *timer;
    uint32_t head_events;
    uint8_t head_direction, head_angle, head_config_status;
    uint32_t lease_deadline;

    cfw_stream stream;
    uint8_t *store;
    uint32_t store_bytes;
    uint32_t store_granules;
    uint32_t store_used;
    uint8_t store_map[STORE_GRANULES_MAX / 8];
    uint32_t use_clock;
    uint32_t evicted;
    cfw_asset assets[CACHE_ASSETS];
    cfw_lens lens[2];
    struct cfw_transaction *transaction;
    uint8_t cache_ready;
    uint8_t refuse_reason;
    cfw_vector_work *vector_work;
    uint32_t anim_last_tick;
    uint8_t anim_active;
    uint8_t anim_period_ms;
    uint32_t anim_started, anim_prev_tick;
    uint16_t anim_ticks, anim_steps, anim_renders;
    uint16_t anim_pan_base, anim_presented_base;
    uint8_t anim_render_max_ms, anim_gap_max_ms;
    uint16_t pan_requests;
    volatile uint16_t presented;
    volatile uint8_t hook_compose_max_ms, hook_update_max_ms;
    uint8_t present_gate;
    uint8_t tuning;
    volatile uint8_t wake_posted;
    uint32_t activity_tick;
#define PRESENT_RETRY_MS 100u
    uint16_t anim_skipped;

    cfw_uplink uplink[UPLINK_QUEUE];
    uint8_t uplink_head, uplink_tail;
    uint32_t last_uplink_tick;

    uint8_t wheel_listening;
    uint8_t btn_hooked;
    volatile uint8_t keyq[KEYQ_SIZE];
    volatile uint8_t keyq_w, keyq_r;
    int32_t crown_accum;
    uint16_t crown_step;

    uint8_t compass_mode;
    uint8_t compass_axes;
    uint8_t compass_started;
    uint8_t compass_span_valid;
    uint8_t compass_avg_valid;
    int8_t compass_rc;
    volatile uint16_t compass_heading;
    volatile uint8_t compass_accuracy;
    volatile uint32_t compass_seq;
    uint32_t compass_sent_seq;
    uint16_t compass_last_heading;
    uint32_t compass_sent_tick, compass_raw_tick;
    int32_t compass_min[3], compass_max[3];
    int32_t compass_avg_m[3], compass_avg_a[3];
    volatile int16_t compass_raw[9];

    uint64_t sensor_handle;
    uint8_t sensor_users;
    uint8_t sensor_started;
    int8_t sensor_rc;
    uint8_t head_armed;
    uint8_t head_state;
    uint8_t head_detect;
    uint8_t head_candidate;
    volatile uint8_t head_pending;
    volatile int16_t head_pitch;
    uint16_t head_cfw_events;
    uint8_t head_avg_valid;
    uint32_t head_since;
    int32_t head_avg[3];
    int32_t head_gravity;
    volatile uint8_t imu_w, imu_r;
    uint32_t imu_kept_tick, imu_sent_tick;
    int16_t imu_ring[IMU_RING][6];
    uint32_t imu_tick[IMU_RING];
    uint8_t probe_active;
    uint8_t probe_seen;
    uint32_t probe_deadline;
    uint16_t nack_count;
    uint8_t last_nack;
} customCfwContext;

#define CFW_CTX_MAGIC 0x47494F43u

customCfwContext *cfw_ctx(void);
customCfwContext *cfw_ctx_peek(void);
uint8_t *cfw_rn_entry(void);
void cfw_zero(void *p, uint32_t n);

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
void __aeabi_memclr(void *d, size_t n);
void __aeabi_memclr4(void *d, size_t n);
void __aeabi_memclr8(void *d, size_t n);

int cfw_page_open(customCfwContext *ctx, uint8_t *reason);
void cfw_page_close(customCfwContext *ctx, uint8_t reason);
void cfw_page_ensure_ui(customCfwContext *ctx);
void cfw_page_ensure_timer(customCfwContext *ctx);
void cfw_page_tick(customCfwContext *ctx);
void cfw_screen_state_cb(int old_state, int new_state, int reason);

void cfw_input_wheel_listen(customCfwContext *ctx, int on);
void cfw_input_crown_step(customCfwContext *ctx, uint8_t arg);
void cfw_input_btn_listen(customCfwContext *ctx);
void cfw_input_poll(customCfwContext *ctx);
void cfw_head_angle(customCfwContext *ctx, uint8_t angle);
int cfw_gesture(customCfwContext *ctx, uint8_t type, uint8_t source);
int cfw_head_emit(customCfwContext *ctx, uint8_t state, uint8_t source);
void cfw_head_tick(customCfwContext *ctx);
void cfw_head_probe(customCfwContext *ctx);

void cfw_ident_direct(const customCfwContext *ctx);
void cfw_diag_direct(const customCfwContext *ctx);
void cfw_send_diag(customCfwContext *ctx);
void cfw_send_page_state(customCfwContext *ctx, uint8_t state, uint8_t reason);

cfw_vector_work *cfw_vec_work(customCfwContext *ctx);
int cfw_vec_compile(cfw_vector_work *w, const uint8_t *src, uint32_t len);
void cfw_vec_path_draw(customCfwContext *ctx, cfw_vector_work *w, const cfw_path *path, const int16_t *p, const cfw_rotation *t);
void cfw_vec_shape_draw(customCfwContext *ctx, cfw_vector_work *w, const cfw_object *o);
int cfw_vec_rotated(const cfw_rotation *t);

uint32_t cfw_op_len(const uint8_t *p, uint32_t avail);
uint8_t cfw_op_check(customCfwContext *ctx, cfw_lens *L, const uint8_t *p, uint8_t *reason);
void cfw_op_apply(cfw_lens *L, const uint8_t *p);
void cfw_anim_freeze_all(cfw_lens *L);
int cfw_anim_any(const cfw_lens *L);
void cfw_anim_arm(customCfwContext *ctx);
void cfw_anim_stop(customCfwContext *ctx);
void cfw_anim_tick(customCfwContext *ctx);
void cfw_anim_settled(customCfwContext *ctx, cfw_lens *L);
void cfw_scene_render(customCfwContext *ctx, cfw_lens *L);
void cfw_scene_hide(customCfwContext *ctx, cfw_lens *L);
void cfw_scene_reset(customCfwContext *ctx, uint8_t cap);
#define REPLY_EXTRA_MAX 170u
int cfw_scene_message(customCfwContext *ctx, cfw_lens *L, const uint8_t *msg, uint32_t len,
                      uint8_t *status, uint16_t *request, int first, uint8_t *extra, uint8_t *extra_len);
cfw_object *object_find(cfw_lens *L, uint32_t id);
void cfw_scene_takeover(customCfwContext *ctx, cfw_lens *L);
int cfw_scene_record_len(const uint8_t *rec, uint32_t avail);
int cfw_scene_record_check(customCfwContext *ctx, const uint8_t *rec, uint32_t len);
void cfw_scene_record_draw(customCfwContext *ctx, cfw_lens *L, const uint8_t *rec, uint32_t len);
int cfw_scene_draw_image_asset(customCfwContext *ctx, cfw_lens *L, uint32_t asset, int x, int y, uint8_t opt);
int cfw_scene_draw_string(customCfwContext *ctx, cfw_lens *L, uint32_t font, int x, int y, uint8_t opt, const uint8_t *str, uint32_t n);
uint8_t cfw_font_line_height(void);
uint16_t rd16(const uint8_t *p);
uint32_t rd32(const uint8_t *p);

void cfw_geom_draw(customCfwContext *ctx, uint8_t type, uint8_t width, const int16_t *params);

int cfw_raster_mode(uint8_t mode);
int cfw_raster_message(customCfwContext *ctx, cfw_lens *L, const uint8_t *msg, uint32_t len, int first,
                       uint8_t *reply_mode, uint8_t *status, uint16_t *request, uint8_t *extra, uint8_t *extra_len);

int cfw_uplink_push(customCfwContext *ctx, const uint8_t *data, uint8_t len);
void cfw_uplink_flush(customCfwContext *ctx);
void cfw_control(customCfwContext *ctx, uint8_t ctrl, uint8_t arg);

static inline const char *fw_i18n_get_text(void *i18n, const char *key) {
    return FW(const char *(*)(void *, const char *), FWA_i18n_get_text)(i18n, key);
}
static inline const char *fw_i18n_text_for_language(void *i18n, const char *lang, const char *key) {
    return FW(const char *(*)(void *, const char *, const char *), FWA_i18n_text_for_language)(i18n, lang, key);
}
void cfw_compass_control(customCfwContext *ctx, uint8_t arg);
void cfw_compass_stop(customCfwContext *ctx);
void cfw_compass_tick(customCfwContext *ctx);
void cfw_compass_sample(customCfwContext *ctx, const int32_t a[3], const int32_t g[3], const int32_t m[3]);

void cfw_sensor_acquire(customCfwContext *ctx, uint8_t user);
void cfw_sensor_release(customCfwContext *ctx, uint8_t user);
void cfw_imu_control(customCfwContext *ctx, uint8_t arg);
void cfw_imu_tick(customCfwContext *ctx);
void cfw_imu_link_lost(customCfwContext *ctx);
void cfw_head_sample(customCfwContext *ctx, const int32_t a[3], uint32_t now);

const char *cfw_disconnect_hint(void *i18n, const char *key);
int cfw_link_up(void);
void cfw_applist_show(void *view);
void cfw_board_show(void *view);
void cfw_hint_unregistered(void *i18n, void *label, const char *key);
void cfw_bond_name_label(void *label, const char *name);
const char *cfw_bond_language(void *self);
const char *cfw_bond_text(void *i18n, const char *key);

void cfw_display_probe(customCfwContext *ctx, uint8_t mode);
void cfw_lcdc_hook(void *src, void *area, uint32_t c, uint32_t flag, void *depth);
void cfw_disp_pass(int on);
void cfw_page_present(customCfwContext *ctx);
int cfw_disp_wake(customCfwContext *ctx);
void cfw_disp_keep_power(customCfwContext *ctx);
void cfw_disp_eyes(customCfwContext *ctx, uint8_t mask);

#define TIO_MSG_ID 0x54494d47u
#define TIO_WAKE_ID 0x54494d4bu
#define GATE_HOLD 0x01u
#define GATE_NOT_OWN 0x02u
#define GATE_PENDING 0x04u
#define GATE_NO_POWER 0x08u
#define GATE_NO_DRIVER 0x10u
#define GATE_NO_FD 0x20u
void cfw_post_wake(customCfwContext *ctx);
typedef struct {
    uint32_t id;
    const uint8_t *data;
    uint32_t bytes, reserved;
    void *context;
    uint32_t release;
} TIONativeMessage;
#define TIO_RELEASE (CFW_BASE_LEGACY ? 0u : (uint32_t)FWA_free)
void cfw_head_hook(void *handler, const TIONativeMessage *message);

void cfw_ancs_hook(void *self, const TIONativeMessage *m);

typedef struct { void *slot[9]; } cfw_rn_callbacks;
#if CFW_BASE_LEGACY
extern const cfw_rn_callbacks cfw_rn_cbs;
#endif

#endif
