#include <stdint.h>
#include "memory.h"
#include "cfw_context.h"
#include "malloc.h"
#include "protobuf.h"

typedef void (*mic_sel_fn)(uint32_t selector);
typedef void (*mic_void_fn)(void);
typedef int  (*pcm_register_fn)(uint32_t app_id, uint32_t slot, void *cb);
typedef int  (*pcm_unregister_fn)(uint32_t app_id, uint32_t slot);
typedef void (*algo_process_fn)(const void *pcm, uint32_t length, int16_t *ssr, int16_t *angle);
typedef int  (*audio_notify_fn)(const void *buf, uint32_t len);
typedef uint32_t (*lens_side_fn2)(void);

#define FW_CODEC_MIC_INIT    ((mic_sel_fn)0x005aef33U)
#define FW_CODEC_MIC_DEINIT  ((mic_void_fn)0x005aefe3U)
#define FW_PDM_MIC_INIT      ((mic_sel_fn)0x005af049U)
#define FW_PDM_MIC_DEINIT    ((mic_void_fn)0x005af09fU)
#define FW_PCM_REGISTER      ((pcm_register_fn)0x00599501U)
#define FW_PCM_UNREGISTER    ((pcm_unregister_fn)0x00599659U)
#define FW_ALGO_PROCESS      ((algo_process_fn)0x005b1581U)
#define FW_AUDIO_NOTIFY      ((audio_notify_fn)0x0047f17dU)
#define FW_MIC_SIDE          ((lens_side_fn2)0x00465d4dU)

typedef void (*codec_ctrl_fn)(uint32_t param);
#define FW_CODEC_CTRL        ((codec_ctrl_fn)0x005599cdU)
typedef void (*codec_prep_fn)(uint32_t subtype);
#define FW_CODEC_PREP        ((codec_prep_fn)0x005599efU)
typedef void (*audm_fn)(uint32_t app_id);
#define FW_AUDM_ACQUIRE      ((audm_fn)0x0056e155U)
typedef void (*codec_pwr_step_fn)(void);
#define FW_CODEC_PWR_OFF     ((codec_pwr_step_fn)0x00598f45U)
#define FW_CODEC_PWR_ON      ((codec_pwr_step_fn)0x00598e91U)
#define FW_AUDM_RELEASE      ((audm_fn)0x0056e2e7U)
#define MIC_AUDM_APP_ID      7u
#define CODEC_ON_FLAG        ((volatile uint8_t *)0x200784e6U)
#define DMA_FRAME_COUNT      ((volatile uint32_t *)0x20077eacU)
#define CODEC_I2S_INIT       ((volatile uint8_t *)0x20078446U)
#define CODEC_POWER_ON       ((volatile uint8_t *)0x20078445U)
#define AUDIO_SYNC_FLAG      ((volatile uint8_t *)0x200784c6U)
#define AUDIO_APP_SLOTS      ((volatile uint8_t *)0x200773f8U)
#define AUDIO_APP_SLOT_CFW   7u
#define BLE_CONN_CTX_PTR     ((volatile uint32_t *)0x200775f8U)
#define BLE_FAST_MODE_FLAG   ((volatile uint8_t *)0x20078411U)
#ifndef BLE_MODE_FAST
#define BLE_MODE_FAST        0xA3u
#endif
#define BLE_REQ_MODE_LAST    ((volatile uint8_t *)0x2000550bU)
#define BLE_MODE_ACCEPTED    ((volatile uint8_t *)0x2000550cU)
#define BLE_MODE_DEFERRED    ((volatile uint8_t *)0x2000550fU)
#define BLE_MODE_SETTER      ((volatile uint8_t *)0x2000550dU)
#define BLE_FAST_BUDGET_MASK ((volatile uint8_t *)0x20078410U)
#define BLE_REQ_PENDING      ((volatile uint8_t *)0x20078413U)
#define BLE_REQ_COUNTER      ((volatile uint32_t *)0x200775fcU)
typedef void (*conn_speed_fn)(uint32_t auto_slow);
#define FW_CONN_FAST         ((conn_speed_fn)0x0047d6cdU)
typedef void (*dm_set_phy_fn)(uint8_t conn_id, uint8_t all_phys, uint8_t tx_phys, uint8_t rx_phys, uint16_t phy_options);
#define FW_DM_SET_PHY        ((dm_set_phy_fn)0x004df155U)
#define PHONE_CONN_OBJ_PTR   ((volatile uint32_t *)0x200775d4U)
// external(Even G2 firmware): the BLE queue silently drops streaming messages past half of its 150 entries and still returns success.
#define BLE_MSGTX_CTRL       ((volatile uint32_t *)0x20004f14U)
#define BLE_QUEUE_DEPTH_OFF  0x38u
#define RELAY_NOTIFY_MAX_DEPTH 48u
static uint32_t ble_notify_queue_depth(void) {
    uint32_t h = BLE_MSGTX_CTRL[3];
    if ((h >> 24) != 0x20u) return 0u;
    return *(volatile uint32_t *)(h + BLE_QUEUE_DEPTH_OFF);
}
// external(Even G2 firmware): the host never raises its TX octets, so a notify leaves as 27-byte PDUs.
typedef void (*hci_set_data_len_fn)(uint16_t handle, uint16_t tx_octets, uint16_t tx_time);
typedef void *(*dm_conn_ccb_fn)(uint8_t conn_id);
#define FW_HCI_LE_SET_DATA_LEN ((hci_set_data_len_fn)0x00546f53U)
#define FW_DM_CONN_CCB         ((dm_conn_ccb_fn)0x004cd9a7U)
#define DLE_TX_OCTETS          251u
#define DLE_TX_TIME_US         2120u
typedef uint32_t (*common_data_fn)(uint32_t record_id, const uint8_t *data, uint32_t len, void *entry);
#define FW_AUDM_PEER_MSG_ORIG ((common_data_fn)0x0056e6ebU)
typedef int (*peer_send_fn)(uint32_t record_id, const void *buf, uint32_t len, uint32_t opt);
#define FW_PEER_SEND         ((peer_send_fn)0x0046ad9dU)
typedef int (*lc3_encode_fn)(const void *pcm, uint32_t bytes, void *out, int32_t *written, void *ctx);
#define FW_LC3_ENCODE_MONO   ((lc3_encode_fn)0x005992c9U)
static int relay_on(const customCfwContext *ctx);
static void relay_tap(customCfwContext *ctx, const void *pcm, uint32_t bytes);

#define MIC_CONTROL_FIELD    103u
#define MIC_STATUS_FIELD     104u
#define MIC_PROTO_VERSION    1u
#define MIC_OP_CONFIGURE     1u
#define MIC_OP_QUERY         2u
#define MIC_OP_STOP          3u
#define MIC_OP_RENEW         4u

