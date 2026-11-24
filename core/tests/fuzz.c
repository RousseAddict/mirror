// Mutation fuzzer for every parser an unauthenticated or untrusted peer can reach.
// Build with ASan/UBSan (make fuzz). No libFuzzer in Apple's CLT clang, so this is a small
// self-contained loop: random + mutated-valid inputs, deterministic seed, time budget.
//   fuzz [seconds]   (default 60)
#define OPENSSL_SUPPRESS_DEPRECATED 1
#include "mirror/buf.h"
#include "mirror/conn.h"
#include "mirror/crypto.h"
#include "mirror/host.h"
#include "mirror/proto.h"
#include "mirror/tile.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }

static void mutate(uint8_t *p, size_t *n, size_t cap) {
    int k = 1 + rnd() % 8;
    while (k--) {
        switch (rnd() % 5) {
        case 0: if (*n) p[rnd() % *n] ^= (uint8_t)(1u << (rnd() % 8)); break;
        case 1: if (*n) p[rnd() % *n] = (uint8_t)rnd(); break;
        case 2: if (*n) *n = rnd() % *n; break;                                  // truncate
        case 3: if (*n < cap) p[(*n)++] = (uint8_t)rnd(); break;                  // extend
        case 4: if (*n >= 4) { size_t i = rnd() % (*n - 3); uint32_t v = rnd() % 4 ? 0xFFFFFFFFu : rnd() % 70000; wr32(p + i, v); } break;
        }
    }
}

static void fuzz_tlv(int iters) {
    uint8_t buf[512];
    for (int it = 0; it < iters; it++) {
        mbuf b;
        mbuf_init(&b);
        tlv_u8(&b, T_WANT, 2);
        tlv_str(&b, T_NAME, "fuzz");
        tlv_u32(&b, T_KDF_M, 16384);
        size_t n = b.len < sizeof buf ? b.len : sizeof buf;
        memcpy(buf, b.p, n);
        mbuf_free(&b);
        mutate(buf, &n, sizeof buf);
        uint8_t u8; uint16_t u16; uint32_t u32; uint64_t u64; char s[32];
        const uint8_t *v; size_t vl;
        for (uint8_t t = 0; t < 10; t++) {
            tlv_find(buf, n, t, &v, &vl);
            tlv_get_u8(buf, n, t, &u8);
            tlv_get_u16(buf, n, t, &u16);
            tlv_get_u32(buf, n, t, &u32);
            tlv_get_u64(buf, n, t, &u64);
            tlv_get_str(buf, n, t, s, sizeof s);
        }
    }
}

static void fuzz_frames(int iters) {
    int w = 192, h = 128;
    size_t st = (size_t)w * 4;
    uint8_t *src = malloc(st * h), *fb = calloc(st, h);
    for (size_t i = 0; i < st * h; i++) src[i] = (uint8_t)(i * 7 + (i >> 9));
    menc *e = menc_new(w, h);
    mbuf o;
    mbuf_init(&o);
    menc_frame(e, src, st, 1, 1, &o);
    uint8_t *buf = malloc(o.len + 64);
    for (int it = 0; it < iters; it++) {
        size_t n;
        if (rnd() % 4 == 0) { n = rnd() % 200; for (size_t i = 0; i < n; i++) buf[i] = (uint8_t)rnd(); }
        else { n = o.len; memcpy(buf, o.p, n); mutate(buf, &n, o.len + 64); }
        uint32_t fid; int a, b, c, d;
        mdec_apply(fb, w, h, st, buf, (uint32_t)n, &fid, &a, &b, &c, &d);
    }
    free(buf); mbuf_free(&o); menc_free(e); free(src); free(fb);
}

