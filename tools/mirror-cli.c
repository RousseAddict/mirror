// mirror-cli — test host (synthetic screen) and test client for libmirror.
//
//   mirror-cli host <datadir> [-p port] [-fps n] [-pin] [-password pw] [-name name] [-screen file]
//       synthetic 640x960 animated screen; -pin opens a pairing window and prints the PIN;
//       -name: the host name clients see; -screen: a fixed screen instead, raw 640x960 BGRA
//       (scripts/mac-screenshots.sh makes one from a picture)
//   mirror-cli connect <datadir> <addr> [-p port] (-pin PIN | -password PW [-remember] | -trusted ID)
//       [-frames n] [-png out.png] [-stats] [-hold ms] then input actions, run in the given order
//       ~1.5 s apart: -tap x,y  -drag x1,y1,x2,y2  -text "utf8" (\b = delete backward, \n = return)  -home  -lock
//       -wake  -unlock (= -wakehome: wake + show home/keypad)  -wait ms  -gap ms (new spacing)
//       -snap copy.png (copy of the screen so far, needs -png)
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
static uint8_t *g_screen;   // -screen: a fixed picture instead of the animation
static int grab(void *ctx, const uint8_t **px, size_t *st) {
    static int t;
    if (g_screen) {   // the picture, with one pixel's blue nudged each frame so frames keep flowing like a live screen
        memcpy(g_fb, g_screen, sizeof g_fb);
        g_fb[0] ^= (uint8_t)(++t & 1);
        *px = g_fb;
        *st = SW * 4;
        return 0;
    }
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
    else if (type == M_TEXT) {   // shown escaped: \b delete backward, \n return, \t tab
        printf("input: text \"");
        for (uint32_t i = 0; i < n; i++) {
            if (p[i] == 8) printf("\\b"); else if (p[i] == 10) printf("\\n"); else if (p[i] == 9) printf("\\t");
            else putchar(p[i]);
        }
        printf("\"\n");
    } else if (n >= 1) printf("input: type=%d code=%d\n", type, p[0]);
    fflush(stdout);
}
static void session(void *ctx, int on, const char *client, int role) { printf("session %s: %s role=%d\n", on ? "start" : "end", client, role); fflush(stdout); }

typedef struct { mhost *h; int fd; mhost_io *io; } job;
static void *serve(void *a) { job *j = a; mhost_serve(j->h, j->fd, j->io); free(j); return NULL; }

static int cmd_host(int argc, char **argv) {
    const char *dir = argv[2];
    int port = M_PORT, fps = 10, pin = 0;
    const char *pw = NULL, *name = "mirror-cli host", *screen = NULL;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-fps") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-pin")) pin = 1;
        else if (!strcmp(argv[i], "-password") && i + 1 < argc) pw = argv[++i];
        else if (!strcmp(argv[i], "-name") && i + 1 < argc) name = argv[++i];
        else if (!strcmp(argv[i], "-screen") && i + 1 < argc) screen = argv[++i];
    }
    if (screen) {
        FILE *f = fopen(screen, "rb");
        g_screen = malloc(SW * SH * 4);
        if (!f || !g_screen || fread(g_screen, 1, SW * SH * 4, f) != SW * SH * 4) {
            fprintf(stderr, "-screen: need a raw %dx%d BGRA file (%d bytes)\n", SW, SH, SW * SH * 4);
            return 1;
        }
        fclose(f);
    }
    mhost *h = mhost_open(dir, name);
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
// Input actions run in command-line order, ~1.5 s apart (-gap changes that).
enum { A_TAP, A_DRAG, A_TEXT, A_BTN, A_INTENT, A_WAIT, A_SNAP, A_GAP };
typedef struct { int kind, n; double x, y, x2, y2; const char *s; } action;
typedef struct {
    mclient *c;
    int want, got;
    const char *png;
    action acts[48];
    int nacts, hold_ms, stats;
    uint64_t t0;
} cctx;

static void copy_file(const char *from, const char *to) {
    FILE *a = fopen(from, "rb"), *b = a ? fopen(to, "wb") : NULL;
    char buf[65536];
    size_t n;
    if (a && b) while ((n = fread(buf, 1, sizeof buf, a)) > 0) fwrite(buf, 1, n, b);
    if (a) fclose(a);
    if (b) fclose(b);
}