#define MIC_SRC_CODEC        0u
#define MIC_SRC_PDM          1u
#define MIC_CODEC_LC3        0u
#define MIC_CODEC_RAW        1u
#define MIC_FLAG_BEAMFORM    0x01u
#define MIC_FLAG_ARM_HW      0x02u
#define MIC_FLAG_MGR_CTRL    0x04u
#define MIC_FLAG_PHY_2M      0x08u
#define MIC_FLAG_RIGHT_DEAF  0x10u
#define MIC_FLAG_DLE         0x80u
#define MIC_FLAG_WE_POWERED    0x40u
#define MIC_FLAG_UNREG_PENDING 0x20u
#define MIC_FLAG_PUBLIC_MASK   (MIC_FLAG_BEAMFORM | MIC_FLAG_ARM_HW | MIC_FLAG_MGR_CTRL | MIC_FLAG_PHY_2M | MIC_FLAG_RIGHT_DEAF | MIC_FLAG_DLE)
#define MIC_STREAM_TRUNC     0x80u
#define MIC_CODEC_ADPCM      2u
#define MIC_ADPCM_RATE_100HZ 80u
#define MIC_ADPCM_FULL_RATE_100HZ 160u
#define MIC_ADPCM_MAX_SAMPLES 200u
#define MIC_STREAM_SLICE_SHIFT 4u
#define MIC_STREAM_SLICE_MASK  0x30u
#define MIC_STREAM_MORE        0x08u
#define MIC_MAX_SLICES         4u
// external(Even G2 firmware): the left temple drops every settings reply, so only the stream frame can name its side.
#define MIC_STREAM_LEFT        0x40u

#define MIC_RATE_MIN_100HZ   80u
#define MIC_RATE_MAX_100HZ   480u
#define MIC_RATE_DEFAULT     160u
#define MIC_BR_MAX_100BPS    5000u
#define MIC_LEASE_MS         90000u

#define MIC_STREAM_MAGIC0    'S'
#define MIC_STREAM_MAGIC1    'M'
#define MIC_STREAM_HDR_BYTES 21u
#define MIC_STREAM_MAX_PAY   1600u
#define MIC_PCM_SLOT         0u
#define MIC_APP_ID           0x4643u
#define MIC_STOCK_OWNER_ID   0x10Bu

static uint8_t mic_popcount2(uint8_t mask) {
    return (uint8_t)((mask & 1u) + ((mask >> 1) & 1u));
}

static uint16_t mic_effective_rate(const customCfwContext *ctx) {
    return ctx->mic_rate_hz_div >= MIC_ADPCM_FULL_RATE_100HZ
        ? (uint16_t)MIC_ADPCM_FULL_RATE_100HZ : (uint16_t)MIC_ADPCM_RATE_100HZ;
}

static uint8_t mic_effective_channels(const customCfwContext *ctx) {
    if (ctx->mic_source == MIC_SRC_PDM) return 1u;
    return ctx->mic_chan_mask == 0x1u ? 1u : 2u;
}

static int mic_lease_live(const customCfwContext *ctx) {
    return ctx->mic_lease_deadline != 0 &&
           (int32_t)(ctx->mic_lease_deadline - FW_MS_TICK) > 0;
}

