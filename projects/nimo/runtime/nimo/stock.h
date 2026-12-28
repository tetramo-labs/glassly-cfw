#ifndef NIMO_STOCK_H
#define NIMO_STOCK_H

#include <stdint.h>
#include "ram.h"

#define NIMO_PANEL_W 540u
#define NIMO_PANEL_H 280u
#define NIMO_PANEL_STRIDE 270u

typedef void (*nimo_ui_fn)(void *arg);
typedef void (*nimo_timer_fn)(void *timer);

typedef struct {
    uint32_t index_adv;
    uint8_t box_w, box_h;
    int8_t ofs_x, ofs_y;
} nimo_glyph_record;
typedef struct {
    const uint8_t *glyph_bitmap;
    const nimo_glyph_record *glyph_dsc;
} nimo_font_dsc;
typedef struct {
    const void *get_glyph_dsc, *get_glyph_bitmap, *release_glyph;
    int32_t line_height, base_line;
    uint8_t flags;
    int8_t underline_position, underline_thickness;
    const nimo_font_dsc *dsc;
} nimo_font;
typedef struct {
    const void *resolved_font;
    uint16_t adv_w, box_w, box_h;
    int16_t ofs_x, ofs_y;
    uint16_t stride;
    uint32_t format;
    uint8_t flags;
    int32_t outline_stroke_width;
    uint32_t gid;
    const void *entry, *spare[3];
} nimo_glyph_dsc;

#define NIMO_APP_GROUP 1u
#define NIMO_APP_ARMS_OPENED 13u
#define NIMO_APP_ARMS_CLOSED 14u
#define NIMO_EVENT_POWER_OFF 1001u
#define NIMO_POWER_STATE_ON 1u

#ifdef NIMO_HOST
int nimo_send_response(uint32_t cmd, uint32_t key, const void *data, uint32_t len);
int nimo_is_master(void);
int nimo_peer_ui(uint32_t id, const void *data, uint32_t len);
void nimo_still_reset(void);
int nimo_light_read(uint16_t *lux);
int nimo_light_power(uint32_t on);
int nimo_gui_post_async(nimo_ui_fn fn, void *arg);
void *nimo_malloc(uint32_t size);
void nimo_free(void *ptr);
uint32_t nimo_heap_free(void);
uint32_t nimo_heap_largest(uint32_t caps);
uint32_t nimo_now_ms(void);
void *nimo_display_mutex(void);
void nimo_os_lock(void *mutex);
void nimo_os_unlock(void *mutex);
int nimo_panel_flush(const uint8_t *fb, uint32_t x, uint32_t row0, uint32_t w, uint32_t nrows);
int nimo_set_brightness(uint32_t level);
void nimo_repaint_all(void);
void nimo_cancel_auto_off(uint32_t reason);
int nimo_display_wake(void);
int nimo_display_off(void);
int nimo_app_post(uint32_t group, uint32_t id, const void *data, uint32_t len);
int nimo_app_event(uint32_t event);
extern volatile uint32_t nimo_host_power_state;
#define NIMO_POWER_STATE nimo_host_power_state
void *nimo_lv_screen_active(void);
void nimo_lv_obj_invalidate(void *obj);
void *nimo_lv_timer_create(nimo_timer_fn fn, uint32_t period_ms, void *user);
void nimo_lv_timer_delete(void *timer);
void nimo_critical_enter(void);
void nimo_critical_exit(void);
int nimo_font_glyph(const nimo_font *font, nimo_glyph_dsc *dsc, uint32_t letter, uint32_t next);
extern const nimo_font nimo_host_text_font;
#define NIMO_TEXT_FONT (&nimo_host_text_font)
extern volatile uint8_t nimo_host_panel_up, nimo_host_left, nimo_host_display_on, nimo_host_lit;
extern volatile uint8_t nimo_host_light_powered, nimo_host_light_wanted, nimo_host_light_factory;
#define NIMO_LIGHT_POWERED nimo_host_light_powered
#define NIMO_LIGHT_WANTED nimo_host_light_wanted
#define NIMO_LIGHT_FACTORY nimo_host_light_factory
extern volatile uint16_t nimo_host_panel_brightness;
extern volatile uint32_t nimo_host_blank_ticks;
extern uint8_t nimo_host_fb[2][NIMO_PANEL_STRIDE * NIMO_PANEL_H];
extern volatile uint8_t nimo_host_fb_back, nimo_host_fb_front;
#define NIMO_FB(i) (nimo_host_fb[(i)])
#define NIMO_FB_BACK nimo_host_fb_back
#define NIMO_FB_FRONT nimo_host_fb_front
#define NIMO_PANEL_UP nimo_host_panel_up
#define NIMO_IS_LEFT nimo_host_left
#define NIMO_DISPLAY_ON nimo_host_display_on
#define NIMO_LIT nimo_host_lit
#define NIMO_BLANK nimo_host_blank_ticks
#define NIMO_PANEL_BRIGHTNESS nimo_host_panel_brightness
#else
#ifdef NIMO_1164
#define NIMO_ADDR(v1151, v1164) v1164
#else
#define NIMO_ADDR(v1151, v1164) v1151
#endif
typedef int (*nimo_send_response_fn)(uint32_t cmd, uint32_t key, const void *data, uint32_t len);
#define nimo_send_response ((nimo_send_response_fn)NIMO_ADDR(0x0426e2d6u, 0x0428c88cu))

