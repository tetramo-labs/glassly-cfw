#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cfw.h"

static customCfwContext g_ctx;
customCfwContext *cfw_ctx_peek(void) { return &g_ctx; }
int cfw_uplink_push(customCfwContext *ctx, const uint8_t *data, uint8_t len) { (void)ctx; (void)data; (void)len; return 1; }
void cfw_sensor_acquire(customCfwContext *ctx, uint8_t user) { ctx->sensor_users |= user; ctx->sensor_started = 1; }
void cfw_sensor_release(customCfwContext *ctx, uint8_t user) { ctx->sensor_users &= (uint8_t)~user; }

#include "compass.c"

static void face(double degrees, double magnet_ut) {
    double r = degrees * M_PI / 180.0;
    int32_t a[3] = { 1000, 0, 0 }, g[3] = { 0, 0, 0 };
    int32_t m[3] = {
        (int32_t)lround((80.0 - 45.0) * 100),
        (int32_t)lround((-60.0 + 20.0 * cos(r) + magnet_ut) * 100),
        (int32_t)lround((35.0 + 20.0 * sin(r)) * 100),
    };
    for (int i = 0; i < 40; i++) cfw_compass_sample(&g_ctx, a, g, m);
}

static void turn_around(void) {
    for (int d = 0; d <= 360; d += 5) face(d, 0);
}

static int expect(const char *what, int heading, int accuracy) {
    int off = abs((int)g_ctx.compass_heading - heading);
    if (off > 1800) off = 3600 - off;
    int good = g_ctx.compass_accuracy == accuracy && (heading < 0 || off <= 20);
    printf("%s: heading %.1f accuracy %u %s\n", what, g_ctx.compass_heading / 10.0, g_ctx.compass_accuracy, good ? "ok" : "WRONG");
    return !good;
}

static int calibration_test(void) {
    int bad = 0;
    memset(&g_ctx, 0, sizeof g_ctx);
    cfw_compass_control(&g_ctx, 1);
    face(90, 0);
    bad += expect("before looking around", -1, 0);
    turn_around();
    face(90, 0);
    bad += expect("east after a full turn", 900, 2);

    cfw_compass_control(&g_ctx, 0);
    cfw_compass_control(&g_ctx, 1);
    face(180, 0);
    bad += expect("south right after a restart", 1800, 2);

    face(180, 200);
    bad += expect("next to a magnet", -1, 0);
    face(180, 0);
    bad += expect("magnet taken away", -1, 0);
    turn_around();
    face(270, 0);
    bad += expect("west after another turn", 2700, 2);
    return bad;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "calibration")) return calibration_test();
    if (argc > 1 && !strcmp(argv[1], "atan2")) {
        double worst = 0;
        for (int y = -3000; y <= 3000; y += 37)
            for (int x = -3000; x <= 3000; x += 41) {
                if (!x && !y) continue;
                double want = fmod(atan2(y, x) * 1800.0 / M_PI + 3600.0, 3600.0);
                double got = cp_atan2_deci(y, x);
                double d = fabs(got - want); if (d > 1800) d = 3600 - d;
                if (d > worst) worst = d;
            }
        printf("atan2: worst error %.1f deci-degrees %s\n", worst, worst <= 5 ? "ok" : "TOO LARGE");
        return worst <= 5 ? 0 : 1;
    }
    g_ctx.compass_mode = 2;
    g_ctx.compass_axes = argc > 1 ? (uint8_t)strtoul(argv[1], NULL, 0) : 0;
    char line[512];
    int n = 0;
    while (fgets(line, sizeof line, stdin)) {
        char *p = strstr(line, "compass raw a=(");
        if (!p) continue;
        int32_t a[3], g[3], m[3];
        if (sscanf(p, "compass raw a=(%d,%d,%d)/1000 g=(%d,%d,%d)/100 m=(%d,%d,%d)/100", &a[0], &a[1], &a[2], &g[0], &g[1], &g[2], &m[0], &m[1], &m[2]) != 9) continue;
        cfw_compass_sample(&g_ctx, a, g, m);
        printf("%.12s heading %5.1f accuracy %u  g=(%d,%d,%d)\n", line, g_ctx.compass_heading / 10.0, g_ctx.compass_accuracy, g[0], g[1], g[2]);
        n++;
    }
    fprintf(stderr, "%d records\n", n);
    return n ? 0 : 1;
}
