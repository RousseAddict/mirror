// mirror-cli — test host (synthetic screen) and test client for libmirror.
//
//   mirror-cli host <datadir> [-p port] [-fps n] [-pin] [-password pw]
//       synthetic 640x960 animated screen; -pin opens a pairing window and prints the PIN
//   mirror-cli connect <datadir> <addr> [-p port] (-pin PIN | -password PW [-remember] | -trusted ID)
//       [-frames n] [-png out.png] [-tap x,y]... [-text "utf8"]... [-home] [-wakehome] [-hold ms]
//       (-text: \b = delete backward, \n = return)
//       pairs or reconnects, receives n frames (default 3), writes the screen as PNG, sends input
//   mirror-cli hosts <datadir>       saved hosts
#define OPENSSL_SUPPRESS_DEPRECATED 1
#include "mirror/client.h"
#include "mirror/conn.h"
#include "mirror/crypto.h"
#include "mirror/host.h"
#include "mirror/proto.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

static int write_png(const char *path, const uint8_t *fb, int w, int h, size_t st) {
    CFDataRef d = CFDataCreate(NULL, fb, (CFIndex)(st * h));
    CGDataProviderRef p = CGDataProviderCreateWithCFData(d);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGImageRef img = CGImageCreate(w, h, 8, 32, st, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, p,
                                   NULL, false, kCGRenderingIntentDefault);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
    CGImageDestinationAddImage(dst, img, NULL);
    int ok = CGImageDestinationFinalize(dst);
    CFRelease(dst); CFRelease(url); CGImageRelease(img); CGColorSpaceRelease(cs); CGDataProviderRelease(p); CFRelease(d);
    return ok ? 0 : -1;
}

// ---------------------------------------------------------------- synthetic host
#define SW 640
#define SH 960
static uint8_t g_fb[SW * SH * 4];
static int grab(void *ctx, const uint8_t **px, size_t *st) {
    static int t;
    t++;
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            uint8_t *p = g_fb + ((size_t)y * SW + x) * 4;
            int bar = (y / 120) % 2;
            p[0] = bar ? 230 : 40; p[1] = bar ? 230 : 40; p[2] = bar ? 230 : 40; p[3] = 255;
            if (y > 400 && y < 560 && x > ((t * 8) % (SW - 80)) && x < ((t * 8) % (SW - 80)) + 80) { p[0] = 0; p[1] = 0; p[2] = 255; }
        }
    *px = g_fb;
    *st = SW * 4;
    return 0;
}
static void input(void *ctx, uint8_t type, const uint8_t *p, uint32_t n) {
    if (type == M_TOUCH && n >= 5) printf("input: touch phase=%d x=%.3f y=%.3f\n", p[0], ((p[1] << 8) | p[2]) / 65535.0, ((p[3] << 8) | p[4]) / 65535.0);
    else if (n >= 1) printf("input: type=%d code=%d\n", type, p[0]);
    fflush(stdout);
}
static void session(void *ctx, int on, const char *client, int role) { printf("session %s: %s role=%d\n", on ? "start" : "end", client, role); fflush(stdout); }

typedef struct { mhost *h; int fd; mhost_io *io; } job;
static void *serve(void *a) { job *j = a; mhost_serve(j->h, j->fd, j->io); free(j); return NULL; }