typedef int (*nimo_peer_ui_fn)(uint32_t id, const void *data, uint32_t len);
#define nimo_peer_ui ((nimo_peer_ui_fn)NIMO_ADDR(0x041fc078u, 0x0420c0c6u))

typedef void (*nimo_still_reset_fn)(void);
#define nimo_still_reset ((nimo_still_reset_fn)NIMO_ADDR(0x04277b18u, 0x042a02f8u))

typedef int (*nimo_light_read_fn)(uint16_t *lux);
typedef int (*nimo_light_power_fn)(uint32_t on);
#define nimo_light_read ((nimo_light_read_fn)NIMO_ADDR(0x041ff79cu, 0x0420aa80u))
#define nimo_light_power ((nimo_light_power_fn)NIMO_ADDR(0x041faf7eu, 0x0420a930u))

typedef int (*nimo_is_master_fn)(void);
#define nimo_is_master ((nimo_is_master_fn)NIMO_ADDR(0x041fc24eu, 0x0420c296u))

typedef int (*nimo_gui_post_async_fn)(nimo_ui_fn fn, void *arg);
#define nimo_gui_post_async ((nimo_gui_post_async_fn)NIMO_ADDR(0x04206cf2u, 0x042198bcu))

typedef void *(*nimo_malloc_fn)(uint32_t size);
typedef void (*nimo_free_fn)(void *ptr);
typedef uint32_t (*nimo_heap_free_fn)(void);
typedef uint32_t (*nimo_heap_largest_fn)(uint32_t caps);
#define nimo_malloc ((nimo_malloc_fn)NIMO_ADDR(0x041fa772u, 0x04209522u))
#define nimo_free ((nimo_free_fn)NIMO_ADDR(0x041fa784u, 0x04209534u))
#define nimo_heap_free ((nimo_heap_free_fn)NIMO_ADDR(0x042f7aeau, 0x0433b49au))
#define nimo_heap_largest ((nimo_heap_largest_fn)NIMO_ADDR(0x042f7a38u, 0x0433b3e8u))

typedef uint32_t (*nimo_now_fn)(void);
#define nimo_now_ms ((nimo_now_fn)NIMO_ADDR(0x041fa73cu, 0x042094ecu))

typedef void *(*nimo_display_mutex_fn)(void);
typedef void (*nimo_lock_fn)(void *mutex);
#define nimo_display_mutex ((nimo_display_mutex_fn)NIMO_ADDR(0x041fc706u, 0x0420c8d2u))
#define nimo_os_lock ((nimo_lock_fn)NIMO_ADDR(0x0200ed06u, 0x0420c91eu))
#define nimo_os_unlock ((nimo_lock_fn)NIMO_ADDR(0x0200ed7eu, 0x0420c946u))

typedef int (*nimo_panel_flush_fn)(const uint8_t *fb, uint32_t x, uint32_t row0, uint32_t w, uint32_t nrows);
#define nimo_panel_flush ((nimo_panel_flush_fn)NIMO_ADDR(0x04200db2u, 0x042126aau))

typedef int (*nimo_set_brightness_fn)(uint32_t level);
#define nimo_set_brightness ((nimo_set_brightness_fn)NIMO_ADDR(0x041fec90u, 0x0420fb50u))

typedef void (*nimo_void_fn)(void);
#define nimo_repaint_all ((nimo_void_fn)NIMO_ADDR(0x041fe71au, 0x0420f470u))

typedef void (*nimo_cancel_auto_off_fn)(uint32_t reason);
#define nimo_cancel_auto_off ((nimo_cancel_auto_off_fn)NIMO_ADDR(0x04268164u, 0x042843e0u))