// ---- sessions: real TLS to an in-process host, then hostile control messages
static uint8_t g_fb[32 * 32 * 4];
static int grab(void *c, const uint8_t **px, size_t *st) { *px = g_fb; *st = 128; return 0; }
typedef struct { mhost *h; int lfd; volatile int stop; } hctx;
static void *serve(void *a) {
    hctx *x = a;
    mhost_io io = {NULL, 32, 32, 30, "fuzz", "fuzz", grab, NULL, NULL};
    while (!x->stop) { int fd = accept(x->lfd, NULL, NULL); if (fd >= 0) mhost_serve(x->h, fd, &io); }
    return NULL;
}

static void fuzz_sessions(int iters, int port) {
    char hd[] = "/tmp/mirror-fuzz-h-XXXXXX", cd[] = "/tmp/mirror-fuzz-c-XXXXXX";
    if (!mkdtemp(hd) || !mkdtemp(cd)) return;
    hctx x = {mhost_open(hd, "fuzz"), mnet_listen(port, 1), 0};
    char pin[7];
    mhost_pair_open(x.h, pin);
    mhost_password_set(x.h, "fuzz-password");
    pthread_t t;
    pthread_create(&t, NULL, serve, &x);
    mident id;
    mident_load_or_create(&id, cd);
    SSL_CTX *ctx = mtls_ctx(0, &id);
    static const uint8_t types[] = {M_HELLO, M_AUTH_START, M_CHALLENGE, M_PROOF, M_PROOF_OK, M_GRANTED, M_ERROR, M_PING, M_BYE, 0x77};
    for (int it = 0; it < iters; it++) {
        int fd = mnet_connect("127.0.0.1", port, 2000);
        if (fd < 0) continue;
        mconn *c = mconn_new(fd, ctx, 0);
        if (mconn_handshake(c, 3000)) { mconn_free(c); continue; }
        int msgs = 1 + rnd() % 4;
        for (int m = 0; m < msgs; m++) {
            mbuf b;
            mbuf_init(&b);
            // mostly well-formed skeletons, then mutated
            tlv_u8(&b, T_WANT, (uint8_t)(1 + rnd() % 3));
            tlv_u8(&b, T_METHOD, (uint8_t)(1 + rnd() % 3));
            uint8_t big[400];
            for (int i = 0; i < 400; i++) big[i] = (uint8_t)rnd();
            tlv_put(&b, T_A, big, rnd() % 2 ? 384 : rnd() % 400);
            tlv_put(&b, T_M1, big, rnd() % 2 ? 32 : rnd() % 64);
            uint8_t raw[1200];
            size_t n = b.len < sizeof raw ? b.len : sizeof raw;
            memcpy(raw, b.p, n);
            mbuf_free(&b);
            mutate(raw, &n, sizeof raw);
            uint8_t type = m == 0 && rnd() % 3 ? M_HELLO : types[rnd() % sizeof types];
            uint8_t chan = rnd() % 8 ? M_CH_CONTROL : (uint8_t)rnd();
            mconn_queue(c, chan, type, raw, (uint32_t)(n > 4000 ? 4000 : n));
            mmsg r;
            mconn_poll(c, 20, &r);
        }
        mmsg r;
        for (int k = 0; k < 3 && mconn_poll(c, 30, &r) >= 0; k++) {}
        mconn_free(c);
        if (it % 50 == 0) { mhost_pair_open(x.h, pin); }
    }
    x.stop = 1;
    shutdown(x.lfd, SHUT_RDWR);
    close(x.lfd);
    SSL_CTX_free(ctx);
    mident_free(&id);
}

int main(int argc, char **argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 60;
    mcrypto_init();
    uint64_t end = mnow_ms() + (uint64_t)secs * 1000;
    long rounds = 0;
    while (mnow_ms() < end) {
        fuzz_tlv(20000);
        fuzz_frames(2000);
        fuzz_sessions(40, M_PORT + 200);
        rounds++;
        printf("round %ld ok\n", rounds);
        fflush(stdout);
    }
    printf("fuzz: %ld rounds, no crash\n", rounds);
    return 0;
}
