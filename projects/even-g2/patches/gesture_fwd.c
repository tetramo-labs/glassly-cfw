typedef int *(*gesture_modelookup_t)(void *g);
typedef int (*gesture_sysevt_t)(int, int, int, int, int, int);
#define GESTURE_FW_MODE ((gesture_modelookup_t)0x0045decbu)
#define GESTURE_FW_SYSEVT ((gesture_sysevt_t)0x004ef959u)
#define GESTURE_UI_CTX (*(void *volatile *)0x200777fcu)
#define GESTURE_APP_EVENHUB 0xe0
#define GESTURE_ET_HEAD_UP 12
#define GESTURE_ET_RING_PRESS 14
#define GESTURE_ET_HEAD_DOWN 15
#define GESTURE_SUBTYPE_RING_PRESS 0x0du
#define GESTURE_SUBTYPE_HEAD_UP    6u
#define GESTURE_SUBTYPE_HEAD_DOWN  7u
typedef unsigned (*headup_switch_t)(void);
#define HEADUP_FW_SWITCH ((headup_switch_t)0x00467291u)

int *gesture_ring_press_mode_impl(void *ctx, const unsigned char *event)
{
    int *mode = GESTURE_FW_MODE(ctx);
    if (!event || !mode || *mode != GESTURE_APP_EVENHUB || !cfw_fb_lease_active()) return mode;
    uint32_t subtype = (uint32_t)event[2] | ((uint32_t)event[3] << 8) |
                       ((uint32_t)event[4] << 16) | ((uint32_t)event[5] << 24);
    if (subtype != GESTURE_SUBTYPE_HEAD_DOWN) power_input();
    if (event[0] == 4 && event[1] == 0 && subtype == GESTURE_SUBTYPE_RING_PRESS) {
        GESTURE_FW_SYSEVT(0, 0, 0, GESTURE_ET_RING_PRESS, 0, 4);
    } else if ((subtype == GESTURE_SUBTYPE_HEAD_UP || subtype == GESTURE_SUBTYPE_HEAD_DOWN) &&
               HEADUP_FW_SWITCH() != 0) {
        GESTURE_FW_SYSEVT(0, 0, 0, subtype == GESTURE_SUBTYPE_HEAD_UP ? GESTURE_ET_HEAD_UP
                                                                       : GESTURE_ET_HEAD_DOWN, 0, 0);
    }
    return mode;
}

__attribute__((naked)) int *gesture_ring_press_mode(void *ctx __attribute__((unused)))
{
    __asm volatile("mov r1, r6\n\tb gesture_ring_press_mode_impl");
}

__attribute__((used, noinline)) static int faceclaw_gesture_event(
    const unsigned char *event, int event_type)
{
    if (cfw_fb_lease_active() && event) {
        int *mode = GESTURE_FW_MODE(GESTURE_UI_CTX);
        if (mode && *mode == GESTURE_APP_EVENHUB) {
            GESTURE_FW_SYSEVT(0, 0, 0, event_type, 0, event[0]);
            return 1;
        }
    }
    return 0;
}

#define GESTURE_ENTRY(name, event) \
__attribute__((naked)) int name(void) { \
    __asm volatile( \
        "push {r3, lr}\n\t" \
        "mov r0, r6\n\t" \
        "movs r1, #" event "\n\t" \
        "bl faceclaw_gesture_event\n\t" \
        "cmp r0, #0\n\t" \
        "beq 1f\n\t" \
        "add sp, #8\n\t" \
        "movw r0, #0x5183\n\t" \
        "movt r0, #0x0044\n\t" \
        "bx r0\n" \
        "1:\n\t" \
        "movw r3, #0x4827\n\t" \
        "movt r3, #0x0046\n\t" \
        "blx r3\n\t" \
        "pop {r3, pc}" \
        ::: "memory"); \
}
GESTURE_ENTRY(gesture_press, "9")
GESTURE_ENTRY(gesture_release, "10")
GESTURE_ENTRY(gesture_short_long, "11")
#undef GESTURE_ENTRY

int headup_gate_impl(int stock_result, const unsigned char *message);