static const int16_t mic_ima_steps[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767 };
static const int8_t mic_ima_index_delta[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

typedef struct { int32_t predictor; int32_t index; } mic_ima_state;

static uint8_t mic_ima_encode(mic_ima_state *st, int32_t sample) {
    int32_t step = mic_ima_steps[st->index];
    int32_t diff = sample - st->predictor;
    uint8_t code = 0;
    if (diff < 0) { code = 8; diff = -diff; }
    int32_t delta = step >> 3;
    if (diff >= step) { code |= 4; diff -= step; delta += step; }
    step >>= 1;
    if (diff >= step) { code |= 2; diff -= step; delta += step; }
    step >>= 1;
    if (diff >= step) { code |= 1; delta += step; }
    st->predictor += (code & 8) ? -delta : delta;
    if (st->predictor > 32767) st->predictor = 32767;
    if (st->predictor < -32768) st->predictor = -32768;
    st->index += mic_ima_index_delta[code & 15];
    if (st->index < 0) st->index = 0;
    if (st->index > 88) st->index = 88;
    return code & 15;
}

static uint32_t mic_pack_adpcm(const int16_t *pcm, uint32_t bytes, uint8_t nch, uint8_t decim, uint32_t first, uint8_t *out, uint32_t cap) {
    uint32_t total = bytes / 2u;
    uint32_t per_ch = nch == 2u ? total / 2u : total;
    if (first >= per_ch) return 0u;
    uint32_t avail = per_ch - first;
    uint32_t out_samples = decim == 2u ? avail / 2u : avail;
    if (out_samples > MIC_ADPCM_MAX_SAMPLES) out_samples = MIC_ADPCM_MAX_SAMPLES;
    if (cap < 6u + out_samples) out_samples = cap > 6u ? cap - 6u : 0u;
    const int16_t *c0 = pcm + first;
    const int16_t *c1 = nch == 2u ? pcm + per_ch + first : pcm + first;
    mic_ima_state s0 = { c0[0], 0 }, s1 = { c1[0], 0 };
    out[0] = (uint8_t)s0.predictor; out[1] = (uint8_t)(s0.predictor >> 8); out[2] = 0;
    out[3] = (uint8_t)s1.predictor; out[4] = (uint8_t)(s1.predictor >> 8); out[5] = 0;
    for (uint32_t i = 0; i < out_samples; i++) {
        int32_t a, b;
        if (decim == 2u) {
            a = ((int32_t)c0[2u * i] + (int32_t)c0[2u * i + 1u]) >> 1;
            b = ((int32_t)c1[2u * i] + (int32_t)c1[2u * i + 1u]) >> 1;
        } else {
            a = c0[i];
            b = c1[i];
        }
        out[6u + i] = (uint8_t)(mic_ima_encode(&s0, a) | (mic_ima_encode(&s1, b) << 4));
    }
    return 6u + out_samples;
}

static void mic_finish_unregister(customCfwContext *ctx);
static int vg_lease_live(const customCfwContext *ctx, uint32_t now);
void mic_watchdog_tick(void *arg);
void mic_settle_tick(void *arg);
static void mic_complete_bringup(customCfwContext *ctx);
#define MIC_PWR_OFF_MS 100u
#define MIC_SYNC_SETTLE_MS 12000u
#define MIC_CODEC_SETTLE_MS 8000u
#define MIC_I2S_REINIT_GAP_MS 1000u
#define MIC_LEFT_EXTRA_MS 6000u

__attribute__((used, noinline)) void mic_pcm_tap(uint32_t source, const void *pcm, uint32_t bytes) {
    (void)source;
    customCfwContext *ctx = peekCustomCfwContext();
    if (!ctx) return;
    if (!ctx->mic_hw_armed) { mic_finish_unregister(ctx); return; }
    if (!ctx->mic_active || pcm == 0 || bytes == 0) return;

    if (relay_on(ctx)) { if (*CODEC_ON_FLAG) *CODEC_ON_FLAG = 0u; relay_tap(ctx, pcm, bytes); return; }   /* 2.2.10.62 */
    uint8_t nch = mic_effective_channels(ctx);
    int16_t ssr = 0, angle = 0;
    if (*CODEC_ON_FLAG) *CODEC_ON_FLAG = 0u;
    if ((ctx->mic_flags & MIC_FLAG_BEAMFORM) && nch == 2u && ctx->mic_format == 0u)
        FW_ALGO_PROCESS(pcm, bytes, &ssr, &angle);

    uint8_t decim = ctx->mic_rate_hz_div >= MIC_ADPCM_FULL_RATE_100HZ ? 1u : 2u;
    uint32_t per_ch = bytes / 2u / (nch == 2u ? 2u : 1u);
    uint32_t slice_in = MIC_ADPCM_MAX_SAMPLES * decim;
    uint32_t slices = (per_ch + slice_in - 1u) / slice_in;
    if (slices > MIC_MAX_SLICES) slices = MIC_MAX_SLICES;
    uint8_t *f = (uint8_t *)cfw_malloc(MIC_STREAM_HDR_BYTES + 6u + MIC_ADPCM_MAX_SAMPLES);
    if (!f) return;
    uint32_t tick = FW_MS_TICK;
    uint16_t rate = decim == 2u ? MIC_ADPCM_RATE_100HZ : MIC_ADPCM_FULL_RATE_100HZ;
    uint8_t side_left = FW_MIC_SIDE() == 2u ? MIC_STREAM_LEFT : 0u;
    for (uint32_t si = 0; si < slices; si++) {
        uint8_t flags = (uint8_t)(ctx->mic_flags & (MIC_FLAG_BEAMFORM | MIC_FLAG_ARM_HW));
        flags |= (uint8_t)((si << MIC_STREAM_SLICE_SHIFT) & MIC_STREAM_SLICE_MASK) | side_left;
        if (si + 1u < slices) flags |= MIC_STREAM_MORE;
        if (si + 1u == MIC_MAX_SLICES && per_ch > slices * slice_in) flags |= MIC_STREAM_TRUNC;
        uint32_t pay = mic_pack_adpcm((const int16_t *)pcm, bytes, nch, decim, si * slice_in, f + MIC_STREAM_HDR_BYTES, 6u + MIC_ADPCM_MAX_SAMPLES);
        if (pay == 0u) break;
        uint16_t seq = (uint16_t)ctx->mic_frames;
        f[0] = MIC_STREAM_MAGIC0; f[1] = MIC_STREAM_MAGIC1; f[2] = MIC_PROTO_VERSION;
        f[3] = flags;
        f[4] = (uint8_t)seq; f[5] = (uint8_t)(seq >> 8);
        f[6] = (uint8_t)tick; f[7] = (uint8_t)(tick >> 8);
        f[8] = (uint8_t)(tick >> 16); f[9] = (uint8_t)(tick >> 24);
        f[10] = nch;
        f[11] = (uint8_t)rate; f[12] = (uint8_t)(rate >> 8);
        f[13] = ctx->mic_format;
        f[14] = MIC_CODEC_ADPCM;
        f[15] = (uint8_t)angle; f[16] = (uint8_t)((uint16_t)angle >> 8);
        f[17] = (uint8_t)ssr;   f[18] = (uint8_t)((uint16_t)ssr >> 8);
        f[19] = (uint8_t)pay;   f[20] = (uint8_t)(pay >> 8);
        FW_AUDIO_NOTIFY(f, MIC_STREAM_HDR_BYTES + pay);
        ctx->mic_frames++;
        ctx->mic_last_tap_tick = FW_MS_TICK;
    }
    FW_FREE(f);
}

static unsigned char mic_link_mode(void) {
    uint32_t cx = *BLE_CONN_CTX_PTR;
    if ((cx >> 24) != 0x20u) return 0;
    return *(volatile uint8_t *)(cx + 0x1eu);
}

static void mic_request_fast_link(void) {
    FW_CONN_FAST(0u);
}

#define RELAY_RECORD_ID      0x010Cu
#define RELAY_MAGIC_AUDIO    0xA5u
#define RELAY_MAGIC_START    0xA6u
#define RELAY_MAGIC_ACK      0xA7u
#define RELAY_MAGIC_STOP     0xA8u
#define RELAY_DT_US          10000u
#define RELAY_SR_HZ          16000u
#define RELAY_FRAME_SAMPLES  160u
#define RELAY_MAX_FRAMES     5u
#define RELAY_MAX_FBYTES     80u
#define RELAY_ENC_CTX_BYTES  2720u
#define RELAY_RING_N         4u
#define RELAY_ENTRY_HDR      12u
#define RELAY_ENTRY_BYTES    (RELAY_ENTRY_HDR + 2u * RELAY_MAX_FRAMES * RELAY_MAX_FBYTES)
#define RELAY_PKT_HDR        10u
#define RELAY_OUT_BYTES      (MIC_STREAM_HDR_BYTES + 4u + 4u * RELAY_MAX_FRAMES * RELAY_MAX_FBYTES + 16u)
#define RELAY_PAIR_MAX_AGE_MS 250
#define RELAY_START_RETRY_MS 2000u
#define RELAY_START_HEARTBEAT_MS 1000u
#define MIC_STREAM_RELAY     0x04u

static inline uint32_t relay_rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline void relay_wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void relay_zero(void *p, uint32_t n) { uint8_t *b = (uint8_t *)p; while (n--) *b++ = 0; }

static int relay_on(const customCfwContext *ctx) { return ctx->mic_codec == MIC_CODEC_LC3; }

#define RELAY_NOTIFY_MAX_FBYTES 53u
static uint8_t relay_fbytes_for(const customCfwContext *ctx) {
    uint32_t br = (uint32_t)ctx->mic_bitrate_100 * 100u;
    if (br < 16000u || br > 64000u) br = 32000u;
    uint32_t fb = br / 800u;
    if (fb < 20u) fb = 20u;
    if (fb > RELAY_NOTIFY_MAX_FBYTES) fb = RELAY_NOTIFY_MAX_FBYTES;
    return (uint8_t)fb;
}

static void relay_enc_reset(customCfwContext *ctx, uint8_t fb) {
    for (unsigned c = 0; c < 2u; c++) {
        uint8_t *e = (uint8_t *)ctx->relay_enc[c];
        if (!e) continue;
        relay_zero(e, RELAY_ENC_CTX_BYTES);
        e[0] = 0u;
        relay_wr32(e + 0x04, RELAY_DT_US);
        relay_wr32(e + 0x08, RELAY_SR_HZ);
        relay_wr32(e + 0x0c, 2u);
        relay_wr32(e + 0x10, c);
        relay_wr32(e + 0x14, (uint32_t)fb * 800u);
        relay_wr32(e + 0x18, 0u);
    }
    ctx->relay_fbytes = fb;
}

static int relay_alloc(customCfwContext *ctx) {
    for (unsigned c = 0; c < 2u; c++)
        if (!ctx->relay_enc[c]) ctx->relay_enc[c] = cfw_heap13_malloc(RELAY_ENC_CTX_BYTES);
    if (!ctx->relay_ring) {
        ctx->relay_ring = (uint8_t *)cfw_heap13_malloc(RELAY_RING_N * RELAY_ENTRY_BYTES);
        if (ctx->relay_ring) relay_zero(ctx->relay_ring, RELAY_RING_N * RELAY_ENTRY_BYTES);
    }
    if (!ctx->relay_out) ctx->relay_out = (uint8_t *)cfw_heap13_malloc(RELAY_OUT_BYTES);
    return ctx->relay_enc[0] && ctx->relay_enc[1] && ctx->relay_ring && ctx->relay_out;
}

static uint32_t relay_encode_channel(customCfwContext *ctx, unsigned c, const void *pcm, uint32_t bytes, uint8_t *out) {
    uint8_t *e = (uint8_t *)ctx->relay_enc[c];
    if (!e) return 0u;
    relay_wr32(e + 0x10, c);
    int32_t written = 0;
    int r = FW_LC3_ENCODE_MONO(pcm, bytes, out, &written, e);
    uint32_t fb = ctx->relay_fbytes;
    if (r != 0 || written <= 0 || ((uint32_t)written % fb) != 0u) { ctx->relay_enc_fail++; return 0u; }
    return (uint32_t)written / fb;
}

static void relay_send_ctl(uint8_t magic, uint32_t tick, uint8_t fb) {
    uint8_t b[6];
    b[0] = magic; b[1] = fb; relay_wr32(b + 2, tick);
    customCfwContext *ctx = peekCustomCfwContext();
    int r = FW_PEER_SEND(RELAY_RECORD_ID, b, 6u, 0u);
    if (ctx) { ctx->relay_tx_ctl++; if (r == 0) ctx->relay_tx_ctl_ok++; }
}

static void relay_ring_put(customCfwContext *ctx, const uint8_t *pkt, uint32_t len) {
    if (!ctx->relay_ring || len < RELAY_PKT_HDR) return;
    uint8_t nf = pkt[7], fb = pkt[8];
    if (nf == 0u || nf > RELAY_MAX_FRAMES || fb < 20u || fb > RELAY_MAX_FBYTES) { ctx->relay_bad_len++; return; }
    if (len < RELAY_PKT_HDR + 2u * nf * fb) { ctx->relay_bad_len++; return; }
    uint32_t now = FW_MS_TICK;
    uint8_t *best = 0; uint32_t best_age = 0;
    for (unsigned i = 0; i < RELAY_RING_N; i++) {
        uint8_t *en = ctx->relay_ring + i * RELAY_ENTRY_BYTES;
        if (!en[0]) { best = en; break; }
        uint32_t age = now - relay_rd32(en + 8);
        if (!best || age > best_age) { best = en; best_age = age; }
    }
    best[0] = 0u;
    best[1] = fb; best[2] = pkt[1]; best[3] = pkt[2];
    relay_wr32(best + 4, relay_rd32(pkt + 3)); relay_wr32(best + 8, now);
    { const uint8_t *s = pkt + RELAY_PKT_HDR; uint8_t *d = best + RELAY_ENTRY_HDR; uint32_t n = 2u * nf * fb; while (n--) *d++ = *s++; }
    best[0] = nf;
    ctx->relay_rx_pkts++;
}

static uint8_t *relay_ring_take(customCfwContext *ctx, uint32_t now, int *offset_ms) {
    uint8_t *best = 0; uint32_t best_rx = 0;
    for (unsigned i = 0; i < RELAY_RING_N; i++) {
        uint8_t *en = ctx->relay_ring + i * RELAY_ENTRY_BYTES;
        if (!en[0]) continue;
        uint32_t rx = relay_rd32(en + 8);
        if ((int)(now - rx) > RELAY_PAIR_MAX_AGE_MS) { en[0] = 0u; continue; }
        if (!best || (int)(rx - best_rx) < 0) { best = en; best_rx = rx; }
    }
    if (best) *offset_ms = (int)(relay_rd32(best + 4) - now);
    return best;
}

static void relay_tap(customCfwContext *ctx, const void *pcm, uint32_t bytes) {
    if (!relay_alloc(ctx)) return;
    uint8_t fb = ctx->relay_fbytes ? ctx->relay_fbytes : relay_fbytes_for(ctx);
    if (!ctx->relay_fbytes) relay_enc_reset(ctx, fb);
    uint32_t frame_in = RELAY_FRAME_SAMPLES * 2u * 2u;
    uint32_t nf = bytes / frame_in;
    if (nf == 0u || (bytes % frame_in) != 0u) { ctx->relay_bad_len++; return; }
    if (nf > RELAY_MAX_FRAMES) { nf = RELAY_MAX_FRAMES; bytes = nf * frame_in; }
    uint32_t now = FW_MS_TICK;
    uint8_t *o = ctx->relay_out;
    if ((++ctx->relay_stat_ctr % 40u) == 0u) {
        uint8_t st[36];
        st[0] = 'R'; st[1] = 'S'; st[2] = (uint8_t)MIC_PROTO_VERSION; st[3] = (uint8_t)FW_MIC_SIDE();
        st[4] = (uint8_t)ctx->relay_rx_pkts; st[5] = (uint8_t)(ctx->relay_rx_pkts >> 8);
        st[6] = (uint8_t)ctx->relay_tx_pkts; st[7] = (uint8_t)(ctx->relay_tx_pkts >> 8);
        st[8] = (uint8_t)ctx->relay_ctl_rx; st[9] = (uint8_t)(ctx->relay_ctl_rx >> 8);
        st[10] = (uint8_t)ctx->relay_hook_calls; st[11] = (uint8_t)(ctx->relay_hook_calls >> 8);
        st[12] = (uint8_t)ctx->relay_paired; st[13] = (uint8_t)(ctx->relay_paired >> 8);
        st[14] = (uint8_t)ctx->relay_missing; st[15] = (uint8_t)(ctx->relay_missing >> 8);
        st[16] = (uint8_t)ctx->relay_enc_fail; st[17] = (uint8_t)(ctx->relay_enc_fail >> 8);
        st[18] = ctx->relay_started; st[19] = fb;
        st[20] = (uint8_t)ctx->relay_tx_ctl; st[21] = (uint8_t)(ctx->relay_tx_ctl >> 8);
        st[22] = (uint8_t)ctx->relay_tx_ctl_ok; st[23] = (uint8_t)(ctx->relay_tx_ctl_ok >> 8);
        st[24] = ctx->relay_last_rx[0]; st[25] = ctx->relay_last_rx[1];
        st[26] = ctx->relay_last_rx[2]; st[27] = ctx->relay_last_rx[3];
        st[28] = (uint8_t)ctx->relay_last_rx_len; st[29] = (uint8_t)(ctx->relay_last_rx_len >> 8);
        st[30] = (uint8_t)ctx->relay_bad_len; st[31] = (uint8_t)(ctx->relay_bad_len >> 8);
        st[32] = (uint8_t)ctx->relay_notify_skipped; st[33] = (uint8_t)(ctx->relay_notify_skipped >> 8);
        { uint32_t d = ble_notify_queue_depth(); st[34] = (uint8_t)(d > 255u ? 255u : d); }
        st[35] = (uint8_t)ctx->gate_timeouts;
        FW_AUDIO_NOTIFY(st, 36u);
    }
    if (FW_MIC_SIDE() == 1u) {
        if (!ctx->relay_started) return;
        uint8_t *d0 = o + RELAY_PKT_HDR, *d1 = d0 + nf * fb;
        if (relay_encode_channel(ctx, 0u, pcm, bytes, d0) != nf) return;
        if (relay_encode_channel(ctx, 1u, pcm, bytes, d1) != nf) return;
        o[0] = RELAY_MAGIC_AUDIO;
        o[1] = (uint8_t)ctx->relay_seq; o[2] = (uint8_t)(ctx->relay_seq >> 8);
        relay_wr32(o + 3, now + (uint32_t)ctx->relay_offset_ticks);
        o[7] = (uint8_t)nf; o[8] = fb; o[9] = 0u;
        if (FW_PEER_SEND(RELAY_RECORD_ID, o, RELAY_PKT_HDR + 2u * nf * fb, 0u) == 0) ctx->relay_tx_pkts++;
        ctx->relay_seq++;
        ctx->mic_frames++;
        ctx->mic_last_tap_tick = now;
        return;
    }
    if ((now - ctx->relay_start_tick) > RELAY_START_HEARTBEAT_MS) {
        ctx->relay_start_tick = now; relay_send_ctl(RELAY_MAGIC_START, now, fb);
    }
    uint8_t *pay = o + MIC_STREAM_HDR_BYTES;
    uint8_t *L0 = pay + 4u, *L1 = L0 + nf * fb, *R0 = L1 + nf * fb, *R1 = R0 + nf * fb;
    if (relay_encode_channel(ctx, 0u, pcm, bytes, L0) != nf) return;
    if (relay_encode_channel(ctx, 1u, pcm, bytes, L1) != nf) return;
    int off = 0; uint8_t present = 0u;
    uint8_t *en = relay_ring_take(ctx, now, &off);
    if (en && en[1] == fb && en[0] == nf) {
        const uint8_t *s = en + RELAY_ENTRY_HDR; uint32_t n = 2u * nf * fb; uint8_t *d = R0;
        while (n--) *d++ = *s++;
        en[0] = 0u; present = 1u; ctx->relay_paired++; ctx->relay_last_offset_ms = (int16_t)off;
    } else {
        relay_zero(R0, 2u * nf * fb); ctx->relay_missing++; off = 0;
    }
    if (off > 127) off = 127;
    if (off < -127) off = -127;
    for (uint32_t f = 0; f < nf; f++) {
        uint8_t nb[MIC_STREAM_HDR_BYTES + 4u + 4u * RELAY_NOTIFY_MAX_FBYTES];
        uint8_t *np = nb + MIC_STREAM_HDR_BYTES;
        np[0] = 1u; np[1] = fb; np[2] = (uint8_t)(int8_t)off; np[3] = present;
        const uint8_t *chs[4] = { L0 + f * fb, L1 + f * fb, R0 + f * fb, R1 + f * fb };
        for (unsigned c = 0; c < 4u; c++) {
            const uint8_t *sc = chs[c]; uint8_t *dc = np + 4u + (uint32_t)c * fb;
            for (uint32_t k = 0; k < fb; k++) dc[k] = sc[k];
        }
        uint32_t paylen = 4u + 4u * fb;
        uint16_t seq = (uint16_t)ctx->mic_frames;
        nb[0] = MIC_STREAM_MAGIC0; nb[1] = MIC_STREAM_MAGIC1; nb[2] = MIC_PROTO_VERSION;
        nb[3] = (uint8_t)(MIC_FLAG_ARM_HW | MIC_STREAM_LEFT | MIC_STREAM_RELAY);
        nb[4] = (uint8_t)seq; nb[5] = (uint8_t)(seq >> 8);
        relay_wr32(nb + 6, now + f * 10u);
        nb[10] = 4u;
        nb[11] = (uint8_t)MIC_RATE_DEFAULT; nb[12] = (uint8_t)(MIC_RATE_DEFAULT >> 8);
        nb[13] = 0u;
        nb[14] = MIC_CODEC_LC3;
        nb[15] = 0xFFu; nb[16] = 0x7Fu;
        nb[17] = (uint8_t)off; nb[18] = (uint8_t)((uint16_t)(int16_t)off >> 8);
        nb[19] = (uint8_t)paylen; nb[20] = (uint8_t)(paylen >> 8);
        if (ble_notify_queue_depth() >= RELAY_NOTIFY_MAX_DEPTH) ctx->relay_notify_skipped++;
        else FW_AUDIO_NOTIFY(nb, MIC_STREAM_HDR_BYTES + paylen);
        ctx->mic_frames++;
    }
    ctx->mic_last_tap_tick = now;
}

static int relay_handle_peer(customCfwContext *ctx, const uint8_t *data, uint32_t len) {
    if (!ctx || !data || len < 1u) return 0;
    uint8_t magic = data[0];
    if (magic >= RELAY_MAGIC_AUDIO && magic <= RELAY_MAGIC_STOP) ctx->relay_ctl_rx++;   /* 2.2.10.63 */
    if (magic == RELAY_MAGIC_AUDIO) {
        if (FW_MIC_SIDE() == 2u && relay_on(ctx) && ctx->mic_hw_armed) relay_ring_put(ctx, data, len);
        return 1;
    }
    if (magic == RELAY_MAGIC_START && len >= 6u) {
        if (FW_MIC_SIDE() == 1u) {
            uint8_t fb = data[1]; uint32_t left_tick = relay_rd32(data + 2); uint32_t now = FW_MS_TICK;
            if (fb < 20u || fb > RELAY_NOTIFY_MAX_FBYTES) return 1;
            if (!ctx->relay_started) {
                if (relay_alloc(ctx)) relay_enc_reset(ctx, fb);
                ctx->relay_seq = 0u; ctx->relay_started = 1u;
            }
            ctx->relay_offset_ticks = (int32_t)(left_tick - now);
            relay_send_ctl(RELAY_MAGIC_ACK, now, fb);
        }
        return 1;
    }
    if (magic == RELAY_MAGIC_ACK) {
        if (FW_MIC_SIDE() == 2u) ctx->relay_started = 1u;
        return 1;
    }
    if (magic == RELAY_MAGIC_STOP) {
        if (FW_MIC_SIDE() == 1u) ctx->relay_started = 0u;
        return 1;
    }
    return 0;
}

uint32_t mic_peer_sync_hook(uint32_t record_id, const uint8_t *data, uint32_t len, void *entry) {
    { customCfwContext *hc = peekCustomCfwContext();
      if (hc) { hc->relay_hook_calls++;
        hc->relay_last_rx_len = (uint16_t)len;
        for (unsigned i = 0; i < 4u; i++) hc->relay_last_rx[i] = (i < len && data) ? data[i] : 0u; } }   /* 2.2.10.64 */
    if (relay_handle_peer(peekCustomCfwContext(), data, len)) return 0u;
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx && (ctx->mic_flags & MIC_FLAG_ARM_HW) && (ctx->mic_flags & MIC_FLAG_RIGHT_DEAF) && ctx->mic_hw_armed) {
        int deaf = (FW_MIC_SIDE() == 2u) || (ctx->mic_last_tap_tick != 0u);
        if (deaf) { ctx->mic_peer_sync_ignored++; return 0u; }
    }
    return FW_AUDM_PEER_MSG_ORIG(record_id, data, len, entry);
}

