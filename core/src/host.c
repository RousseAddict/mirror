#define OPENSSL_SUPPRESS_DEPRECATED 1
#include "mirror/host.h"
#include "mirror/buf.h"
#include "mirror/conn.h"
#include "mirror/crypto.h"
#include "mirror/proto.h"
#include "mirror/tile.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <openssl/crypto.h>

#define MAX_TRUSTED 64
#define MAX_SESS 4
#define MAX_RATE 32

typedef struct { uint8_t fp[32]; int role; char name[64]; } trusted_t;
typedef struct { char ip[48]; int fails; uint64_t until; } rate_t;

struct mhost {
    pthread_mutex_t mu;
    char dir[512], id[16], name[64];
    mident ident;
    SSL_CTX *ssl;
    // pairing window
    char pin[7];
    uint64_t pin_until;
    int pin_tries;
    uint8_t pin_salt[16];
    BIGNUM *pin_v;
    // password
    int has_pw;
    uint8_t pw_salt[16];
    BIGNUM *pw_v;
    uint32_t pw_m, pw_t;
    trusted_t trusted[MAX_TRUSTED];
    int ntrusted;
    rate_t rate[MAX_RATE];
    mconn *sess[MAX_SESS];
    uint8_t sess_fp[MAX_SESS][32];   // client key once authenticated (all zero before)
};

// ---------------------------------------------------------------- files
static void path(mhost *h, const char *f, char *out, size_t cap) { snprintf(out, cap, "%s/%s", h->dir, f); }

static FILE *open_private(const char *p, const char *mode) {
    int fd = open(p, O_WRONLY | O_CREAT | (mode[0] == 'a' ? O_APPEND : O_TRUNC), 0600);
    return fd < 0 ? NULL : fdopen(fd, mode);
}

static void save_trusted(mhost *h) {
    char p[600];
    path(h, "trusted.txt", p, sizeof p);
    FILE *f = open_private(p, "w");
    if (!f) return;
    for (int i = 0; i < h->ntrusted; i++) {
        char hx[65];
        mhex(h->trusted[i].fp, 32, hx);
        fprintf(f, "%s %d %s\n", hx, h->trusted[i].role, h->trusted[i].name);
    }
    fclose(f);
}

