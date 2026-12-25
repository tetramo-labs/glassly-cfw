#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "volume_gate_core.h"

#define N 800u
static int16_t quiet[N], loud[N], mid[N];

static void fill_n(int16_t *buf, unsigned n, int16_t amplitude) {
    for (unsigned i = 0; i < n; i++) buf[i] = (i & 1u) ? amplitude : (int16_t)-amplitude;
}
static void fill(int16_t *buf, int16_t amplitude) { fill_n(buf, N, amplitude); }

static int feed(vg_state *s, const int16_t *pcm, uint32_t now, uint8_t *ev) {
    return vg_process(s, pcm, N, now, ev);
}

static unsigned run(vg_state *s, const int16_t *pcm, unsigned chunks, uint32_t *now,
                    unsigned counts[4]) {
    unsigned passed = 0;
    for (unsigned i = 0; i < chunks; i++) {
        uint8_t ev;
        *now += 50u;
        if (feed(s, pcm, *now, &ev)) passed++;
        assert(ev <= VG_EVENT_HEARTBEAT);
        counts[ev]++;
    }
    return passed;
}

int main(void) {
    fill(quiet, 100);
    fill(mid, 500);
    fill(loud, 3000);

    assert(vg_rms(quiet, N, 0) == 100u);
    assert(vg_rms(loud, N, 0) == 3000u);
    assert(vg_rms(quiet, 0, 0) == 0u);
    assert(vg_isqrt(0) == 0 && vg_isqrt(1) == 1 && vg_isqrt(9) == 3 && vg_isqrt(1000000) == 1000);
    {
        int16_t full[N];
        fill(full, 32767);
        assert(vg_rms(full, N, 0) == 32767u);
    }

    vg_state s;
    memset(&s, 0, sizeof s);
    uint32_t now = 1000;
    unsigned c[4];

    vg_configure(&s, 0, 1000, 3000, 2000);
    memset(c, 0, sizeof c);
    assert(run(&s, quiet, 100, &now, c) == 100);
    assert(c[VG_EVENT_OPENED] == 0 && c[VG_EVENT_CLOSED] == 0 && c[VG_EVENT_HEARTBEAT] == 0);
    assert(s.passed == 0 && s.dropped == 0);

    vg_configure(&s, 1, 1000, 3000, 2000);
    memset(c, 0, sizeof c);
    now += 5000;
    unsigned passed = run(&s, quiet, 61, &now, c);
    assert(passed == 60);
    assert(!s.open && c[VG_EVENT_CLOSED] == 1 && c[VG_EVENT_OPENED] == 0);
    assert(s.dropped == 1);

    memset(c, 0, sizeof c);
    assert(run(&s, quiet, 80, &now, c) == 0);
    assert(c[VG_EVENT_HEARTBEAT] == 2 && c[VG_EVENT_CLOSED] == 0);

    memset(c, 0, sizeof c);
    assert(run(&s, loud, 1, &now, c) == 1);
    assert(s.open && c[VG_EVENT_OPENED] == 1);
    assert(s.peak_rms == 3000 && s.last_rms == 3000);

    memset(c, 0, sizeof c);
    passed = run(&s, quiet, 70, &now, c);
    assert(passed == 59);
    assert(!s.open && c[VG_EVENT_CLOSED] == 1);

    vg_configure(&s, 1, 1000, 1000, 100);
    now += 5000;
    memset(c, 0, sizeof c);
    run(&s, quiet, 30, &now, c);
    assert(!s.open);
    memset(c, 0, sizeof c);
    for (unsigned i = 0; i < 20; i++) {
        run(&s, loud, 1, &now, c);
        run(&s, quiet, 10, &now, c);
    }
    assert(s.open && c[VG_EVENT_OPENED] == 1 && c[VG_EVENT_CLOSED] == 0);

    vg_configure(&s, 1, 500, 100, 100);
    now += 5000;
    memset(c, 0, sizeof c);
    run(&s, quiet, 10, &now, c);
    assert(!s.open);
    memset(c, 0, sizeof c);
    assert(run(&s, mid, 1, &now, c) == 1 && s.open);
    vg_configure(&s, 1, 501, 100, 100);
    now += 5000;
    memset(c, 0, sizeof c);
    run(&s, quiet, 10, &now, c);
    assert(!s.open);
    memset(c, 0, sizeof c);
    assert(run(&s, mid, 1, &now, c) == 0 && !s.open);

    vg_configure(&s, 1, 0, 100, 100);
    now += 5000;
    memset(c, 0, sizeof c);
    assert(run(&s, quiet, 100, &now, c) == 100 && s.open);

    vg_configure(&s, 1, 1000, 100, 100);
    now += 5000;
    memset(c, 0, sizeof c);
    run(&s, quiet, 10, &now, c);
    assert(!s.open);
    now += VG_SESSION_GAP_MS + 1;
    memset(c, 0, sizeof c);
    assert(run(&s, quiet, 1, &now, c) == 1 && s.open && c[VG_EVENT_OPENED] == 1);

    vg_configure(&s, 1, 1000, 1000, 100);
    now = 0xfffffff0u;
    memset(c, 0, sizeof c);
    run(&s, quiet, 40, &now, c);
    assert(!s.open && c[VG_EVENT_CLOSED] == 1);
    memset(c, 0, sizeof c);
    assert(run(&s, loud, 1, &now, c) == 1 && s.open);

    vg_configure(&s, 1, 65535, 65535, 65535);
    assert(s.threshold == 32767 && s.hold_ms == VG_MAX_HOLD_MS && s.min_open_ms == VG_MAX_OPEN_MS);

    assert(vg_config_matches(&s, 1, 65535, 65535, 65535));
    assert(vg_config_matches(&s, 1, 32767, VG_MAX_HOLD_MS, VG_MAX_OPEN_MS));
    assert(vg_config_matches(&s, 7, 40000, 61000, 62000));
    assert(!vg_config_matches(&s, 1, 32766, 65535, 65535) && !vg_config_matches(&s, 1, 65535, 59999, 65535));
    assert(!vg_config_matches(&s, 1, 65535, 65535, 59999) && !vg_config_matches(&s, 0, 65535, 65535, 65535));
    vg_configure(&s, 0, 100, 100, 100);
    assert(!vg_config_matches(&s, 0, 100, 100, 100) && !vg_config_matches(&s, 1, 100, 100, 100));

    vg_configure(&s, 1, 1000, 1000, 100);
    now = 200000;
    assert(vg_heard_tick(&s, 1, 0) == 0 && vg_heard_tick(&s, 1, 1234) == 1234);
    uint32_t tap = 0;
    for (unsigned i = 0; i < 100; i++) {
        uint8_t ev;
        now += 50u;
        if (feed(&s, quiet, now, &ev)) tap = now;
    }
    assert(!s.open && tap != 0 && now - tap > 3000u && s.last_frame_tick == now);
    assert(vg_heard_tick(&s, 1, tap) == now && vg_heard_tick(&s, 1, 0) == now);
    assert(vg_heard_tick(&s, 0, tap) == tap);
    assert(vg_heard_tick(&s, 1, now + 10u) == now + 10u);
    {
        uint8_t ev;
        now += 50u;
        assert(feed(&s, loud, now, &ev) == 1 && s.open);
        assert(vg_heard_tick(&s, 1, tap) == tap);
    }
    s.enabled = 0;
    assert(vg_heard_tick(&s, 1, tap) == tap);
    vg_configure(&s, 1, 1000, 1000, 100);
    assert(vg_heard_tick(&s, 1, tap) == tap);

    {
        static int16_t big[9000];
        fill_n(big, 9000, 2000);
        assert(vg_rms(big, 9000, 0) == 2000u);
    }

    printf("PASS: volume gate host test\n");
    return 0;
}