static void *inputs(void *a) {
    cctx *x = a;
    int gap = 1500;
    usleep(800 * 1000);
    for (int i = 0; i < x->nacts; i++) {
        action *k = &x->acts[i];
        switch (k->kind) {
        case A_TAP:
            mclient_touch(x->c, M_PHASE_DOWN, k->x, k->y);
            usleep(60 * 1000);
            mclient_touch(x->c, M_PHASE_UP, k->x, k->y);
            printf("sent tap %.3f,%.3f\n", k->x, k->y);
            break;
        case A_DRAG:   // 300 ms, 18 moves
            mclient_touch(x->c, M_PHASE_DOWN, k->x, k->y);
            for (int j = 1; j <= 18; j++) {
                usleep(16 * 1000);
                mclient_touch(x->c, M_PHASE_MOVE, k->x + (k->x2 - k->x) * j / 18, k->y + (k->y2 - k->y) * j / 18);
            }
            mclient_touch(x->c, M_PHASE_UP, k->x2, k->y2);
            printf("sent drag %.3f,%.3f -> %.3f,%.3f\n", k->x, k->y, k->x2, k->y2);
            break;
        case A_TEXT: {
            char b[M_TEXT_MAX];
            size_t n = 0;
            for (const char *p = k->s; *p && n < sizeof b; p++) {
                if (p[0] == '\\' && p[1] == 'b') { b[n++] = 0x08; p++; }
                else if (p[0] == '\\' && p[1] == 'n') { b[n++] = '\n'; p++; }
                else b[n++] = *p;
            }
            mclient_text(x->c, b, n);
            printf("sent text (%zu bytes)\n", n);
            break;
        }
        case A_BTN: mclient_button(x->c, k->n); printf("sent button %d\n", k->n); break;
        case A_INTENT: mclient_intent(x->c, k->n); printf("sent intent %d\n", k->n); break;
        case A_WAIT: usleep((useconds_t)k->n * 1000); continue;
        case A_GAP: gap = k->n; continue;
        case A_SNAP: if (x->png) copy_file(x->png, k->s); printf("snap %s (frames %d)\n", k->s, x->got); continue;
        }
        usleep((useconds_t)gap * 1000);
    }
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
    if (!x->nacts && !x->hold_ms && x->got >= x->want) mclient_disconnect(x->c);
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
        else if (!strcmp(argv[i], "-stats")) x.stats = 1;
        else if (!strcmp(argv[i], "-hold") && i + 1 < argc) x.hold_ms = atoi(argv[++i]);
        else if (x.nacts >= 48) continue;
        else if (!strcmp(argv[i], "-tap") && i + 1 < argc) {
            action *k = &x.acts[x.nacts++];
            k->kind = A_TAP;
            sscanf(argv[++i], "%lf,%lf", &k->x, &k->y);
        } else if (!strcmp(argv[i], "-drag") && i + 1 < argc) {
            action *k = &x.acts[x.nacts++];
            k->kind = A_DRAG;
            sscanf(argv[++i], "%lf,%lf,%lf,%lf", &k->x, &k->y, &k->x2, &k->y2);
        } else if (!strcmp(argv[i], "-text") && i + 1 < argc) x.acts[x.nacts++] = (action){.kind = A_TEXT, .s = argv[++i]};
        else if (!strcmp(argv[i], "-home")) x.acts[x.nacts++] = (action){.kind = A_BTN, .n = M_BTN_HOME};
        else if (!strcmp(argv[i], "-lock")) x.acts[x.nacts++] = (action){.kind = A_BTN, .n = M_BTN_LOCK};
        else if (!strcmp(argv[i], "-wake")) x.acts[x.nacts++] = (action){.kind = A_INTENT, .n = M_INTENT_WAKE};
        else if (!strcmp(argv[i], "-wakehome") || !strcmp(argv[i], "-unlock"))
            x.acts[x.nacts++] = (action){.kind = A_INTENT, .n = M_INTENT_WAKE_HOME};
        else if (!strcmp(argv[i], "-wait") && i + 1 < argc) x.acts[x.nacts++] = (action){.kind = A_WAIT, .n = atoi(argv[++i])};
        else if (!strcmp(argv[i], "-gap") && i + 1 < argc) x.acts[x.nacts++] = (action){.kind = A_GAP, .n = atoi(argv[++i])};
        else if (!strcmp(argv[i], "-snap") && i + 1 < argc) x.acts[x.nacts++] = (action){.kind = A_SNAP, .s = argv[++i]};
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
    if (x.nacts || x.hold_ms) pthread_create(&t, NULL, inputs, &x);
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