static void mic_request_phy_2m(customCfwContext *ctx) {
    if (!(ctx->mic_flags & MIC_FLAG_PHY_2M)) return;
    uint32_t obj = *PHONE_CONN_OBJ_PTR;
    if ((obj >> 24) != 0x20u) return;
    uint8_t cid = *(volatile uint8_t *)(obj + 4u);
    if (cid == 0u || cid > 4u) return;
    FW_DM_SET_PHY(cid, 0u, 0x02u, 0x02u, 0u);
}

static void mic_request_dle(customCfwContext *ctx) {
    if (!(ctx->mic_flags & MIC_FLAG_DLE)) return;
    uint32_t obj = *PHONE_CONN_OBJ_PTR;
    if ((obj >> 24) != 0x20u) return;
    uint8_t cid = *(volatile uint8_t *)(obj + 4u);
    if (cid == 0u || cid > 4u) return;
    uint8_t *ccb = (uint8_t *)FW_DM_CONN_CCB(cid);
    if (ccb == 0) return;
    uint16_t handle = (uint16_t)(ccb[0xc] | ((uint16_t)ccb[0xd] << 8));
    if (handle == 0u || handle > 0x0effu) return;
    FW_HCI_LE_SET_DATA_LEN(handle, DLE_TX_OCTETS, DLE_TX_TIME_US);
    ctx->mic_dle_requests++;
}

