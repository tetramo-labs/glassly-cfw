#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static uint8_t *host_get_ctx(void);
static int host_hook(const void *data, uint32_t len);
static uint8_t *host_get_state(void);
static int host_reflash(int col, int row, int x0, int y0, int x1, int y1);
#define FW_GET_CTX host_get_ctx
#define FW_SPEC_BLE_COMMAND_HOOK host_hook
#define FW_GET_STATE host_get_state
static uint32_t host_wear_word;
#define FW_WEAR_WORD() host_wear_word
#define FW_REFLASH_FB host_reflash
static void host_panel_write(const void *data, uint32_t len);
static void host_panel_command(uint32_t command);
static void host_panel_wait(uint32_t ms);
#define FW_PANEL_WRITE_DATA host_panel_write
#define FW_PANEL_COMMAND host_panel_command
#define FW_PANEL_WAIT_MS host_panel_wait
static int host_lcd_depth, host_unlocked_pushes;
static int host_lcd_lock(int64_t timeout) { (void)timeout; host_lcd_depth++; return 0; }
static int host_lcd_unlock(void) { host_lcd_depth--; return 0; }
#define FW_LCD_LOCK host_lcd_lock
#define FW_LCD_UNLOCK host_lcd_unlock
#define FW_SEND_OF(ctx) host_send
#define FW_SYSTEM_SUSPEND host_suspend
#define FW_SYSTEM_RESUME host_resume
static int host_panel_resume(uint8_t *panel);
static int host_panel_suspend(uint8_t *panel);
#define FW_PANEL_CB_OF(panel, slot) ((slot) == 0x10 ? host_panel_on : (slot) == 0x0c ? host_panel_off : \
                                     (slot) == 0x08 ? host_panel_resume : host_panel_suspend)
static uint8_t host_ram[0x1400 + 64];
static int host_utf_draw(int u, const char *t, unsigned f, int x0, int y0, int x1, int y1, unsigned l, unsigned d, int p10, void *cb, int p12);
static int host_set_rows(void *rows);
static int host_manual_flush(void);
#define FW_GUI_UTF_DRAW host_utf_draw
#define FW_GUI_SET_ROWS host_set_rows
#define FW_GUI_MANUAL_FLUSH host_manual_flush
static void *host_malloc(uint32_t size);
#define FW_MALLOC host_malloc
static uint8_t host_peek_mem[64];
#define FW_PEEK_PTR(addr) (host_peek_mem + ((addr) & 63))
static uint8_t host_ram2[0x13f0 + 64];
#define FW_CFW_RAM2 (host_ram2 + 32)
static uint8_t host_ram3[32 + 0x13a4 + 32];
#define FW_CFW_RAM3 (host_ram3 + 32)
static uint8_t *host_text_rows[420 + 336 / sizeof(uint8_t *) + 1];
#define CFW_TEXT_TABLE host_text_rows
static int host_display_post(uint8_t screen, uint32_t p2, uint32_t p3);
static int host_msleep(int ms);
#define FW_DISPLAY_POST host_display_post
#define FW_K_MSLEEP host_msleep
static uint32_t host_ticks = 0x7fff0000u;
static uint32_t host_ticks32(void) { return host_ticks; }
#define FW_TICKS32 host_ticks32
static uint32_t host_touch_code; static uint8_t host_key_sem_ready; static int host_sem_gives; static void *host_last_sem;
static uint8_t host_key_sem[16];
static void host_sem_give(void *sem);
#define FW_TOUCH_EVENT (&host_touch_code)
#define FW_KEY_EVENT_SEM ((void *)host_key_sem)
#define FW_KEY_EVENT_SEM_READY (&host_key_sem_ready)
#define FW_K_SEM_GIVE host_sem_give
static uint8_t host_event_pending = 0xFF; static int host_enqueues; static uint8_t host_enqueued[256]; static uint32_t host_enqueued_len;
static uint8_t host_queue[32][256]; static uint32_t host_queue_len[32]; static int host_queued;
static int host_enqueue(const void *data, uint32_t len);
static uint8_t host_ancs_record[0x1b4]; static int host_ancs_queued, host_ancs_dequeues;
static int host_dequeue_ancs(void *record);
static uint8_t host_ancs_uid_entry[12];
#define FW_DEQUEUE_ANCS host_dequeue_ancs
#define FW_ANCS_UID_ENTRY ((const volatile uint8_t *)host_ancs_uid_entry)
static uint8_t host_ancs_conn_object; static void *host_ancs_conn; static int host_ancs_security = 1;
static int host_security_requests, host_discoveries; static uint32_t host_ancs_discovery_flags;
static void *host_get_ancs_conn(void) { return host_ancs_conn; }
static int host_get_security(void *conn) { return conn == host_ancs_conn ? host_ancs_security : 0; }
static int host_set_security(void *conn, int level) { if (conn != host_ancs_conn || level != 2) abort(); host_security_requests++; return 0; }
static void host_discover_gattp(void *conn, uint32_t uuid_type, uint32_t unused) { (void)unused; if (conn != host_ancs_conn || uuid_type) abort(); host_discoveries++; }
#define FW_ANCS_CONN host_get_ancs_conn
#define FW_CONN_GET_SECURITY host_get_security
#define FW_CONN_SET_SECURITY host_set_security
#define FW_DISCOVER_GATTP host_discover_gattp
#define FW_ANCS_DISCOVERY_FLAGS (&host_ancs_discovery_flags)
static uint32_t host_ancs_security_fails;
#define FW_ANCS_SECURITY_FAILS (&host_ancs_security_fails)
static int host_enqueue_uid(const uint8_t *notification);
#define FW_ENQUEUE_UID host_enqueue_uid
struct fw_gatt_subscription;
static int host_gatt_subscribe(void *conn, struct fw_gatt_subscription *subscription);
static int host_gatt_write_ccc(void *conn, struct fw_gatt_subscription *subscription);
static struct fw_gatt_subscription *host_get_source_subscription(void);
#define FW_GATT_SUBSCRIBE host_gatt_subscribe
#define FW_GATT_WRITE_CCC host_gatt_write_ccc
#define FW_ANCS_SOURCE_SUBSCRIPTION host_get_source_subscription()
#define FW_EVENT_PENDING (&host_event_pending)
#define FW_ENQUEUE_BT_DATA host_enqueue
static int32_t host_imu[3];
#define FW_IMU_ATTITUDE host_imu
static uint8_t host_mic_mode = 1; static uint32_t host_mic_to_flash = 1;
#define FW_MIC_MODE (&host_mic_mode)
#define FW_MIC_TO_FLASH (&host_mic_to_flash)
static uint8_t host_test_mode;
static uint8_t host_get_test_mode(void) { return host_test_mode; }
#define FW_TEST_MODE host_get_test_mode
static uint8_t host_arena[48 * 1024 + 64];
#define FW_ADDR_OF(ptr) ((uint32_t)((uint8_t *)(ptr) - host_arena))
#define FW_PTR_OF(addr) (host_arena + (addr))
#define FW_CFW_RAM (host_ram + 32)
static int host_panel_on(uint8_t *panel);
static int host_panel_off(uint8_t *panel);
static int brightness_writes, last_brightness;
static int host_write_brightness(uint32_t level) { brightness_writes++; last_brightness = (int)level; return 0; }
#define FW_PANEL_WRITE_BRIGHTNESS host_write_brightness
static int host_jbd_resume(uint8_t *panel);
static int host_jbd_suspend(uint8_t *panel);
#define FW_JBD_PANEL_RESUME host_jbd_resume
#define FW_JBD_PANEL_SUSPEND host_jbd_suspend
static int host_suspend(uint8_t *s);
static int host_resume(uint8_t *s);
#define FW_FRAME_OF(panel) ((void)(panel), host_frame)
static int host_send(const void *data, uint32_t len);
static uint8_t *host_frame;
#include "../../cfw/src/g1cfw.c"

#define GUARD 64
static uint8_t state[0x1100];
static uint8_t frame_store[GUARD + 5 + 200 * 320 + GUARD];
static uint8_t *frame;
static uint8_t ctx[0x260];
static uint8_t last_reply[64];
static uint32_t last_reply_len;
static int hook_calls, reflash_calls, last_rect[6];

static int host_send(const void *data, uint32_t len)
{
    if (len > sizeof last_reply) {
        abort();
    }
    memcpy(last_reply, data, len);
    last_reply_len = len;
    return 0;
}

static uint8_t *host_get_ctx(void) { return ctx; }
static int host_hook(const void *data, uint32_t len) { (void)data; (void)len; hook_calls++; return 1; }
static uint8_t *host_get_state(void) { return state; }
static uint8_t pushed_row[320];
static int margin_rows, margin_dirty, margin_max_row;
static uint8_t panel_cache[480 * 320], panel_latch[480 * 320];
static int panel_dark, panel_sync_busy, panel_order_errors, panel_raw_writes, reflash_fail;
static void host_panel_write(const void *data, uint32_t len)
{
    const uint8_t *p = data;
    if (host_lcd_depth <= 0 || !panel_dark || panel_sync_busy) panel_order_errors++;
    if (len != 2566 || p[0] != 2 || p[3] != 0 || p[4] != 0xff) { panel_order_errors++; return; }
    unsigned address = ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3];
    unsigned row = address >> 10;
    if ((address & 1023) != 0 || row > 472 || row % 8) { panel_order_errors++; return; }
    panel_raw_writes++;
    margin_rows += 8;
    if ((int)row + 7 > margin_max_row) margin_max_row = (int)row + 7;
    for (unsigned i = 5; i < len; i++) if (p[i]) margin_dirty = 1;
    memcpy(panel_cache + row * 320, p + 5, 8 * 320);
}
static void host_panel_command(uint32_t command)
{
    if (host_lcd_depth <= 0 || panel_sync_busy) panel_order_errors++;
    if (command == 0xa9) panel_dark = 1;
    else if (command == 0xa3) {
        if (memcmp(panel_cache, panel_latch, sizeof panel_cache)) panel_order_errors++;
        panel_dark = 0;
    } else if (command == 0x97) {
        memcpy(panel_latch, panel_cache, sizeof panel_cache);
        panel_sync_busy = 1;
    } else panel_order_errors++;
}
static void host_panel_wait(uint32_t ms)
{
    if (host_lcd_depth <= 0 || ms != 1 || !panel_sync_busy) panel_order_errors++;
    panel_sync_busy = 0;
}
static uint32_t reflash_cost_ticks, row_cost_ticks, frame_cost_ticks;
static int push_log[8][4], pushes_logged;
static int host_reflash(int col, int row, int x0, int y0, int x1, int y1)
{
    reflash_calls++;
    if (y0 < 0 || y1 > 199 || y0 > y1) abort();
    host_ticks += reflash_cost_ticks + frame_cost_ticks + row_cost_ticks * (uint32_t)(y1 - y0 + 1);
    frame_cost_ticks = 0;
    if (pushes_logged < 8) {
        int pushed[4] = { x0, x1, row + y0, row + y1 };
        memcpy(push_log[pushes_logged], pushed, sizeof pushed);
    }
    pushes_logged++;
    if (host_lcd_depth <= 0) host_unlocked_pushes++;
    int r[6] = { col, row, x0, y0, x1, y1 };
    memcpy(last_rect, r, sizeof r);
    if (host_frame) memcpy(pushed_row, host_frame, sizeof pushed_row);
    if (reflash_fail) return -1;
    if (panel_sync_busy) panel_order_errors++;
    for (int y = y0; y <= y1; y++) {
        if (row + y < 0 || row + y >= 480) continue;
        for (int x = x0 / 2; x < x1 / 2; x++) {
            int dest = col / 2 + x;
            if (dest >= 0 && dest < 320) panel_cache[(row + y) * 320 + dest] = host_frame[y * 320 + x];
        }
    }
    memcpy(panel_latch, panel_cache, sizeof panel_cache);
    return 0;
}

static int host_suspend(uint8_t *s)
{
    if (s[0xfea] == 0) { s[0xfea] = 1; *(int *)(s + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 0; }
    return 0;
}
static int host_resume(uint8_t *s)
{
    if (s[0xfea] == 1) { s[0xfea] = 0; *(int *)(s + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 1; }
    return 0;
}

static int panel_cb_calls;
static int host_panel_on(uint8_t *panel) { panel_cb_calls++; *(int *)(panel + FW_PANEL_POWERED) = 1; return 0; }
static int host_panel_off(uint8_t *panel) { panel_cb_calls++; *(int *)(panel + FW_PANEL_POWERED) = 0; return 0; }
static int resume_calls, suspend_calls, resume_refuses;
static uint32_t panel_wake_cost_ticks;
static int host_panel_resume(uint8_t *panel) { panel_cb_calls++; resume_calls++; host_ticks += panel_wake_cost_ticks; if (resume_refuses) return -1; *(int *)(panel + FW_PANEL_POWERED) = 1; return 0; }
static int host_panel_suspend(uint8_t *panel) { panel_cb_calls++; suspend_calls++; *(int *)(panel + FW_PANEL_POWERED) = 0; return 0; }
static int jbd_resume_calls, jbd_suspend_calls;
static int host_jbd_resume(uint8_t *panel) { (void)panel; panel_cb_calls++; jbd_resume_calls++; return 0; }
static int host_jbd_suspend(uint8_t *panel) { (void)panel; panel_cb_calls++; jbd_suspend_calls++; return 0; }

static char utf_text[256]; static unsigned utf_font, utf_lines; static int utf_box[4], utf_calls, rows_set, manual_flush_calls; static void *rows_arg;
static uint8_t *utf_row_first, *utf_row_last, *utf_spare;
static uint8_t utf_ink; static int utf_ink_bytes;
static uint8_t *utf_firsts[8], *utf_tenths[8], *utf_lasts[8];
static int host_utf_draw(int u, const char *t, unsigned f, int x0, int y0, int x1, int y1, unsigned l, unsigned d, int p10, void *cb, int p12)
{
    if (u || d || p10 || cb || p12) abort();
    if (rows_arg != (void *)host_text_rows || y0 < 0 || y1 >= 420) abort();
    strncpy(utf_text, t, sizeof utf_text - 1); utf_font = f; utf_lines = l;
    utf_box[0] = x0; utf_box[1] = y0; utf_box[2] = x1; utf_box[3] = y1; utf_calls++;
    utf_row_first = host_text_rows[y0];
    utf_row_last = host_text_rows[y1];
    if (utf_calls <= 8) {
        utf_firsts[utf_calls - 1] = host_text_rows[y0];
        utf_tenths[utf_calls - 1] = y0 + 10 <= y1 ? host_text_rows[y0 + 10] : NULL;
        utf_lasts[utf_calls - 1] = host_text_rows[y1];
    }
    utf_spare = (uint8_t *)(host_text_rows + 420);
    for (int y = y0; y <= y1; y++) {
        if (utf_ink) memset(host_text_rows[y] + x0 / 2, utf_ink, (size_t)utf_ink_bytes);
        else host_text_rows[y][x0 / 2] |= 0;
    }
    return 0;
}
static int host_set_rows(void *rows) { rows_arg = rows; rows_set++; return 0; }
static int host_manual_flush(void) { manual_flush_calls++; return 0; }

static int malloc_calls; static uint32_t malloc_size;
static void *host_malloc(uint32_t size) { malloc_calls++; malloc_size = size; return size > 32 * 1024 ? NULL : host_arena + 32; }

static void host_sem_give(void *sem) { host_sem_gives++; host_last_sem = sem; }
static int host_enqueue(const void *data, uint32_t len)
{
    if (len > sizeof host_enqueued) abort();
    memcpy(host_enqueued, data, len); host_enqueued_len = len; host_enqueues++;
    if (host_queued < 32) { memcpy(host_queue[host_queued], data, len); host_queue_len[host_queued] = len; }
    host_queued++;
    return 0;
}
static uint8_t host_uid_queued[8]; static int host_uids_queued;
static int host_enqueue_uid(const uint8_t *notification)
{
    memcpy(host_uid_queued, notification, sizeof host_uid_queued);
    host_uids_queued++;
    return 0;
}

static fw_gatt_subscription host_source_subscription = { .ccc_handle = 41, .value = 1 };
static fw_gatt_subscription *host_get_source_subscription(void) { return &host_source_subscription; }
static int host_subscribe_result, host_subscribes, host_ccc_writes; static uint16_t host_ccc_values[8];
static int host_gatt_subscribe(void *conn, fw_gatt_subscription *subscription)
{
    if (conn != host_ancs_conn || subscription->value != 1) abort();
    host_subscribes++;
    return host_subscribe_result;
}
static int host_gatt_write_ccc(void *conn, fw_gatt_subscription *subscription)
{
    if (conn != host_ancs_conn) abort();
    host_ccc_values[host_ccc_writes++ & 7] = subscription->value;
    return 0;
}

static int host_dequeue_ancs(void *record)
{
    host_ancs_dequeues++;
    if (!host_ancs_queued) return 1;
    host_ancs_queued = 0;
    memcpy(record, host_ancs_record, sizeof host_ancs_record);
    return 0;
}
static int post_calls, sleep_calls, last_sleep; static uint8_t last_screen;
static int host_display_post(uint8_t screen, uint32_t p2, uint32_t p3) { (void)p2; (void)p3; post_calls++; last_screen = screen; return 0; }
static int host_msleep(int ms) { sleep_calls++; last_sleep = ms; host_ticks += (uint32_t)ms * 32768u / 1000u; return 0; }

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static void guards_intact(void)
{
    for (int i = 0; i < GUARD; i++) {
        CHECK(frame_store[i] == 0xA5);
        CHECK(frame_store[sizeof frame_store - 1 - i] == 0xA5);
    }
}

static int send_packet(const uint8_t *packet, uint32_t len)
{
    last_reply_len = 0;
    return cfw_rx(packet, len);
}

static int32_t rd32le(const uint8_t *p)
{
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}

static int px(int x, int y)
{
    uint8_t b = frame[y * 320 + x / 2];
    return (x & 1) ? (b & 0xF) : (b >> 4);
}

static int count_level(int x0, int y0, int x1, int y1, int level)
{
    int n = 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (px(x, y) == level) n++;
    return n;
}

static int pushed(int x0, int x1, int row0, int row1)
{
    for (int i = 0; i < pushes_logged && i < 8; i++) {
        if (push_log[i][0] == x0 && push_log[i][1] == x1 && push_log[i][2] == row0 && push_log[i][3] == row1) return 1;
    }
    return 0;
}

static int put_rect(int id, int x, int y, int w, int h, int level)
{
    uint8_t put[] = { 0xF0, 0x20, (uint8_t)id, 0, 1, 0, 2, 0x01, (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8),
                      (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)h, (uint8_t)(h >> 8), 0, 0, (uint8_t)level, 0, 0 };
    return send_packet(put, sizeof put) == 0 && last_reply[2] == CFW_OK;
}

static int dirty_matches_full(void)
{
    static uint8_t seen[sizeof panel_cache];
    memcpy(seen, panel_cache, sizeof seen);
    cfw_obj_present(0);
    return memcmp(seen, panel_cache, sizeof seen) == 0;
}

static void write_pgm(const char *dir, int index, const char *label)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%03d-%s.pgm", dir, index, label);
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return;
    }
    fprintf(f, "P5\n640 200\n255\n");
    for (int y = 0; y < 200; y++) {
        for (int x = 0; x < 640; x++) {
            fputc(px(x, y) * 17, f);
        }
    }
    fclose(f);
}

static int replay(const char *path, const char *dir)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n + 1);
    if (fread(d, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        return 1;
    }
    fclose(f);
    char label[300] = "start";
    int shots = 0, msgs = 0, errors = 0;
    uint8_t seq = 0;
    uint16_t render_errors = cfw_animation()->render_errors;
    for (long pos = 0; pos < n;) {
        uint8_t tag = d[pos++];
        if (tag == 1 && pos + 2 <= n) {
            uint32_t len = (uint32_t)(d[pos] | d[pos + 1] << 8);
            pos += 2;
            if (pos + (long)len > n) {
                errors++;
                break;
            }
            const uint8_t *m = d + pos;
            pos += len;
            uint16_t crc = cfw_crc16(m, len);
            uint32_t sent = 0;
            int first = 1;
            while (first || sent < len) {
                uint8_t pkt[255];
                uint32_t k = 4;
                pkt[0] = 0xF0; pkt[1] = 0x10; pkt[2] = seq++;
                if (first) {
                    pkt[4] = (uint8_t)len; pkt[5] = (uint8_t)(len >> 8); pkt[6] = (uint8_t)crc; pkt[7] = (uint8_t)(crc >> 8);
                    k = 8;
                }
                uint32_t take = len - sent < sizeof pkt - k ? len - sent : (uint32_t)(sizeof pkt - k);
                memcpy(pkt + k, m + sent, take);
                sent += take;
                k += take;
                pkt[3] = (uint8_t)((first ? 1 : 0) | (sent >= len ? 2 : 0));
                first = 0;
                send_packet(pkt, k);
            }
            msgs++;
            if (last_reply_len < 5 || last_reply[1] != 0x10 || (last_reply[2] != CFW_OK && last_reply[2] != CFW_PANEL_OFF)) {
                printf("replay: message %d (%s, %u bytes) refused: status %d after %d records\n", msgs, label, len, last_reply[2], last_reply[4]);
                errors++;
            }
            if (cfw_animation()->render_errors != render_errors) {
                printf("replay: message %d (%s) left %u object renders failing while presenting\n", msgs, label,
                       cfw_animation()->render_errors - render_errors);
                render_errors = cfw_animation()->render_errors;
                errors++;
            }
        } else if (tag == 2 && pos + 4 <= n) {
            uint32_t ms = (uint32_t)rd32le(d + pos);
            pos += 4;
            cfw_anims *a = cfw_animation();
            uint32_t period = a->period_ms ? a->period_ms : 20;
            for (uint32_t t = 0; t <= ms / period && a->active; t++) {
                cfw_display_tick(state, 0x10, 0, 2);
            }
            if (a->render_errors != render_errors) {
                printf("replay: %u object renders failed during the %u ms wait after %s\n",
                       a->render_errors - render_errors, ms, label);
                render_errors = a->render_errors;
                errors++;
            }
            if (dir) {
                write_pgm(dir, shots, label);
            }
            shots++;
        } else if (tag == 4 && pos + 5 <= n) {
            int x = d[pos] | d[pos + 1] << 8, y = d[pos + 2] | d[pos + 3] << 8, want = d[pos + 4];
            pos += 5;
            if (x < 0 || x >= 640 || y < 0 || y >= 200 || px(x, y) != want) {
                printf("replay: probe (%d,%d) in %s is %d, expected %d\n", x, y, label, (x >= 0 && x < 640 && y >= 0 && y < 200) ? px(x, y) : -1, want);
                errors++;
            }
        } else if (tag == 5) {
            if (dir) {
                write_pgm(dir, shots, label);
            }
            shots++;
        } else if (tag == 3 && pos + 1 <= n) {
            uint32_t len = d[pos++];
            memcpy(label, d + pos, len);
            label[len] = 0;
            for (uint32_t i = 0; i < len; i++) if (label[i] == '/' || label[i] == ' ') label[i] = '_';
            pos += len;
        } else {
            printf("replay: bad tag %d at offset %ld\n", tag, pos - 1);
            errors++;
            break;
        }
    }
    free(d);
    guards_intact();
    printf("replay: %d messages, %d snapshots, %d errors%s\n", msgs, shots, errors, failures ? ", guard failures" : "");
    return (errors || failures) ? 1 : 0;
}