static void load_trusted(mhost *h) {
    char p[600], line[256];
    path(h, "trusted.txt", p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    while (h->ntrusted < MAX_TRUSTED && fgets(line, sizeof line, f)) {
        char hx[80], name[64] = "";
        int role = 0;
        if (sscanf(line, "%79s %d %63[^\n]", hx, &role, name) < 2) continue;
        trusted_t *t = &h->trusted[h->ntrusted];
        if (munhex(hx, t->fp, 32)) continue;
        t->role = role;
        snprintf(t->name, sizeof t->name, "%s", name);
        h->ntrusted++;
    }
    fclose(f);
}

static void save_password(mhost *h) {
    char p[600];
    path(h, "password.txt", p, sizeof p);
    if (!h->has_pw) { unlink(p); return; }
    FILE *f = open_private(p, "w");
    if (!f) return;
    char sx[33], *vx = BN_bn2hex(h->pw_v);
    mhex(h->pw_salt, 16, sx);
    fprintf(f, "%s %s %u %u\n", sx, vx, h->pw_m, h->pw_t);
    OPENSSL_free(vx);
    fclose(f);
}

static void load_password(mhost *h) {
    char p[600], sx[64], vx[1024];
    unsigned m, t;
    path(h, "password.txt", p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    if (fscanf(f, "%63s %1023s %u %u", sx, vx, &m, &t) == 4 && !munhex(sx, h->pw_salt, 16) &&
        BN_hex2bn(&h->pw_v, vx)) {
        h->pw_m = m;
        h->pw_t = t;
        h->has_pw = 1;
    }
    fclose(f);
}

static void load_conf(mhost *h) {
    char p[600], line[128];
    path(h, "host.conf", p, sizeof p);
    FILE *f = fopen(p, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0;
            if (!strncmp(line, "id=", 3)) snprintf(h->id, sizeof h->id, "%s", line + 3);
        }
        fclose(f);
    }
    if (strlen(h->id) != 9) {
        mrand_digits(h->id, 9);
        if (h->id[0] == '0') h->id[0] = '1';
        f = open_private(p, "w");
        if (f) { fprintf(f, "id=%s\n", h->id); fclose(f); }
    }
}

void mhost_audit(mhost *h, const char *fmt, ...) {
    char p[600], ts[32];
    path(h, "audit.log", p, sizeof p);
    FILE *f = open_private(p, "a");
    if (!f) return;
    time_t now = time(NULL);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", localtime(&now));
    fprintf(f, "%s ", ts);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

mhost *mhost_open(const char *dir, const char *name) {
    if (mcrypto_init()) return NULL;
    mhost *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    pthread_mutex_init(&h->mu, NULL);
    snprintf(h->dir, sizeof h->dir, "%s", dir);
    snprintf(h->name, sizeof h->name, "%s", name ? name : "mirror host");
    mkdir(dir, 0700);
    if (mident_load_or_create(&h->ident, dir) || !(h->ssl = mtls_ctx(1, &h->ident))) {
        mhost_close(h);
        return NULL;
    }
    load_conf(h);
    load_trusted(h);
    load_password(h);
    return h;
}

void mhost_close(mhost *h) {
    if (!h) return;
    if (h->ssl) SSL_CTX_free(h->ssl);
    mident_free(&h->ident);
    BN_clear_free(h->pin_v);
    BN_clear_free(h->pw_v);
    pthread_mutex_destroy(&h->mu);
    free(h);
}

const char *mhost_id(mhost *h) { return h->id; }
const char *mhost_name(mhost *h) { return h->name; }
const uint8_t *mhost_fp(mhost *h) { return h->ident.fp; }

int mhost_pair_open(mhost *h, char pin[7]) {
    char p[7];
    uint8_t salt[16];
    if (mrand_digits(p, 6) || mrand(salt, 16)) return -1;
    BIGNUM *x = msrp_x_pin(salt, p);
    BIGNUM *v = x ? msrp_verifier(x) : NULL;
    BN_clear_free(x);
    if (!v) return -1;
    pthread_mutex_lock(&h->mu);
    BN_clear_free(h->pin_v);
    h->pin_v = v;
    memcpy(h->pin_salt, salt, 16);
    memcpy(h->pin, p, 7);
    h->pin_until = mnow_ms() + M_PIN_WINDOW_S * 1000ull;
    h->pin_tries = M_PIN_TRIES;
    pthread_mutex_unlock(&h->mu);
    memcpy(pin, p, 7);
    mhost_audit(h, "pair-window open");
    return 0;
}

void mhost_pair_close(mhost *h) {
    pthread_mutex_lock(&h->mu);
    h->pin_until = 0;
    BN_clear_free(h->pin_v);
    h->pin_v = NULL;
    OPENSSL_cleanse(h->pin, sizeof h->pin);
    pthread_mutex_unlock(&h->mu);
}

int mhost_password_set(mhost *h, const char *pw) {
    if (!pw || strlen(pw) < 6) return -1;
    uint8_t salt[16];
    if (mrand(salt, 16)) return -1;
    BIGNUM *x = msrp_x_password(salt, pw, M_ARGON2_MIN_M_KIB, M_ARGON2_MIN_T);
    BIGNUM *v = x ? msrp_verifier(x) : NULL;
    BN_clear_free(x);
    if (!v) return -1;
    pthread_mutex_lock(&h->mu);
    BN_clear_free(h->pw_v);
    h->pw_v = v;
    memcpy(h->pw_salt, salt, 16);
    h->pw_m = M_ARGON2_MIN_M_KIB;
    h->pw_t = M_ARGON2_MIN_T;
    h->has_pw = 1;
    save_password(h);
    // clients that were remembered through the old password lose that trust (they keep it
    // only if they were paired by PIN): v1 keeps it simple and revokes nobody, but audits it.
    pthread_mutex_unlock(&h->mu);
    mhost_audit(h, "password set");
    return 0;
}

int mhost_password_gen(mhost *h, char *out, size_t cap) {
    char pw[11];
    if (cap < sizeof pw || mrand_password(pw, 10) || mhost_password_set(h, pw)) return -1;
    memcpy(out, pw, sizeof pw);
    return 0;
}

void mhost_password_clear(mhost *h) {
    pthread_mutex_lock(&h->mu);
    h->has_pw = 0;
    BN_clear_free(h->pw_v);
    h->pw_v = NULL;
    save_password(h);
    pthread_mutex_unlock(&h->mu);
    mhost_audit(h, "password cleared");
}

int mhost_trusted_dump(mhost *h, char *out, size_t cap) {
    size_t n = 0;
    out[0] = 0;
    pthread_mutex_lock(&h->mu);
    for (int i = 0; i < h->ntrusted && n < cap; i++) {
        char hx[65], sh[10];
        mhex(h->trusted[i].fp, 32, hx);
        mfp_short(h->trusted[i].fp, sh);
        n += (size_t)snprintf(out + n, cap - n, "%s %s %d %s\n", sh, hx, h->trusted[i].role, h->trusted[i].name);
    }
    pthread_mutex_unlock(&h->mu);
    return h->ntrusted;
}

int mhost_revoke(mhost *h, const char *prefix) {
    size_t pl = strlen(prefix);
    if (pl < 8) return 0;
    int removed = 0;
    pthread_mutex_lock(&h->mu);
    for (int i = 0; i < h->ntrusted;) {
        char hx[65];
        mhex(h->trusted[i].fp, 32, hx);
        if (!strncasecmp(hx, prefix, pl)) {
            h->trusted[i] = h->trusted[--h->ntrusted];
            removed++;
        } else i++;
    }
    if (removed) save_trusted(h);
    // a revoked device loses its live session too, not just future ones
    int kicked = 0;
    for (int i = 0; i < MAX_SESS; i++) {
        if (!h->sess[i]) continue;
        char hx[65];
        mhex(h->sess_fp[i], 32, hx);
        if (!strncasecmp(hx, prefix, pl)) { mconn_close_soon(h->sess[i]); kicked++; }
    }
    pthread_mutex_unlock(&h->mu);
    if (removed) mhost_audit(h, "revoked %s (%d) sessions ended %d", prefix, removed, kicked);
    return removed;
}

int mhost_sessions(mhost *h) {
    int n = 0;
    pthread_mutex_lock(&h->mu);
    for (int i = 0; i < MAX_SESS; i++) n += h->sess[i] != NULL;
    pthread_mutex_unlock(&h->mu);
    return n;
}

int mhost_status(mhost *h, char *out, size_t cap) {
    char sh[10];
    mfp_short(h->ident.fp, sh);
    uint64_t now = mnow_ms();
    pthread_mutex_lock(&h->mu);
    int win = h->pin_until > now ? (int)((h->pin_until - now) / 1000) : 0;
    int n = snprintf(out, cap, "id=%s fp=%s name=%s pair_window_s=%d password=%d trusted=%d",
                     h->id, sh, h->name, win, h->has_pw, h->ntrusted);
    pthread_mutex_unlock(&h->mu);
    return n;
}

void mhost_kick_all(mhost *h) {
    pthread_mutex_lock(&h->mu);
    for (int i = 0; i < MAX_SESS; i++) if (h->sess[i]) mconn_close_soon(h->sess[i]);
    pthread_mutex_unlock(&h->mu);
}

// ---------------------------------------------------------------- session helpers
static void send_error(mconn *c, int code, uint32_t retry, const char *text) {
    mbuf b;
    mbuf_init(&b);
    tlv_u16(&b, T_CODE, (uint16_t)code);
    if (retry) tlv_u32(&b, T_RETRY, retry);
    if (text) tlv_str(&b, T_TEXT, text);
    mconn_queue(c, M_CH_CONTROL, M_ERROR, b.p, (uint32_t)b.len);
    mbuf_free(&b);
    mmsg m;
    mconn_poll(c, 0, &m);  // flush
}

static int rate_check(mhost *h, const char *ip, uint32_t *retry) {
    uint64_t now = mnow_ms();
    int ok = 1;
    pthread_mutex_lock(&h->mu);
    for (int i = 0; i < MAX_RATE; i++)
        if (!strcmp(h->rate[i].ip, ip) && h->rate[i].until > now) {
            ok = 0;
            *retry = (uint32_t)((h->rate[i].until - now) / 1000 + 1);
        }
    pthread_mutex_unlock(&h->mu);
    return ok;
}

static void rate_fail(mhost *h, const char *ip) {
    pthread_mutex_lock(&h->mu);
    rate_t *slot = NULL, *oldest = &h->rate[0];
    for (int i = 0; i < MAX_RATE; i++) {
        if (!strcmp(h->rate[i].ip, ip)) { slot = &h->rate[i]; break; }
        if (h->rate[i].until < oldest->until) oldest = &h->rate[i];
    }
    if (!slot) { slot = oldest; memset(slot, 0, sizeof *slot); snprintf(slot->ip, sizeof slot->ip, "%s", ip); }
    slot->fails++;
    uint64_t back = 1000ull << (slot->fails > 12 ? 12 : slot->fails);  // 2^n s, capped ≈ 68 min
    slot->until = mnow_ms() + back;
    pthread_mutex_unlock(&h->mu);
}

static int find_trusted(mhost *h, const uint8_t fp[32], int *role) {
    int found = 0;
    pthread_mutex_lock(&h->mu);
    for (int i = 0; i < h->ntrusted; i++)
        if (!CRYPTO_memcmp(h->trusted[i].fp, fp, 32)) { *role = h->trusted[i].role; found = 1; break; }
    pthread_mutex_unlock(&h->mu);
    return found;
}

static void add_trusted(mhost *h, const uint8_t fp[32], const char *name, int role) {
    pthread_mutex_lock(&h->mu);
    int i;
    for (i = 0; i < h->ntrusted; i++) if (!memcmp(h->trusted[i].fp, fp, 32)) break;
    if (i == h->ntrusted) {
        if (h->ntrusted == MAX_TRUSTED) i = 0; else h->ntrusted++;
    }
    memcpy(h->trusted[i].fp, fp, 32);
    h->trusted[i].role = role;
    snprintf(h->trusted[i].name, sizeof h->trusted[i].name, "%s", name);
    for (char *p = h->trusted[i].name; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
    save_trusted(h);
    pthread_mutex_unlock(&h->mu);
}

static int reg_sess(mhost *h, mconn *c, int add) {
    int ok = 0;
    pthread_mutex_lock(&h->mu);
    for (int i = 0; i < MAX_SESS; i++) {
        if (add && !h->sess[i]) { h->sess[i] = c; memset(h->sess_fp[i], 0, 32); ok = 1; break; }
        if (!add && h->sess[i] == c) { h->sess[i] = NULL; ok = 1; break; }
    }
    pthread_mutex_unlock(&h->mu);
    return ok;
}

// SRP exchange for PIN or password. Returns role (>0) on success, 0 on failure (error sent).
static int srp_auth(mhost *h, mconn *c, int method, const uint8_t fp_c[32], const char *ip,
                    const char *cname, uint64_t deadline, int *remember_out) {
    uint8_t salt[16];
    BIGNUM *v = NULL;
    uint32_t m = 0, t = 0, retry = 0;
    pthread_mutex_lock(&h->mu);
    if (method == M_AUTH_PIN) {
        if (h->pin_v && h->pin_until > mnow_ms() && h->pin_tries > 0) {
            v = BN_dup(h->pin_v);
            memcpy(salt, h->pin_salt, 16);
        }
    } else if (h->has_pw) {
        v = BN_dup(h->pw_v);
        memcpy(salt, h->pw_salt, 16);
        m = h->pw_m;
        t = h->pw_t;
    }
    pthread_mutex_unlock(&h->mu);
    if (!v) {
        send_error(c, method == M_AUTH_PIN ? M_E_WINDOW : M_E_NOMETHOD, 0,
                   method == M_AUTH_PIN ? "pairing window closed" : "no password set");
        return 0;
    }
    if (method == M_AUTH_PASSWORD && !rate_check(h, ip, &retry)) {
        BN_clear_free(v);
        send_error(c, M_E_RATE, retry, "too many attempts");
        mhost_audit(h, "login rate-limited ip=%s", ip);
        return 0;
    }
    BIGNUM *b = NULL, *B = NULL;
    int role = 0;
    mbuf o;
    mbuf_init(&o);
    if (msrp_host_start(v, &b, &B)) goto out;
    uint8_t Bb[384];
    int Bl = mbn_to(B, Bb, sizeof Bb);
    tlv_put(&o, T_SALT, salt, 16);
    tlv_put(&o, T_B, Bb, (size_t)Bl);
    tlv_u8(&o, T_KDF, method == M_AUTH_PIN ? M_KDF_PIN : M_KDF_ARGON2ID);
    if (method == M_AUTH_PASSWORD) { tlv_u32(&o, T_KDF_M, m); tlv_u32(&o, T_KDF_T, t); }
    mconn_queue(c, M_CH_CONTROL, M_CHALLENGE, o.p, (uint32_t)o.len);

    mmsg msg;
    if (mconn_expect(c, deadline, &msg) != 1 || msg.type != M_PROOF) goto out;
    const uint8_t *Ap, *m1p;
    size_t Al, m1l;
    uint8_t rem = 0;
    if (tlv_find(msg.data, msg.len, T_A, &Ap, &Al) != 1 || tlv_find(msg.data, msg.len, T_M1, &m1p, &m1l) != 1 ||
        m1l != 32 || Al == 0 || Al > 384) {
        send_error(c, M_E_PROTO, 0, "bad proof");
        goto out;
    }
    tlv_get_u8(msg.data, msg.len, T_REMEMBER, &rem);
    BIGNUM *A = BN_bin2bn(Ap, (int)Al, NULL);
    uint8_t K[32], E[32], m1[32], m2[32];
    int good = A && !msrp_host_key(A, v, b, B, K) && !mconn_exporter(c, E) &&
               !msrp_m1(K, E, A, B, fp_c, h->ident.fp, m1) && !CRYPTO_memcmp(m1, m1p, 32);
    BN_free(A);
    if (!good) {
        int closed = 0;
        if (method == M_AUTH_PIN) {
            pthread_mutex_lock(&h->mu);
            if (--h->pin_tries <= 0) { h->pin_until = 0; closed = 1; }
            pthread_mutex_unlock(&h->mu);
        } else rate_fail(h, ip);
        mhost_audit(h, "%s auth FAILED ip=%s name=%s%s", method == M_AUTH_PIN ? "pin" : "password", ip,
                    cname, closed ? " (window closed)" : "");
        send_error(c, M_E_AUTH, 0, "authentication failed");
        goto out;
    }
    msrp_m2(K, E, m1, h->ident.fp, fp_c, m2);
    OPENSSL_cleanse(K, sizeof K);
    mbuf_reset(&o);
    tlv_put(&o, T_M2, m2, 32);
    mconn_queue(c, M_CH_CONTROL, M_PROOF_OK, o.p, (uint32_t)o.len);
    role = M_ROLE_CONTROL;
    *remember_out = method == M_AUTH_PIN || rem;
    if (method == M_AUTH_PIN) mhost_pair_close(h);  // one pairing per window
out:
    mbuf_free(&o);
    BN_clear_free(b);
    BN_free(B);
    BN_clear_free(v);
    return role;
}

void mhost_serve(mhost *h, int fd, const mhost_io *io) {
    char ip[48];
    mnet_peer_ip(fd, ip, sizeof ip);
    mconn *c = mconn_new(fd, h->ssl, 1);
    if (!c) { close(fd); return; }
    if (!reg_sess(h, c, 1)) { mconn_free(c); return; }  // too many sessions
    uint8_t fp_c[32];
    char cname[64] = "?", cmodel[48] = "", cos[32] = "";
    int role = 0, trusted = 0, remember = 0;
    menc *enc = NULL;
    mbuf o;
    mbuf_init(&o);
    if (mconn_handshake(c, 10000) || mconn_peer_fp(c, fp_c)) goto done;
    uint64_t deadline = mnow_ms() + M_AUTH_DEADLINE_MS;
    mmsg msg;
    if (mconn_expect(c, deadline, &msg) != 1 || msg.type != M_HELLO) goto done;
    uint8_t want = 0;
    tlv_get_u8(msg.data, msg.len, T_WANT, &want);
    tlv_get_str(msg.data, msg.len, T_NAME, cname, sizeof cname);
    tlv_get_str(msg.data, msg.len, T_MODEL, cmodel, sizeof cmodel);
    tlv_get_str(msg.data, msg.len, T_OS, cos, sizeof cos);
    for (char *p = cname; *p; p++) if ((unsigned char)*p < 32) *p = ' ';

    pthread_mutex_lock(&h->mu);
    uint8_t methods = M_METH_TRUSTED | (h->pin_v && h->pin_until > mnow_ms() ? M_METH_PIN : 0) |
                      (h->has_pw ? M_METH_PASSWORD : 0);
    pthread_mutex_unlock(&h->mu);
    tlv_u8(&o, T_PROTO, M_PROTO_VERSION);
    tlv_str(&o, T_NAME, h->name);
    tlv_str(&o, T_MODEL, io->model ? io->model : "");
    tlv_str(&o, T_OS, io->os ? io->os : "");
    tlv_str(&o, T_HOSTID, h->id);
    tlv_u8(&o, T_METHODS, methods);
    mconn_queue(c, M_CH_CONTROL, M_HELLO, o.p, (uint32_t)o.len);

    if (want == M_AUTH_TRUSTED) {
        if (find_trusted(h, fp_c, &role)) {
            trusted = 1;
        } else {
            char sh[10];
            mfp_short(fp_c, sh);
            mhost_audit(h, "unknown client %s ip=%s name=%s", sh, ip, cname);
            send_error(c, M_E_UNKNOWN, 0, "unknown client: pair first");
            goto done;
        }
    } else if (want == M_AUTH_PIN || want == M_AUTH_PASSWORD) {
        if (mconn_expect(c, deadline, &msg) != 1 || msg.type != M_AUTH_START) goto done;
        uint8_t meth = 0;
        tlv_get_u8(msg.data, msg.len, T_METHOD, &meth);
        if (meth != want) { send_error(c, M_E_PROTO, 0, "method mismatch"); goto done; }
        role = srp_auth(h, c, want, fp_c, ip, cname, deadline, &remember);
        if (!role) goto done;
        if (remember) { add_trusted(h, fp_c, cname, role); trusted = 1; }
    } else {
        send_error(c, M_E_PROTO, 0, "bad hello");
        goto done;
    }
    pthread_mutex_lock(&h->mu);
    for (int i = 0; i < MAX_SESS; i++) if (h->sess[i] == c) memcpy(h->sess_fp[i], fp_c, 32);
    pthread_mutex_unlock(&h->mu);
    {
        char sh[10];
        mfp_short(fp_c, sh);
        mhost_audit(h, "session start %s ip=%s name=%s model=%s os=%s via=%s role=%d", sh, ip, cname, cmodel, cos,
                    want == M_AUTH_TRUSTED ? "trusted" : want == M_AUTH_PIN ? "pin" : "password", role);
    }
    mbuf_reset(&o);
    tlv_u8(&o, T_ROLE, (uint8_t)role);
    tlv_u8(&o, T_TRUSTED, (uint8_t)trusted);
    tlv_u16(&o, T_WIDTH, (uint16_t)io->width);
    tlv_u16(&o, T_HEIGHT, (uint16_t)io->height);
    tlv_str(&o, T_GHOSTID, h->id);
    mconn_queue(c, M_CH_CONTROL, M_GRANTED, o.p, (uint32_t)o.len);
    mconn_set_maxlen(c, 65536);
    if (io->session) io->session(io->ctx, 1, cname, role);

    // ---- streaming
    enc = menc_new(io->width, io->height);
    if (!enc) goto ended;
    int credits = 2, keyframe = 1;
    uint32_t fid = 0;
    int interval = 1000 / (io->fps > 0 ? io->fps : 10);
    uint64_t next = mnow_ms(), last_rx = mnow_ms();
    for (;;) {
        uint64_t now = mnow_ms();
        int to = next > now ? (int)(next - now) : 0;
        if (to > 200) to = 200;
        int r = mconn_poll(c, to, &msg);
        if (r < 0) break;
        now = mnow_ms();
        if (r == 1) {
            last_rx = now;
            if (msg.chan == M_CH_CONTROL) {
                if (msg.type == M_FRAME_ACK) { if (credits < 2) credits++; }
                else if (msg.type == M_KEYFRAME_REQ) keyframe = 1;
                else if (msg.type == M_PING) mconn_queue(c, M_CH_CONTROL, M_PONG, msg.data, msg.len);
                else if (msg.type == M_BYE) break;
            } else if (msg.chan == M_CH_INPUT && role == M_ROLE_CONTROL && io->input) {
                io->input(io->ctx, msg.type, msg.data, msg.len);
            }
        }
        if (now - last_rx > M_HOST_DEAD_MS) break;  // client vanished (it pings every M_PING_MS)
        if (now >= next && credits > 0) {
            const uint8_t *px;
            size_t stride;
            if (io->grab(io->ctx, &px, &stride) == 0) {
                int n = menc_frame(enc, px, stride, keyframe, fid + 1, &o);
                if (n > 0) {
                    fid++;
                    keyframe = 0;
                    mconn_queue(c, M_CH_VIDEO, M_FRAME, o.p, (uint32_t)o.len);
                    credits--;
                }
            }
            next = now + (uint64_t)interval;
        }
    }
ended:
    if (io->session) io->session(io->ctx, 0, cname, role);
    mhost_audit(h, "session end name=%s ip=%s", cname, ip);
done:
    menc_free(enc);
    mbuf_free(&o);
    reg_sess(h, c, 0);
    mconn_free(c);
}