static void mic_session_start(customCfwContext *ctx) {
    if (!(ctx->mic_flags & MIC_FLAG_ARM_HW)) return;
    ctx->mic_armed_tick = FW_MS_TICK;
    ctx->mic_last_tap_tick = 0u;
    mic_request_fast_link();
    mic_request_phy_2m(ctx);
    mic_request_dle(ctx);
    if (relay_on(ctx)) {                                          /* 2.2.10.62 */
        ctx->relay_started = 0u; ctx->relay_seq = 0u;
        ctx->relay_tx_pkts = ctx->relay_rx_pkts = ctx->relay_paired = ctx->relay_missing = 0u;
        ctx->relay_enc_fail = ctx->relay_bad_len = 0u; ctx->relay_last_offset_ms = 0;
        ctx->relay_ctl_rx = 0u; ctx->relay_hook_calls = 0u; ctx->relay_stat_ctr = 0u;
        ctx->relay_tx_ctl = 0u; ctx->relay_tx_ctl_ok = 0u; ctx->relay_last_rx_len = 0u;
        if (relay_alloc(ctx)) relay_enc_reset(ctx, relay_fbytes_for(ctx));
        if (FW_MIC_SIDE() == 2u) { ctx->relay_start_tick = FW_MS_TICK; relay_send_ctl(RELAY_MAGIC_START, ctx->relay_start_tick, ctx->relay_fbytes); }
    }
    if (ctx->mic_source == MIC_SRC_CODEC) {
        ctx->mic_flags &= (uint8_t)~(MIC_FLAG_WE_POWERED | MIC_FLAG_UNREG_PENDING);
        if (ctx->mic_watchdog_timer) FW_TIMER_STOP(ctx->mic_watchdog_timer);
        ctx->mic_hw_armed = 1;
        // external(Even G2 firmware): the audio manager powers the codec down once every app slot reads 0.
        if (!ctx->mic_codec_cycled) {
            ctx->mic_codec_cycled = 1u;
            { unsigned char mk[4] = { 'M','K', (unsigned char)MIC_PROTO_VERSION, (unsigned char)FW_MIC_SIDE() };
              FW_AUDIO_NOTIFY(mk, 4u); }
            if (FW_MIC_SIDE() == 2u) FW_AUDM_ACQUIRE(MIC_AUDM_APP_ID);
            ctx->mic_codec_ready_tick = FW_MS_TICK + MIC_SYNC_SETTLE_MS;
        }
        {
            uint32_t now = FW_MS_TICK;
            if (ctx->mic_codec_ready_tick && (int32_t)(ctx->mic_codec_ready_tick - now) > 0) {
                uint32_t wait = ctx->mic_codec_ready_tick - now;
                if (ctx->mic_settle_timer == 0)
                    ctx->mic_settle_timer = FW_TIMER_NEW(CFW_FN_ADDR(mic_settle_tick), 0, ctx, 0);
                if (ctx->mic_settle_timer) {
                    ctx->mic_settle_stage = 1u;
                    FW_TIMER_STOP(ctx->mic_settle_timer);
                    FW_TIMER_START(ctx->mic_settle_timer, wait ? wait : 1u);
                    ctx->mic_stage_deadline_tick = FW_MS_TICK + wait + 3000u;
                    return;
                }
            }
        }
        mic_complete_bringup(ctx);
        return;
    }
    if (ctx->mic_source == MIC_SRC_PDM) {
        FW_CODEC_MIC_DEINIT();
        FW_PDM_MIC_INIT(0);
    } else {
        FW_PDM_MIC_DEINIT();
        FW_CODEC_MIC_INIT(mic_effective_channels(ctx) == 2u ? 1u : 0u);
    }
    FW_PCM_REGISTER(MIC_STOCK_OWNER_ID, MIC_PCM_SLOT, CFW_FN_ADDR(mic_pcm_tap));
    ctx->mic_hw_armed = 1;
}