static void mic_main_thread_ends_session(void)
{
    state[FW_STATE_MIC_ARM] &= (uint8_t)~4;
}

static void mic_survives_stock_stops(const uint8_t *mic_on, const uint8_t *mic_off)
{
    uint8_t saved_mode = state[1], saved_side = state[0];
    void *saved_link = host_ancs_conn;
    int saved_hooks = hook_calls;
    uint8_t stock_on[] = { 0x0E, 0x01 }, stock_off[] = { 0x0E, 0x00 };
    host_ancs_conn = &host_ancs_conn_object;
    state[0] = 1;

    for (uint8_t mode = 2; mode <= 4; mode++) {
        state[1] = mode;
        CHECK(send_packet(mic_on, 3) == 0 && host_mic_mode == 0);
        CHECK(cfw_stock_mic_stop() == 0 && host_mic_mode == 0);
        host_sem_gives = 0;
        cfw_work_mode_tick();
        CHECK(host_sem_gives == 0 && host_mic_mode == 0);

        mic_main_thread_ends_session();
        cfw_work_mode_tick();
        CHECK(host_sem_gives == 1 && host_last_sem == state + 0x68 && (state[FW_STATE_MIC_ARM] & 4) && host_mic_mode == 0);

        CHECK(send_packet(mic_off, 3) == 0 && host_mic_mode == 1);
        mic_main_thread_ends_session();
        cfw_work_mode_tick();
        CHECK(host_sem_gives == 1 && host_mic_mode == 1 && !(state[FW_STATE_MIC_ARM] & 4));
    }

    uint8_t docked_or_asleep[] = { 1, 5, 6, 8 };
    for (unsigned i = 0; i < sizeof docked_or_asleep; i++) {
        state[1] = 2;
        CHECK(send_packet(mic_on, 3) == 0 && host_mic_mode == 0);
        state[1] = docked_or_asleep[i];
        cfw_stock_mic_stop();
        CHECK(host_mic_mode == 1);
        mic_main_thread_ends_session();
        host_sem_gives = 0;
        cfw_work_mode_tick();
        CHECK(host_sem_gives == 0 && host_mic_mode == 1);
        state[1] = 2;
        cfw_work_mode_tick();
        CHECK(host_sem_gives == 1 && host_mic_mode == 0);
    }
    CHECK(send_packet(mic_off, 3) == 0);
    mic_main_thread_ends_session();

    host_mic_mode = 0;
    cfw_stock_mic_stop();
    CHECK(host_mic_mode == 1);
    host_mic_mode = 0;
    state[0] = 2;
    cfw_stock_mic_stop();
    CHECK(host_mic_mode == 0);
    host_test_mode = 1;
    cfw_stock_mic_stop();
    CHECK(host_mic_mode == 1);
    host_test_mode = 0;
    state[0] = 1;

    host_sem_gives = 0;
    send_packet(stock_on, sizeof stock_on);
    CHECK(hook_calls == saved_hooks + 1);
    cfw_work_mode_tick();
    CHECK(host_sem_gives == 1 && host_mic_mode == 0);
    cfw_stock_mic_stop();
    CHECK(host_mic_mode == 0);
    send_packet(stock_off, sizeof stock_off);
    CHECK(hook_calls == saved_hooks + 2);
    cfw_stock_mic_stop();
    CHECK(host_mic_mode == 1);
    mic_main_thread_ends_session();
    cfw_work_mode_tick();
    CHECK(host_sem_gives == 1);

    CHECK(send_packet(mic_on, 3) == 0);
    host_ancs_conn = 0;
    mic_main_thread_ends_session();
    host_sem_gives = 0;
    cfw_work_mode_tick();
    CHECK(host_mic_mode == 1 && !cfw_mic_state()->recording && host_sem_gives == 0);

    state[0] = saved_side;
    state[1] = saved_mode;
    host_ancs_conn = saved_link;
}

static void ancs_counts_what_the_phone_sent(const uint8_t *query)
{
    uint8_t fresh[8] = { 7, 0, 0, 0, 0, 0x02, 4, 1 }, pre_existing[8] = { 8, 0, 0, 0, 0, 0x06, 4, 1 };
    uint8_t modified_pre_existing[8] = { 8, 0, 0, 0, 1, 0x06, 4, 1 }, removed[8] = { 8, 0, 0, 0, 2, 0x06, 4, 1 };
    cfw_ancs_state()->source.seen = 254;
    host_uids_queued = 0;

    CHECK(cfw_ancs_source() == ctx && cfw_ancs_queue(fresh) == 0);
    CHECK(host_uids_queued == 1 && memcmp(host_uid_queued, fresh, sizeof fresh) == 0);
    CHECK(cfw_ancs_source() == ctx && cfw_ancs_queue(pre_existing) != 0 && host_uids_queued == 1);
    CHECK(cfw_ancs_source() == ctx && cfw_ancs_queue(modified_pre_existing) != 0 && host_uids_queued == 1);
    CHECK(cfw_ancs_source() == ctx && cfw_ancs_queue(removed) == 0 && host_uids_queued == 2);
    CHECK(cfw_ancs_source() == ctx);

    CHECK(send_packet(query, 3) == 0 && last_reply[22] == 3 && last_reply[23] == 1);
    CHECK(last_reply[24] == 2 && last_reply[25] == 0);
}

static void ancs_subscribes_again(void)
{
    void *saved_link = host_ancs_conn; int saved_security = host_ancs_security; uint8_t saved_side = state[0];
    uint8_t resubscribe[] = { 0xF0, 0x35, 0x07 }, check[] = { 0xF0, 0x35, 0x06 }, zero[] = { 0xF0, 0x35, 0x00 }, past[] = { 0xF0, 0x35, 0x08 };
    host_ancs_conn = &host_ancs_conn_object;
    host_ancs_security = 2;
    host_ancs_security_fails = 0;
    state[0] = 2;

    host_subscribe_result = 0;
    CHECK(cfw_gatt_subscribe(host_ancs_conn, &host_source_subscription) == 0 && host_subscribes == 1 && host_ccc_writes == 0);
    host_subscribe_result = -12;
    CHECK(cfw_gatt_subscribe(host_ancs_conn, &host_source_subscription) == -12 && host_ccc_writes == 0);
    host_subscribe_result = -120;
    CHECK(cfw_gatt_subscribe(host_ancs_conn, &host_source_subscription) == 0 && host_ccc_writes == 1 && host_ccc_values[0] == 1);

    host_ccc_writes = 0;
    host_discoveries = 0;
    host_ancs_discovery_flags = 2;
    CHECK(send_packet(resubscribe, sizeof resubscribe) == 0 && last_reply[2] == CFW_OK);
    CHECK(host_ccc_writes == 1 && host_ccc_values[0] == 0 && host_source_subscription.value == 1);
    CHECK(host_discoveries == 1 && host_ancs_discovery_flags == 0);

    host_ancs_discovery_flags = 1;
    CHECK(send_packet(resubscribe, sizeof resubscribe) == 0 && host_ccc_writes == 1 && host_discoveries == 1 && host_ancs_discovery_flags == 1);
    host_ancs_discovery_flags = 3;
    CHECK(send_packet(resubscribe, sizeof resubscribe) == 0 && host_ccc_writes == 1 && host_discoveries == 1 && host_ancs_discovery_flags == 3);
    host_ancs_discovery_flags = 0;
    CHECK(send_packet(resubscribe, sizeof resubscribe) == 0 && host_ccc_writes == 1 && host_discoveries == 2);

    host_ancs_conn = 0;
    host_ancs_discovery_flags = 2;
    CHECK(send_packet(resubscribe, sizeof resubscribe) == 0 && last_reply[18] == 0 && host_ccc_writes == 1 && host_discoveries == 2);

    CHECK(send_packet(check, sizeof check) == 0 && last_reply[2] == CFW_BAD_RECORD);
    CHECK(send_packet(zero, sizeof zero) == 0 && last_reply[2] == CFW_BAD_RECORD);
    CHECK(send_packet(past, sizeof past) == 0 && last_reply[2] == CFW_BAD_RECORD);

    host_ancs_discovery_flags = 0;
    host_ancs_conn = saved_link;
    host_ancs_security = saved_security;
    state[0] = saved_side;
}