typedef int (*nimo_display_wake_fn)(void);
#define nimo_display_wake ((nimo_display_wake_fn)NIMO_ADDR(0x04269de2u, 0x04286138u))

#ifdef NIMO_1164
typedef int (*nimo_app_post_fn)(uint32_t group, uint32_t id, const void *data, uint32_t len);
typedef int (*nimo_app_event_fn)(uint32_t event);
#define nimo_display_off ((nimo_display_wake_fn)0x04204f2au)
#define nimo_app_post ((nimo_app_post_fn)0x041ffe70u)
#define nimo_app_event ((nimo_app_event_fn)0x041dace6u)
#define NIMO_POWER_STATE (*(volatile const uint32_t *)0x0200fb00u)
#endif

// external(LVGL): lv_timer_create asserts forever when it runs out of memory.
typedef void *(*nimo_screen_fn)(void);
typedef void (*nimo_obj_fn)(void *obj);
typedef void *(*nimo_timer_create_fn)(nimo_timer_fn fn, uint32_t period_ms, void *user);
#define nimo_lv_screen_active ((nimo_screen_fn)NIMO_ADDR(0x0424143cu, 0x0426275cu))
#define nimo_lv_obj_invalidate ((nimo_obj_fn)NIMO_ADDR(0x04233f3au, 0x04253f8eu))
#define nimo_lv_timer_create ((nimo_timer_create_fn)NIMO_ADDR(0x0423f7f8u, 0x04260b18u))
#define nimo_lv_timer_delete ((nimo_obj_fn)NIMO_ADDR(0x0423f89eu, 0x04260bbeu))

#define nimo_critical_enter ((nimo_void_fn)NIMO_ADDR(0x041fa74eu, 0x042094feu))
#define nimo_critical_exit ((nimo_void_fn)NIMO_ADDR(0x041fa760u, 0x04209510u))

typedef int (*nimo_font_glyph_fn)(const nimo_font *font, nimo_glyph_dsc *dsc, uint32_t letter, uint32_t next);
#define nimo_font_glyph ((nimo_font_glyph_fn)NIMO_ADDR(0x04243e8au, 0x042651aau))
#define NIMO_TEXT_FONT ((const nimo_font *)NIMO_ADDR(0x0431ee44u, 0x04363574u))
_Static_assert(__builtin_offsetof(nimo_font, line_height) == 12 && __builtin_offsetof(nimo_font, dsc) == 24,
               "lv_font_t layout");
_Static_assert(__builtin_offsetof(nimo_glyph_dsc, adv_w) == 4 && __builtin_offsetof(nimo_glyph_dsc, format) == 16 &&
               __builtin_offsetof(nimo_glyph_dsc, gid) == 28, "lv_font_glyph_dsc_t layout");
_Static_assert(sizeof(nimo_glyph_record) == 8, "lv_font_fmt_txt_glyph_dsc_t layout");

#define NIMO_PANEL_UP (*(volatile const uint8_t *)NIMO_ADDR(0x020121beu, 0x02012ba2u))
#define NIMO_IS_LEFT (*(volatile const uint8_t *)NIMO_ADDR(0x02011b18u, 0x02012258u))
#define NIMO_DISPLAY_ON (*(volatile const uint8_t *)NIMO_ADDR(0x02011fa6u, 0x0201288au))
#define NIMO_LIT (*(volatile uint8_t *)NIMO_LIT_FLAG)
#define NIMO_BLANK (*(volatile uint32_t *)NIMO_BLANK_TICKS)
#define NIMO_PANEL_BRIGHTNESS (*(volatile const uint16_t *)NIMO_ADDR(0x0201198eu, 0x020120aau))
#define NIMO_LIGHT_POWERED (*(volatile const uint8_t *)NIMO_ADDR(0x0201221fu, 0x02012c07u))
#define NIMO_LIGHT_WANTED (*(volatile const uint8_t *)NIMO_ADDR(0x02012a77u, 0x02013593u))
#define NIMO_LIGHT_FACTORY (*(volatile const uint8_t *)NIMO_ADDR(0x02012e5au, 0x02013aaeu))

#define NIMO_FB(i) ((uint8_t *)(NIMO_ADDR(0x0202f064u, 0x020358c4u) + (uint32_t)(i) * 0x12750u))
#define NIMO_FB_BACK (*(volatile uint8_t *)NIMO_ADDR(0x020120fbu, 0x02012a77u))
#define NIMO_FB_FRONT (*(volatile uint8_t *)NIMO_ADDR(0x0201198au, 0x020120a6u))
#endif

#endif