static void mic_release_stock_apps(customCfwContext *ctx) {
    for (unsigned i = 1; i < 7u; i++) {
        if (AUDIO_APP_SLOTS[i]) { FW_AUDM_RELEASE((uint32_t)i); ctx->mic_stock_releases++; }
    }
}

static void mic_complete_bringup(customCfwContext *ctx) {
    mic_release_stock_apps(ctx);
    FW_CODEC_PREP(1u);
    ctx->mic_flags |= MIC_FLAG_WE_POWERED;
    FW_CODEC_CTRL(1u);
    *CODEC_ON_FLAG = 0u;
    ctx->mic_codec_ready_tick = 0u;
    FW_PCM_REGISTER(MIC_STOCK_OWNER_ID, MIC_PCM_SLOT, CFW_FN_ADDR(mic_pcm_tap));
}

void mic_settle_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (!ctx || ctx->magic != CFW_CTX_MAGIC) return;
    if (!ctx->mic_hw_armed || !ctx->mic_active) { ctx->mic_settle_stage = 0u; return; }
    if (ctx->mic_settle_stage == 3u) {
        FW_CODEC_PWR_ON();
        ctx->mic_settle_stage = 1u;
        {
            uint32_t now = FW_MS_TICK;
            uint32_t wait = (ctx->mic_codec_ready_tick && (int32_t)(ctx->mic_codec_ready_tick - now) > 0)
                ? ctx->mic_codec_ready_tick - now : MIC_CODEC_SETTLE_MS;
            if (ctx->mic_settle_timer) { FW_TIMER_START(ctx->mic_settle_timer, wait ? wait : 1u); ctx->mic_stage_deadline_tick = FW_MS_TICK + wait + 3000u; }
        }
        return;
    }
    if (FW_MIC_SIDE() == 1u && ctx->mic_settle_stage == 1u) {
        uint32_t v = ctx->mic_bitrate_100 & 0xfu;
        if (v == 1u) {
            FW_CODEC_CTRL(0u);
            FW_CODEC_PREP(1u);
            ctx->mic_settle_stage = 2u;
            if (ctx->mic_settle_timer) { FW_TIMER_START(ctx->mic_settle_timer, MIC_CODEC_SETTLE_MS); ctx->mic_stage_deadline_tick = FW_MS_TICK + MIC_CODEC_SETTLE_MS + 3000u; }
            return;
        }
        if (v == 2u) {
            FW_CODEC_CTRL(0u);
            ctx->mic_settle_stage = 2u;
            if (ctx->mic_settle_timer) { FW_TIMER_START(ctx->mic_settle_timer, MIC_I2S_REINIT_GAP_MS); ctx->mic_stage_deadline_tick = FW_MS_TICK + MIC_I2S_REINIT_GAP_MS + 3000u; }
            return;
        }
        if (v == 3u) {
            mic_release_stock_apps(ctx);
            ctx->mic_settle_stage = 0u;
            ctx->mic_codec_ready_tick = 0u;
            ctx->mic_flags |= MIC_FLAG_WE_POWERED;
            *CODEC_ON_FLAG = 0u;
            FW_PCM_REGISTER(MIC_STOCK_OWNER_ID, MIC_PCM_SLOT, CFW_FN_ADDR(mic_pcm_tap));
            return;
        }
    }
    if (FW_MIC_SIDE() == 1u && ctx->mic_settle_stage == 2u) {
        mic_release_stock_apps(ctx);
        ctx->mic_settle_stage = 0u;
        ctx->mic_codec_ready_tick = 0u;
        ctx->mic_flags |= MIC_FLAG_WE_POWERED;
        FW_CODEC_CTRL(1u);
        *CODEC_ON_FLAG = 0u;
        FW_PCM_REGISTER(MIC_STOCK_OWNER_ID, MIC_PCM_SLOT, CFW_FN_ADDR(mic_pcm_tap));
        return;
    }
    ctx->mic_settle_stage = 0u;
    mic_complete_bringup(ctx);
}

static void mic_finish_unregister(customCfwContext *ctx) {
    if (!(ctx->mic_flags & MIC_FLAG_UNREG_PENDING)) return;
    ctx->mic_flags &= (uint8_t)~MIC_FLAG_UNREG_PENDING;
    FW_PCM_UNREGISTER(MIC_STOCK_OWNER_ID, MIC_PCM_SLOT);
}