int main(int argc, char **argv)
{
    host_frame = frame = frame_store + GUARD + 5;
    memset(frame_store, 0xA5, sizeof frame_store);
    memset(frame, 0, 200 * 320);
    uint8_t *panel = state + FW_PANEL_OFFSET;
    *(uint32_t *)(panel + FW_PANEL_FRAME) = 0x20012340u;
    *(int *)(panel + FW_PANEL_COL_OFFSET) = 7;
    *(int *)(panel + FW_PANEL_ROW_OFFSET) = 35;
    *(int *)(panel + FW_PANEL_POWERED) = 1;
    host_ancs_conn = &host_ancs_conn_object;
    if (argc >= 3 && strcmp(argv[1], "--replay") == 0) {
        return replay(argv[2], argc > 3 ? argv[3] : NULL);
    }

    memset(panel_cache, 0xff, sizeof panel_cache);
    memset(panel_latch, 0xff, sizeof panel_latch);
    memset(frame, 0x3c, 200 * 320);
    *(int *)(panel + FW_PANEL_POWERED) = 0;
    CHECK(cfw_panel_init_clear() == 0);
    CHECK(panel_dark && !panel_sync_busy && panel_raw_writes == 60 && margin_rows == 480);
    CHECK(!panel_order_errors && !margin_dirty && margin_max_row == 479);
    for (unsigned i = 0; i < sizeof panel_cache; i++) CHECK(panel_cache[i] == 0 && panel_latch[i] == 0);
    for (unsigned i = 0; i < 200 * 320; i++) CHECK(frame[i] == 0x3c);
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 0 && host_lcd_depth == 0);
    FW_LCD_LOCK(-1); host_panel_command(0xa3); FW_LCD_UNLOCK();
    CHECK(!panel_dark && !panel_order_errors);
    *(int *)(panel + FW_PANEL_POWERED) = 1;
    memset(frame, 0, 200 * 320);
    margin_rows = margin_dirty = margin_max_row = panel_raw_writes = 0;

    const uint8_t stock[] = { 0x25, 0x06, 0x00 };
    CHECK(send_packet(stock, sizeof stock) == 1 && hook_calls == 1 && last_reply_len == 0);
    const uint8_t text[] = { '#', 't' };
    CHECK(send_packet(text, sizeof text) == 1 && hook_calls == 2);
    CHECK(send_packet(stock, 0) == 1 && hook_calls == 3);

    const uint8_t ping[] = { 0xF0, 0x00 };
    CHECK(send_packet(ping, sizeof ping) == 0 && hook_calls == 3);
    CHECK(last_reply_len == 15 && last_reply[0] == 0xF0 && last_reply[1] == 0 && last_reply[2] == 0);
    CHECK(memcmp(last_reply + 3, "G1CFW/63", 9) == 0 && last_reply[12] == 1 && last_reply[13] == 6 && last_reply[14] == 3);

    const uint8_t only_sid[] = { 0xF0 };
    CHECK(send_packet(only_sid, 1) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    const uint8_t unknown[] = { 0xF0, 0x7F };
    CHECK(send_packet(unknown, 2) == 0 && last_reply[1] == 0x7F && last_reply[2] == CFW_BAD_COMMAND);

    const uint8_t info[] = { 0xF0, 0x04 };
    CHECK(send_packet(info, 2) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 1);
    CHECK(last_reply[5] == 7 && last_reply[7] == 35 && last_reply[13] == 160 && last_reply[14] == 200);
    CHECK(last_reply_len == 17 && (last_reply[15] | last_reply[16] << 8) == 380);

    uint8_t fill[12] = { 0xF0, 0x02, 0x02, 10, 0, 20, 0, 8, 0, 3, 0, 0x0C };
    CHECK(send_packet(fill, sizeof fill) == 0 && last_reply[2] == CFW_OK);
    CHECK(frame[20 * 320 + 5] == 0xCC && frame[20 * 320 + 8] == 0xCC && frame[20 * 320 + 9] == 0);
    CHECK(frame[22 * 320 + 5] == 0xCC && frame[23 * 320 + 5] == 0 && frame[20 * 320 + 4] == 0);
    CHECK(reflash_calls == 1 && last_rect[0] == 7 && last_rect[1] == 35 && last_rect[2] == 10 && last_rect[3] == 20);
    CHECK(last_rect[4] == 18 && last_rect[5] == 22);

    uint8_t bad[12];
    memcpy(bad, fill, sizeof bad); bad[3] = 11;
    CHECK(send_packet(bad, sizeof bad) == 0 && last_reply[2] == CFW_BAD_RECT);
    memcpy(bad, fill, sizeof bad); bad[7] = 7;
    CHECK(send_packet(bad, sizeof bad) == 0 && last_reply[2] == CFW_BAD_RECT);
    memcpy(bad, fill, sizeof bad); bad[9] = 0;
    CHECK(send_packet(bad, sizeof bad) == 0 && last_reply[2] == CFW_BAD_RECT);
    memcpy(bad, fill, sizeof bad); bad[3] = 0x7E; bad[4] = 0x02;
    CHECK(send_packet(bad, sizeof bad) == 0 && last_reply[2] == CFW_BAD_RECT);
    memcpy(bad, fill, sizeof bad); bad[5] = 0xC6;
    CHECK(send_packet(bad, sizeof bad) == 0 && last_reply[2] == CFW_BAD_RECT);
    memcpy(bad, fill, sizeof bad); bad[3] = 0xFE; bad[4] = 0xFF; bad[7] = 0x04; bad[8] = 0;
    CHECK(send_packet(bad, sizeof bad) == 0 && last_reply[2] == CFW_BAD_RECT);
    CHECK(send_packet(fill, 11) == 0 && last_reply[2] == CFW_BAD_LENGTH);

    uint8_t blit[] = { 0xF0, 0x01, 0x01 | 0x90, 4, 0, 100, 0, 16, 0, 2, 0, 0xA5, 0xFF, 0x00, 0x81 };
    CHECK(send_packet(blit, sizeof blit) == 0 && last_reply[2] == CFW_OK && reflash_calls == 1);
    CHECK(frame[100 * 320 + 2] == 0x90 && frame[100 * 320 + 3] == 0x90 && frame[100 * 320 + 4] == 0x09);
    CHECK(frame[100 * 320 + 5] == 0x09 && frame[100 * 320 + 6] == 0x99 && frame[100 * 320 + 9] == 0x99);
    CHECK(frame[100 * 320 + 10] == 0 && frame[100 * 320 + 1] == 0);
    CHECK(frame[101 * 320 + 2] == 0 && frame[101 * 320 + 5] == 0 && frame[101 * 320 + 6] == 0x90 && frame[101 * 320 + 9] == 0x09);
    uint8_t blit_default[] = { 0xF0, 0x01, 0x01, 0, 0, 0, 0, 8, 0, 1, 0, 0x80 };
    CHECK(send_packet(blit_default, sizeof blit_default) == 0 && frame[0] == 0xF0 && frame[1] == 0);
    uint8_t raw[] = { 0xF0, 0x01, 0x02, 0x7C, 0x02, 0xC7, 0, 4, 0, 1, 0, 0x12, 0x34 };
    CHECK(send_packet(raw, sizeof raw) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2);
    CHECK(frame[199 * 320 + 318] == 0x12 && frame[199 * 320 + 319] == 0x34 && last_rect[4] == 640 && last_rect[5] == 199);
    CHECK(send_packet(raw, sizeof raw - 1) == 0 && last_reply[2] == CFW_BAD_LENGTH && reflash_calls == 2);

    uint8_t flush[] = { 0xF0, 0x03, 0, 0, 0, 0, 0x80, 0x02, 0xC8, 0 };
    CHECK(send_packet(flush, sizeof flush) == 0 && last_reply[2] == CFW_OK && reflash_calls == 3);
    *(int *)(panel + FW_PANEL_POWERED) = 0;
    CHECK(send_packet(flush, sizeof flush) == 0 && last_reply[2] == CFW_PANEL_OFF && reflash_calls == 3);
    CHECK(send_packet(fill, sizeof fill) == 0 && last_reply[2] == CFW_PANEL_OFF && frame[20 * 320 + 5] == 0xCC);

    uint8_t panel_off_cmd[] = { 0xF0, 0x05, 0x00 };
    margin_rows = 0;
    CHECK(send_packet(panel_off_cmd, sizeof panel_off_cmd) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 1 && last_reply[4] == 0);
    CHECK(send_packet(flush, sizeof flush) == 0 && last_reply[2] == CFW_PANEL_OFF && margin_rows == 0);
    uint8_t panel_on_cmd[] = { 0xF0, 0x05, 0x01 };
    reflash_calls = 0;
    CHECK(send_packet(panel_on_cmd, sizeof panel_on_cmd) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0 && last_reply[4] == 1);
    CHECK(margin_rows == 480 && reflash_calls == 2 && last_rect[1] == 35 && last_rect[4] == 640 && last_rect[5] == 199);
    CHECK(send_packet(flush, sizeof flush) == 0 && last_reply[2] == CFW_OK);
    uint8_t panel_force_off[] = { 0xF0, 0x05, 0x03 };
    CHECK(send_packet(panel_force_off, sizeof panel_force_off) == 0 && last_reply[2] == CFW_OK && last_reply[4] == 0 && panel_cb_calls == 1);
    CHECK(send_packet(flush, sizeof flush) == 0 && last_reply[2] == CFW_PANEL_OFF);
    CHECK(margin_rows == 480);
    uint8_t panel_force_on[] = { 0xF0, 0x05, 0x02 };
    CHECK(send_packet(panel_force_on, sizeof panel_force_on) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0 && last_reply[4] == 1 && panel_cb_calls == 2);
    CHECK(margin_rows == 960);
    CHECK(send_packet(flush, sizeof flush) == 0 && last_reply[2] == CFW_OK);
    uint8_t panel_bad[] = { 0xF0, 0x05, 0x0A };
    CHECK(send_packet(panel_bad, sizeof panel_bad) == 0 && last_reply[2] == CFW_BAD_COMMAND);
    CHECK(send_packet(panel_bad, 2) == 0 && last_reply[2] == CFW_BAD_LENGTH);

    *(int *)(panel + FW_PANEL_POWERED) = 1;
    hook_calls = 0;
    const uint8_t bmp[] = { 0x15, 0x01, 0xAA };
    CHECK(send_packet(bmp, sizeof bmp) == 0 && hook_calls == 0 && last_reply_len == 0);
    const uint8_t bmp_end[] = { 0x20, 0x0D, 0x0E };
    CHECK(send_packet(bmp_end, sizeof bmp_end) == 0 && hook_calls == 0);
    const uint8_t nav[] = { 0x0A, 0x01, 0x00, 0x00, 0x01 };
    const uint8_t prompter[] = { 0x09, 0x05, 0x00 };
    const uint8_t dash7[] = { 0x06, 0x10, 0x00, 0x00, 0x07, 0x01 };
    const uint8_t dash3[] = { 0x06, 0x10, 0x00, 0x00, 0x03, 0x01 };
    const uint8_t note8[] = { 0x1E, 0x10, 0x00, 0x00, 0x08 };
    CHECK(send_packet(nav, sizeof nav) == 0 && send_packet(prompter, sizeof prompter) == 0 && hook_calls == 0);
    CHECK(send_packet(dash7, sizeof dash7) == 0 && send_packet(dash3, sizeof dash3) == 0 && send_packet(note8, sizeof note8) == 0);
    CHECK(hook_calls == 0 && last_reply_len == 0);
    const uint8_t weather[] = { 0x06, 0x15, 0x00, 0x00, 0x01, 0x00 };
    const uint8_t layout[] = { 0x26, 0x08, 0x00, 0x01, 0x02, 0x01 };
    const uint8_t note1[] = { 0x1E, 0x10, 0x00, 0x00, 0x01 };
    const uint8_t dash_short[] = { 0x06, 0x04 };
    CHECK(send_packet(weather, sizeof weather) == 1 && send_packet(layout, sizeof layout) == 1);
    CHECK(send_packet(note1, sizeof note1) == 1 && send_packet(dash_short, sizeof dash_short) == 1 && hook_calls == 4);
    hook_calls = 0;
    CHECK(memcmp(host_ram + 32, "CFW1", 4) == 0);
    CHECK(host_ram[0] == 0 && host_ram[sizeof host_ram - 1] == 0);

    CHECK(cfw_crc16((const uint8_t *)"123456789", 9) == 0x29B1);

    memset(frame, 0, 200 * 320);
    reflash_calls = 0;
    uint8_t msg[] = { 0x02, 10, 0, 0x00, 4, 0, 6, 0, 8, 0, 2, 0, 0x07,
                      0x03, 8, 0, 4, 0, 6, 0, 8, 0, 2, 0 };
    uint16_t crc = cfw_crc16(msg, sizeof msg);
    uint8_t s1[] = { 0xF0, 0x10, 7, 0x01, (uint8_t)sizeof msg, 0, (uint8_t)crc, (uint8_t)(crc >> 8), msg[0], msg[1], msg[2], msg[3], msg[4], msg[5], msg[6], msg[7] };
    CHECK(send_packet(s1, sizeof s1) == 0 && last_reply_len == 0);
    uint8_t s2[2 + 2 + 8];
    s2[0] = 0xF0; s2[1] = 0x10; s2[2] = 8; s2[3] = 0x00; memcpy(s2 + 4, msg + 8, 8);
    CHECK(send_packet(s2, sizeof s2) == 0 && last_reply_len == 0);
    uint8_t s3[2 + 2 + 8];
    s3[0] = 0xF0; s3[1] = 0x10; s3[2] = 9; s3[3] = 0x02; memcpy(s3 + 4, msg + 16, 8);
    CHECK(send_packet(s3, sizeof s3) == 0 && last_reply_len == 5 && last_reply[2] == CFW_OK && last_reply[3] == 9 && last_reply[4] == 2);
    CHECK(frame[6 * 320 + 2] == 0x77 && frame[6 * 320 + 5] == 0x77 && frame[6 * 320 + 6] == 0 && frame[7 * 320 + 2] == 0x77 && frame[8 * 320 + 2] == 0);
    CHECK(reflash_calls == 1 && last_rect[2] == 4 && last_rect[4] == 12 && last_rect[5] == 7);
    *(int *)(panel + FW_PANEL_POWERED) = 0;
    memset(frame, 0, 200 * 320);
    CHECK(send_packet(s1, sizeof s1) == 0 && send_packet(s2, sizeof s2) == 0 && send_packet(s3, sizeof s3) == 0);
    CHECK(last_reply[2] == CFW_PANEL_OFF && last_reply[4] == 2 && frame[6 * 320 + 2] == 0x77 && reflash_calls == 1);
    *(int *)(panel + FW_PANEL_POWERED) = 1;
    CHECK(send_packet(s1, sizeof s1) == 0 && last_reply_len == 0);
    uint8_t bad_seq[sizeof s2]; memcpy(bad_seq, s2, sizeof s2); bad_seq[2] = 9;
    CHECK(send_packet(bad_seq, sizeof bad_seq) == 0 && last_reply[2] == CFW_BAD_SEQ && last_reply[3] == 9);
    CHECK(send_packet(s3, sizeof s3) == 0 && last_reply[2] == CFW_BAD_SEQ);
    uint8_t s1_bad[sizeof s1]; memcpy(s1_bad, s1, sizeof s1); s1_bad[6] ^= 0xFF;
    CHECK(send_packet(s1_bad, sizeof s1_bad) == 0 && last_reply_len == 0);
    CHECK(send_packet(s2, sizeof s2) == 0 && send_packet(s3, sizeof s3) == 0 && last_reply[2] == CFW_BAD_CRC);
    memset(frame, 0, 200 * 320);
    reflash_calls = 0;
    CHECK(send_packet(s1, sizeof s1) == 0 && send_packet(s2, sizeof s2) == 0 && send_packet(s3, sizeof s3) == 0 && last_reply[2] == CFW_OK && reflash_calls == 1);
    uint8_t s3_once[sizeof s3]; memcpy(s3_once, s3, sizeof s3); s3_once[3] = 0x02 | 0x04;
    uint8_t s1_next[sizeof s1]; memcpy(s1_next, s1, sizeof s1); s1_next[2] = 10;
    uint8_t s2_next[sizeof s2]; memcpy(s2_next, s2, sizeof s2); s2_next[2] = 11;
    s3_once[2] = 12;
    CHECK(send_packet(s1_next, sizeof s1_next) == 0 && send_packet(s2_next, sizeof s2_next) == 0 && send_packet(s3_once, sizeof s3_once) == 0);
    CHECK(last_reply[2] == CFW_OK && last_reply[3] == 12 && last_reply[4] == 2 && reflash_calls == 1);
    s1_next[2] = 13; s2_next[2] = 14; s3_once[2] = 15; s3_once[3] = 0x02;
    CHECK(send_packet(s1_next, sizeof s1_next) == 0 && send_packet(s2_next, sizeof s2_next) == 0 && send_packet(s3_once, sizeof s3_once) == 0);
    CHECK(last_reply[2] == CFW_OK && reflash_calls == 2);
    {
        const uint8_t block[] = { 0x38, 'a', 'b', 'c', 3, 0, 0x50, 'x', 'y', 'z', '1', '2' };
        uint8_t out[32];
        CHECK(cfw_lz4(block, block + sizeof block, out, sizeof out) == 20 && memcmp(out, "abcabcabcabcabcxyz12", 20) == 0);
        CHECK(cfw_lz4(block, block + sizeof block, out, 19) == -1);
        CHECK(cfw_lz4(block, block + 5, out, sizeof out) == -1);
        const uint8_t far[] = { 0x38, 'a', 'b', 'c', 4, 0, 0x50, 'x', 'y', 'z', '1', '2' };
        CHECK(cfw_lz4(far, far + sizeof far, out, sizeof out) == -1);
        const uint8_t zero[] = { 0x38, 'a', 'b', 'c', 0, 0, 0x50, 'x', 'y', 'z', '1', '2' };
        CHECK(cfw_lz4(zero, zero + sizeof zero, out, sizeof out) == -1);
        const uint8_t phone[] = { 0xff, 0x01, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x00, 0x1d, 0xf0, 0x04, 0x74, 0x61, 0x69, 0x6c, 0x20, 0x6f, 0x66, 0x20, 0x74, 0x68, 0x65, 0x20, 0x6d, 0x65, 0x73, 0x73, 0x61, 0x67, 0x65 };
        uint8_t big[96];
        CHECK(cfw_lz4(phone, phone + sizeof phone, big, sizeof big) == 83 && memcmp(big + 64, "tail of the message", 19) == 0);
        for (int i = 0; i < 64; i++) CHECK(big[i] == i % 16);
    }
    {
        memset(frame, 0, 200 * 320);
        reflash_calls = 0;
        uint8_t z[2 + 2 + 24];
        z[0] = sizeof msg; z[1] = 0;
        z[2] = 0xF0; z[3] = sizeof msg - 15;
        memcpy(z + 4, msg, sizeof msg);
        uint16_t zcrc = cfw_crc16(z, sizeof z);
        uint8_t zp[8 + sizeof z] = { 0xF0, 0x10, 50, 0x01 | 0x02 | 0x08, (uint8_t)sizeof z, 0, (uint8_t)zcrc, (uint8_t)(zcrc >> 8) };
        memcpy(zp + 8, z, sizeof z);
        CHECK(send_packet(zp, sizeof zp) == 0 && last_reply[2] == CFW_OK && last_reply[4] == 2);
        CHECK(frame[6 * 320 + 2] == 0x77 && frame[7 * 320 + 5] == 0x77 && reflash_calls == 1);
        zp[2] = 51; zp[3] |= 0x04;
        CHECK(send_packet(zp, sizeof zp) == 0 && last_reply[2] == CFW_OK && last_reply[4] == 2 && reflash_calls == 1);
        uint8_t big[sizeof z];
        memcpy(big, z, sizeof z); big[0] = 0xF0; big[1] = 0x0F;
        uint16_t bcrc = cfw_crc16(big, sizeof big);
        uint8_t bp[8 + sizeof big] = { 0xF0, 0x10, 52, 0x01 | 0x02 | 0x08, (uint8_t)sizeof big, 0, (uint8_t)bcrc, (uint8_t)(bcrc >> 8) };
        memcpy(bp + 8, big, sizeof big);
        CHECK(send_packet(bp, sizeof bp) == 0 && last_reply[2] == CFW_BAD_RLE);
        memcpy(big, z, sizeof z); big[0] = sizeof msg + 1;
        bcrc = cfw_crc16(big, sizeof big);
        bp[2] = 53; bp[6] = (uint8_t)bcrc; bp[7] = (uint8_t)(bcrc >> 8);
        memcpy(bp + 8, big, sizeof big);
        CHECK(send_packet(bp, sizeof bp) == 0 && last_reply[2] == CFW_BAD_RLE && reflash_calls == 1);
        for (int i = 0; i < 32; i++) { CHECK(host_ram[i] == 0); CHECK(host_ram[sizeof host_ram - 1 - i] == 0); }
    }
    uint8_t big[] = { 0xF0, 0x10, 1, 0x01, 0x01, 0x20, 0, 0 };
    CHECK(send_packet(big, sizeof big) == 0 && last_reply[2] == CFW_TOO_BIG);
    uint8_t msg2[] = { 0x03, 8, 0, 0, 0, 0, 0, 2, 0, 1, 0,
                       0x03, 8, 0, 1, 0, 0, 0, 2, 0, 1, 0 };
    crc = cfw_crc16(msg2, sizeof msg2);
    uint8_t one[2 + 2 + 4 + sizeof msg2];
    one[0] = 0xF0; one[1] = 0x10; one[2] = 20; one[3] = 0x03; one[4] = sizeof msg2; one[5] = 0; one[6] = (uint8_t)crc; one[7] = (uint8_t)(crc >> 8);
    memcpy(one + 8, msg2, sizeof msg2);
    CHECK(send_packet(one, sizeof one) == 0 && last_reply[2] == CFW_BAD_RECT && last_reply[4] == 1);

    memset(frame, 0, 200 * 320);
    uint8_t rle1[] = { 0xF0, 0x01, 0x01 | 0x04, 0, 0, 0, 0, 16, 0, 2, 0, 0x03, 0xFF, 0x00, 0x00, 0xFF };
    CHECK(send_packet(rle1, sizeof rle1) == 0 && last_reply[2] == CFW_OK);
    CHECK(frame[0] == 0xFF && frame[3] == 0xFF && frame[4] == 0 && frame[7] == 0 && frame[320 + 0] == 0 && frame[320 + 4] == 0xFF && frame[320 + 7] == 0xFF);
    uint8_t rle2[] = { 0xF0, 0x01, 0x01 | 0x04, 0, 0, 0, 0, 16, 0, 6, 0, 0xF5, 0x00 };
    CHECK(send_packet(rle2, sizeof rle2) == 0 && last_reply[2] == CFW_OK && frame[0] == 0 && frame[320 + 4] == 0);
    uint8_t rle_short[] = { 0xF0, 0x01, 0x01 | 0x04, 0, 0, 0, 0, 16, 0, 6, 0, 0xF6, 0x00 };
    CHECK(send_packet(rle_short, sizeof rle_short) == 0 && last_reply[2] == CFW_BAD_RLE);
    uint8_t rle3[] = { 0xF0, 0x01, 0x04, 2, 0, 0, 0, 8, 0, 1, 0, 0xFD, 0x5A };
    CHECK(send_packet(rle3, sizeof rle3) == 0 && last_reply[2] == CFW_OK && frame[1] == 0x5A && frame[4] == 0x5A && frame[5] == 0);

    const uint8_t stats[] = { 0xF0, 0x11 };
    CHECK(send_packet(stats, sizeof stats) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 8 && last_reply[5] == 7 && last_reply[7] == 7);

    memset(frame, 0xAA, 200 * 320);
    reflash_calls = 0;
    uint8_t textpk[] = { 0xF0, 0x06, 0, 0x03, 32, 0, 32, 0, 0x60, 0x02, 59, 0, 1, 'H', 'i' };
    CHECK(send_packet(textpk, sizeof textpk) == 0 && last_reply[2] == CFW_OK && utf_calls == 1);
    CHECK(strcmp(utf_text, "Hi") == 0 && utf_font == 0 && utf_lines == 1 && utf_box[0] == 32 && utf_box[1] == 0 && utf_box[2] == 608 && utf_box[3] == 27);
    CHECK(utf_row_first == frame + 32 * 320 && utf_row_last == frame + 59 * 320);
    CHECK(rows_set == 2 && rows_arg == panel + FW_PANEL_ROWS && manual_flush_calls == 1);
    CHECK(frame[32 * 320 + 16] == 0 && frame[59 * 320 + 303] == 0 && frame[32 * 320 + 15] == 0xAA && frame[60 * 320 + 16] == 0xAA);
    CHECK(reflash_calls == 1 && last_rect[2] == 32 && last_rect[3] == 32 && last_rect[4] == 608 && last_rect[5] == 59);
    uint8_t text_bad[sizeof textpk]; memcpy(text_bad, textpk, sizeof textpk); text_bad[2] = 3;
    CHECK(send_packet(text_bad, sizeof text_bad) == 0 && last_reply[2] == CFW_BAD_FONT);
    memcpy(text_bad, textpk, sizeof textpk); text_bad[4] = 33;
    CHECK(send_packet(text_bad, sizeof text_bad) == 0 && last_reply[2] == CFW_BAD_RECT);
    memcpy(text_bad, textpk, sizeof textpk); text_bad[10] = 174;
    CHECK(send_packet(text_bad, sizeof text_bad) == 0 && last_reply[2] == CFW_BAD_RECT);
    memcpy(text_bad, textpk, sizeof textpk); text_bad[10] = 173;
    CHECK(send_packet(text_bad, sizeof text_bad) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(textpk, 13) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    uint8_t text_long[13 + 241]; memcpy(text_long, textpk, 13); memset(text_long + 13, 'x', 241);
    CHECK(send_packet(text_long, sizeof text_long) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    CHECK(utf_calls == 2);
    uint8_t tmsg[3 + 13];
    tmsg[0] = 0x06; tmsg[1] = 13; tmsg[2] = 0; memcpy(tmsg + 3, textpk + 2, 13);
    crc = cfw_crc16(tmsg, sizeof tmsg);
    uint8_t tpk[8 + sizeof tmsg];
    tpk[0] = 0xF0; tpk[1] = 0x10; tpk[2] = 40; tpk[3] = 0x03; tpk[4] = sizeof tmsg; tpk[5] = 0; tpk[6] = (uint8_t)crc; tpk[7] = (uint8_t)(crc >> 8);
    memcpy(tpk + 8, tmsg, sizeof tmsg);
    CHECK(send_packet(tpk, sizeof tpk) == 0 && last_reply[2] == CFW_OK && last_reply[4] == 1 && utf_calls == 3);

    uint8_t copy_gone[] = { 0xF0, 0x07, 0x00, 10, 0, 10, 0, 4, 0, 3, 0, 10, 0, 9, 0 };
    CHECK(send_packet(copy_gone, sizeof copy_gone) == 0 && last_reply[2] == CFW_BAD_COMMAND);

    memset(frame, 0, 200 * 320);
    const uint8_t no_asset[] = { 0xF0, 0x09, 5, 0, 0x00, 0, 0, 0, 0 };
    CHECK(send_packet(no_asset, sizeof no_asset) == 0 && last_reply[2] == CFW_NO_ASSET && malloc_calls == 0);
    uint8_t put1[] = { 0xF0, 0x08, 5, 0, 0x00, 0x00, 16, 0, 2, 0, 0xFF, 0x00 };
    CHECK(send_packet(put1, sizeof put1) == 0 && last_reply[2] == CFW_OK && malloc_calls == 3 && malloc_size == 32 * 1024);
    CHECK(send_packet(no_asset, sizeof no_asset) == 0 && last_reply[2] == CFW_BAD_ASSET);
    uint8_t put2[] = { 0xF0, 0x08, 5, 0, 0x00, 0x01, 16, 0, 2, 0, 0x00, 0xFF };
    CHECK(send_packet(put2, sizeof put2) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(put2, sizeof put2) == 0 && last_reply[2] == CFW_BAD_ASSET);
    uint8_t drawa[] = { 0xF0, 0x09, 5, 0, 0x92, 4, 0, 100, 0 };
    reflash_calls = 0;
    CHECK(send_packet(drawa, sizeof drawa) == 0 && last_reply[2] == CFW_OK && reflash_calls == 1);
    CHECK(frame[100 * 320 + 2] == 0x99 && frame[100 * 320 + 5] == 0x99 && frame[100 * 320 + 6] == 0 && frame[101 * 320 + 2] == 0 && frame[101 * 320 + 6] == 0x99);
    CHECK(last_rect[2] == 4 && last_rect[3] == 100 && last_rect[4] == 20 && last_rect[5] == 101);
    uint8_t puts[] = { 0xF0, 0x08, 9, 0, 0x02, 0x00, 0, 0, 0, 0, 'H', 'e', 'y' };
    CHECK(send_packet(puts, sizeof puts) == 0 && last_reply[2] == CFW_OK);
    uint8_t atext[] = { 0xF0, 0x0A, 9, 0, 0, 0x02, 32, 0, 32, 0, 0x60, 0x02, 59, 0, 1 };
    utf_calls = 0;
    CHECK(send_packet(atext, sizeof atext) == 0 && last_reply[2] == CFW_OK && utf_calls == 1 && strcmp(utf_text, "Hey") == 0 && utf_box[3] == 27);
    CHECK(send_packet(drawa, 8) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    uint8_t text_as_img[] = { 0xF0, 0x09, 9, 0, 0x00, 0, 0, 0, 0 };
    CHECK(send_packet(text_as_img, sizeof text_as_img) == 0 && last_reply[2] == CFW_BAD_ASSET);
    const uint8_t ainfo[] = { 0xF0, 0x0C };
    CHECK(send_packet(ainfo, sizeof ainfo) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 2 && last_reply[5] == 7 && last_reply[8] == 32 && last_reply[9] == 1);
    uint8_t puts2[] = { 0xF0, 0x08, 9, 0, 0x02, 0x00, 0, 0, 0, 0, 'Y', 'o' };
    CHECK(send_packet(puts2, sizeof puts2) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(ainfo, sizeof ainfo) == 0 && last_reply[3] == 2 && last_reply[5] == 6);
    const uint8_t aclear[] = { 0xF0, 0x0B };
    CHECK(send_packet(aclear, sizeof aclear) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(ainfo, sizeof ainfo) == 0 && last_reply[3] == 0 && last_reply[5] == 0);
    CHECK(send_packet(drawa, sizeof drawa) == 0 && last_reply[2] == CFW_NO_ASSET);
    CHECK(host_arena[0] == 0 && host_arena[sizeof host_arena - 1] == 0);
    uint8_t bad_kind[] = { 0xF0, 0x08, 1, 0, 0x07, 0x00, 2, 0, 1, 0, 0 };
    CHECK(send_packet(bad_kind, sizeof bad_kind) == 0 && last_reply[2] == CFW_BAD_ASSET);

    memset(frame, 0, 200 * 320);
    *(int *)(panel + FW_PANEL_POWERED) = 1;
    static const int16_t shape_recs[][12] = {
        { 1, 0, 15, 1, -50, 199, 700, 170 },
        { 3, 0, 10, 0, 320, 10, 100, 60, 0 },
        { 3, 0, 15, 0, 430, 10, 100, 60, 16 },
        { 2, 0, 15, 4, 540, 10, 90, 60, 20 },
        { 5, 0, 15, 0, 100, 100, 60 },
        { 4, 0, 12, 8, 240, 100, 60 },
        { 5, 0, 8, 0, 480, 130, 1 },
        { 1, 0, 15, 1, 20, 190, 200, 190 },
        { 1, 0, 9, 6, 20, 175, 200, 175 },
        { 7, 0, 15, 0, 320, 190, 400, 190, 360, 150 },
        { 9, 0, 11, 0, 410, 150, 490, 160, 480, 195, 420, 185 },
        { 8, 0, 15, 1, 500, 150, 550, 158, 545, 195, 505, 188 },
        { 10, 0, 15, 1, 20, 60, 140, -40, 220, 60 },
        { 11, 0, 15, 4, 320, 100, 380, 75, 440, 125, 500, 100 },
        { 12, 0, 15, 3, 560, 120, 40, 180, 360 },
        { 13, 0, 6, 0, 600, 160, 30, 0, 360 },
        { 13, 0, 15, 0, 300, 20, 15, -90, 135 },
    };
    enum { SHAPE_N = sizeof shape_recs / sizeof shape_recs[0] };
    uint8_t shapes[4 + 20 * SHAPE_N];
    shapes[0] = 0xF0; shapes[1] = 0x0D; shapes[2] = 0x02; shapes[3] = SHAPE_N;
    for (int i = 0; i < SHAPE_N; i++) {
        uint8_t *rec = shapes + 4 + 20 * i;
        rec[0] = (uint8_t)shape_recs[i][0]; rec[1] = (uint8_t)shape_recs[i][1]; rec[2] = (uint8_t)shape_recs[i][2]; rec[3] = (uint8_t)shape_recs[i][3];
        for (int k = 0; k < 8; k++) { rec[4 + 2 * k] = (uint8_t)shape_recs[i][4 + k]; rec[5 + 2 * k] = (uint8_t)(shape_recs[i][4 + k] >> 8); }
    }
    reflash_calls = 0;
    CHECK(send_packet(shapes, sizeof shapes) == 0 && last_reply[2] == CFW_OK && reflash_calls == 1 && last_rect[4] == 640 && last_rect[5] == 199);
    int disc = count_level(40, 40, 161, 161, 15);
    CHECK(disc > 11000 && disc < 11700);
    CHECK(px(100, 100) == 15 && px(100, 39) == 0 && px(100, 40) == 15 && px(100, 160) == 15 && px(100, 161) == 0);
    CHECK(px(39, 100) == 0 && px(40, 100) == 15 && px(160, 100) == 15 && px(161, 100) == 0);
    CHECK(px(240, 100) == 0 && px(240, 40) == 12 && px(240, 47) == 12 && px(240, 48) == 0 && px(180, 100) == 12 && px(188, 100) == 0);
    CHECK(px(320, 10) == 10 && px(419, 69) == 10 && px(420, 10) == 0 && px(320, 70) == 0);
    CHECK(px(430, 10) == 0 && px(432, 12) == 0 && px(440, 12) == 15 && px(480, 10) == 15 && px(430, 40) == 15);
    CHECK(px(540, 10) == 0 && px(585, 10) == 15 && px(585, 13) == 15 && px(585, 14) == 0 && px(585, 40) == 0 && px(540, 40) == 15 && px(543, 40) == 15 && px(544, 40) == 0);
    CHECK(px(479, 129) == 8 && px(481, 131) == 8 && px(478, 130) == 0 && px(482, 130) == 0 && px(480, 128) == 0);
    CHECK(px(20, 190) == 15 && px(200, 190) == 15 && px(19, 190) == 0 && px(100, 189) == 0 && px(100, 191) == 0);
    CHECK(px(100, 175) == 9 && px(100, 172) == 9 && px(100, 177) == 9 && px(100, 171) == 0 && px(100, 178) == 0);
    CHECK(px(360, 185) == 15 && px(330, 185) == 15 && px(300, 160) == 0 && px(405, 150) == 0 && px(450, 172) == 11 && px(500, 150) == 15 && px(525, 172) == 0);
    CHECK(px(560, 80) == 15 && px(520, 120) == 15 && px(600, 120) == 15 && px(560, 120) == 0 && px(560, 160) == 0);
    int pie = count_level(569, 129, 632, 192, 6);
    CHECK(pie > 2750 && pie < 3100);
    CHECK(px(300, 20) == 15 && px(305, 10) == 15 && px(310, 25) == 15 && px(295, 30) == 15 && px(290, 25) == 0 && px(290, 15) == 0);
    CHECK(count_level(20, 0, 221, 61, 15) > 150 && count_level(318, 70, 503, 130, 15) > 400);
    CHECK(px(0, 197) == 15 && px(639, 172) == 15);
    guards_intact();
    uint8_t shapes_bad[24] = { 0xF0, 0x0D, 0x00, 1, 16, 0, 15, 1 };
    CHECK(send_packet(shapes_bad, sizeof shapes_bad) == 0 && last_reply[2] == CFW_BAD_RECORD);
    shapes_bad[4] = 0;
    CHECK(send_packet(shapes_bad, sizeof shapes_bad) == 0 && last_reply[2] == CFW_BAD_RECORD);
    CHECK(send_packet(shapes, 10) == 0 && last_reply[2] == CFW_BAD_LENGTH);

    for (int i = 0; i < 64; i++) host_peek_mem[i] = (uint8_t)i;
    uint8_t peek[] = { 0xF0, 0x12, 0x08, 0, 0, 0x20, 32 };
    CHECK(send_packet(peek, sizeof peek) == 0 && last_reply[2] == CFW_OK && last_reply_len == 19 && last_reply[3] == 8 && last_reply[18] == 23);
    CHECK(send_packet(peek, 6) == 0 && last_reply[2] == CFW_BAD_LENGTH);

    uint8_t put5[] = { 0xF0, 0x08, 5, 0, 0x00, 0x00, 16, 0, 2, 0, 0xFF, 0x00, 0x00, 0xFF };
    CHECK(send_packet(put5, sizeof put5) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(puts2, sizeof puts2) == 0 && last_reply[2] == CFW_OK);
    uint8_t o1[] = { 0xF0, 0x20, 1, 0, 1, 0, 2, 0x01, 10, 0, 10, 0, 8, 0, 4, 0, 0, 0, 0x0C, 0, 0 };
    uint8_t o2[] = { 0xF0, 0x20, 2, 0, 1, 0, 0, 0x01, 20, 0, 50, 0, 0, 0, 0, 0, 5, 0, 0x0F, 0, 0 };
    uint8_t o3[] = { 0xF0, 0x20, 3, 0, 7, 0, 1, 0x01, 32, 0, 32, 0, 0x40, 0x02, 28, 0, 9, 0, 0, 0, 1 };
    CHECK(send_packet(o1, sizeof o1) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(o2, sizeof o2) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(o3, sizeof o3) == 0 && last_reply[2] == CFW_OK);
    CHECK(memcmp(host_ram2 + 32, "OBJ5", 4) == 0 && host_ram2[0] == 0 && host_ram2[sizeof host_ram2 - 1] == 0);
    memset(frame, 0x33, 200 * 320);
    utf_calls = 0; reflash_calls = 0;
    uint8_t show[] = { 0xF0, 0x21, 0x03, 3, 1, 0, 2, 0, 3, 0 };
    CHECK(send_packet(show, sizeof show) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2 && last_rect[4] == 640);
    CHECK(frame[0] == 0 && frame[10 * 320 + 5] == 0xCC && frame[13 * 320 + 8] == 0xCC && frame[14 * 320 + 5] == 0);
    CHECK(frame[50 * 320 + 10] == 0xFF && frame[50 * 320 + 14] == 0 && frame[51 * 320 + 14] == 0xFF);
    CHECK(utf_calls == 1 && strcmp(utf_text, "Yo") == 0 && utf_box[0] == 32 && utf_box[2] == 608 && utf_box[3] == 27);
    CHECK(utf_row_first == frame + 32 * 320);
    const uint8_t ostate[] = { 0xF0, 0x23 };
    CHECK(send_packet(ostate, sizeof ostate) == 0 && last_reply[2] == CFW_OK && last_reply[5] == 3 && last_reply[6] == 3 && last_reply[7] == 1 && last_reply[9] == 1 && last_reply[11] == 2 && last_reply[15] == 3 && last_reply[17] == 7);
    uint8_t show_bad[] = { 0xF0, 0x21, 0x01, 1, 9, 9 };
    memset(frame, 0x33, 200 * 320);
    CHECK(send_packet(show_bad, sizeof show_bad) == 0 && last_reply[2] == CFW_NO_OBJECT && frame[0] == 0x33);
    const uint8_t hide[] = { 0xF0, 0x22 };
    CHECK(send_packet(hide, sizeof hide) == 0 && last_reply[2] == CFW_OK && frame[0] == 0 && frame[64000 - 1] == 0 && reflash_calls == 4);
    CHECK(((uintptr_t)frame & 3u) == 1u);
    memset(frame, 0x33, 200 * 320);
    FW_LCD_LOCK(-1);
    cfw_compose(0, 3, 7, 0);
    FW_LCD_UNLOCK();
    CHECK(frame[3 * 320 - 1] == 0x33 && frame[3 * 320] == 0 && frame[7 * 320 - 1] == 0 && frame[7 * 320] == 0x33);
    CHECK(count_level(0, 3, 640, 7, 0) == 4 * 640 && count_level(0, 0, 640, 3, 3) == 3 * 640 && count_level(0, 7, 640, 200, 3) == 193 * 640);
    uint8_t drop[] = { 0xF0, 0x24, 1, 2, 0 };
    CHECK(send_packet(drop, sizeof drop) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(ostate, sizeof ostate) == 0 && last_reply[5] == 2 && last_reply[6] == 0);
    uint8_t show2[] = { 0xF0, 0x21, 0x00, 2, 1, 0, 3, 0 };
    CHECK(send_packet(show2, sizeof show2) == 0 && last_reply[2] == CFW_OK && reflash_calls == 4);
    CHECK(send_packet(show, sizeof show) == 0 && last_reply[2] == CFW_NO_OBJECT);
    CHECK(send_packet(o2, sizeof o2) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(show, sizeof show) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(drop, sizeof drop) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(ostate, sizeof ostate) == 0 && last_reply[2] == CFW_OK && last_reply_len == 15);
    CHECK(last_reply[5] == 2 && last_reply[6] == 2 && last_reply[7] == 1 && last_reply[11] == 3);
    CHECK(send_packet(o2, sizeof o2) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(ostate, sizeof ostate) == 0 && last_reply[5] == 3 && last_reply[6] == 2 && last_reply[11] == 3);
    uint8_t clear_all[] = { 0xF0, 0x24, 0 };
    CHECK(send_packet(clear_all, sizeof clear_all) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(ostate, sizeof ostate) == 0 && last_reply[5] == 0);
    CHECK(send_packet(o1, 20) == 0 && last_reply[2] == CFW_BAD_LENGTH);

    CHECK(send_packet(o1, sizeof o1) == 0 && last_reply[2] == CFW_OK);
    uint8_t show1[] = { 0xF0, 0x21, 0x03, 1, 1, 0 };
    CHECK(send_packet(show1, sizeof show1) == 0 && last_reply[2] == CFW_OK);
    post_calls = 0; sleep_calls = 0; reflash_calls = 0;
    uint8_t anim[] = { 0xF0, 0x25, 40, 1, 1, 0, 0x03, 0x00, 4, 0, 110, 0, 50, 0 };
    CHECK(send_packet(anim, sizeof anim) == 0 && last_reply[2] == CFW_OK && post_calls == 1 && last_screen == 0x10);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(reflash_calls == 1 && sleep_calls == 1 && last_sleep == 40 && post_calls == 2);
    CHECK(last_rect[2] == 10 && last_rect[3] == 10 && last_rect[4] == 44 && last_rect[5] == 23);
    CHECK(frame[20 * 320 + 17] == 0x0C && frame[20 * 320 + 18] == 0xCC && frame[20 * 320 + 16] == 0 && frame[23 * 320 + 21] == 0xC0 && frame[24 * 320 + 17] == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    cfw_display_tick(state, 0x10, 0, 2);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(reflash_calls == 4 && sleep_calls == 3 && post_calls == 4);
    CHECK(frame[50 * 320 + 55] == 0xCC && frame[53 * 320 + 58] == 0xCC && frame[10 * 320 + 5] == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(reflash_calls == 4 && post_calls == 4);
    cfw_display_tick(state, 0x06, 0, 2);
    CHECK(reflash_calls == 4);
    uint8_t anim_bad[] = { 0xF0, 0x25, 40, 1, 9, 9, 0x03, 0x00, 4, 0, 0, 0, 0, 0 };
    CHECK(send_packet(anim_bad, sizeof anim_bad) == 0 && last_reply[2] == CFW_NO_OBJECT);
    CHECK(send_packet(anim, 11) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    CHECK(send_packet(anim, 7) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    uint8_t anim_mask[] = { 0xF0, 0x25, 40, 1, 1, 0, 0x00, 0x02, 4, 0, 1, 0 };
    CHECK(send_packet(anim_mask, sizeof anim_mask) == 0 && last_reply[2] == CFW_BAD_RECORD);
    uint8_t anim_none[] = { 0xF0, 0x25, 40, 1, 1, 0, 0x00, 0x00, 4, 0 };
    CHECK(send_packet(anim_none, sizeof anim_none) == 0 && last_reply[2] == CFW_BAD_RECORD);
    uint8_t anim2[] = { 0xF0, 0x25, 0, 1, 1, 0, 0x03, 0x00, 3, 1, 10, 0, 10, 0 };
    CHECK(send_packet(anim2, sizeof anim2) == 0 && last_reply[2] == CFW_OK && last_sleep == 40);
    for (int i = 0; i < 3; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(frame[10 * 320 + 5] == 0xCC && frame[13 * 320 + 8] == 0xCC && frame[14 * 320 + 5] == 0 && frame[50 * 320 + 55] == 0);
    CHECK(host_ram2[0] == 0 && host_ram2[sizeof host_ram2 - 1] == 0);
    const uint8_t astate[] = { 0xF0, 0x26 };
    CHECK(send_packet(astate, sizeof astate) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0 && last_reply[4] == 40 && last_reply[5] == 7 && last_reply[9] == 0);
    uint8_t shp_asset[] = { 0xF0, 0x08, 11, 0, 0x02, 0x00, 0, 0, 0, 0, 1, 1, 0, 15, 1, 0, 0, 0, 0, 5, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(send_packet(shp_asset, sizeof shp_asset) == 0 && last_reply[2] == CFW_OK);
    uint8_t o5[] = { 0xF0, 0x20, 5, 0, 1, 0, 3, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 11, 0, 0x0F, 0, 0 };
    CHECK(send_packet(o5, sizeof o5) == 0 && last_reply[2] == CFW_OK);
    uint8_t show5[] = { 0xF0, 0x21, 0x01, 1, 5, 0 };
    CHECK(send_packet(show5, sizeof show5) == 0 && last_reply[2] == CFW_OK);
    CHECK(px(0, 0) == 15 && px(5, 5) == 15 && px(1, 0) == 0 && px(6, 6) == 0);
    uint8_t anim5[] = { 0xF0, 0x25, 0, 1, 5, 0, 0x03, 0x00, 1, 0, 0, 0, 0, 0 };
    CHECK(send_packet(anim5, sizeof anim5) == 0 && last_reply[2] == CFW_BAD_RECORD);

    CHECK(send_packet(put5, sizeof put5) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(puts2, sizeof puts2) == 0 && last_reply[2] == CFW_OK);
    memset(frame, 0, 200 * 320);
    utf_calls = 0;
    uint8_t shapes_assets[4 + 40] = { 0xF0, 0x0D, 0x00, 2,
        14, 0, 9, 0, 20, 0, 50, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        15, 0, 15, 1, 100, 0, 100, 0, 64, 0, 40, 0, 9, 0, 2, 0, 0, 0, 0, 0 };
    CHECK(send_packet(shapes_assets, sizeof shapes_assets) == 0 && last_reply[2] == CFW_OK);
    CHECK(px(20, 50) == 9 && px(27, 50) == 9 && px(28, 50) == 0 && px(20, 51) == 0 && px(28, 51) == 9);
    CHECK(utf_calls == 1 && utf_font == 1 && utf_lines == 2 && utf_box[0] == 100 && utf_box[2] == 164 && utf_box[3] == 39);
    uint8_t shapes_no_asset[24] = { 0xF0, 0x0D, 0x00, 1, 14, 0, 15, 0, 0, 0, 0, 0, 77, 0 };
    CHECK(send_packet(shapes_no_asset, sizeof shapes_no_asset) == 0 && last_reply[2] == CFW_OK);

    uint16_t img_errors = cfw_animation()->render_errors;
    uint8_t oimg[] = { 0xF0, 0x20, 7, 0, 1, 0, 0, 0x01, 0, 0, 50, 0, 0, 0, 0, 0, 5, 0, 0x09, 0, 0 };
    uint8_t show_img[] = { 0xF0, 0x21, 0x03, 1, 7, 0 };
    const int16_t img_at[][2] = { { -10, 50 }, { -5, 50 }, { 631, 50 }, { 101, -1 } };
    for (int i = 0; i < 4; i++) {
        oimg[8] = (uint8_t)img_at[i][0]; oimg[9] = (uint8_t)(img_at[i][0] >> 8);
        oimg[10] = (uint8_t)img_at[i][1]; oimg[11] = (uint8_t)(img_at[i][1] >> 8);
        CHECK(send_packet(oimg, sizeof oimg) == 0 && last_reply[2] == CFW_OK);
        CHECK(send_packet(show_img, sizeof show_img) == 0 && last_reply[2] == CFW_OK);
        if (i == 0) {
            CHECK(count_level(0, 50, 640, 51, 9) == 0 && count_level(0, 51, 6, 52, 9) == 6 && px(6, 51) == 0);
        } else if (i == 1) {
            CHECK(px(0, 50) == 9 && px(1, 50) == 9 && px(2, 50) == 0 && px(1, 51) == 0 && count_level(2, 51, 10, 52, 9) == 8 && px(10, 51) == 0);
        } else if (i == 2) {
            CHECK(count_level(630, 50, 638, 51, 9) == 8 && px(629, 50) == 0 && px(638, 50) == 0 && px(637, 51) == 0 && px(638, 51) == 9 && px(639, 51) == 9);
        } else {
            CHECK(px(107, 0) == 0 && count_level(108, 0, 116, 1, 9) == 8 && px(116, 0) == 0 && count_level(0, 1, 640, 2, 9) == 0);
        }
    }
    uint8_t put4[] = { 0xF0, 0x08, 13, 0, 0x01, 0x00, 8, 0, 1, 0, 0x12, 0x34, 0x56, 0x78 };
    CHECK(send_packet(put4, sizeof put4) == 0 && last_reply[2] == CFW_OK);
    oimg[16] = 13; oimg[8] = 0xFD; oimg[9] = 0xFF; oimg[10] = 50; oimg[11] = 0;
    CHECK(send_packet(oimg, sizeof oimg) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(show_img, sizeof show_img) == 0 && last_reply[2] == CFW_OK);
    CHECK(px(0, 50) == 5 && px(1, 50) == 6 && px(3, 50) == 8 && px(4, 50) == 0);
    oimg[8] = 0x7B; oimg[9] = 0x02;
    CHECK(send_packet(oimg, sizeof oimg) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(show_img, sizeof show_img) == 0 && last_reply[2] == CFW_OK);
    CHECK(px(633, 50) == 0 && px(634, 50) == 1 && px(639, 50) == 6);
    oimg[16] = 5; oimg[8] = 20; oimg[9] = 0;
    CHECK(send_packet(oimg, sizeof oimg) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(show_img, sizeof show_img) == 0 && last_reply[2] == CFW_OK);
    uint8_t img_glide[] = { 0xF0, 0x25, 40, 1, 7, 0, 0x01, 0x00, 4, 0, 33, 0 };
    CHECK(send_packet(img_glide, sizeof img_glide) == 0 && last_reply[2] == CFW_OK);
    for (int i = 0; i < 4; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(!cfw_animation()->active && cfw_animation()->render_errors == img_errors);
    CHECK(px(31, 50) == 0 && count_level(32, 50, 40, 51, 9) == 8 && px(40, 50) == 0 && count_level(0, 50, 32, 51, 9) == 0);
    uint8_t drop7[] = { 0xF0, 0x24, 1, 7, 0 };
    CHECK(send_packet(drop7, sizeof drop7) == 0 && last_reply[2] == CFW_OK);

    uint8_t o6[] = { 0xF0, 0x20, 6, 0, 1, 0, 4, 0x01, 5, 1, 15, 0, 100, 0, 100, 0, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(send_packet(o6, sizeof o6) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(o6, sizeof o6 - 1) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    uint8_t o6_bad[sizeof o6];
    memcpy(o6_bad, o6, sizeof o6); o6_bad[8] = 16;
    CHECK(send_packet(o6_bad, sizeof o6_bad) == 0 && last_reply[2] == CFW_BAD_RECORD);
    memcpy(o6_bad, o6, sizeof o6); o6_bad[6] = 6;
    CHECK(send_packet(o6_bad, sizeof o6_bad) == 0 && last_reply[2] == CFW_BAD_RECORD);
    uint8_t show6[] = { 0xF0, 0x21, 0x03, 1, 6, 0 };
    reflash_calls = 0;
    CHECK(send_packet(show6, sizeof show6) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2);
    CHECK(px(100, 100) == 15 && px(100, 80) == 15 && px(100, 79) == 0 && px(120, 100) == 15 && px(121, 100) == 0 && px(0, 0) == 0);
    post_calls = 0; reflash_calls = 0;
    uint8_t tween[] = { 0xF0, 0x25, 40, 1, 6, 0, 0x05, 0x01, 4, 0, 0x2C, 0x01, 40, 0, 8, 0 };
    CHECK(send_packet(tween, sizeof tween) == 0 && last_reply[2] == CFW_OK && post_calls == 1);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(reflash_calls == 1 && last_rect[2] == 78 && last_rect[3] == 73 && last_rect[4] == 178 && last_rect[5] == 127);
    CHECK(px(150, 100) == 14 && px(126, 100) == 14 && px(124, 100) == 0 && px(100, 100) == 0 && px(90, 100) == 0);
    for (int i = 0; i < 3; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(reflash_calls == 4 && post_calls == 4);
    CHECK(px(300, 100) == 8 && px(260, 100) == 8 && px(259, 100) == 0 && px(340, 100) == 8 && px(341, 100) == 0 && px(150, 100) == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(reflash_calls == 4 && post_calls == 4);
    uint8_t o8[] = { 0xF0, 0x20, 8, 0, 1, 0, 4, 0x01, 3, 1, 15, 0, 10, 0, 150, 0, 20, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(send_packet(o8, sizeof o8) == 0 && last_reply[2] == CFW_OK);
    uint8_t show68[] = { 0xF0, 0x21, 0x03, 2, 6, 0, 8, 0 };
    CHECK(send_packet(show68, sizeof show68) == 0 && last_reply[2] == CFW_OK && px(29, 155) == 15 && px(30, 155) == 0);
    uint8_t tween_a[] = { 0xF0, 0x25, 0, 1, 6, 0, 0x01, 0x00, 4, 0, 100, 0 };
    CHECK(send_packet(tween_a, sizeof tween_a) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(250, 100) == 8 && px(300, 100) == 0);
    uint8_t tween_b[] = { 0xF0, 0x25, 0, 1, 8, 0, 0x04, 0x00, 2, 0, 60, 0 };
    CHECK(send_packet(tween_b, sizeof tween_b) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(200, 100) == 8 && px(49, 155) == 15 && px(50, 155) == 0);
    uint8_t tween_c[] = { 0xF0, 0x25, 0, 1, 6, 0, 0x01, 0x00, 2, 0, 0xF4, 0x01 };
    CHECK(send_packet(tween_c, sizeof tween_c) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(350, 100) == 8 && px(200, 100) == 0 && px(69, 155) == 15 && px(70, 155) == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(500, 100) == 8 && px(350, 100) == 0);
    CHECK(send_packet(astate, sizeof astate) == 0 && last_reply[3] == 0);
    post_calls = 0; reflash_calls = 0;
    uint8_t snap[] = { 0xF0, 0x25, 0, 1, 8, 0, 0x00, 0x01, 0, 0, 3, 0 };
    CHECK(send_packet(snap, sizeof snap) == 0 && last_reply[2] == CFW_OK && post_calls == 0 && reflash_calls == 1);
    CHECK(px(20, 155) == 3 && last_rect[3] == 149 && last_rect[5] == 160);
    uint8_t cur_lin[] = { 0xF0, 0x25, 0, 1, 6, 0, 0x01, 0x00, 4, 0x80, 100, 0, 0, 0, 255, 255 };
    CHECK(send_packet(cur_lin, sizeof cur_lin) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(400, 100) == 8 && px(358, 100) == 0 && px(443, 100) == 0);
    for (int i = 0; i < 3; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(100, 100) == 8 && px(400, 100) == 0);
    uint8_t cur_in[] = { 0xF0, 0x25, 0, 1, 6, 0, 0x01, 0x00, 4, 0x80, 0xF4, 0x01, 107, 0, 255, 255 };
    CHECK(send_packet(cur_in, sizeof cur_in) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(130, 100) == 8 && px(200, 100) == 0);
    for (int i = 0; i < 3; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(500, 100) == 8 && px(130, 100) == 0);
    CHECK(send_packet(cur_in, sizeof cur_in - 2) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    uint8_t cur_bad[] = { 0xF0, 0x25, 0, 1, 6, 0, 0x01, 0x00, 4, 7, 100, 0 };
    CHECK(send_packet(cur_bad, sizeof cur_bad) == 0 && last_reply[2] == CFW_BAD_RECORD);
    uint8_t jq[] = { 0xF0, 0x23, 0xFF, 0, 0 };
    CHECK(send_packet(jq, sizeof jq) == 0 && last_reply[2] == CFW_OK && last_reply[5] == 0xFF);
    uint16_t jrev = (uint16_t)(last_reply[3] | last_reply[4] << 8);
    jq[3] = (uint8_t)jrev; jq[4] = (uint8_t)(jrev >> 8);
    CHECK(send_packet(jq, sizeof jq) == 0 && last_reply[2] == CFW_OK && last_reply[5] == 0 && last_reply_len == 6);
    uint8_t o30[] = { 0xF0, 0x20, 30, 0, 3, 0, 2, 0x01, 0, 0, 0, 0, 2, 0, 2, 0, 0, 0, 0x0F, 0, 0 };
    CHECK(send_packet(o30, sizeof o30) == 0 && last_reply[2] == CFW_OK);
    uint8_t drop30[] = { 0xF0, 0x24, 1, 30, 0 };
    CHECK(send_packet(drop30, sizeof drop30) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(jq, sizeof jq) == 0 && last_reply[2] == CFW_OK && last_reply[5] == 2 && last_reply_len == 16);
    CHECK(last_reply[6] == 1 && last_reply[7] == 30 && last_reply[9] == 3 && last_reply[11] == 2 && last_reply[12] == 30 && last_reply[14] == 0);
    uint16_t jrev2 = (uint16_t)(last_reply[3] | last_reply[4] << 8);
    CHECK(jrev2 == (uint16_t)(jrev + 2));
    jq[3] = (uint8_t)(jrev + 1); jq[4] = (uint8_t)((jrev + 1) >> 8);
    CHECK(send_packet(jq, sizeof jq) == 0 && last_reply[5] == 1 && last_reply[6] == 2);
    for (int i = 0; i < 12; i++) { o30[2] = (uint8_t)(31 + i); CHECK(send_packet(o30, sizeof o30) == 0 && last_reply[2] == CFW_OK); }
    jq[3] = (uint8_t)jrev; jq[4] = (uint8_t)(jrev >> 8);
    CHECK(send_packet(jq, sizeof jq) == 0 && last_reply[5] == 0xFF);
    for (int i = 0; i < 12; i++) { drop30[3] = (uint8_t)(31 + i); CHECK(send_packet(drop30, sizeof drop30) == 0 && last_reply[2] == CFW_OK); }
    uint8_t ostate_page[] = { 0xF0, 0x23, 0 };
    CHECK(send_packet(ostate_page, sizeof ostate_page) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0 && last_reply_len == 4 + 4 * 4);
    CHECK(last_reply[4] == 1 && last_reply[8] == 5 && last_reply[12] == 6 && last_reply[16] == 8);
    ostate_page[2] = 1;
    CHECK(send_packet(ostate_page, sizeof ostate_page) == 0 && last_reply[2] == CFW_OK && last_reply_len == 4);
    CHECK(send_packet(tween_a, sizeof tween_a) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    uint8_t freeze6[] = { 0xF0, 0x24, 2, 6, 0 };
    CHECK(send_packet(freeze6, sizeof freeze6) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(send_packet(astate, sizeof astate) == 0 && last_reply[3] == 0 && px(400, 100) == 8);
    CHECK(send_packet(tween_a, sizeof tween_a) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    reflash_calls = 0;
    uint8_t finish_all[] = { 0xF0, 0x24, 3 };
    CHECK(send_packet(finish_all, sizeof finish_all) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2 && px(100, 100) == 8 && px(325, 100) == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(send_packet(astate, sizeof astate) == 0 && last_reply[3] == 0);
    CHECK(send_packet(tween_a, sizeof tween_a) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(o6, sizeof o6) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(send_packet(astate, sizeof astate) == 0 && last_reply[3] == 0 && px(100, 100) == 8);
    CHECK(send_packet(show68, sizeof show68) == 0 && last_reply[2] == CFW_OK && px(100, 100) == 15 && px(500, 100) == 0);
    uint8_t many[2 + 2 + 21 * 8];
    many[0] = 0xF0; many[1] = 0x25; many[2] = 0; many[3] = 21;
    for (int i = 0; i < 21; i++) {
        uint8_t dot[sizeof o6];
        memcpy(dot, o6, sizeof o6); dot[2] = (uint8_t)(20 + i); dot[12] = (uint8_t)(10 + i); dot[16] = 2;
        CHECK(send_packet(dot, sizeof dot) == 0 && last_reply[2] == CFW_OK);
        uint8_t *e = many + 4 + 8 * i;
        e[0] = (uint8_t)(20 + i); e[1] = 0; e[2] = 0x01; e[3] = 0; e[4] = 2; e[5] = 0; e[6] = 200; e[7] = 0;
    }
    CHECK(send_packet(many, sizeof many) == 0 && last_reply[2] == CFW_NO_MEMORY);
    many[3] = 20;
    CHECK(send_packet(many, sizeof many - 8) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(astate, sizeof astate) == 0 && last_reply[3] == 1);
    CHECK(host_ram2[0] == 0 && host_ram2[sizeof host_ram2 - 1] == 0);
    const uint8_t hide_all[] = { 0xF0, 0x22, 0x00 };
    CHECK(send_packet(hide_all, sizeof hide_all) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(astate, sizeof astate) == 0 && last_reply[3] == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(send_packet(clear_all, sizeof clear_all) == 0 && last_reply[2] == CFW_OK);
    CHECK(host_ram2[0] == 0 && host_ram2[sizeof host_ram2 - 1] == 0);
    guards_intact();

    CHECK(send_packet(puts2, sizeof puts2) == 0 && last_reply[2] == CFW_OK);
    uint8_t o3dim[] = { 0xF0, 0x20, 3, 0, 8, 0, 1, 0x01, 32, 0, 32, 0, 0x40, 0x02, 28, 0, 9, 0, 0x05, 0, 1 };
    CHECK(send_packet(o3dim, sizeof o3dim) == 0 && last_reply[2] == CFW_OK);
    memset(frame, 0, 200 * 320);
    utf_ink = 0xF9; utf_ink_bytes = 288;
    uint8_t show3[] = { 0xF0, 0x21, 0x02, 1, 3, 0 };
    CHECK(send_packet(show3, sizeof show3) == 0 && last_reply[2] == CFW_OK);
    CHECK(frame[32 * 320 + 16] == 0x53 && frame[59 * 320 + 303] == 0x53 && frame[32 * 320 + 15] == 0 && frame[60 * 320 + 16] == 0 && frame[32 * 320 + 304] == 0);
    uint8_t dim_tween[] = { 0xF0, 0x25, 0, 1, 3, 0, 0x00, 0x01, 1, 0, 15, 0 };
    CHECK(send_packet(dim_tween, sizeof dim_tween) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(send_packet(ostate, sizeof ostate) == 0 && last_reply[2] == CFW_OK);
    CHECK(cfw_animation()->render_errors == 0);
    uint8_t odd_tween[] = { 0xF0, 0x25, 0, 1, 3, 0, 0x01, 0x00, 1, 0, 0x45, 0x00 };
    CHECK(send_packet(odd_tween, sizeof odd_tween) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(cfw_animation()->render_errors == 0);
    uint8_t show3push[] = { 0xF0, 0x21, 0x03, 1, 3, 0 };
    CHECK(send_packet(show3push, sizeof show3push) == 0 && last_reply[2] == CFW_OK);
    uint8_t back_tween[] = { 0xF0, 0x25, 0, 1, 3, 0, 0x01, 0x00, 0, 0, 32, 0 };
    CHECK(send_packet(back_tween, sizeof back_tween) == 0 && last_reply[2] == CFW_OK);
    utf_ink = 0;

    uint8_t path_cmds[2 * (4 * 5 + 1)];
    {
        int n = 0;
        int16_t sq[2][8] = { { 100, 20, 260, 20, 260, 180, 100, 180 }, { 140, 60, 220, 60, 220, 140, 140, 140 } };
        for (int c = 0; c < 2; c++) {
            for (int v = 0; v < 4; v++) {
                path_cmds[n++] = v == 0 ? 0 : 1;
                int16_t x = (int16_t)(sq[c][2 * v] * 16), y = (int16_t)(sq[c][2 * v + 1] * 16);
                path_cmds[n++] = (uint8_t)x; path_cmds[n++] = (uint8_t)(x >> 8);
                path_cmds[n++] = (uint8_t)y; path_cmds[n++] = (uint8_t)(y >> 8);
            }
            path_cmds[n++] = 4;
        }
        CHECK(n == (int)sizeof path_cmds);
    }
    uint8_t path_put[10 + sizeof path_cmds] = { 0xF0, 0x08, 30, 0, 0x03, 0x00, 1, 0, 0, 0 };
    memcpy(path_put + 10, path_cmds, sizeof path_cmds);
    CHECK(send_packet(path_put, sizeof path_put) == 0 && last_reply[2] == CFW_OK);
    path_put[2] = 31; path_put[6] = 0;
    CHECK(send_packet(path_put, sizeof path_put) == 0 && last_reply[2] == CFW_OK);
    path_put[2] = 32; path_put[5] = 1;
    CHECK(send_packet(path_put, sizeof path_put) == 0 && last_reply[2] == CFW_BAD_ASSET);
    path_put[5] = 0;
    CHECK(send_packet(path_put, sizeof path_put - 1) == 0 && last_reply[2] == CFW_BAD_ASSET);
    path_put[10] = 7;
    CHECK(send_packet(path_put, sizeof path_put) == 0 && last_reply[2] == CFW_BAD_ASSET);
    path_put[10] = 0;

    CHECK(send_packet(ainfo, sizeof ainfo) == 0 && last_reply[2] == CFW_OK);
    int assets_before = last_reply[3];
    uint8_t o9[] = { 0xF0, 0x20, 9, 0, 1, 0, 5, 0x01, 0, 0, 0, 0, 0, 1, 0, 0, 30, 0, 0x0F, 0, 0 };
    CHECK(send_packet(o9, sizeof o9) == 0 && last_reply[2] == CFW_OK);
    uint8_t show9[] = { 0xF0, 0x21, 0x03, 1, 9, 0 };
    CHECK(send_packet(show9, sizeof show9) == 0 && last_reply[2] == CFW_OK);
    CHECK(px(120, 40) == 15 && px(180, 100) == 0 && px(90, 40) == 0 && px(100, 20) == 15 && px(259, 179) == 15 && px(260, 180) == 0);
    o9[16] = 31;
    CHECK(send_packet(o9, sizeof o9) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(show9, sizeof show9) == 0 && last_reply[2] == CFW_OK && px(180, 100) == 15);
    o9[16] = 30; o9[8] = 100; o9[12] = 128; o9[13] = 0;
    CHECK(send_packet(o9, sizeof o9) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(show9, sizeof show9) == 0 && last_reply[2] == CFW_OK);
    CHECK(px(160, 20) == 15 && px(190, 50) == 0 && px(229, 89) == 15 && px(230, 90) == 0 && px(120, 40) == 0);
    o9[16] = 9;
    CHECK(send_packet(o9, sizeof o9) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(show9, sizeof show9) == 0 && last_reply[2] == CFW_BAD_ASSET);
    o9[16] = 30;
    CHECK(send_packet(o9, sizeof o9) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(ainfo, sizeof ainfo) == 0 && last_reply[3] == assets_before);

    uint8_t o10[] = { 0xF0, 0x20, 10, 0, 1, 0, 4, 0x01, 3, 1, 15, 0, 0x2C, 0x01, 80, 0, 100, 0, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(send_packet(o10, sizeof o10) == 0 && last_reply[2] == CFW_OK);
    uint8_t show10[] = { 0xF0, 0x21, 0x03, 1, 10, 0 };
    CHECK(send_packet(show10, sizeof show10) == 0 && last_reply[2] == CFW_OK && px(310, 90) == 15 && px(350, 50) == 0);
    uint8_t rot90[] = { 0xF0, 0x25, 0, 1, 10, 0, 0x00, 0x1C, 0, 0, 0xA0, 0x05, 0x5E, 0x01, 90, 0 };
    reflash_calls = 0;
    CHECK(send_packet(rot90, sizeof rot90) == 0 && last_reply[2] == CFW_OK && reflash_calls == 1);
    CHECK(last_rect[2] == 298 && last_rect[3] == 40 && last_rect[4] == 402 && last_rect[5] == 140);
    CHECK(px(350, 50) == 15 && px(350, 130) == 15 && px(350, 30) == 0 && px(310, 90) == 0 && px(380, 90) == 0 && px(345, 90) == 15);
    uint8_t rot_back[] = { 0xF0, 0x25, 0, 1, 10, 0, 0x00, 0x04, 2, 0, 0, 0 };
    CHECK(send_packet(rot_back, sizeof rot_back) == 0 && last_reply[2] == CFW_OK);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(350, 90) == 15 && px(320, 60) == 15 && px(310, 90) == 0 && px(350, 50) == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(px(310, 90) == 15 && px(350, 50) == 0 && px(320, 60) == 0);
    uint8_t o12[] = { 0xF0, 0x20, 12, 0, 1, 0, 4, 0x01, 4, 1, 15, 6, 0x40, 0x01, 100, 0, 40, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(send_packet(o12, sizeof o12) == 0 && last_reply[2] == CFW_OK);
    uint8_t show12[] = { 0xF0, 0x21, 0x03, 1, 12, 0 };
    CHECK(send_packet(show12, sizeof show12) == 0 && last_reply[2] == CFW_OK);
    int ring0 = count_level(270, 50, 371, 151, 15);
    CHECK(ring0 > 1300 && ring0 < 1550);
    for (int deg = 30; deg < 360; deg += 30) {
        uint8_t spin[] = { 0xF0, 0x25, 0, 1, 12, 0, 0x00, 0x1C, 0, 0, (uint8_t)(deg * 16), (uint8_t)((deg * 16) >> 8), 0x40, 0x01, 100, 0 };
        CHECK(send_packet(spin, sizeof spin) == 0 && last_reply[2] == CFW_OK);
        int lit = count_level(270, 50, 371, 151, 15);
        if (lit < ring0 - ring0 / 8 || lit > ring0 + ring0 / 8) {
            printf("rotated ring at %d degrees lights %d pixels, unrotated %d\n", deg, lit, ring0);
            failures++;
        }
    }
    CHECK(send_packet(o1, sizeof o1) == 0 && last_reply[2] == CFW_OK);
    uint8_t rot_rect[] = { 0xF0, 0x25, 0, 1, 1, 0, 0x00, 0x04, 0, 0, 0, 0 };
    CHECK(send_packet(rot_rect, sizeof rot_rect) == 0 && last_reply[2] == CFW_BAD_RECORD);
    uint8_t rot_path[] = { 0xF0, 0x25, 0, 1, 9, 0, 0x00, 0x1E, 0, 0, 0, 0, 0xA0, 0x05, 190, 0, 50, 0 };
    CHECK(send_packet(rot_path, sizeof rot_path) == 0 && last_reply[2] == CFW_BAD_RECORD);
    uint8_t rot_path_ok[] = { 0xF0, 0x25, 0, 1, 9, 0, 0x00, 0x1C, 0, 0, 0xA0, 0x05, 190, 0, 50, 0 };
    CHECK(send_packet(show9, sizeof show9) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(rot_path_ok, sizeof rot_path_ok) == 0 && last_reply[2] == CFW_OK);
    CHECK(px(160, 20) == 15 && px(190, 50) == 0 && px(229, 89) == 15);
    uint8_t o13[] = { 0xF0, 0x20, 13, 0, 1, 0, 4, 0x01, 1, 1, 15, 20, 100, 0, 100, 0, 160, 0, 160, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(send_packet(o13, sizeof o13) == 0 && last_reply[2] == CFW_OK);
    uint8_t show13[] = { 0xF0, 0x21, 0x03, 2, 9, 0, 13, 0 };
    CHECK(send_packet(show13, sizeof show13) == 0 && last_reply[2] == CFW_OK && px(87, 100) == 15 && px(100, 87) == 15);
    uint32_t full_before = cfw_animation()->full_pushes;
    uint8_t glide13[] = { 0xF0, 0x25, 40, 1, 13, 0, 0x0F, 0x00, 4, 0, 140, 0, 100, 0, 200, 0, 160, 0 };
    CHECK(send_packet(glide13, sizeof glide13) == 0 && last_reply[2] == CFW_OK);
    for (int i = 0; i < 4; i++) {
        cfw_display_tick(state, 0x10, 0, 2);
        CHECK(dirty_matches_full());
    }
    uint8_t glide9[] = { 0xF0, 0x25, 40, 1, 9, 0, 0x01, 0x04, 4, 0, 140, 0, 0x40, 0x0B };
    CHECK(send_packet(glide9, sizeof glide9) == 0 && last_reply[2] == CFW_OK);
    for (int i = 0; i < 4; i++) {
        cfw_display_tick(state, 0x10, 0, 2);
        CHECK(dirty_matches_full());
    }
    uint8_t turn13[] = { 0xF0, 0x25, 40, 1, 13, 0, 0x00, 0x1C, 4, 0, 0xA0, 0x05, 170, 0, 130, 0 };
    CHECK(send_packet(turn13, sizeof turn13) == 0 && last_reply[2] == CFW_OK);
    for (int i = 0; i < 4; i++) {
        cfw_display_tick(state, 0x10, 0, 2);
        CHECK(dirty_matches_full());
    }
    CHECK(!cfw_animation()->active && cfw_animation()->full_pushes == full_before);
    CHECK(px(170, 130) == 15 && px(150, 150) == 15 && px(190, 110) == 15 && px(140, 100) == 0 && px(200, 160) == 0);
    static const int16_t sweep[][12] = {
        { 1, 13, 300, 60, 380, 120, 0, 0, 0, 0 },
        { 6, 9, 300, 60, 390, 80, 330, 140, 0, 0 },
        { 9, 0, 300, 60, 380, 50, 390, 130, 310, 140 },
        { 11, 7, 300, 100, 320, 20, 380, 180, 400, 100 },
        { 12, 11, 340, 100, 40, 20, 250, 0, 0, 0 },
        { 13, 0, 340, 100, 45, -30, 200, 0, 0, 0 },
        { 2, 5, 300, 60, 90, 60, 12, 0, 0, 0 },
        { 4, 4, 340, 100, 38, 0, 0, 0, 0, 0 },
        { 10, 30, 340, 100, 341, 101, 342, 100, 0, 0 },
        { 12, 25, 340, 100, 1, 0, 300, 0, 0, 0 },
    };
    uint8_t o14[28] = { 0xF0, 0x20, 14, 0, 1, 0, 4, 0x01 };
    uint8_t show14[] = { 0xF0, 0x21, 0x03, 1, 14, 0 };
    for (unsigned k = 0; k < sizeof sweep / sizeof sweep[0]; k++) {
        o14[8] = (uint8_t)sweep[k][0]; o14[9] = 1; o14[10] = 15; o14[11] = (uint8_t)sweep[k][1];
        for (int i = 0; i < 8; i++) { o14[12 + 2 * i] = (uint8_t)sweep[k][2 + i]; o14[13 + 2 * i] = (uint8_t)(sweep[k][2 + i] >> 8); }
        CHECK(send_packet(o14, sizeof o14) == 0 && last_reply[2] == CFW_OK);
        CHECK(send_packet(show14, sizeof show14) == 0 && last_reply[2] == CFW_OK);
        static const int deg[] = { 7, 33, 61, 95, 140, 200, 300, 0 };
        for (int a = 0; a < 8; a++) {
            uint8_t snap14[] = { 0xF0, 0x25, 0, 1, 14, 0, 0x00, 0x1C, 0, 0, (uint8_t)(deg[a] * 16), (uint8_t)((deg[a] * 16) >> 8), 0x59, 0x01, 95, 0 };
            CHECK(send_packet(snap14, sizeof snap14) == 0 && last_reply[2] == CFW_OK);
            if (!dirty_matches_full()) {
                printf("type %d snapped to %d degrees left pixels outside its boxes\n", sweep[k][0], deg[a]);
                failures++;
            }
        }
    }
    CHECK(cfw_animation()->full_pushes == full_before);
    CHECK(send_packet(clear_all, sizeof clear_all) == 0 && last_reply[2] == CFW_OK);
    guards_intact();
    CHECK(host_ram3[0] == 0 && host_ram3[31] == 0 && host_ram3[sizeof host_ram3 - 1] == 0);

    uint8_t in_state[] = { 0xF0, 0x31 };
    CHECK(send_packet(in_state, sizeof in_state) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0 && last_reply_len == 20);
    host_touch_code = 2;
    last_reply_len = 0;
    host_ancs_conn = 0;
    cfw_touch_event();
    CHECK(host_sem_gives == 0 && last_reply_len == 0);
    host_ancs_conn = &host_ancs_conn_object;
    cfw_touch_event();
    CHECK(host_sem_gives == 0 && last_reply_len == 7 && last_reply[1] == 0x32 && last_reply[2] == CFW_OK && last_reply[3] == 0 && last_reply[4] == 2 && last_reply[5] == 2 && last_reply[6] == 0);
    host_key_sem_ready = 1;
    last_reply_len = 0;
    cfw_touch_event();
    CHECK(host_sem_gives == 1 && host_last_sem == (void *)host_key_sem && last_reply_len == 7 && last_reply[4] == 2 && last_reply[5] == 3);
    uint8_t in_notify[] = { 0xF0, 0x30, 0x01 };
    CHECK(send_packet(in_notify, sizeof in_notify) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0x01);
    host_touch_code = 1;
    host_ancs_conn = 0;
    cfw_touch_event();
    host_ancs_conn = &host_ancs_conn_object;
    CHECK(last_reply_len == 7 && last_reply[1] == 0x32 && last_reply[2] == CFW_OK && last_reply[3] == 0 && last_reply[4] == 1 && last_reply[5] == 4 && last_reply[6] == 0);
    CHECK(host_sem_gives == 2);
    uint8_t in_grab[] = { 0xF0, 0x30, 0x03 };
    CHECK(send_packet(in_grab, sizeof in_grab) == 0 && last_reply[2] == CFW_OK);
    host_touch_code = 4;
    cfw_touch_event();
    CHECK(host_sem_gives == 2 && last_reply[3] == 0 && last_reply[4] == 4 && last_reply[5] == 5);
    CHECK(send_packet(in_state, sizeof in_state) == 0 && last_reply[3] == 0x03 && last_reply[4] == 4 && last_reply[5] == 5 && last_reply[7] == 2);
    uint8_t in_bad[] = { 0xF0, 0x30, 0x80, 50, 60 };
    CHECK(send_packet(in_bad, sizeof in_bad) == 0 && last_reply[2] == CFW_BAD_RECORD);
    uint8_t in_short[] = { 0xF0, 0x30 };
    CHECK(send_packet(in_short, sizeof in_short) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    CHECK(send_packet(in_state, sizeof in_state) == 0 && last_reply[3] == 0x03);
    uint8_t in_release[] = { 0xF0, 0x30, 0x00 };
    CHECK(send_packet(in_release, sizeof in_release) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0);
    CHECK((uint8_t *)cfw_input_state() + sizeof(cfw_input) <= FW_CFW_RAM2 + FW_CFW_RAM2_SIZE);

    memset(ctx, 0, sizeof ctx);
    host_enqueues = 0; host_sem_gives = 0; sleep_calls = 0;
    cfw_stock_event(6, 0, 0);
    CHECK(host_sem_gives == 1 && host_last_sem == ctx + 0x218 && host_enqueues == 0 && sleep_calls == 1 && last_sleep == 1);
    CHECK(host_event_pending == 6);
    ctx[0x248] = 1;
    host_event_pending = 0xFF;
    cfw_stock_event(2, 0, 0);
    CHECK(host_enqueues == 1 && host_enqueued_len == 3 && host_enqueued[0] == 0xF5 && host_enqueued[1] == 2 && host_enqueued[2] == 0xCB);
    CHECK(host_event_pending == 0xFF && host_sem_gives == 1);
    host_event_pending = 0x05;
    cfw_stock_event(0xF1, 0, 0);
    CHECK(host_enqueues == 1 && host_event_pending == 0x05);
    host_event_pending = 0xFF;
    uint8_t in_events[] = { 0xF0, 0x30, 0x04 };
    CHECK(send_packet(in_events, sizeof in_events) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0x04);
    cfw_stock_event(3, 0, 0);
    CHECK(last_reply_len == 7 && last_reply[1] == 0x32 && last_reply[3] == 1 && last_reply[4] == 3 && last_reply[5] == 4 && last_reply[6] == 0);
    CHECK(host_enqueues == 2 && host_enqueued[1] == 3);
    uint8_t in_grab_events[] = { 0xF0, 0x30, 0x0C };
    CHECK(send_packet(in_grab_events, sizeof in_grab_events) == 0 && last_reply[2] == CFW_OK);
    cfw_stock_event(7, 0, 0);
    CHECK(last_reply[3] == 1 && last_reply[4] == 7 && host_enqueues == 2 && host_sem_gives == 1);
    CHECK(send_packet(in_state, sizeof in_state) == 0 && last_reply[3] == 0x0C && last_reply[9] == 7 && last_reply[10] == 5 && last_reply[12] == 3);
    CHECK(send_packet(in_release, sizeof in_release) == 0 && last_reply[2] == CFW_OK);

    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 0;
    panel_cb_calls = 0;
    cfw_stock_event(6, 0, 0);
    CHECK(panel_cb_calls == 1 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    cfw_stock_event(6, 0, 0);
    CHECK(panel_cb_calls == 1);
    cfw_stock_event(8, 0, 0);
    CHECK(panel_cb_calls == 2 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    cfw_stock_event(7, 0, 0);
    CHECK(panel_cb_calls == 2);
    uint8_t in_manual[] = { 0xF0, 0x30, 0x10 };
    CHECK(send_packet(in_manual, sizeof in_manual) == 0 && last_reply[2] == CFW_OK);
    cfw_stock_event(6, 0, 0);
    CHECK(panel_cb_calls == 2);
    CHECK(send_packet(in_state, sizeof in_state) == 0 && last_reply[14] == 2);
    CHECK(send_packet(in_release, sizeof in_release) == 0 && last_reply[2] == CFW_OK);
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 1;

    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 0;
    uint8_t mark[] = { 0xF0, 0x20, 50, 0, 1, 0, 2, 0x01, 14, 0, 0, 0, 2, 0, 1, 0, 0, 0, 0x05, 0, 0 };
    uint8_t show_mark[] = { 0xF0, 0x21, 0x00, 1, 50, 0 };
    CHECK(send_packet(mark, sizeof mark) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(show_mark, sizeof show_mark) == 0 && last_reply[2] == CFW_OK);
    panel_cb_calls = 0;
    pushed_row[7] = 0;
    panel[FW_PANEL_BRIGHTNESS_LEVEL] = 0x15;
    brightness_writes = resume_calls = suspend_calls = jbd_resume_calls = jbd_suspend_calls = 0;
    resume_refuses = 1;
    margin_rows = margin_dirty = margin_max_row = 0;
    cfw_work_mode(3);
    CHECK(resume_calls == 1 && panel_cb_calls == 2 && brightness_writes == 1 && last_brightness == 0x15);
    CHECK(*(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1 && pushed_row[7] == 0 && jbd_resume_calls == 0);
    CHECK(cfw_animation()->repush == 1 && cfw_animation()->ticking == 1 && margin_rows == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(cfw_animation()->repush == 0 && cfw_animation()->ticking == 0 && pushed_row[7] == 0x55);
    CHECK(margin_rows == 480 && !margin_dirty && margin_max_row == 479 && host_frame[0] == 0 && host_frame[7] == 0x55);
    cfw_work_mode(2);
    CHECK(panel_cb_calls == 2);
    state[FW_STATE_WORK_MODE] = 3;
    pushed_row[7] = 0;
    cfw_work_mode_tick(); cfw_work_mode_tick();
    CHECK(pushed_row[7] == 0);
    cfw_work_mode_tick();
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(pushed_row[7] == 0x55 && panel_cb_calls == 2);
    pushed_row[7] = 0;
    cfw_work_mode_tick(); cfw_work_mode_tick();
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(pushed_row[7] == 0);
    cfw_work_mode_tick();
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(pushed_row[7] == 0x55);
    pushed_row[7] = 0;
    cfw_work_mode_tick();
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(pushed_row[7] == 0);
    cfw_work_mode(4);
    CHECK(suspend_calls == 0 && panel_cb_calls == 2 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    state[FW_STATE_WORK_MODE] = 4;
    for (unsigned i = 1; i < CFW_OFF_TICKS; i++) cfw_work_mode_tick();
    CHECK(suspend_calls == 0 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    cfw_work_mode_tick();
    CHECK(suspend_calls == 1 && panel_cb_calls == 3 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    cfw_work_mode(9);
    CHECK(panel_cb_calls == 3);
    resume_refuses = 0;
    panel_cb_calls = 2;
    state[FW_STATE_WORK_MODE] = 4;
    CHECK(send_packet(in_state, sizeof in_state) == 0 && last_reply[14] == 4 && last_reply[15] == 4 && last_reply[16] == 9 && last_reply[17] == 4 && last_reply[18] == 107);

    state[FW_STATE_WORK_MODE] = 3;
    state[FW_STATE_WEAR_DETECT] = 0;
    pushed_row[7] = 0;
    cfw_work_mode_tick();
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(panel_cb_calls == 3 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1 && pushed_row[7] == 0x55);
    CHECK(state[FW_STATE_WEAR_DETECT] == 1);
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 3);
    state[FW_STATE_WORK_MODE] = 5;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 4 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    CHECK(cfw_suspend_gate(state) == 1);
    CHECK(send_packet(in_state, sizeof in_state) == 0 && last_reply[14] == 6 && last_reply[17] == 4 && last_reply[18] == 110 && last_reply[19] == 1);
    CHECK(send_packet(in_manual, sizeof in_manual) == 0 && last_reply[2] == CFW_OK);
    state[FW_STATE_WORK_MODE] = 3;
    state[FW_STATE_WEAR_DETECT] = 0;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 4 && cfw_suspend_gate(state) == 0 && state[FW_STATE_WEAR_DETECT] == 0);
    CHECK(send_packet(in_release, sizeof in_release) == 0 && last_reply[2] == CFW_OK);
    CHECK(last_reply[3] == 0 && last_reply[4] == 56 && last_reply[5] == 53);

    state[FW_STATE_WORK_MODE] = 3;
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 1;
    host_wear_word = 48;
    for (unsigned i = 0; i < CFW_OFF_TICKS / 2; i++) cfw_work_mode_tick();
    CHECK(panel_cb_calls == 4 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    host_wear_word = 66;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 4 && cfw_input_state()->off_ticks == 0);
    host_wear_word = 48;
    for (unsigned i = 1; i < CFW_OFF_TICKS; i++) cfw_work_mode_tick();
    host_wear_word = 55;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 4 && cfw_input_state()->off_ticks == 0);
    host_wear_word = 48;
    for (unsigned i = 1; i < CFW_OFF_TICKS; i++) cfw_work_mode_tick();
    cfw_stock_event(6, 0, 0);
    CHECK(panel_cb_calls == 4 && cfw_input_state()->off_ticks == 0);
    cfw_work_mode(3);
    for (unsigned i = 1; i < CFW_OFF_TICKS; i++) cfw_work_mode_tick();
    CHECK(panel_cb_calls == 4 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    CHECK(send_packet(in_manual, sizeof in_manual) == 0 && last_reply[2] == CFW_OK);
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 4 && cfw_input_state()->off_ticks == 0);
    CHECK(send_packet(in_release, sizeof in_release) == 0 && last_reply[2] == CFW_OK);
    for (unsigned i = 1; i < CFW_OFF_TICKS; i++) cfw_work_mode_tick();
    CHECK(panel_cb_calls == 4 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 5 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 5);
    host_wear_word = 55;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 5);
    host_wear_word = 66;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 6 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    uint8_t in_thresholds[] = { 0xF0, 0x30, 0x00, 70, 66 };
    CHECK(send_packet(in_thresholds, sizeof in_thresholds) == 0 && last_reply[2] == CFW_OK && last_reply[4] == 70 && last_reply[5] == 66);
    for (unsigned i = 1; i < CFW_OFF_TICKS; i++) cfw_work_mode_tick();
    CHECK(panel_cb_calls == 6);
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 7 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    uint8_t in_bad_thresholds[] = { 0xF0, 0x30, 0x00, 50, 60 };
    CHECK(send_packet(in_bad_thresholds, sizeof in_bad_thresholds) == 0 && last_reply[2] == CFW_BAD_RECORD);
    uint8_t in_defaults[] = { 0xF0, 0x30, 0x00, 56, 53 };
    CHECK(send_packet(in_defaults, sizeof in_defaults) == 0 && last_reply[2] == CFW_OK);
    host_wear_word = 0;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 8 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    host_wear_word = 66;
    cfw_work_mode(8);
    CHECK(panel_cb_calls == 9 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    cfw_work_mode(3);
    CHECK(panel_cb_calls == 10 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    cfw_work_mode(5);
    CHECK(panel_cb_calls == 11 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    cfw_stock_event(6, 0, 0);
    CHECK(panel_cb_calls == 12 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    cfw_stock_event(0x0b, 0, 0);
    CHECK(panel_cb_calls == 13 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    cfw_work_mode(3);
    CHECK(panel_cb_calls == 14 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);

    uint8_t panel_hold[] = { 0xF0, 0x05, 0x08 };
    uint8_t panel_release[] = { 0xF0, 0x05, 0x09 };
    host_wear_word = 66;
    CHECK(send_packet(panel_hold, sizeof panel_hold) == 0 && last_reply[2] == CFW_OK && last_reply_len == 5 && last_reply[4] == 0);
    CHECK(panel_cb_calls == 15 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    cfw_stock_event(6, 0, 0);
    cfw_work_mode(3);
    state[FW_STATE_WORK_MODE] = 3;
    state[FW_STATE_WEAR_DETECT] = 0;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 15 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    CHECK(state[FW_STATE_WEAR_DETECT] == 1 && cfw_suspend_gate(state) == 1);
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 1;
    host_wear_word = 55;
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 16 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    CHECK(send_packet(panel_release, sizeof panel_release) == 0 && last_reply[2] == CFW_OK && last_reply[4] == 0);
    CHECK(panel_cb_calls == 16);
    cfw_work_mode_tick();
    CHECK(panel_cb_calls == 17 && *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    CHECK(send_packet(panel_hold, sizeof panel_hold) == 0 && last_reply[4] == 0);
    CHECK(send_packet(in_manual, sizeof in_manual) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(panel_force_on, sizeof panel_force_on) == 0 && last_reply[4] == 1);
    cfw_work_mode_tick();
    CHECK(*(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    CHECK(send_packet(in_release, sizeof in_release) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(panel_release, sizeof panel_release) == 0 && last_reply[4] == 1);
    uint8_t in_no_wear[] = { 0xF0, 0x30, 0x80 };
    CHECK(send_packet(in_no_wear, sizeof in_no_wear) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0x80);
    cfw_work_mode_tick();
    CHECK(state[FW_STATE_WEAR_DETECT] == 0 && cfw_suspend_gate(state) == 1);
    host_wear_word = 0x46;
    for (unsigned i = 0; i < 2 * CFW_OFF_TICKS; i++) cfw_work_mode_tick();
    CHECK(*(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    cfw_work_mode(5);
    CHECK(*(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 0);
    CHECK(send_packet(in_release, sizeof in_release) == 0 && last_reply[2] == CFW_OK);
    cfw_work_mode_tick();
    CHECK(state[FW_STATE_WEAR_DETECT] == 1);
    host_wear_word = 0;
    host_frame[7] = 0;
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 1;

    uint8_t mic_q_early[] = { 0xF0, 0x40, 0x02 };
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_COL_OFFSET) = 0;
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_ROW_OFFSET) = 210;
    state[FW_PANEL_OFFSET + FW_PANEL_HEIGHT_GEAR] = 2;
    state[FW_PANEL_OFFSET + FW_PANEL_DEPTH_GEAR] = 3;
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 1;
    uint8_t view_get[] = { 0xF0, 0x14, 0x01 };
    CHECK(send_packet(view_get, sizeof view_get) == 0 && last_reply[2] == CFW_OK && last_reply_len == 13);
    CHECK(last_reply[3] == 0 && last_reply[5] == 0 && last_reply[7] == 0 && last_reply[9] == 210 && last_reply[11] == 2 && last_reply[12] == 3);
    reflash_calls = 0;
    margin_rows = margin_dirty = margin_max_row = 0;
    uint8_t view_set[] = { 0xF0, 0x14, 0x00, 0xF8, 0xFF, 0x23, 0x00 };
    CHECK(send_packet(view_set, sizeof view_set) == 0 && last_reply[2] == CFW_OK);
    CHECK(margin_rows == 480 && !margin_dirty && margin_max_row == 479);
    CHECK(reflash_calls == 2 && last_rect[0] == 0 && last_rect[1] == 245 && last_rect[2] == 0 && last_rect[4] == 640 && last_rect[5] == 199);
    CHECK(last_reply[3] == 0xF8 && last_reply[4] == 0xFF && last_reply[5] == 0x23 && last_reply[9] == 210);
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 0;
    cfw_work_mode(3);
    CHECK(*(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) == 1);
    CHECK(send_packet(view_get, sizeof view_get) == 0 && last_reply[3] == 0xF8 && last_reply[5] == 0x23);
    CHECK(send_packet(mic_q_early, sizeof mic_q_early) == 0 && last_reply[2] == CFW_OK);
    memset(panel_cache, 0xff, sizeof panel_cache);
    memset(panel_latch, 0xff, sizeof panel_latch);
    CHECK(cfw_repush(panel) == CFW_OK && !panel_dark && !panel_sync_busy);
    for (unsigned x = 0; x < 320; x++) CHECK(panel_cache[x] == 0 && panel_cache[479 * 320 + x] == 0);
    CHECK(!panel_order_errors && host_lcd_depth == 0);
    uint8_t saved_frame[200 * 320];
    memcpy(saved_frame, frame, sizeof saved_frame);
    int saved_col = *(int *)(panel + FW_PANEL_COL_OFFSET);
    for (int col = -8; col <= 8; col += 16) {
        *(int *)(panel + FW_PANEL_COL_OFFSET) = col;
        memset(panel_cache, 0xff, sizeof panel_cache);
        CHECK(cfw_repush(panel) == CFW_OK && !panel_dark);
        for (int y = 0; y < 480; y++) {
            int edge = col > 0 ? 0 : 319;
            CHECK(panel_cache[y * 320 + edge] == 0);
        }
        CHECK(memcmp(frame, saved_frame, sizeof saved_frame) == 0);
    }
    *(int *)(panel + FW_PANEL_COL_OFFSET) = saved_col;
    reflash_fail = 1;
    CHECK(cfw_repush(panel) == CFW_PANEL_OFF && panel_dark && !panel_sync_busy);
    reflash_fail = 0;
    CHECK(cfw_repush(panel) == CFW_OK && !panel_dark);
    int saved_dy = cfw_view_state()->dy;
    cfw_view_state()->dy = -480;
    CHECK(cfw_repush(panel) == CFW_OK && !panel_dark && !panel_sync_busy);
    for (unsigned i = 0; i < sizeof panel_cache; i++) CHECK(panel_cache[i] == 0 && panel_latch[i] == 0);
    CHECK(!panel_order_errors && host_lcd_depth == 0);
    cfw_view_state()->dy = (int16_t)saved_dy;
    uint8_t view_far[] = { 0xF0, 0x14, 0x00, 0x00, 0x00, 0xE8, 0x03 };
    CHECK(send_packet(view_far, sizeof view_far) == 0 && last_reply[2] == CFW_BAD_RECT);
    CHECK(send_packet(view_get, sizeof view_get) == 0 && last_reply[3] == 0xF8 && last_reply[5] == 0x23);
    uint8_t view_short[] = { 0xF0, 0x14, 0x00, 0x01 };
    CHECK(send_packet(view_short, sizeof view_short) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    uint8_t view_zero[] = { 0xF0, 0x14, 0x00, 0, 0, 0, 0 };
    reflash_calls = 0;
    CHECK(send_packet(view_zero, sizeof view_zero) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2 && last_rect[1] == 210);
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 0;
    reflash_calls = 0;
    CHECK(send_packet(view_zero, sizeof view_zero) == 0 && last_reply[2] == CFW_OK && reflash_calls == 0);
    *(int *)(state + FW_PANEL_OFFSET + FW_PANEL_POWERED) = 1;
    uint8_t flush_all[] = { 0xF0, 0x03, 0, 0, 0, 0, 0x80, 0x02, 0xC8, 0x00 };
    CHECK(send_packet(flush_all, sizeof flush_all) == 0 && last_reply[2] == CFW_OK && last_rect[0] == 0 && last_rect[1] == 210);

    uint8_t view_dx[] = { 0xF0, 0x14, 0x00, 8, 0, 0, 0 };
    CHECK(send_packet(view_dx, sizeof view_dx) == 0 && last_reply[2] == CFW_OK && cfw_animation()->window);
    memset(frame, 0, 200 * 320);
    frame[0 * 320 + 50] = 0xF0;
    frame[3 * 320 + 319] = 0x0F;
    frame[5 * 320 + 0] = 0xF0;
    uint8_t snapshot[200 * 320];
    memcpy(snapshot, frame, sizeof snapshot);
    CHECK(send_packet(flush_all, sizeof flush_all) == 0 && last_reply[2] == CFW_OK);
    CHECK(last_rect[0] == 0 && last_rect[2] == 0 && last_rect[4] == 640);
    CHECK(pushed_row[54] == 0xF0 && pushed_row[50] == 0 && pushed_row[0] == 0 && pushed_row[3] == 0);
    CHECK(memcmp(frame, snapshot, sizeof snapshot) == 0);
    uint8_t flush_band[] = { 0xF0, 0x03, 0x60, 0x00, 0x03, 0x00, 0x40, 0x00, 0x01, 0x00 };
    CHECK(send_packet(flush_band, sizeof flush_band) == 0 && last_reply[2] == CFW_OK);
    CHECK(last_rect[2] == 104 && last_rect[4] == 168 && last_rect[3] == 3 && last_rect[5] == 3);
    CHECK(memcmp(frame, snapshot, sizeof snapshot) == 0);
    uint8_t view_dxn[] = { 0xF0, 0x14, 0x00, 0xF4, 0xFF, 0, 0 };
    CHECK(send_packet(view_dxn, sizeof view_dxn) == 0 && last_reply[2] == CFW_OK);
    memcpy(frame, snapshot, sizeof snapshot);
    CHECK(send_packet(flush_all, sizeof flush_all) == 0 && last_reply[2] == CFW_OK && last_rect[2] == 0 && last_rect[4] == 640);
    CHECK(pushed_row[44] == 0xF0 && pushed_row[50] == 0);
    CHECK(memcmp(frame, snapshot, sizeof snapshot) == 0);
    uint8_t view_odd[] = { 0xF0, 0x14, 0x00, 7, 0, 0, 0 };
    CHECK(send_packet(view_odd, sizeof view_odd) == 0 && last_reply[2] == CFW_BAD_RECT);
    uint8_t view_big[] = { 0xF0, 0x14, 0x00, 26, 0, 0, 0 };
    CHECK(send_packet(view_big, sizeof view_big) == 0 && last_reply[2] == CFW_BAD_RECT);
    CHECK(send_packet(view_zero, sizeof view_zero) == 0 && last_reply[2] == CFW_OK);
    for (int i = 0; i < 32; i++) { CHECK(host_ram3[i] == 0); CHECK(host_ram3[sizeof host_ram3 - 1 - i] == 0); }

    cfw_display_tick(state, 0x10, 0, 2);
    uint8_t view_tall[] = { 0xF0, 0x14, 0x00, 0, 0, 0x92, 0xFF };
    CHECK(send_packet(view_tall, sizeof view_tall) == 0 && last_reply[2] == CFW_OK);
    uint8_t low[] = { 0xF0, 0x20, 51, 0, 1, 0, 2, 0x01, 20, 0, 0x2C, 0x01, 8, 0, 4, 0, 0, 0, 0x09, 0, 0 };
    CHECK(send_packet(low, sizeof low) == 0 && last_reply[2] == CFW_OK);
    uint8_t show_low[] = { 0xF0, 0x21, 0x02, 2, 50, 0, 51, 0 };
    reflash_calls = 0;
    memset(panel_cache, 0, sizeof panel_cache);
    CHECK(send_packet(show_low, sizeof show_low) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2 && cfw_animation()->window);
    CHECK(panel_cache[400 * 320 + 10] == 0x99 && panel_cache[403 * 320 + 13] == 0x99 && panel_cache[404 * 320 + 10] == 0 && panel_cache[400 * 320 + 14] == 0);
    CHECK(panel_cache[100 * 320 + 7] == 0x55 && frame[7] == 0x55 && frame[100 * 320 + 10] == 0);
    uint8_t glide_low[] = { 0xF0, 0x25, 33, 1, 51, 0, 0x02, 0x00, 4, 0, 0x5E, 0x01 };
    post_calls = 0; reflash_calls = 0;
    CHECK(send_packet(glide_low, sizeof glide_low) == 0 && last_reply[2] == CFW_OK && post_calls == 1);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(reflash_calls == 1 && last_rect[1] == 400 && last_rect[3] == 0 && last_rect[5] == 15 && last_rect[2] == 20 && last_rect[4] == 28);
    CHECK(!cfw_animation()->window && panel_cache[412 * 320 + 10] == 0x99 && panel_cache[400 * 320 + 10] == 0);
    for (int i = 0; i < 3; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(!cfw_animation()->active && panel_cache[450 * 320 + 10] == 0x99 && panel_cache[412 * 320 + 10] == 0);
    uint8_t fill_w[] = { 0xF0, 0x02, 0x00, 0, 0, 0, 0, 4, 0, 1, 0, 0x03 };
    CHECK(send_packet(fill_w, sizeof fill_w) == 0 && last_reply[2] == CFW_OK && cfw_animation()->window);
    CHECK(frame[0] == 0x33 && frame[1] == 0x33 && frame[7] == 0x55 && frame[50 * 320 + 10] == 0);
    uint8_t fill_low[] = { 0xF0, 0x02, 0x00, 0, 0, 0x2C, 0x01, 4, 0, 1, 0, 0x03 };
    CHECK(send_packet(fill_low, sizeof fill_low) == 0 && last_reply[2] == CFW_BAD_RECT);
    uint8_t flush_canvas[] = { 0xF0, 0x03, 0, 0, 0, 0, 0x80, 0x02, 0x7C, 0x01 };
    reflash_calls = 0;
    memset(panel_cache, 0, sizeof panel_cache);
    CHECK(send_packet(flush_canvas, sizeof flush_canvas) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2);
    CHECK(panel_cache[100 * 320] == 0x33 && panel_cache[100 * 320 + 7] == 0x55 && panel_cache[450 * 320 + 10] == 0x99);
    flush_canvas[8] = 0x7D;
    CHECK(send_packet(flush_canvas, sizeof flush_canvas) == 0 && last_reply[2] == CFW_BAD_RECT);
    uint8_t put_hello[] = { 0xF0, 0x08, 12, 0, 0x02, 0x00, 0, 0, 0, 0, 'H', 'e', 'l', 'l', 'o' };
    CHECK(send_packet(put_hello, sizeof put_hello) == 0 && last_reply[2] == CFW_OK);
    uint8_t edge_text[] = { 0xF0, 0x20, 52, 0, 1, 0, 1, 0x01, 40, 0, 190, 0, 200, 0, 27, 0, 12, 0, 0x0F, 0, 1 };
    CHECK(send_packet(edge_text, sizeof edge_text) == 0 && last_reply[2] == CFW_OK);
    uint8_t show_edge[] = { 0xF0, 0x21, 0x02, 1, 52, 0 };
    utf_calls = 0;
    CHECK(send_packet(show_edge, sizeof show_edge) == 0 && last_reply[2] == CFW_OK && utf_calls == 2 && utf_box[1] == 0 && utf_box[3] == 26);
    CHECK(utf_firsts[0] == utf_spare && utf_tenths[0] == frame && utf_lasts[0] == frame + 16 * 320);
    CHECK(utf_firsts[1] == frame + 190 * 320 && utf_tenths[1] == utf_spare && utf_lasts[1] == utf_spare);
    uint8_t tall_text[] = { 0xF0, 0x20, 52, 0, 2, 0, 1, 0x01, 0, 0, 10, 0, 0x80, 0x02, 0x5E, 0x01, 12, 0, 0x0F, 0, 12 };
    CHECK(send_packet(tall_text, sizeof tall_text) == 0 && last_reply[2] == CFW_OK);
    utf_calls = 0;
    CHECK(send_packet(show_edge, sizeof show_edge) == 0 && last_reply[2] == CFW_OK && utf_calls == 2 && utf_box[3] == 349 && utf_lines == 12);
    CHECK(utf_firsts[1] == frame + 10 * 320 && utf_lasts[1] == utf_spare && utf_lasts[0] == frame + 159 * 320);
    guards_intact();
    CHECK(send_packet(show_low, sizeof show_low) == 0 && last_reply[2] == CFW_OK);
    uint8_t glide_slow[] = { 0xF0, 0x25, 33, 1, 51, 0, 0x02, 0x00, 10, 0, 0xFA, 0x00 };
    CHECK(send_packet(glide_slow, sizeof glide_slow) == 0 && last_reply[2] == CFW_OK);
    uint32_t slow_start = host_ticks;
    int slow_ticks = 0;
    while (cfw_animation()->active && slow_ticks < 40) {
        frame_cost_ticks = 50u * 32768u / 1000u;
        cfw_display_tick(state, 0x10, 0, 2);
        slow_ticks++;
    }
    uint32_t slow_ms = (host_ticks - slow_start) * 1000u / 32768u;
    frame_cost_ticks = 0;
    CHECK(slow_ticks >= 5 && slow_ticks <= 8 && slow_ms >= 280 && slow_ms <= 400 && last_sleep == (int)CFW_TICK_REST);
    CHECK(panel_cache[350 * 320 + 10] == 0x99 && cfw_animation()->frame_ms >= 49 && cfw_animation()->frame_ms <= 50);
    CHECK(send_packet(glide_low, sizeof glide_low) == 0 && last_reply[2] == CFW_OK);
    frame_cost_ticks = 10u * 32768u / 1000u;
    cfw_display_tick(state, 0x10, 0, 2);
    frame_cost_ticks = 0;
    CHECK(last_sleep == 23 || last_sleep == 24);
    for (int i = 0; i < 4; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(!cfw_animation()->active);
    cfw_animation()->ticking = 1;
    cfw_animation()->ticked = cfw_clock() - 2048u;
    post_calls = 0;
    CHECK(send_packet(glide_low, sizeof glide_low) == 0 && last_reply[2] == CFW_OK && post_calls == 1);
    for (int i = 0; i < 4; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(!cfw_animation()->active && !cfw_animation()->ticking);
    cfw_animation()->ticking = 1;
    cfw_animation()->ticked = cfw_clock() - 20u * 3600u * 1024u;
    post_calls = 0;
    CHECK(send_packet(glide_low, sizeof glide_low) == 0 && last_reply[2] == CFW_OK && post_calls == 1);
    for (int i = 0; i < 4; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(!cfw_animation()->active && !cfw_animation()->ticking);
    host_ticks = 0u - 1400u;
    post_calls = 0;
    CHECK(send_packet(glide_slow, sizeof glide_slow) == 0 && last_reply[2] == CFW_OK && post_calls == 1);
    cfw_display_tick(state, 0x10, 0, 2);
    frame_cost_ticks = 10u * 32768u / 1000u;
    cfw_display_tick(state, 0x10, 0, 2);
    frame_cost_ticks = 0;
    CHECK(host_ticks < 0x10000u && post_calls == 3 && (last_sleep == 23 || last_sleep == 24));
    CHECK(cfw_animation()->frame_ms >= 9 && cfw_animation()->frame_ms <= 10);
    uint8_t level50[] = { 0xF0, 0x25, 0, 1, 50, 0, 0x00, 0x01, 1, 0, 5, 0 };
    CHECK(send_packet(level50, sizeof level50) == 0 && last_reply[2] == CFW_OK && post_calls == 3);
    int wrap_ticks = 0;
    while (cfw_animation()->active && wrap_ticks < 40) {
        cfw_display_tick(state, 0x10, 0, 2);
        wrap_ticks++;
    }
    CHECK(wrap_ticks >= 7 && wrap_ticks <= 9 && panel_cache[350 * 320 + 10] == 0x99 && !cfw_animation()->ticking);
    uint8_t lost[] = { 0xF0, 0x20, 53, 0, 1, 0, 0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 99, 0, 0x0F, 0, 0 };
    CHECK(send_packet(lost, sizeof lost) == 0 && last_reply[2] == CFW_OK);
    uint8_t show_lost[] = { 0xF0, 0x21, 0x00, 2, 50, 0, 53, 0 };
    CHECK(send_packet(show_lost, sizeof show_lost) == 0 && last_reply[2] == CFW_NO_ASSET);
    CHECK(cfw_repush(panel) == CFW_NO_ASSET && !panel_dark && !panel_order_errors && frame[7] == 0x55);
    uint8_t drop53[] = { 0xF0, 0x24, 1, 53, 0 };
    CHECK(send_packet(drop53, sizeof drop53) == 0 && last_reply[2] == CFW_OK);
    CHECK(send_packet(view_zero, sizeof view_zero) == 0 && last_reply[2] == CFW_OK);
    guards_intact();

    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(!cfw_animation()->ticking && !cfw_animation()->repush);
    host_imu[0] = 16623; host_imu[1] = -32906; host_imu[2] = 1325;
    post_calls = 0; sleep_calls = 0;
    uint8_t imu_go[] = { 0xF0, 0x33, 50, 3, 0 };
    CHECK(send_packet(imu_go, sizeof imu_go) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 1 && last_reply[4] == 50 && last_reply[5] == 3);
    CHECK(post_calls == 1 && last_screen == 0x10);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(last_reply_len == 17 && last_reply[1] == 0x34 && last_reply[3] == 0 && last_reply[4] == 0);
    CHECK(rd32le(last_reply + 5) == 16623 && rd32le(last_reply + 9) == -32906 && rd32le(last_reply + 13) == 1325);
    CHECK(sleep_calls == 1 && last_sleep == 50 && post_calls == 2);
    host_imu[2] = -7190;
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(last_reply[3] == 1 && rd32le(last_reply + 13) == -7190 && post_calls == 3);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(last_reply[3] == 2 && post_calls == 3 && sleep_calls == 2);
    last_reply_len = 0;
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(last_reply_len == 0 && post_calls == 3);
    uint8_t imu_forever[] = { 0xF0, 0x33, 10, 0xFF, 0xFF };
    CHECK(send_packet(imu_forever, sizeof imu_forever) == 0 && last_reply[2] == CFW_OK && post_calls == 4);
    for (int i = 0; i < 5; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(last_reply[1] == 0x34 && last_reply[3] == 7 && post_calls == 9 && last_sleep == 10);
    uint8_t imu_stop[] = { 0xF0, 0x33, 0, 0, 0 };
    CHECK(send_packet(imu_stop, sizeof imu_stop) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0 && rd32le(last_reply + 7) == 8);
    last_reply_len = 0;
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(last_reply_len == 0 && post_calls == 9);
    uint8_t imu_fast[] = { 0xF0, 0x33, 5, 1, 0 };
    CHECK(send_packet(imu_fast, sizeof imu_fast) == 0 && last_reply[2] == CFW_BAD_RECORD);
    CHECK((uint8_t *)cfw_imu_state() + sizeof(cfw_imu) <= FW_CFW_RAM2 + FW_CFW_RAM2_SIZE);

    host_sem_gives = 0;
    uint8_t mic_q[] = { 0xF0, 0x40, 0x02 };
    CHECK(send_packet(mic_q, sizeof mic_q) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0 && last_reply_len == 10 && last_reply[8] == 1 && last_reply[9] == 0);
    uint8_t mic_on[] = { 0xF0, 0x40, 0x01 };
    CHECK(send_packet(mic_on, sizeof mic_on) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 1 && last_reply[4] == 1);
    CHECK(host_mic_mode == 0 && host_mic_to_flash == 0 && (state[FW_STATE_MIC_ARM] & 4) && host_sem_gives == 1 && host_last_sem == state + 0x68);
    CHECK(last_reply[8] == 0 && last_reply[9] == 4);
    CHECK(send_packet(mic_on, sizeof mic_on) == 0 && host_sem_gives == 1 && last_reply[4] == 2);
    uint8_t mic_off[] = { 0xF0, 0x40, 0x00 };
    CHECK(send_packet(mic_off, sizeof mic_off) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0 && host_mic_mode == 1 && last_reply[6] == 1);
    state[FW_STATE_MIC_ARM] &= (uint8_t)~4;
    CHECK(send_packet(mic_on, sizeof mic_on) == 0 && host_sem_gives == 2 && host_mic_mode == 0);
    uint8_t mic_bad[] = { 0xF0, 0x40, 0x03 };
    CHECK(send_packet(mic_bad, sizeof mic_bad) == 0 && last_reply[2] == CFW_BAD_RECORD);
    mic_survives_stock_stops(mic_on, mic_off);
    CHECK((uint8_t *)cfw_mic_state() + sizeof(cfw_mic) <= FW_CFW_RAM2 + FW_CFW_RAM2_SIZE);

    CHECK((uint8_t *)cfw_ancs_state() + sizeof(cfw_ancs) <= FW_CFW_RAM2 + FW_CFW_RAM2_SIZE);
    state[FW_STATE_SIDE] = 2;
    host_ancs_conn = 0;
    uint8_t ancs_q[] = { 0xF0, 0x35, 0x03 };
    CHECK(send_packet(ancs_q, sizeof ancs_q) == 0 && last_reply[2] == CFW_OK && last_reply_len == 26);
    CHECK(memcmp(last_reply + 3, "AN\x01\x04", 4) == 0 && last_reply[7] == 0 && last_reply[8] == 2);
    CHECK(last_reply[14] == 0xff && last_reply[18] == 0 && last_reply[21] == 0);
    memset(host_ancs_record, 0, sizeof host_ancs_record);
    const uint32_t uid = 0x11223344u;
    strcpy((char *)host_ancs_record + FW_ANCS_REC_APP_ID, "com.apple.MobileSMS");
    strcpy((char *)host_ancs_record + FW_ANCS_REC_APP_NAME, "Messages");
    strcpy((char *)host_ancs_record + FW_ANCS_REC_TITLE, "Alice");
    memset(host_ancs_record + FW_ANCS_REC_MESSAGE, 'm', 200);
    strcpy((char *)host_ancs_record + FW_ANCS_REC_DATE, "20261112T093000");
    memcpy(host_ancs_uid_entry, &uid, 4);
    host_ancs_uid_entry[4] = 0; host_ancs_uid_entry[5] = 0x02; host_ancs_uid_entry[6] = 4; host_ancs_uid_entry[7] = 3;
    host_queued = 0; host_ancs_queued = 1;
    CHECK(cfw_ancs_recv(ctx) == 0 && host_ancs_dequeues == 1 && host_queued == 0 && !host_ancs_queued);
    CHECK(cfw_ancs_recv(ctx) == 0 && host_ancs_dequeues == 2 && host_queued == 0);
    CHECK(send_packet(ancs_q, sizeof ancs_q) == 0 && last_reply[9] == 1 && last_reply[10] == 0 && last_reply[11] == 0);
    uint8_t ancs_on[] = { 0xF0, 0x35, 0x01 };
    CHECK(send_packet(ancs_on, sizeof ancs_on) == 0 && last_reply[2] == CFW_OK && last_reply[7] == 1);
    CHECK(host_security_requests == 0 && host_discoveries == 0 && last_reply[21] == 0);
    host_ancs_conn = &host_ancs_conn_object;
    state[FW_STATE_NOTIFY_ENABLED] = 1; state[FW_STATE_FORCE_BIND] = 0;
    CHECK(send_packet(ancs_on, sizeof ancs_on) == 0 && host_security_requests == 1 && host_discoveries == 0);
    CHECK(last_reply[14] == 1 && last_reply[15] == 0 && last_reply[16] == 1 && last_reply[17] == 0 && last_reply[18] == 1 && last_reply[21] == 1);
    host_ancs_security_fails = 3;
    CHECK(send_packet(ancs_on, sizeof ancs_on) == 0 && host_security_requests == 1 && host_discoveries == 0);
    host_ancs_security_fails = 0;
    host_ancs_security = 2;
    CHECK(send_packet(ancs_on, sizeof ancs_on) == 0 && host_security_requests == 1 && host_discoveries == 1 && last_reply[21] == 3);
    host_ancs_discovery_flags = 1;
    CHECK(send_packet(ancs_on, sizeof ancs_on) == 0 && host_discoveries == 1 && last_reply[15] == 1);
    host_ancs_discovery_flags = 2;
    CHECK(send_packet(ancs_on, sizeof ancs_on) == 0 && host_discoveries == 1 && last_reply[15] == 2);
    host_ancs_discovery_flags = 0;
    CHECK(send_packet(ancs_q, sizeof ancs_q) == 0 && host_discoveries == 1);
    state[FW_STATE_SIDE] = 1;
    CHECK(send_packet(ancs_on, sizeof ancs_on) == 0 && host_discoveries == 1);
    state[FW_STATE_SIDE] = 2;
    host_queued = 0; host_ancs_queued = 1;
    CHECK(cfw_ancs_recv(ctx) == 0 && host_queued == 8);
    static const uint8_t ancs_source[] = { 0xF0, 0x36, 0x00, 'A', 'N', 1, 1, 0, 0x02, 4, 3, 0x44, 0x33, 0x22, 0x11 };
    CHECK(host_queue_len[0] == sizeof ancs_source && memcmp(host_queue[0], ancs_source, sizeof ancs_source) == 0);
    CHECK(send_packet(ancs_source, sizeof ancs_source) == 0 && last_reply_len == sizeof ancs_source
          && memcmp(last_reply, ancs_source, sizeof ancs_source) == 0);
    CHECK(host_queue_len[1] == 7 + 5 + 19 + 8 && host_queue[1][6] == 3 && host_queue[1][7] == 8 && host_queue[1][8] == 0);
    CHECK(host_queue[1][11] == 19 && memcmp(host_queue[1] + 12, "com.apple.MobileSMSMessages", 27) == 0);
    for (int i = 2; i < 8; i++) {
        CHECK(host_queue[i][6] == 2 && memcmp(host_queue[i] + 7, &uid, 4) == 0 && host_queue_len[i] <= 150);
    }
    CHECK(host_queue[2][11] == 0 && host_queue[2][12] == 19 && memcmp(host_queue[2] + 16, "com.apple.MobileSMS", 19) == 0);
    CHECK(host_queue[3][11] == 1 && host_queue[3][12] == 5 && memcmp(host_queue[3] + 16, "Alice", 5) == 0);
    CHECK(host_queue[4][11] == 2 && host_queue[4][12] == 0 && host_queue_len[4] == 16);
    CHECK(host_queue[5][11] == 3 && host_queue[5][12] == 200 && host_queue[5][14] == 0 && host_queue_len[5] == 150);
    CHECK(host_queue[6][11] == 3 && host_queue[6][12] == 200 && host_queue[6][14] == 134 && host_queue_len[6] == 16 + 66);
    CHECK(host_queue[7][11] == 5 && host_queue[7][12] == 15 && memcmp(host_queue[7] + 16, "20261112T093000", 15) == 0);
    CHECK(send_packet(ancs_q, sizeof ancs_q) == 0 && last_reply[11] == 8 && last_reply[9] == 1);
    CHECK(last_reply[19] == 2 && last_reply[20] == 0);
    host_ancs_record[FW_ANCS_REC_EVENT] = 2;
    memcpy(host_ancs_record + FW_ANCS_REC_UID, &uid, 4);
    host_ancs_uid_entry[0] ^= 1;
    host_queued = 0; host_ancs_queued = 1;
    CHECK(cfw_ancs_recv(ctx) == 0 && host_queued == 1 && host_queue[0][7] == 2 && host_queue[0][8] == 0 && host_queue[0][9] == 0);
    CHECK(memcmp(host_queue[0] + 11, &uid, 4) == 0);
    host_ancs_record[FW_ANCS_REC_EVENT] = 0;
    memset(host_ancs_record + FW_ANCS_REC_UID, 0, 4);
    host_ancs_uid_entry[0] ^= 1;
    host_ticks += 89u * 32768u;
    uint8_t ancs_renew[] = { 0xF0, 0x35, 0x05 };
    CHECK(send_packet(ancs_renew, sizeof ancs_renew) == 0 && last_reply[7] == 1);
    host_ticks += 89u * 32768u;
    host_queued = 0; host_ancs_queued = 1;
    CHECK(cfw_ancs_recv(ctx) == 0 && host_queued == 8);
    host_ticks += 2u * 32768u;
    host_queued = 0; host_ancs_queued = 1;
    CHECK(cfw_ancs_recv(ctx) == 0 && host_queued == 0);
    host_ticks += 0x80000000u;
    host_queued = 0; host_ancs_queued = 1;
    CHECK(cfw_ancs_recv(ctx) == 0 && host_queued == 0);
    CHECK(send_packet(ancs_q, sizeof ancs_q) == 0 && last_reply[7] == 0);
    CHECK(send_packet(ancs_renew, sizeof ancs_renew) == 0 && last_reply[7] == 0);
    CHECK(send_packet(ancs_on, sizeof ancs_on) == 0 && last_reply[7] == 1);
    uint8_t ancs_off[] = { 0xF0, 0x35, 0x02 };
    CHECK(send_packet(ancs_off, sizeof ancs_off) == 0 && last_reply[7] == 0 && last_reply[9] == 3);
    uint8_t ancs_act[] = { 0xF0, 0x35, 0x04 };
    CHECK(send_packet(ancs_act, sizeof ancs_act) == 0 && last_reply[2] == CFW_BAD_RECORD);
    CHECK(send_packet(ancs_q, 2) == 0 && last_reply[2] == CFW_BAD_LENGTH);
    ancs_counts_what_the_phone_sent(ancs_q);
    ancs_subscribes_again();
    state[FW_STATE_SIDE] = 0;

    for (int result = 0; result < 3; result++) {
        const uint8_t *m = result == 2 ? msg2 : msg;
        unsigned n = result == 2 ? sizeof msg2 : sizeof msg;
        uint16_t sum = cfw_crc16(m, n);
        uint8_t packet[64] = {0xF0, 0x10, 30, 3, (uint8_t)n, 0, (uint8_t)sum, (uint8_t)(sum >> 8)};
        memcpy(packet + 8, m, n);
        *(int *)(panel + FW_PANEL_POWERED) = result != 1;
        CHECK(send_packet(packet, n + 8) == 0);
        uint8_t expected = result == 0 ? CFW_OK : result == 1 ? CFW_PANEL_OFF : CFW_BAD_RECT;
        CHECK(last_reply[2] == expected);
        uint8_t done = last_reply[4];
        int pushes = reflash_calls, messages = cfw_context()->stream_msgs;
        packet[6] ^= 1;
        CHECK(send_packet(packet, n + 8) == 0 && last_reply[2] == CFW_BAD_CRC);
        CHECK(cfw_context()->last_status == CFW_BAD_CRC);
        packet[6] ^= 1;
        packet[2] = 31;
        packet[3] |= CFW_STREAM_ONCE;
        CHECK(send_packet(packet, n + 8) == 0 && last_reply[2] == expected && last_reply[4] == done);
        CHECK(reflash_calls == pushes && cfw_context()->stream_msgs == messages);
    }

    *(int *)(panel + FW_PANEL_POWERED) = 1;
    *(int *)(panel + FW_PANEL_ROW_OFFSET) = 0;
    memcpy(snapshot, frame, sizeof snapshot);
    const int clips[][5] = {
        {0, 0, 200, 0, 199}, {-10, 0, 200, 10, 199},
        {400, 0, 200, 0, 79}, {-199, 0, 200, 199, 199},
        {479, 0, 200, 0, 0}, {-200, 0, 200, 0, -1},
        {480, 0, 200, 0, -1}, {-55, 50, 10, 55, 59},
        {425, 50, 10, 50, 54}, {-60, 50, 10, 0, -1}
    };
    for (unsigned i = 0; i < sizeof clips / sizeof clips[0]; i++) {
        cfw_view_state()->dy = (int16_t)clips[i][0];
        cfw_view_state()->dx = i & 1 ? -8 : 8;
        cfw_rect r = {0, (uint16_t)clips[i][1], 640, (uint16_t)clips[i][2]};
        reflash_calls = 0;
        CHECK(cfw_flush(panel, &r) == CFW_OK);
        if (clips[i][4] < 0) {
            CHECK(reflash_calls == 0);
        } else {
            CHECK(reflash_calls == 1 && last_rect[3] == clips[i][3] && last_rect[5] == clips[i][4]);
            CHECK(last_rect[1] + last_rect[3] >= 0 && last_rect[1] + last_rect[5] < 480);
        }
        CHECK(memcmp(frame, snapshot, sizeof snapshot) == 0);
    }
    cfw_view_state()->dy = 0;
    cfw_view_state()->dx = 0;
    CHECK(send_packet(clear_all, sizeof clear_all) == 0 && last_reply[2] == CFW_OK);
    uint8_t da[] = { 0xF0, 0x20, 1, 0, 1, 0, 2, 0x01, 10, 0, 10, 0, 8, 0, 4, 0, 0, 0, 0x0C, 0, 0 };
    uint8_t db[] = { 0xF0, 0x20, 4, 0, 1, 0, 2, 0x01, 0x2C, 0x01, 0xFA, 0, 20, 0, 10, 0, 0, 0, 0x0F, 0, 0 };
    CHECK(send_packet(da, sizeof da) == 0 && send_packet(db, sizeof db) == 0 && last_reply[2] == CFW_OK);
    uint8_t dshow[] = { 0xF0, 0x21, 0x07, 2, 1, 0, 4, 0 };
    uint8_t dhide_quiet[] = { 0xF0, 0x22, 0x00 };
    reflash_calls = 0;
    CHECK(send_packet(dshow, sizeof dshow) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2 && last_rect[4] == 640);
    CHECK(send_packet(dhide_quiet, sizeof dhide_quiet) == 0 && send_packet(dshow, sizeof dshow) == 0 && reflash_calls == 4);
    CHECK(last_rect[2] == 10 && last_rect[3] == 10 && last_rect[4] == 320 && last_rect[5] == 199);
    CHECK(frame[10 * 320 + 5] == 0xCC);
    CHECK(send_packet(dshow, sizeof dshow) == 0 && last_reply[2] == CFW_OK && reflash_calls == 4);
    da[4] = 2; da[8] = 40; da[10] = 12;
    CHECK(send_packet(da, sizeof da) == 0 && send_packet(dshow, sizeof dshow) == 0 && last_reply[2] == CFW_OK);
    CHECK(reflash_calls == 5 && last_rect[2] == 10 && last_rect[3] == 10 && last_rect[4] == 48 && last_rect[5] == 15);
    CHECK(frame[10 * 320 + 5] == 0 && frame[12 * 320 + 20] == 0xCC && frame[12 * 320 + 24] == 0);
    uint8_t dshow4[] = { 0xF0, 0x21, 0x07, 1, 4, 0 };
    CHECK(send_packet(dshow4, sizeof dshow4) == 0 && last_reply[2] == CFW_OK && reflash_calls == 7 && frame[12 * 320 + 20] == 0);
    CHECK(send_packet(da, sizeof da) == 0 && send_packet(dshow4, sizeof dshow4) == 0 && reflash_calls == 7);
    uint8_t dfill[] = { 0xF0, 0x02, 0x00, 0, 0, 0, 0, 4, 0, 1, 0, 0x03 };
    CHECK(send_packet(dfill, sizeof dfill) == 0 && last_reply[2] == CFW_OK && cfw_objects()->direct == 1);
    CHECK(send_packet(dshow4, sizeof dshow4) == 0 && reflash_calls == 9 && last_rect[2] == 0 && last_rect[4] == 640);
    CHECK(cfw_objects()->direct == 0);
    uint8_t dclear[] = { 0xF0, 0x0B };
    CHECK(send_packet(dclear, sizeof dclear) == 0 && send_packet(dshow4, sizeof dshow4) == 0 && reflash_calls == 11);
    uint8_t dhide[] = { 0xF0, 0x22, 0x06 };
    CHECK(send_packet(dhide, sizeof dhide) == 0 && last_reply[2] == CFW_OK && reflash_calls == 12 && cfw_objects()->shown_count == 0);
    uint8_t dshow0[] = { 0xF0, 0x21, 0x03, 2, 1, 0, 4, 0 };
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && reflash_calls == 14 && last_rect[4] == 640);

    uint8_t in_blank[] = { 0xF0, 0x30, 0x60 };
    CHECK(send_packet(in_blank, sizeof in_blank) == 0 && last_reply[2] == CFW_OK && last_reply[3] == 0x60);
    state[FW_STATE_WORK_MODE] = 3;
    host_wear_word = 66;
    *(int *)(panel + FW_PANEL_POWERED) = 1;
    cfw_work_mode_tick();
    CHECK(cfw_input_state()->idle_ticks == 0 && *(int *)(panel + FW_PANEL_POWERED) == 1);
    CHECK(send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 1; i < CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 1);
    cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 0 && cfw_input_state()->blanked == 1);
    for (unsigned i = 0; i < 20; i++) cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 0);
    int calls_before_worn = panel_cb_calls;
    cfw_stock_event(6, 0, 0);
    CHECK(panel_cb_calls == calls_before_worn && *(int *)(panel + FW_PANEL_POWERED) == 0);
    host_wear_word = 55;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0);
    cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 1 && cfw_input_state()->blanked == 0 && cfw_input_state()->push_ticks == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(send_packet(in_release, sizeof in_release) == 0 && send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 0; i < 2 * CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 1);
    uint8_t in_blank_retry[] = { 0xF0, 0x30, 0x20 };
    CHECK(send_packet(in_blank_retry, sizeof in_blank_retry) == 0);
    for (unsigned i = 0; i < CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 0);
    CHECK(send_packet(dshow0, sizeof dshow0) == 0);
    cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 1 && cfw_input_state()->push_ticks == CFW_PUSH_TICKS - 1);
    cfw_display_tick(state, 0x10, 0, 2);

    state[FW_STATE_WORK_MODE] = 4;
    CHECK(send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 0; i < 8; i++) cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 0);
    state[FW_STATE_WORK_MODE] = 3;
    host_wear_word = 66;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0);
    cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 1);

    int *lit = (int *)(panel + FW_PANEL_POWERED);
    int top = *(int *)(panel + FW_PANEL_ROW_OFFSET);
    cfw_input *wake_in = cfw_input_state();
    CHECK(send_packet(in_blank, sizeof in_blank) == 0 && send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 0; i < CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(*lit == 0 && wake_in->blanked == 1 && !cfw_animation()->repush);
    int wake_calls = panel_cb_calls, wake_resumes = resume_calls;
    uint8_t wake_autos = wake_in->panel_autos;
    memset(panel_cache, 0, sizeof panel_cache);
    post_calls = 0;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && last_reply[1] == 0x21 && last_reply[2] == CFW_PANEL_OFF);
    CHECK(*lit == 1 && panel_cb_calls == wake_calls + 1 && resume_calls == wake_resumes + 1);
    CHECK(wake_in->panel_autos == (uint8_t)(wake_autos + 1) && wake_in->blanked == 0 && wake_in->push_ticks == 0);
    CHECK(cfw_animation()->repush == 1 && post_calls == 1 && panel_cache[(top + 12) * 320 + 20] == 0);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(panel_cache[(top + 12) * 320 + 20] == 0xCC && !panel_dark && !panel_order_errors && !cfw_animation()->repush);
    cfw_work_mode_tick();
    CHECK(*lit == 1 && panel_cb_calls == wake_calls + 1);

    state[FW_STATE_WORK_MODE] = 4;
    CHECK(send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 0; i < CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    int dark_calls = panel_cb_calls;
    CHECK(*lit == 0);
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && last_reply[2] == CFW_PANEL_OFF && *lit == 0 && panel_cb_calls == dark_calls);
    cfw_work_mode_tick();
    CHECK(*lit == 0 && panel_cb_calls == dark_calls);
    state[FW_STATE_WORK_MODE] = 3;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 1 && panel_cb_calls == dark_calls + 1);

    CHECK(send_packet(panel_hold, sizeof panel_hold) == 0 && *lit == 0);
    dark_calls = panel_cb_calls;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 0 && panel_cb_calls == dark_calls);
    CHECK(send_packet(panel_release, sizeof panel_release) == 0 && last_reply[4] == 0 && *lit == 0 && panel_cb_calls == dark_calls);
    cfw_work_mode_tick();
    CHECK(*lit == 1);

    uint8_t in_host_panel[] = { 0xF0, 0x30, 0x70 };
    CHECK(send_packet(in_host_panel, sizeof in_host_panel) == 0 && send_packet(panel_force_off, sizeof panel_force_off) == 0 && *lit == 0);
    dark_calls = panel_cb_calls;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 0 && panel_cb_calls == dark_calls);
    CHECK(send_packet(in_blank, sizeof in_blank) == 0 && *lit == 0 && panel_cb_calls == dark_calls);
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 1);

    cfw_work_mode(5);
    state[FW_STATE_WORK_MODE] = 5;
    dark_calls = panel_cb_calls;
    CHECK(*lit == 0 && send_packet(dshow0, sizeof dshow0) == 0 && *lit == 0 && panel_cb_calls == dark_calls);
    state[FW_STATE_WORK_MODE] = 3;
    host_wear_word = 55;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 0 && panel_cb_calls == dark_calls);
    host_wear_word = 40;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 0 && panel_cb_calls == dark_calls);
    host_wear_word = 56;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 1);

    CHECK(send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 0; i < CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    CHECK(*lit == 0 && wake_in->blanked == 1);
    dark_calls = panel_cb_calls;
    cfw_stock_event(6, 0, 0);
    host_wear_word = 53;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 0 && panel_cb_calls == dark_calls);
    host_wear_word = 55;
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 1);

    uint8_t in_blank_no_wear[] = { 0xF0, 0x30, 0xE0 };
    host_wear_word = 66;
    CHECK(send_packet(in_blank_no_wear, sizeof in_blank_no_wear) == 0 && send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 0; i < CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    CHECK(*lit == 0 && state[FW_STATE_WEAR_DETECT] == 0);
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 1 && state[FW_STATE_WEAR_DETECT] == 0);
    CHECK(send_packet(in_blank, sizeof in_blank) == 0);
    cfw_work_mode_tick();
    CHECK(*lit == 1 && state[FW_STATE_WEAR_DETECT] == 1);

    CHECK(send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 0; i < CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    CHECK(*lit == 0);
    uint8_t stream_show[] = { 0xF0, 0x10, 0x00, 0x03, 9, 0, 0, 0, 0x21, 6, 0, 0x03, 2, 1, 0, 4, 0 };
    uint16_t stream_crc = cfw_crc16(stream_show + 8, 9);
    stream_show[6] = (uint8_t)stream_crc; stream_show[7] = (uint8_t)(stream_crc >> 8);
    CHECK(send_packet(stream_show, sizeof stream_show) == 0 && last_reply[1] == 0x10 && last_reply[2] == CFW_PANEL_OFF && last_reply[4] == 1);
    CHECK(cfw_objects()->shown_count == 2 && *lit == 1);
    cfw_display_tick(state, 0x10, 0, 2);

    CHECK(put_rect(60, 100, 20, 40, 10, 15) && send_packet(dhide, sizeof dhide) == 0);
    for (unsigned i = 0; i < CFW_BLANK_TICKS; i++) cfw_work_mode_tick();
    uint8_t slide[] = { 0xF0, 0x25, 33, 1, 60, 0, 0x01, 0x00, 10, 0, 200, 0 };
    CHECK(send_packet(slide, sizeof slide) == 0 && last_reply[2] == CFW_OK && *lit == 0);
    uint8_t show_slide[] = { 0xF0, 0x21, 0x03, 1, 60, 0 };
    panel_wake_cost_ticks = 80u * 32768u / 1000u;
    CHECK(send_packet(show_slide, sizeof show_slide) == 0 && *lit == 1);
    cfw_work_mode_tick();
    panel_wake_cost_ticks = 0;
    const cfw_obj *slider = cfw_obj_find(cfw_objects(), 60);
    frame_cost_ticks = 120u * 32768u / 1000u;
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(frame_cost_ticks == 0 && slider->p[0] >= 109 && slider->p[0] <= 111);
    cfw_display_tick(state, 0x10, 0, 2);
    CHECK(slider->p[0] >= 109 && slider->p[0] <= 112);
    int slide_ticks = 2;
    while (cfw_animation()->active && slide_ticks < 40) {
        cfw_display_tick(state, 0x10, 0, 2);
        slide_ticks++;
    }
    CHECK(slide_ticks >= 10 && slide_ticks <= 12 && slider->p[0] == 200);
    CHECK(panel_cache[(top + 20) * 320 + 100] == 0xFF && panel_cache[(top + 20) * 320 + 99] == 0 && panel_cache[(top + 20) * 320 + 119] == 0xFF);

    CHECK(put_rect(60, 100, 20, 40, 10, 15) && put_rect(61, 400, 300, 60, 12, 15) && put_rect(62, 300, 150, 10, 10, 15));
    uint8_t show_bands[] = { 0xF0, 0x21, 0x03, 3, 60, 0, 61, 0, 62, 0 };
    CHECK(send_packet(show_bands, sizeof show_bands) == 0 && last_reply[2] == CFW_OK);
    uint8_t two_glides[] = { 0xF0, 0x25, 33, 2, 60, 0, 0x01, 0x00, 4, 0, 140, 0, 61, 0, 0x01, 0x00, 4, 0, 0xB8, 0x01 };
    CHECK(send_packet(two_glides, sizeof two_glides) == 0 && last_reply[2] == CFW_OK);
    reflash_calls = 0; pushes_logged = 0;
    reflash_cost_ticks = 36; row_cost_ticks = 8;
    cfw_display_tick(state, 0x10, 0, 2);
    reflash_cost_ticks = 0; row_cost_ticks = 0;
    CHECK(reflash_calls == 2 && pushed(100, 150, top + 20, top + 29) && pushed(400, 470, top + 300, top + 311));
    CHECK(send_packet(astate, sizeof astate) == 0 && last_reply[13] >= 6 && last_reply[13] <= 8 && last_reply[14] == 0);
    CHECK(panel_cache[(top + 20) * 320 + 54] == 0 && panel_cache[(top + 20) * 320 + 55] == 0xFF && panel_cache[(top + 20) * 320 + 74] == 0xFF);
    CHECK(panel_cache[(top + 300) * 320 + 204] == 0 && panel_cache[(top + 300) * 320 + 205] == 0xFF && panel_cache[(top + 311) * 320 + 234] == 0xFF);
    CHECK(panel_cache[(top + 150) * 320 + 150] == 0xFF && dirty_matches_full());
    for (int i = 0; i < 3; i++) cfw_display_tick(state, 0x10, 0, 2);
    CHECK(!cfw_animation()->active && slider->p[0] == 140 && dirty_matches_full());

    CHECK(put_rect(63, 200, 38, 20, 10, 15));
    uint8_t show_near[] = { 0xF0, 0x21, 0x03, 2, 60, 0, 63, 0 };
    CHECK(send_packet(show_near, sizeof show_near) == 0 && last_reply[2] == CFW_OK);
    uint8_t dim_two[] = { 0xF0, 0x25, 0, 2, 60, 0, 0x00, 0x01, 0, 0, 9, 0, 63, 0, 0x00, 0x01, 0, 0, 9, 0 };
    reflash_calls = 0; pushes_logged = 0;
    CHECK(send_packet(dim_two, sizeof dim_two) == 0 && last_reply[2] == CFW_OK && reflash_calls == 1 && pushed(140, 220, top + 20, top + 47));
    CHECK(put_rect(63, 200, 39, 20, 10, 9) && send_packet(show_near, sizeof show_near) == 0);
    dim_two[10] = 15; dim_two[18] = 15;
    reflash_calls = 0; pushes_logged = 0;
    CHECK(send_packet(dim_two, sizeof dim_two) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2);
    CHECK(pushed(140, 180, top + 20, top + 29) && pushed(200, 220, top + 39, top + 48) && dirty_matches_full());

    const int far_rows[] = { 0, 30, 60, 90, 120, 150, 180, 300, 215 };
    uint8_t show_far[4 + 2 * 9] = { 0xF0, 0x21, 0x03, 9 };
    uint8_t dim_far[4 + 8 * 9] = { 0xF0, 0x25, 0, 9 };
    for (int i = 0; i < 9; i++) {
        CHECK(put_rect(64 + i, 40 * i, far_rows[i], 20, 10, 15));
        show_far[4 + 2 * i] = (uint8_t)(64 + i); show_far[5 + 2 * i] = 0;
        uint8_t entry[8] = { (uint8_t)(64 + i), 0, 0x00, 0x01, 0, 0, 9, 0 };
        memcpy(dim_far + 4 + 8 * i, entry, sizeof entry);
    }
    CHECK(send_packet(show_far, sizeof show_far) == 0 && last_reply[2] == CFW_OK);
    reflash_calls = 0; pushes_logged = 0;
    CHECK(send_packet(dim_far, sizeof dim_far) == 0 && last_reply[2] == CFW_OK && reflash_calls == 8);
    for (int i = 0; i < 6; i++) CHECK(pushed(40 * i, 40 * i + 20, top + 30 * i, top + 30 * i + 9));
    CHECK(pushed(240, 340, top + 180, top + 224) && pushed(280, 300, top + 300, top + 309) && dirty_matches_full());
    uint8_t no_box[] = { 0xF0, 0x20, 73, 0, 1, 0, 0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0xE7, 0x03, 15, 0, 0 };
    CHECK(send_packet(no_box, sizeof no_box) == 0 && last_reply[2] == CFW_OK);
    uint8_t dim_whole[] = { 0xF0, 0x25, 0, 2, 64, 0, 0x00, 0x01, 0, 0, 15, 0, 73, 0, 0x00, 0x01, 0, 0, 9, 0 };
    reflash_calls = 0; pushes_logged = 0;
    CHECK(send_packet(dim_whole, sizeof dim_whole) == 0 && last_reply[2] == CFW_OK && reflash_calls == 2);
    CHECK(pushed(0, 640, top, top + 199) && pushed(0, 640, top + 200, top + 379));
    for (int i = 0; i < 14; i++) {
        uint8_t drop[] = { 0xF0, 0x24, 1, (uint8_t)(60 + i), 0 };
        CHECK(send_packet(drop, sizeof drop) == 0 && last_reply[2] == CFW_OK);
    }
    uint8_t show_wander[4 + 2 * 12] = { 0xF0, 0x21, 0x03, 12 };
    for (int i = 0; i < 12; i++) {
        CHECK(put_rect(80 + i, 50 * i, 30 * i, 40, 12, 15));
        show_wander[4 + 2 * i] = (uint8_t)(80 + i); show_wander[5 + 2 * i] = 0;
    }
    CHECK(send_packet(show_wander, sizeof show_wander) == 0 && last_reply[2] == CFW_OK);
    uint32_t wander_seed = 61;
    int wander_mismatches = 0, wander_refused = 0;
    for (int round = 0; round < 60; round++) {
        uint8_t wander[4 + 3 * 10] = { 0xF0, 0x25, 33, 3 };
        for (int k = 0; k < 3; k++) {
            wander_seed = wander_seed * 1664525u + 1013904223u;
            int x = (int)((wander_seed >> 12) % 640) - 20, y = (int)((wander_seed >> 22) % 380) - 10;
            uint8_t entry[10] = { (uint8_t)(80 + (wander_seed >> 8) % 12), 0, 0x03, 0x00, (uint8_t)(1 + (wander_seed >> 4) % 4), 0,
                                  (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8) };
            memcpy(wander + 4 + 10 * k, entry, sizeof entry);
        }
        if (send_packet(wander, sizeof wander) != 0 || last_reply[2] != CFW_OK) wander_refused++;
        for (int tick = 0; tick < 3; tick++) {
            cfw_display_tick(state, 0x10, 0, 2);
            if (!dirty_matches_full()) wander_mismatches++;
        }
    }
    CHECK(wander_refused == 0 && wander_mismatches == 0);
    for (int i = 0; i < 12; i++) {
        uint8_t drop[] = { 0xF0, 0x24, 1, (uint8_t)(80 + i), 0 };
        CHECK(send_packet(drop, sizeof drop) == 0 && last_reply[2] == CFW_OK);
    }
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && last_reply[2] == CFW_OK && *lit == 1);

    CHECK(send_packet(in_release, sizeof in_release) == 0);
    host_wear_word = 66;
    cfw_mic *mic = cfw_mic_state();
    uint16_t mic_stops = mic->stops;
    CHECK(send_packet(imu_forever, sizeof imu_forever) == 0 && last_reply[3] == 1);
    mic->recording = 1; host_mic_mode = 0;
    host_ancs_conn = 0;
    cfw_work_mode_tick();
    CHECK(mic->recording == 0 && host_mic_mode == 1 && mic->stops == mic_stops + 1);
    CHECK(!cfw_imu_state()->active && !cfw_imu_state()->remaining);
    mic->stops = mic_stops;
    for (unsigned i = 2; i < CFW_LINK_TICKS; i++) cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 1 && cfw_objects()->shown_count == 2);
    cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 0 && cfw_objects()->shown_count == 0);
    for (unsigned i = 0; i < 200; i++) cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 0 && cfw_input_state()->idle_ticks == 255);
    CHECK(send_packet(dshow0, sizeof dshow0) == 0 && *lit == 0 && cfw_objects()->shown_count == 2);
    host_ancs_conn = &host_ancs_conn_object;
    cfw_work_mode_tick();
    CHECK(*(int *)(panel + FW_PANEL_POWERED) == 1 && cfw_input_state()->idle_ticks == 0);
    for (int i = 0; i < 8; i++) { cfw_work_mode_tick(); cfw_display_tick(state, 0x10, 0, 2); }
    CHECK(send_packet(clear_all, sizeof clear_all) == 0);

    guards_intact();
    CHECK(host_unlocked_pushes == 0 && host_lcd_depth == 0);
    printf(failures ? "FAILED (%d)\n" : "OK\n", failures);
    return failures != 0;
}