static int cmd_host(int argc, char **argv) {
    const char *dir = argv[2];
    int port = M_PORT, fps = 10, pin = 0;
    const char *pw = NULL;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-fps") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-pin")) pin = 1;
        else if (!strcmp(argv[i], "-password") && i + 1 < argc) pw = argv[++i];
    }
    mhost *h = mhost_open(dir, "mirror-cli host");
    if (!h) { fprintf(stderr, "cannot open host state in %s\n", dir); return 1; }
    char sh[10], st[256];
    mfp_short(mhost_fp(h), sh);
    if (pw) mhost_password_set(h, pw);
    if (pin) { char p[7]; mhost_pair_open(h, p); printf("PIN %s (120 s)\n", p); }
    mhost_status(h, st, sizeof st);
    printf("host %s\n", st);
    int lfd = mnet_listen(port, 0);
    if (lfd < 0) { perror("listen"); return 1; }
    printf("listening on %d\n", port);
    fflush(stdout);
    static mhost_io io = {NULL, SW, SH, 10, "mirror-cli", "synthetic", grab, input, session};
    io.fps = fps;
    for (;;) {
        int fd = accept(lfd, NULL, NULL);
        if (fd < 0) continue;
        job *j = malloc(sizeof *j);
        j->h = h; j->fd = fd; j->io = &io;
        pthread_t t;
        pthread_create(&t, NULL, serve, j);
        pthread_detach(t);
    }
}

// ---------------------------------------------------------------- client
typedef struct {
    mclient *c;
    int want, got;
    const char *png;
    double taps[16][2];
    int ntaps, home, wakehome, hold_ms;
    const char *texts[8];
    int ntexts, stats;
    uint64_t t0;
} cctx;

static void *inputs(void *a) {
    cctx *x = a;
    usleep(800 * 1000);
    if (x->wakehome) { mclient_intent(x->c, M_INTENT_WAKE_HOME); printf("sent wake+home intent\n"); usleep(1500 * 1000); }
    for (int i = 0; i < x->ntaps; i++) {
        mclient_touch(x->c, M_PHASE_DOWN, x->taps[i][0], x->taps[i][1]);
        usleep(60 * 1000);
        mclient_touch(x->c, M_PHASE_UP, x->taps[i][0], x->taps[i][1]);
        printf("sent tap %.3f,%.3f\n", x->taps[i][0], x->taps[i][1]);
        usleep(1500 * 1000);
    }
    for (int i = 0; i < x->ntexts; i++) {
        char b[M_TEXT_MAX];
        size_t n = 0;
        for (const char *p = x->texts[i]; *p && n < sizeof b; p++) {
            if (p[0] == '\\' && p[1] == 'b') { b[n++] = 0x08; p++; }
            else if (p[0] == '\\' && p[1] == 'n') { b[n++] = '\n'; p++; }
            else b[n++] = *p;
        }
        mclient_text(x->c, b, n);
        printf("sent text (%zu bytes)\n", n);
        usleep(1200 * 1000);
    }
    if (x->home) { mclient_button(x->c, M_BTN_HOME); printf("sent home\n"); usleep(1500 * 1000); }
    if (x->hold_ms && x->stats) {   // one line per second: rtt of the last ping, KB received
        uint64_t prev = 0;
        for (int ms = 0; ms < x->hold_ms; ms += 1000) {
            usleep(1000 * 1000);
            int rtt = -1;
            uint64_t rx = 0;
            mclient_stats(x->c, &rtt, &rx);
            printf("stats t=%ds rtt=%d ms rx=%llu KB/s frames=%d\n", ms / 1000 + 1, rtt,
                   (unsigned long long)((rx - prev) / 1024), x->got);
            prev = rx;
        }
    } else if (x->hold_ms) usleep((useconds_t)x->hold_ms * 1000);
    mclient_keyframe(x->c);
    usleep(1500 * 1000);
    mclient_disconnect(x->c);
    return NULL;
}

static void on_frame(void *ctx, const uint8_t *fb, int w, int h, size_t st, int dx, int dy, int dw, int dh) {
    cctx *x = ctx;
    x->got++;
    if (x->png) write_png(x->png, fb, w, h, st);
    if (x->got <= 3 || x->got % 10 == 0) {
        printf("frame %d: dirty %dx%d at %d,%d (+%llu ms)\n", x->got, dw, dh, dx, dy, (unsigned long long)(mnow_ms() - x->t0));
        fflush(stdout);
    }
    if (!x->ntaps && !x->ntexts && !x->home && !x->wakehome && !x->hold_ms && x->got >= x->want) mclient_disconnect(x->c);
}
static void on_closed(void *ctx, const char *why) { printf("closed: %s\n", why); }

