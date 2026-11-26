// libmirror unit + loopback integration tests. Runs on macOS and on the devices.
#define OPENSSL_SUPPRESS_DEPRECATED 1
#include "mirror/buf.h"
#include "mirror/client.h"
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
#include <dirent.h>

static int fails;
#define CHECK(c, ...) do { if (c) printf("  ok   " __VA_ARGS__); else { printf("  FAIL " __VA_ARGS__); fails++; } printf("\n"); } while (0)

static void test_tlv(void) {
    printf("tlv\n");
    mbuf b;
    mbuf_init(&b);
    tlv_u8(&b, 1, 7);
    tlv_str(&b, 2, "hello");
    tlv_u32(&b, 3, 0xDEADBEEF);
    uint8_t u8 = 0;
    uint32_t u32 = 0;
    char s[16];
    CHECK(tlv_get_u8(b.p, b.len, 1, &u8) && u8 == 7, "u8");
    CHECK(tlv_get_str(b.p, b.len, 2, s, sizeof s) && !strcmp(s, "hello"), "str");
    CHECK(tlv_get_u32(b.p, b.len, 3, &u32) && u32 == 0xDEADBEEF, "u32");
    const uint8_t *v;
    size_t n;
    CHECK(tlv_find(b.p, b.len - 1, 3, &v, &n) == -1, "truncated TLV rejected");
    CHECK(tlv_find(b.p, b.len, 9, &v, &n) == 0, "absent tag");
    mbuf_free(&b);
}

static void test_srp(void) {
    printf("srp\n");
    uint8_t salt[16] = {1, 2, 3};
    BIGNUM *x = msrp_x_pin(salt, "123456"), *v = msrp_verifier(x), *b, *B, *A = NULL;
    msrp_host_start(v, &b, &B);
    uint8_t Kc[32], Kh[32];
    CHECK(!msrp_client_key(B, x, &A, Kc) && !msrp_host_key(A, v, b, B, Kh) && !memcmp(Kc, Kh, 32), "right PIN → same key");
    BIGNUM *x2 = msrp_x_pin(salt, "123457"), *A2 = NULL;
    uint8_t Kw[32];
    CHECK(!msrp_client_key(B, x2, &A2, Kw) && !msrp_host_key(A2, v, b, B, Kh) && memcmp(Kw, Kh, 32), "wrong PIN → different key");
    BIGNUM *zero = BN_new();
    BN_zero(zero);
    CHECK(msrp_host_key(zero, v, b, B, Kh) == -1, "A = 0 rejected");
    BN_free(zero);
    BN_free(x); BN_free(x2); BN_free(v); BN_free(b); BN_free(B); BN_free(A); BN_free(A2);
}

static void test_argon(void) {
    printf("argon2id\n");
    uint8_t s[16] = {9}, o1[32], o2[32];
    CHECK(!margon2id("pw", s, 16, 1024, 1, o1) && !margon2id("pw", s, 16, 1024, 1, o2) && !memcmp(o1, o2, 32), "deterministic");
}

static void test_tile(void) {
    printf("tile codec\n");
    int w = 640, h = 960;
    size_t st = (size_t)w * 4;
    uint8_t *src = malloc(st * h), *dst = calloc(st, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t *p = src + y * st + x * 4;
            if (y < 448) { p[0] = 200; p[1] = 100; p[2] = 50; }          // flat → zlib (exact)
            else { p[0] = (uint8_t)x; p[1] = (uint8_t)y; p[2] = (uint8_t)(x ^ y); }  // busy → JPEG
            p[3] = 255;
        }
    menc *e = menc_new(w, h);
    mbuf o;
    mbuf_init(&o);
    int n = menc_frame(e, src, st, 1, 1, &o);
    uint32_t fid;
    int dx, dy, dw, dh;
    CHECK(n > 0 && !mdec_apply(dst, w, h, st, o.p, (uint32_t)o.len, &fid, &dx, &dy, &dw, &dh), "keyframe %d rects, %zu bytes", n, o.len);
    int exact = 1;
    for (int y = 0; y < 448 && exact; y++)
        for (int x = 0; x < w; x++)
            if (memcmp(src + y * st + x * 4, dst + y * st + x * 4, 3)) { exact = 0; break; }
    CHECK(exact, "flat region lossless");
    long err = 0;
    for (int y = 480; y < h; y += 7)
        for (int x = 0; x < w; x += 7) err += abs(src[y * st + x * 4 + 1] - dst[y * st + x * 4 + 1]);
    CHECK(err / ((480 / 7) * (640 / 7)) < 12, "JPEG region close (mean abs err %ld)", err / ((480 / 7) * (640 / 7)));
    CHECK(menc_frame(e, src, st, 0, 2, &o) == 0, "unchanged frame → nothing sent");
    src[100 * st + 100 * 4] ^= 0xFF;
    n = menc_frame(e, src, st, 0, 3, &o);
    CHECK(n == 1 && !mdec_apply(dst, w, h, st, o.p, (uint32_t)o.len, &fid, &dx, &dy, &dw, &dh) && dw == 64 && dh == 64, "one dirty pixel → one 64x64 tile");
    o.p[2] ^= 1;
    mbuf_free(&o);
    menc_free(e);
    free(src);
    free(dst);
}