static void mic_session_stop(customCfwContext *ctx) {
    if (!ctx->mic_hw_armed) return;
    ctx->mic_hw_armed = 0;
    if (relay_on(ctx) && FW_MIC_SIDE() == 2u) relay_send_ctl(RELAY_MAGIC_STOP, FW_MS_TICK, ctx->relay_fbytes);   /* 2.2.10.62 */
    ctx->relay_started = 0u;
    if (FW_MIC_SIDE() == 2u) FW_AUDM_RELEASE(MIC_AUDM_APP_ID);
    if (ctx->mic_settle_timer) FW_TIMER_STOP(ctx->mic_settle_timer);
    ctx->mic_settle_stage = 0u;
    if (ctx->mic_source == MIC_SRC_CODEC) {
        uint8_t busy = 0u;
        if (FW_MIC_SIDE() == 2u) for (unsigned i = 1; i < 7u; i++) busy |= AUDIO_APP_SLOTS[i];
        if ((ctx->mic_flags & MIC_FLAG_WE_POWERED) && !busy) FW_CODEC_CTRL(0u);
        ctx->mic_flags &= (uint8_t)~MIC_FLAG_WE_POWERED;
        // external(Even G2 firmware): enabling the microphone registers the stock callback in slot 0 under this owner id, so a late unregister removes it and silences the microphone.
        ctx->mic_flags |= MIC_FLAG_UNREG_PENDING;
        return;
    }
    FW_PCM_UNREGISTER(MIC_STOCK_OWNER_ID, MIC_PCM_SLOT);
    FW_CODEC_MIC_DEINIT();
    FW_PDM_MIC_DEINIT();
}

void mic_watchdog_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (!ctx || ctx->magic != CFW_CTX_MAGIC) return;
    if (!ctx->mic_hw_armed) return;
    if (mic_lease_live(ctx)) {
        uint32_t left = ctx->mic_lease_deadline - FW_MS_TICK;
        if (ctx->mic_watchdog_timer) FW_TIMER_START(ctx->mic_watchdog_timer, left ? left : 1u);
        return;
    }
    ctx->mic_lease_deadline = 0;
    mic_session_stop(ctx);
    ctx->mic_codec_cycled = 0u;
    ctx->mic_codec_ready_tick = 0u;
}

static void mic_lease_renew(customCfwContext *ctx) {
    ctx->mic_lease_deadline = FW_MS_TICK + MIC_LEASE_MS;
    if (!ctx->mic_hw_armed) return;
    if (ctx->mic_watchdog_timer == 0)
        ctx->mic_watchdog_timer = FW_TIMER_NEW(CFW_FN_ADDR(mic_watchdog_tick), 0, ctx, 0);
    if (ctx->mic_watchdog_timer) {
        FW_TIMER_STOP(ctx->mic_watchdog_timer);
        FW_TIMER_START(ctx->mic_watchdog_timer, MIC_LEASE_MS);
    }
}

static void mic_cleanup_session(void) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (!ctx) return;
    ctx->mic_lease_deadline = 0;
    mic_session_stop(ctx);
    ctx->mic_active = 0;
    ctx->mic_codec_cycled = 0u;
    ctx->mic_codec_ready_tick = 0u;
    if (ctx->mic_watchdog_timer) {
        FW_TIMER_STOP(ctx->mic_watchdog_timer);
        if (FW_TIMER_DELETE(ctx->mic_watchdog_timer) == 0) ctx->mic_watchdog_timer = 0;
    }
    if (ctx->mic_settle_timer) {
        FW_TIMER_STOP(ctx->mic_settle_timer);
        if (FW_TIMER_DELETE(ctx->mic_settle_timer) == 0) ctx->mic_settle_timer = 0;
    }
}

static unsigned mic_status_body(customCfwContext *ctx, unsigned char *body);

static void mic_send_status_notify(customCfwContext *ctx) {
    unsigned char *p = ctx->mic_notify_buf;
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0xC2; p[5] = 0x06;
    unsigned n = mic_status_body(ctx, p + 7);
    p[6] = (unsigned char)n;
    ((send_fn)FW_SEND)(1, 9, p, 7 + n);
    // external(Even G2 firmware): the left temple drops settings notifications, so its status goes out on the streaming path.
    {
        unsigned char *m = (unsigned char *)cfw_malloc(n + 10u);
        if (m) {
            for (unsigned i = 0; i < n; i++) m[i] = p[7 + i];
            uint32_t frames = *DMA_FRAME_COUNT;
            m[n + 0] = (unsigned char)frames; m[n + 1] = (unsigned char)(frames >> 8);
            m[n + 2] = (unsigned char)(frames >> 16); m[n + 3] = (unsigned char)(frames >> 24);
            m[n + 4] = *CODEC_ON_FLAG;
            m[n + 5] = *CODEC_I2S_INIT;
            m[n + 6] = *CODEC_POWER_ON;
            m[n + 7] = *AUDIO_SYNC_FLAG;
            unsigned char slots = 0u;
            for (unsigned i = 0; i < 8u; i++) if (AUDIO_APP_SLOTS[i]) slots |= (unsigned char)(1u << i);
            m[n + 8] = slots;
            m[n + 9] = (unsigned char)FW_MIC_SIDE();
            FW_AUDIO_NOTIFY(m, n + 10u);
            FW_FREE(m);
        }
    }
    {
        unsigned char *l = (unsigned char *)cfw_malloc(20u);
        if (l) {
            uint32_t cx = *BLE_CONN_CTX_PTR;
            uint16_t iv = 0, lat = 0, to = 0; unsigned char mode = 0;
            if ((cx >> 24) == 0x20u) {
                iv = *(volatile uint16_t *)(cx + 0x18u); lat = *(volatile uint16_t *)(cx + 0x1au);
                to = *(volatile uint16_t *)(cx + 0x1cu); mode = *(volatile uint8_t *)(cx + 0x1eu);
            }
            l[0] = 'M'; l[1] = 'L'; l[2] = MIC_PROTO_VERSION;
            l[3] = *BLE_FAST_MODE_FLAG;
            l[4] = (unsigned char)iv; l[5] = (unsigned char)(iv >> 8);
            l[6] = (unsigned char)lat; l[7] = (unsigned char)(lat >> 8);
            l[8] = (unsigned char)to; l[9] = (unsigned char)(to >> 8);
            l[10] = mode; l[11] = (unsigned char)FW_MIC_SIDE();
            l[12] = *BLE_REQ_MODE_LAST; l[13] = *BLE_MODE_ACCEPTED;
            l[14] = *BLE_MODE_DEFERRED; l[15] = *BLE_MODE_SETTER;
            l[16] = *BLE_FAST_BUDGET_MASK; l[17] = *BLE_REQ_PENDING;
            { uint32_t c = *BLE_REQ_COUNTER; l[18] = (unsigned char)c; l[19] = (unsigned char)(c >> 8); }
            FW_AUDIO_NOTIFY(l, 20u);
            FW_FREE(l);
        }
    }
}