static int cmd_connect(int argc, char **argv) {
    if (argc < 4) return 2;
    const char *dir = argv[2], *addr = argv[3], *secret = NULL, *trusted = NULL;
    int port = M_PORT, method = 0, remember = 0;
    static cctx x;
    x.want = 3;
    for (int i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-pin") && i + 1 < argc) { method = M_AUTH_PIN; secret = argv[++i]; }
        else if (!strcmp(argv[i], "-password") && i + 1 < argc) { method = M_AUTH_PASSWORD; secret = argv[++i]; }
        else if (!strcmp(argv[i], "-remember")) remember = 1;
        else if (!strcmp(argv[i], "-trusted") && i + 1 < argc) { method = M_AUTH_TRUSTED; trusted = argv[++i]; }
        else if (!strcmp(argv[i], "-frames") && i + 1 < argc) x.want = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-png") && i + 1 < argc) x.png = argv[++i];
        else if (!strcmp(argv[i], "-tap") && i + 1 < argc && x.ntaps < 16) {
            sscanf(argv[++i], "%lf,%lf", &x.taps[x.ntaps][0], &x.taps[x.ntaps][1]);
            x.ntaps++;
        } else if (!strcmp(argv[i], "-text") && i + 1 < argc && x.ntexts < 8) x.texts[x.ntexts++] = argv[++i];
        else if (!strcmp(argv[i], "-stats")) x.stats = 1;
        else if (!strcmp(argv[i], "-home")) x.home = 1;
        else if (!strcmp(argv[i], "-wakehome")) x.wakehome = 1;
        else if (!strcmp(argv[i], "-hold") && i + 1 < argc) x.hold_ms = atoi(argv[++i]);
    }
    if (!method) { fprintf(stderr, "need -pin, -password or -trusted\n"); return 2; }
    char name[64];
    gethostname(name, sizeof name);
    mclient *c = mclient_open(dir, name, "mirror-cli", "cli");
    if (!c) { fprintf(stderr, "cannot open client state\n"); return 1; }
    uint8_t fp[32];
    const uint8_t *expect = NULL;
    if (trusted) {
        if (mclient_saved_fp(c, trusted, fp)) { fprintf(stderr, "host %s not saved\n", trusted); return 1; }
        expect = fp;
    }
    mgrant g;
    char err[200];
    x.t0 = mnow_ms();
    int r = mclient_connect(c, addr, port, method, secret, remember, expect, &g, err, sizeof err);
    if (r) { printf("connect failed (%d): %s\n", r, err); return 1; }
    char sh[10];
    mfp_short(g.host_fp, sh);
    printf("granted: host %s \"%s\" (%s %s) fp=%s role=%d trusted=%d screen %dx%d (+%llu ms)\n", g.host_id, g.host_name,
           g.host_model, g.host_os, sh, g.role, g.trusted, g.width, g.height, (unsigned long long)(mnow_ms() - x.t0));
    fflush(stdout);
    x.c = c;
    pthread_t t;
    if (x.ntaps || x.ntexts || x.home || x.wakehome || x.hold_ms) pthread_create(&t, NULL, inputs, &x);
    mclient_cb cb = {&x, on_frame, on_closed};
    mclient_run(c, &cb);
    printf("frames: %d\n", x.got);
    mclient_free(c);
    return 0;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc >= 3 && !strcmp(argv[1], "host")) return cmd_host(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "connect")) return cmd_connect(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "hosts")) {
        mclient *c = mclient_open(argv[2], "cli", "", "");
        static char buf[8192];
        if (c) { mclient_saved_hosts(c, buf, sizeof buf); fputs(buf, stdout); }
        return 0;
    }
    fprintf(stderr, "usage: see tools/mirror-cli.c\n");
    return 2;
}