// ---------------------------------------------------------------- loopback host
typedef struct { mhost *h; int lfd; int stop; } hostctx;
static uint8_t g_fb[64 * 48 * 4];
static int grab(void *ctx, const uint8_t **px, size_t *stride) {
    (void)ctx;
    static int t;
    g_fb[(t++ % (64 * 48)) * 4] ^= 0x55;
    *px = g_fb;
    *stride = 64 * 4;
    return 0;
}
static volatile int g_inputs;
static char g_text[64];
static void input(void *ctx, uint8_t type, const uint8_t *p, uint32_t n) {
    (void)ctx;
    if (type == M_TOUCH) g_inputs++;
    if (type == M_TEXT && n < sizeof g_text) { memcpy(g_text, p, n); g_text[n] = 0; }
}

static void *serve_loop(void *arg) {
    hostctx *hc = arg;
    mhost_io io = {NULL, 64, 48, 30, "test", "macOS", grab, input, NULL};
    while (!hc->stop) {
        int fd = accept(hc->lfd, NULL, NULL);
        if (fd < 0) continue;
        mhost_serve(hc->h, fd, &io);
    }
    return NULL;
}

// delete a flat temp directory (system() is unavailable on iOS)
static void rm_flat(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char p[1024];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        unlink(p);
    }
    closedir(d);
    rmdir(dir);
}

static volatile int g_frames;
static void on_frame(void *ctx, const uint8_t *fb, int w, int h, size_t st, int dx, int dy, int dw, int dh) {
    mclient *c = ctx;
    if (++g_frames == 3) mclient_disconnect(c);
    (void)fb; (void)w; (void)h; (void)st; (void)dx; (void)dy; (void)dw; (void)dh;
}

static void *disconnect_later(void *a) {   // ends a session after more than one ping interval
    usleep((M_PING_MS + 700) * 1000);
    mclient_disconnect((mclient *)a);
    return NULL;
}

static mhost *g_rh;
static int g_revoked;
static void *revoke_later(void *a) {
    usleep(300 * 1000);
    g_revoked = mhost_revoke(g_rh, (const char *)a);
    return NULL;
}