int headup_gate_impl(int stock_result, const unsigned char *message)
{
    if (message && stock_result == 1) {
        const unsigned char *record = *(const unsigned char *const *)(message + 8);
        if (record && record[4] != GESTURE_SUBTYPE_HEAD_DOWN) power_input();
        faceclaw_idle_input_forward(record);
    }
    return stock_result;
}

__attribute__((naked)) int headup_gate(void)
{
    __asm volatile(
        "push {r4, lr}\n\t"
        "ldr r4, [sp, #0x14]\n\t"
        "movw r0, #0xf403\n\t"
        "movt r0, #0x0046\n\t"
        "blx r0\n\t"
        "mov r1, r4\n\t"
        "bl headup_gate_impl\n\t"
        "pop {r4, pc}"
        ::: "memory");
}

#define FACECLAW_BRIDGE_RING_REPORT 3u
#define FACECLAW_BRIDGE_STABILIZER 4u

__attribute__((used, noinline)) static int faceclaw_ring_report(
    const unsigned char *report, unsigned length)
{
    if (!report || (uint16_t)length != 11 || report[0] != 0 ||
        report[1] != 9 || report[2] != 0x61 || report[3] != 0 ||
        !cfw_fb_lease_active()) return 0;
    unsigned side = FW_SIDE_ID();
    if (side == 2)
        return cfw_message_bridge_send(FACECLAW_BRIDGE_RING_REPORT,
                                      CFW_MESSAGE_LEFT, report, 11) == 0;
    if (side != 1) return 0;
    customCfwContext *ctx = faceclaw_context_if_valid();
    if (!ctx) return 0;
    unsigned event = 127;
    switch (report[4]) {
        case 0: event = 9; break;
        case 1: event = 0; break;
        case 2: event = 3; break;
        case 4: event = 1; break;
        case 5: event = 2; break;
        case 8: event = 10; break;
        case 9: event = 11; break;
        case 10: event = 14; break;
    }
    uint8_t *p = ctx->ring_notify_buf;
    p[0]=8; p[1]=2; p[2]=0x6a; p[3]=21; p[4]=0x1a; p[5]=19;
    p[6]=8; p[7]=event; p[8]=0x10; p[9]=2;
    p[10]=0xa2; p[11]=6; p[12]=12;
    p[13]='R'; p[14]='I'; p[15]=1; p[16]=1;
    p[17]=report[4]; p[18]=report[5]; p[19]=report[6]; p[20]=0;
    for (unsigned i=0; i<4; ++i) p[21+i]=report[7+i];
    ((send_fn)FW_NOTIFY_SEND)(1, 0xe0, p, 25);
    return 1;
}

__attribute__((naked)) int faceclaw_ring_receive(void)
{
    __asm volatile(
        "push {r0-r4, lr}\n\t"
        "bl faceclaw_ring_report\n\t"
        "cmp r0, #0\n\t"
        "beq 1f\n\t"
        "pop {r0-r4, lr}\n\t"
        "movs r0, #0\n\t"
        "bx lr\n"
        "1:\n\t"
        "pop {r0-r4, lr}\n\t"
        "push {r3,r4,r5,lr}\n\t"
        "sub sp, #16\n\t"
        "movw r3, #0x911f\n\t"
        "movt r3, #0x0047\n\t"
        "bx r3"
        ::: "memory");
}

uint32_t faceclaw_input_bridge_received(uint32_t app_id, const uint8_t *data,
                                        uint32_t length, uint16_t event)
{
    if (app_id == CFW_MESSAGE_SID && data && length && data[0] == FACECLAW_BRIDGE_STABILIZER)
        return cfw_stab_bridge_received(data, length);
    if (app_id != CFW_MESSAGE_SID || !data || !length ||
        data[0] != FACECLAW_BRIDGE_RING_REPORT)
        return cfw_message_bridge_received(app_id, data, length, event);
    if (length != 13) return 0xbu;
    if (data[1] != CFW_MESSAGE_LEFT) return 0xau;
    if (FW_SIDE_ID() == 1) faceclaw_ring_report(data + 2, 11);
    return 0;
}