void mic_apply_control(const uint8_t *data, uint32_t len) {
    if (len < 4u || data[0] != 'M' || data[1] != 'C' ||
        data[2] != MIC_PROTO_VERSION) return;
    customCfwContext *ctx = getCustomCfwContext();
    if (!ctx) return;
    uint8_t op = data[3];
    {
        uint32_t now = FW_MS_TICK;
        int stale = 0;
        if (now < ctx->mic_last_seen_tick) stale = 1;
        if (ctx->mic_hw_armed && !stale) {
            if (ctx->mic_settle_stage != 0u && ctx->mic_stage_deadline_tick
                && (int32_t)(now - ctx->mic_stage_deadline_tick) > 0) stale = 1;
            if (ctx->mic_settle_stage == 0u && (int32_t)(now - ctx->mic_armed_tick) > 20000) {
                uint32_t heard = vg_heard_tick(&ctx->volume_gate, vg_lease_live(ctx, now), ctx->mic_last_tap_tick);
                if (heard == 0u || (int32_t)(now - heard) > 3000) stale = 1;
            }
        }
        if (stale) {
            ctx->mic_recoveries++;
            ctx->mic_settle_timer = 0;
            ctx->mic_watchdog_timer = 0;
            ctx->mic_settle_stage = 0u;
            ctx->mic_hw_armed = 0;
            ctx->mic_active = 0;
            ctx->mic_lease_deadline = 0;
            ctx->mic_codec_cycled = 0u;
            ctx->mic_codec_ready_tick = 0u;
            ctx->mic_stage_deadline_tick = 0u;
            ctx->mic_flags &= (uint8_t)~(MIC_FLAG_WE_POWERED | MIC_FLAG_UNREG_PENDING);
        }
        ctx->mic_last_seen_tick = now;
    }

    if (ctx->mic_hw_armed && ctx->mic_settle_stage == 0u) mic_release_stock_apps(ctx);   /* 2.2.10.60 */
    if (op == MIC_OP_CONFIGURE) {
        if (len < 4u + 9u) return;
        const uint8_t *c = data + 4;

        if (ctx->mic_hw_armed && ctx->mic_settle_stage != 0u) {
            mic_lease_renew(ctx);
            mic_send_status_notify(ctx);
            return;
        }
        if (ctx->mic_hw_armed && ctx->mic_active) {
            uint32_t rate_c = (uint32_t)c[4] | ((uint32_t)c[5] << 8);
            uint32_t br_c = (uint32_t)c[6] | ((uint32_t)c[7] << 8);
            uint8_t src_c = c[0] > MIC_SRC_PDM ? MIC_SRC_CODEC : c[0];
            uint8_t mask_c = (c[1] & 0x03u) ? (c[1] & 0x03u) : 0x01u;
            uint8_t codec_c = c[2] > MIC_CODEC_RAW ? MIC_CODEC_LC3 : c[2];
            uint8_t fmt_c = c[3] > 2u ? 0u : c[3];
            if (rate_c < MIC_RATE_MIN_100HZ) rate_c = MIC_RATE_MIN_100HZ;
            if (rate_c > MIC_RATE_MAX_100HZ) rate_c = MIC_RATE_MAX_100HZ;
            if (br_c > MIC_BR_MAX_100BPS) br_c = MIC_BR_MAX_100BPS;
            if (src_c == ctx->mic_source && mask_c == ctx->mic_chan_mask && codec_c == ctx->mic_codec
                && fmt_c == ctx->mic_format && (uint16_t)rate_c == ctx->mic_rate_hz_div
                && (uint16_t)br_c == ctx->mic_bitrate_100
                && (c[8] & MIC_FLAG_PUBLIC_MASK) == (ctx->mic_flags & MIC_FLAG_PUBLIC_MASK)) {
                mic_lease_renew(ctx);
                mic_send_status_notify(ctx);
                return;
            }
        }

        mic_session_stop(ctx);

        ctx->mic_source    = c[0] > MIC_SRC_PDM ? MIC_SRC_CODEC : c[0];
        ctx->mic_chan_mask = c[1] & 0x03u;
        if (ctx->mic_chan_mask == 0) ctx->mic_chan_mask = 0x01u;
        ctx->mic_codec  = c[2] > MIC_CODEC_RAW ? MIC_CODEC_LC3 : c[2];
        ctx->mic_format = c[3] > 2u ? 0u : c[3];

        uint32_t rate = (uint32_t)c[4] | ((uint32_t)c[5] << 8);
        if (rate < MIC_RATE_MIN_100HZ) rate = MIC_RATE_MIN_100HZ;
        if (rate > MIC_RATE_MAX_100HZ) rate = MIC_RATE_MAX_100HZ;
        ctx->mic_rate_hz_div = (uint16_t)rate;

        uint32_t br = (uint32_t)c[6] | ((uint32_t)c[7] << 8);
        if (br > MIC_BR_MAX_100BPS) br = MIC_BR_MAX_100BPS;
        ctx->mic_bitrate_100 = (uint16_t)br;

        ctx->mic_flags    = c[8] & MIC_FLAG_PUBLIC_MASK;
        ctx->mic_channels = mic_popcount2(ctx->mic_chan_mask);
        ctx->mic_active = 1;
        ctx->mic_frames = 0;
        mic_request_dle(ctx);
        mic_session_start(ctx);
        mic_lease_renew(ctx);
        mic_send_status_notify(ctx);
    } else if (op == MIC_OP_QUERY) {
        mic_send_status_notify(ctx);
    } else if (op == MIC_OP_STOP) {
        mic_cleanup_session();
        mic_send_status_notify(ctx);
    } else if (op == MIC_OP_RENEW) {
        if (ctx->mic_hw_armed && ctx->mic_source == MIC_SRC_CODEC && !*CODEC_I2S_INIT) {
            FW_CODEC_PREP(1u);
            ctx->mic_flags |= MIC_FLAG_WE_POWERED;
            FW_CODEC_CTRL(1u);
        }
        if (ctx->mic_active) mic_lease_renew(ctx);
        if (ctx->mic_hw_armed && mic_link_mode() != BLE_MODE_FAST) mic_request_fast_link();
    }
}

static unsigned mic_status_body(customCfwContext *ctx, unsigned char *body) {
    unsigned n = 0;
    body[n++] = 'M'; body[n++] = 'C'; body[n++] = (unsigned char)MIC_PROTO_VERSION;
    body[n++] = ctx->mic_active;
    body[n++] = ctx->mic_source;
    body[n++] = ctx->mic_chan_mask;
    body[n++] = ctx->mic_codec;
    body[n++] = ctx->mic_format;
    body[n++] = (unsigned char)ctx->mic_rate_hz_div;
    body[n++] = (unsigned char)(ctx->mic_rate_hz_div >> 8);
    body[n++] = (unsigned char)ctx->mic_bitrate_100;
    body[n++] = (unsigned char)(ctx->mic_bitrate_100 >> 8);
    body[n++] = (unsigned char)(ctx->mic_flags & MIC_FLAG_PUBLIC_MASK);
    body[n++] = ctx->mic_hw_armed;
    body[n++] = (unsigned char)FW_MIC_SIDE();
    body[n++] = (unsigned char)ctx->mic_frames;
    body[n++] = (unsigned char)(ctx->mic_frames >> 8);
    body[n++] = (unsigned char)(ctx->mic_frames >> 16);
    body[n++] = (unsigned char)(ctx->mic_frames >> 24);
    uint16_t eff = mic_effective_rate(ctx);
    body[n++] = (unsigned char)eff;
    body[n++] = (unsigned char)(eff >> 8);
    return n;
}

unsigned mic_append_status(unsigned char *buf, unsigned len, unsigned capacity) {
    customCfwContext *ctx = peekCustomCfwContext();
    unsigned char body[24];
    unsigned n;
    if (ctx) {
        n = mic_status_body(ctx, body);
    } else {
        n = 0;
        body[n++] = 'M'; body[n++] = 'C'; body[n++] = (unsigned char)MIC_PROTO_VERSION;
        while (n < 21u) body[n++] = 0;
    }
    return pb_append_bytes_field(buf, len, capacity, 104u, body, n);
}