static void test_e2e(void) {
    printf("loopback sessions\n");
    char hd[] = "/tmp/mirror-test-host-XXXXXX", cd[] = "/tmp/mirror-test-client-XXXXXX";
    if (!mkdtemp(hd) || !mkdtemp(cd)) { printf("  FAIL mkdtemp\n"); fails++; return; }
    hostctx hc = {mhost_open(hd, "test host"), mnet_listen(M_PORT + 100, 1), 0};
    CHECK(hc.h && hc.lfd >= 0, "host up id=%s", hc.h ? mhost_id(hc.h) : "?");
    pthread_t th;
    pthread_create(&th, NULL, serve_loop, &hc);
    mclient *c = mclient_open(cd, "test client", "mac", "macOS");
    mgrant g;
    char err[160];
    int port = M_PORT + 100;

    CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_TRUSTED, NULL, 0, NULL, &g, err, sizeof err) == M_E_UNKNOWN, "unknown client refused (%s)", err);
    CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_PIN, "000000", 0, NULL, &g, err, sizeof err) == M_E_WINDOW, "PIN with closed window refused (%s)", err);

    char pin[7];
    mhost_pair_open(hc.h, pin);
    char wrong[7];
    snprintf(wrong, sizeof wrong, "%06d", (atoi(pin) + 1) % 1000000);
    CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_PIN, wrong, 0, NULL, &g, err, sizeof err) == M_E_AUTH, "wrong PIN refused (%s)", err);
    CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_PIN, pin, 0, NULL, &g, err, sizeof err) == 0 && g.role == M_ROLE_CONTROL && g.trusted, "right PIN paired, trusted, %dx%d", g.width, g.height);
    mclient_cb cb = {c, on_frame, NULL};
    g_frames = 0;
    mclient_touch(c, M_PHASE_DOWN, 0.5, 0.5);
    mclient_touch(c, M_PHASE_UP, 0.5, 0.5);
    mclient_text(c, "h\xc3\xa9llo\b\n", 8);   // UTF-8 é + backspace + return
    mclient_run(c, &cb);
    CHECK(g_frames >= 3, "frames received (%d)", g_frames);
    CHECK(g_inputs == 2, "touches delivered (%d)", (int)g_inputs);
    CHECK(!strcmp(g_text, "h\xc3\xa9llo\b\n"), "text delivered byte-exact");
    {
        int rtt = 0;
        uint64_t rx = 0;
        mclient_stats(c, &rtt, &rx);
        CHECK(rx > 0, "stats: %llu bytes received", (unsigned long long)rx);
    }

    uint8_t fp[32];
    CHECK(!mclient_saved_fp(c, mhost_id(hc.h), fp) && !memcmp(fp, mhost_fp(hc.h), 32), "host saved + pinned");
    CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_TRUSTED, NULL, 0, fp, &g, err, sizeof err) == 0, "trusted reconnect, no secret");
    {
        pthread_t t;
        pthread_create(&t, NULL, disconnect_later, c);
        mclient_run(c, NULL);
        pthread_join(t, NULL);
        int rtt = -1;
        mclient_stats(c, &rtt, NULL);
        CHECK(rtt >= 0 && rtt < 1000, "ping round trip measured (%d ms)", rtt);
    }
    CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_PIN, pin, 0, NULL, &g, err, sizeof err) == M_E_WINDOW, "PIN window closes after one pairing");

    char pw[16];
    mhost_password_gen(hc.h, pw, sizeof pw);
    mclient *c2 = mclient_open(cd, "second", "mac", "macOS");  // same identity dir, fine for the test
    CHECK(mclient_connect(c2, "127.0.0.1", port, M_AUTH_PASSWORD, "wrong-password", 0, NULL, &g, err, sizeof err) == M_E_AUTH, "wrong password refused");
    CHECK(mclient_connect(c2, "127.0.0.1", port, M_AUTH_PASSWORD, pw, 0, NULL, &g, err, sizeof err) == M_E_RATE, "password rate-limited after a failure (%s)", err);
    mclient_free(c2);

    uint8_t bogus[32];
    memset(bogus, 0xAB, 32);
    CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_TRUSTED, NULL, 0, bogus, &g, err, sizeof err) == M_E_HOSTKEY, "changed host key refused");
    {   // saved-host fallback: the IPv4 last reached is tried when the saved name fails
        char buf[2048], line[400], hp[600];
        CHECK(mclient_saved_hosts(c, buf, sizeof buf) == 1 && strstr(buf, " 127.0.0.1 127.0.0.1 test host\n") == NULL &&
              strstr(buf, " 127.0.0.1 - test host\n"), "IP-addressed host: no separate fallback (%s)", buf);
        snprintf(hp, sizeof hp, "%s/hosts.txt", cd);
        FILE *f = fopen(hp, "r");
        CHECK(f && fgets(line, sizeof line, f), "hosts file readable");
        if (f) fclose(f);
        char id[32], hx[80];
        sscanf(line, "%31s %79s", id, hx);
        f = fopen(hp, "w");   // a pre-fallback line (no ",ip"), name that won't resolve
        fprintf(f, "%s %s %d mirror-test-nohost.invalid test host\n", id, hx, port);
        fclose(f);
        CHECK(mclient_saved_hosts(c, buf, sizeof buf) == 1 && strstr(buf, " mirror-test-nohost.invalid - test host\n"),
              "old line read, no fallback IP (%s)", buf);
        CHECK(mclient_connect(c, "mirror-test-nohost.invalid", port, M_AUTH_TRUSTED, NULL, 0, fp, &g, err, sizeof err) == M_E_PROTO,
              "unresolvable name, no fallback: cannot reach (%s)", err);
        f = fopen(hp, "w");
        fprintf(f, "%s %s %d mirror-test-nohost.invalid,127.0.0.1 test host\n", id, hx, port);
        fclose(f);
        CHECK(mclient_connect(c, "mirror-test-nohost.invalid", port, M_AUTH_TRUSTED, NULL, 0, fp, &g, err, sizeof err) == 0,
              "unresolvable name, fallback to last IPv4 (%s)", err);
        mclient_disconnect(c);
        mclient_run(c, NULL);   // drives the close and frees the session
        CHECK(mclient_saved_hosts(c, buf, sizeof buf) == 1 && strstr(buf, " mirror-test-nohost.invalid 127.0.0.1 test host\n"),
              "name kept, last IPv4 saved (%s)", buf);
        f = fopen(hp, "r");
        CHECK(f && fgets(line, sizeof line, f) && strstr(line, " mirror-test-nohost.invalid,127.0.0.1 test host"), "file line has ,ip");
        if (f) fclose(f);

        // the last address now answers with another key (DHCP gave it to another host)
        char hd2[] = "/tmp/mirror-test-host2-XXXXXX";
        CHECK(mkdtemp(hd2) != NULL, "second host dir");
        hostctx h2 = {mhost_open(hd2, "other host"), mnet_listen(M_PORT + 101, 1), 0};
        pthread_t th2;
        pthread_create(&th2, NULL, serve_loop, &h2);
        CHECK(mclient_connect(c, "mirror-test-nohost.invalid", M_PORT + 101, M_AUTH_TRUSTED, NULL, 0, fp, &g, err, sizeof err) == M_E_PROTO &&
              strstr(err, "another device"), "fallback reaching another key: refused, not 'key changed' (%s)", err);
        CHECK(mclient_connect(c, "127.0.0.1", M_PORT + 101, M_AUTH_TRUSTED, NULL, 0, fp, &g, err, sizeof err) == M_E_HOSTKEY,
              "same key mismatch at the asked address: HOST KEY CHANGED");
        h2.stop = 1;
        shutdown(h2.lfd, SHUT_RDWR);
        close(h2.lfd);
        rm_flat(hd2);
    }
    CHECK(mhost_revoke(hc.h, "00000000") == 0, "revoke non-match");
    char hx[65];
    mhex(mclient_fp(c), 32, hx);
    {   // revoke while the device is connected: its live session ends at once
        CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_TRUSTED, NULL, 0, fp, &g, err, sizeof err) == 0, "trusted session before revoke");
        g_rh = hc.h;
        pthread_t t;
        pthread_create(&t, NULL, revoke_later, hx);
        uint64_t t0 = mnow_ms();
        mclient_run(c, NULL);
        pthread_join(t, NULL);
        CHECK(mnow_ms() - t0 < 2000, "revoke ended the live session (%llu ms)", (unsigned long long)(mnow_ms() - t0));
        CHECK(g_revoked == 1, "revoke client");
    }
    CHECK(mclient_connect(c, "127.0.0.1", port, M_AUTH_TRUSTED, NULL, 0, fp, &g, err, sizeof err) == M_E_UNKNOWN, "revoked client refused");

    hc.stop = 1;
    shutdown(hc.lfd, SHUT_RDWR);
    close(hc.lfd);
    mclient_free(c);
    rm_flat(hd);
    rm_flat(cd);
}

int main(void) {
    if (mcrypto_init()) { printf("crypto init failed\n"); return 1; }
    test_tlv();
    test_srp();
    test_argon();
    test_tile();
    test_e2e();
    printf(fails ? "\n%d FAILED\n" : "\nall tests passed\n", fails);
    return fails ? 1 : 0;
}
