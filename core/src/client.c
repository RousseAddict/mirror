#define OPENSSL_SUPPRESS_DEPRECATED 1
#include "mirror/client.h"
#include "mirror/buf.h"
#include "mirror/conn.h"
#include "mirror/crypto.h"
#include "mirror/proto.h"
#include "mirror/tile.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <openssl/crypto.h>

struct mclient {
    pthread_mutex_t mu;
    char dir[512], name[64], model[48], os[32];
    mident ident;
    SSL_CTX *ssl;
    mconn *conn;   // guarded by mu
    int local_close;
    mgrant grant;
    char addr[128];      // what the caller asked for (name or IP)
    char ip[48];         // the IPv4 actually reached, saved as the fallback for next time
    int port;
    int rtt_ms;          // guarded by mu
    uint64_t last_input; // guarded by mu: last touch/button/text (warm-link pings)
    uint64_t rx_bytes;   // guarded by mu
};

mclient *mclient_open(const char *dir, const char *name, const char *model, const char *os) {
    if (mcrypto_init()) return NULL;
    mclient *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    pthread_mutex_init(&c->mu, NULL);
    snprintf(c->dir, sizeof c->dir, "%s", dir);
    snprintf(c->name, sizeof c->name, "%s", name ? name : "mirror client");
    snprintf(c->model, sizeof c->model, "%s", model ? model : "");
    snprintf(c->os, sizeof c->os, "%s", os ? os : "");
    mkdir(dir, 0700);
    if (mident_load_or_create(&c->ident, dir) || !(c->ssl = mtls_ctx(0, &c->ident))) {
        mclient_free(c);
        return NULL;
    }
    return c;
}

void mclient_free(mclient *c) {
    if (!c) return;
    if (c->conn) mconn_free(c->conn);
    if (c->ssl) SSL_CTX_free(c->ssl);
    mident_free(&c->ident);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

const uint8_t *mclient_fp(mclient *c) { return c->ident.fp; }

// ---------------------------------------------------------------- saved hosts
static void hosts_path(mclient *c, char *out, size_t cap) { snprintf(out, cap, "%s/hosts.txt", c->dir); }

// File lines: "host_id fp_hex port addr[,last_ipv4] name". The ",ip" part is optional (files
// written before it existed have none); a comma can't occur in a host name or an IPv4 address.
typedef struct { char id[32], fp[80], addr[128], ip[48], name[128]; int port; } hostrec;

static int parse_host(const char *line, hostrec *r) {
    char a[180];
    int n = 0;
    memset(r, 0, sizeof *r);
    if (sscanf(line, "%31s %79s %d %179s %n", r->id, r->fp, &r->port, a, &n) < 4) return -1;
    char *comma = strchr(a, ',');
    if (comma) {
        *comma = 0;
        snprintf(r->ip, sizeof r->ip, "%s", comma + 1);
    }
    snprintf(r->addr, sizeof r->addr, "%s", a);
    if (n > 0) snprintf(r->name, sizeof r->name, "%s", line + n);
    r->name[strcspn(r->name, "\r\n")] = 0;
    if (!r->name[0]) snprintf(r->name, sizeof r->name, "%s", r->addr);
    return 0;
}

int mclient_saved_hosts(mclient *c, char *out, size_t cap) {
    char p[600], line[400];
    hosts_path(c, p, sizeof p);
    out[0] = 0;
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    size_t used = 0;
    int lines = 0;
    hostrec r;
    while (fgets(line, sizeof line, f)) {
        if (parse_host(line, &r)) continue;
        int k = snprintf(out + used, cap - used, "%s %s %d %s %s %s\n", r.id, r.fp, r.port, r.addr,
                         r.ip[0] ? r.ip : "-", r.name);
        if (k < 0 || (size_t)k >= cap - used) { out[used] = 0; break; }
        used += (size_t)k;
        lines++;
    }
    fclose(f);
    return lines;
}

// the last IPv4 saved for the host with this key ("" if none)
static void saved_ip(mclient *c, const uint8_t fp[32], char *out, size_t cap) {
    char p[600], line[400], hx[65];
    hostrec r;
    out[0] = 0;
    mhex(fp, 32, hx);
    hosts_path(c, p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f))
        if (!parse_host(line, &r) && !strcmp(r.fp, hx)) { snprintf(out, cap, "%s", r.ip); break; }
    fclose(f);
}

int mclient_saved_fp(mclient *c, const char *host_id, uint8_t fp[32]) {
    char p[600], line[400];
    hosts_path(c, p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    int r = -1;
    while (fgets(line, sizeof line, f)) {
        char id[32], hx[80];
        if (sscanf(line, "%31s %79s", id, hx) == 2 && !strcmp(id, host_id) && !munhex(hx, fp, 32)) { r = 0; break; }
    }
    fclose(f);
    return r;
}

static void rewrite_hosts(mclient *c, const char *drop_id, const char *add_line) {
    char p[600], tmp[620], line[400];
    hosts_path(c, p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    FILE *o = fd < 0 ? NULL : fdopen(fd, "w");
    if (!o) return;
    FILE *f = fopen(p, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            char id[32];
            if (sscanf(line, "%31s", id) == 1 && drop_id && !strcmp(id, drop_id)) continue;
            fputs(line, o);
        }
        fclose(f);
    }
    if (add_line) fputs(add_line, o);
    fclose(o);
    rename(tmp, p);
}

int mclient_forget(mclient *c, const char *host_id) {
    rewrite_hosts(c, host_id, NULL);
    return 0;
}

static void save_host(mclient *c) {
    char hx[65], line[400], name[64];
    mhex(c->grant.host_fp, 32, hx);
    snprintf(name, sizeof name, "%s", c->grant.host_name);
    for (char *q = name; *q; q++) if ((unsigned char)*q < 32) *q = ' ';
    char addr[180];
    if (c->ip[0] && strcmp(c->ip, c->addr)) snprintf(addr, sizeof addr, "%s,%s", c->addr, c->ip);
    else snprintf(addr, sizeof addr, "%s", c->addr);
    snprintf(line, sizeof line, "%s %s %d %s %s\n", c->grant.host_id, hx, c->port, addr, name);
    rewrite_hosts(c, c->grant.host_id, line);
}

// ---------------------------------------------------------------- connect / auth
static int fail(char *err, size_t cap, int code, const char *msg) {
    if (err && cap) snprintf(err, cap, "%s", msg);
    return code;
}

static int read_error(const mmsg *m, char *err, size_t cap) {
    uint16_t code = M_E_PROTO;
    uint32_t retry = 0;
    char text[128] = "error";
    tlv_get_u16(m->data, m->len, T_CODE, &code);
    tlv_get_u32(m->data, m->len, T_RETRY, &retry);
    tlv_get_str(m->data, m->len, T_TEXT, text, sizeof text);
    if (err && cap) {
        if (retry) snprintf(err, cap, "%s (retry in %u s)", text, retry);
        else snprintf(err, cap, "%s", text);
    }
    return code;
}

int mclient_connect(mclient *c, const char *host, int port, int method, const char *secret, int remember,
                    const uint8_t *expect_fp, mgrant *g, char *err, size_t errlen) {
    memset(&c->grant, 0, sizeof c->grant);
    snprintf(c->addr, sizeof c->addr, "%s", host);
    c->ip[0] = 0;
    c->port = port;
    // A saved host also has the IPv4 it was last reached at: try it when the address fails (a
    // .local name doesn't resolve over a VPN, or mDNS misses a dozing host).
    char last[48] = "";
    if (expect_fp) saved_ip(c, expect_fp, last, sizeof last);
    int alt = last[0] && strcmp(last, host), via_last = 0;
    int fd = mnet_connect(host, port, alt ? 5000 : 8000);
    if (fd < 0 && alt) {
        fd = mnet_connect(last, port, 5000);
        via_last = fd >= 0;
    }
    if (fd < 0) return fail(err, errlen, M_E_PROTO, "cannot reach host");
    mnet_peer_ip(fd, c->ip, sizeof c->ip);
    if (c->ip[0] == '?') c->ip[0] = 0;
    mconn *k = mconn_new(fd, c->ssl, 0);
    if (!k) return fail(err, errlen, M_E_PROTO, "out of memory");
    int code = M_E_PROTO;
    mbuf o;
    mbuf_init(&o);
    BIGNUM *x = NULL, *A = NULL, *B = NULL;
    if (mconn_handshake(k, 10000)) { code = fail(err, errlen, M_E_PROTO, "TLS handshake failed"); goto bad; }
    uint8_t fp_h[32];
    if (mconn_peer_fp(k, fp_h)) { code = fail(err, errlen, M_E_PROTO, "no host key"); goto bad; }
    if (expect_fp && CRYPTO_memcmp(expect_fp, fp_h, 32)) {
        // Refused either way. At the fallback address it usually means the IP now belongs to
        // another device (DHCP), so it isn't reported as a changed key.
        code = via_last ? fail(err, errlen, M_E_PROTO, "cannot reach host (another device has its last address)")
                        : fail(err, errlen, M_E_HOSTKEY, "HOST KEY CHANGED: refusing to connect");
        goto bad;
    }
    memcpy(c->grant.host_fp, fp_h, 32);
    tlv_u8(&o, T_PROTO, M_PROTO_VERSION);
    tlv_str(&o, T_NAME, c->name);
    tlv_str(&o, T_MODEL, c->model);
    tlv_str(&o, T_OS, c->os);
    tlv_u8(&o, T_WANT, (uint8_t)method);
    mconn_queue(k, M_CH_CONTROL, M_HELLO, o.p, (uint32_t)o.len);
    uint64_t deadline = mnow_ms() + M_AUTH_DEADLINE_MS;
    mmsg m;
    if (mconn_expect(k, deadline, &m) != 1) { code = fail(err, errlen, M_E_PROTO, "no reply from host"); goto bad; }
    if (m.type == M_ERROR) { code = read_error(&m, err, errlen); goto bad; }
    if (m.type != M_HELLO) { code = fail(err, errlen, M_E_PROTO, "unexpected reply"); goto bad; }
    uint8_t methods = 0;
    tlv_get_u8(m.data, m.len, T_METHODS, &methods);
    tlv_get_str(m.data, m.len, T_HOSTID, c->grant.host_id, sizeof c->grant.host_id);
    tlv_get_str(m.data, m.len, T_NAME, c->grant.host_name, sizeof c->grant.host_name);
    tlv_get_str(m.data, m.len, T_MODEL, c->grant.host_model, sizeof c->grant.host_model);
    tlv_get_str(m.data, m.len, T_OS, c->grant.host_os, sizeof c->grant.host_os);

    if (method == M_AUTH_PIN || method == M_AUTH_PASSWORD) {
        if (!secret || !*secret) { code = fail(err, errlen, M_E_AUTH, "missing PIN/password"); goto bad; }
        mbuf_reset(&o);
        tlv_u8(&o, T_METHOD, (uint8_t)method);
        mconn_queue(k, M_CH_CONTROL, M_AUTH_START, o.p, (uint32_t)o.len);
        if (mconn_expect(k, deadline, &m) != 1) { code = fail(err, errlen, M_E_PROTO, "no challenge"); goto bad; }
        if (m.type == M_ERROR) { code = read_error(&m, err, errlen); goto bad; }
        const uint8_t *salt, *Bp;
        size_t sl, Bl;
        uint8_t kdf = 0;
        uint32_t km = 0, kt = 0;
        if (m.type != M_CHALLENGE || tlv_find(m.data, m.len, T_SALT, &salt, &sl) != 1 || sl != 16 ||
            tlv_find(m.data, m.len, T_B, &Bp, &Bl) != 1 || !Bl || Bl > 384 || !tlv_get_u8(m.data, m.len, T_KDF, &kdf)) {
            code = fail(err, errlen, M_E_PROTO, "bad challenge");
            goto bad;
        }
        if (method == M_AUTH_PIN) {
            if (kdf != M_KDF_PIN) { code = fail(err, errlen, M_E_PROTO, "bad kdf"); goto bad; }
            x = msrp_x_pin(salt, secret);
        } else {
            tlv_get_u32(m.data, m.len, T_KDF_M, &km);
            tlv_get_u32(m.data, m.len, T_KDF_T, &kt);
            // never let a host talk us into a cheaper KDF than the protocol minimum
            if (kdf != M_KDF_ARGON2ID || km < M_ARGON2_MIN_M_KIB || kt < M_ARGON2_MIN_T || km > 262144 || kt > 16) {
                code = fail(err, errlen, M_E_PROTO, "host asked for weak/odd KDF parameters");
                goto bad;
            }
            x = msrp_x_password(salt, secret, km, kt);
        }
        B = BN_bin2bn(Bp, (int)Bl, NULL);
        uint8_t K[32], E[32], m1[32], m2[32], Ab[384];
        if (!x || !B || msrp_client_key(B, x, &A, K) || mconn_exporter(k, E) ||
            msrp_m1(K, E, A, B, c->ident.fp, fp_h, m1)) {
            code = fail(err, errlen, M_E_AUTH, "key exchange failed");
            goto bad;
        }
        int Al = mbn_to(A, Ab, sizeof Ab);
        mbuf_reset(&o);
        tlv_put(&o, T_A, Ab, (size_t)Al);
        tlv_put(&o, T_M1, m1, 32);
        tlv_u8(&o, T_REMEMBER, (uint8_t)(remember ? 1 : 0));
        mconn_queue(k, M_CH_CONTROL, M_PROOF, o.p, (uint32_t)o.len);
        if (mconn_expect(k, deadline, &m) != 1) { code = fail(err, errlen, M_E_PROTO, "no proof reply"); goto bad; }
        if (m.type == M_ERROR) { code = read_error(&m, err, errlen); goto bad; }
        const uint8_t *m2p;
        size_t m2l;
        if (m.type != M_PROOF_OK || tlv_find(m.data, m.len, T_M2, &m2p, &m2l) != 1 || m2l != 32 ||
            msrp_m2(K, E, m1, fp_h, c->ident.fp, m2) || CRYPTO_memcmp(m2, m2p, 32)) {
            OPENSSL_cleanse(K, sizeof K);
            code = fail(err, errlen, M_E_AUTH, "host failed to prove the secret (wrong host?)");
            goto bad;
        }
        OPENSSL_cleanse(K, sizeof K);
    }
    if (mconn_expect(k, deadline, &m) != 1) { code = fail(err, errlen, M_E_PROTO, "no grant"); goto bad; }
    if (m.type == M_ERROR) { code = read_error(&m, err, errlen); goto bad; }
    if (m.type != M_GRANTED) { code = fail(err, errlen, M_E_PROTO, "unexpected message"); goto bad; }
    uint8_t role = 0, tr = 0;
    uint16_t w = 0, hh = 0;
    tlv_get_u8(m.data, m.len, T_ROLE, &role);
    tlv_get_u8(m.data, m.len, T_TRUSTED, &tr);
    tlv_get_u16(m.data, m.len, T_WIDTH, &w);
    tlv_get_u16(m.data, m.len, T_HEIGHT, &hh);
    if (!w || !hh || w > 4096 || hh > 4096) { code = fail(err, errlen, M_E_PROTO, "bad screen size"); goto bad; }
    c->grant.role = role;
    c->grant.trusted = tr;
    c->grant.width = w;
    c->grant.height = hh;
    if (method == M_AUTH_PIN || (method == M_AUTH_PASSWORD && remember) || method == M_AUTH_TRUSTED) save_host(c);
    mconn_set_maxlen(k, M_POSTAUTH_MAX);
    pthread_mutex_lock(&c->mu);
    c->conn = k;
    c->local_close = 0;
    pthread_mutex_unlock(&c->mu);
    if (g) *g = c->grant;
    BN_clear_free(x);
    BN_free(A);
    BN_free(B);
    mbuf_free(&o);
    return 0;
bad:
    BN_clear_free(x);
    BN_free(A);
    BN_free(B);
    mbuf_free(&o);
    mconn_free(k);
    return code ? code : M_E_PROTO;
}

// ---------------------------------------------------------------- session
static void queue(mclient *c, uint8_t chan, uint8_t type, const void *p, uint32_t n) {
    pthread_mutex_lock(&c->mu);
    if (chan == M_CH_INPUT) c->last_input = mnow_ms();
    if (c->conn) mconn_queue(c->conn, chan, type, p, n);
    pthread_mutex_unlock(&c->mu);
}

void mclient_touch(mclient *c, int phase, double x, double y) {
    if (x < 0) x = 0; else if (x > 1) x = 1;
    if (y < 0) y = 0; else if (y > 1) y = 1;
    uint8_t b[5];
    b[0] = (uint8_t)phase;
    wr16(b + 1, (uint16_t)(x * 65535.0 + 0.5));
    wr16(b + 3, (uint16_t)(y * 65535.0 + 0.5));
    queue(c, M_CH_INPUT, M_TOUCH, b, 5);
}
void mclient_button(mclient *c, int code) { uint8_t b = (uint8_t)code; queue(c, M_CH_INPUT, M_BUTTON, &b, 1); }
void mclient_intent(mclient *c, int code) { uint8_t b = (uint8_t)code; queue(c, M_CH_INPUT, M_INTENT, &b, 1); }
void mclient_keyframe(mclient *c) { queue(c, M_CH_CONTROL, M_KEYFRAME_REQ, NULL, 0); }
void mclient_text(mclient *c, const char *utf8, size_t len) {
    if (!utf8 || !len) return;
    if (len > M_TEXT_MAX) len = M_TEXT_MAX;
    queue(c, M_CH_INPUT, M_TEXT, utf8, (uint32_t)len);
}
void mclient_stats(mclient *c, int *rtt_ms, uint64_t *rx_bytes) {
    pthread_mutex_lock(&c->mu);
    if (rtt_ms) *rtt_ms = c->rtt_ms;
    if (rx_bytes) *rx_bytes = c->rx_bytes;
    pthread_mutex_unlock(&c->mu);
}

void mclient_disconnect(mclient *c) {
    pthread_mutex_lock(&c->mu);
    if (c->conn) {
        c->local_close = 1;
        mconn_queue(c->conn, M_CH_CONTROL, M_BYE, NULL, 0);
        mconn_close_soon(c->conn);
    }
    pthread_mutex_unlock(&c->mu);
}

void mclient_run(mclient *c, const mclient_cb *cb) {
    pthread_mutex_lock(&c->mu);
    mconn *k = c->conn;
    pthread_mutex_unlock(&c->mu);
    if (!k) { if (cb && cb->closed) cb->closed(cb->ctx, "not connected"); return; }
    int w = c->grant.width, h = c->grant.height;
    size_t stride = (size_t)w * 4;
    uint8_t *fb = calloc((size_t)h, stride);
    const char *reason = "connection lost";
    uint64_t last_ping = mnow_ms(), last_rx = mnow_ms();
    pthread_mutex_lock(&c->mu);
    c->rtt_ms = -1;
    c->rx_bytes = 0;
    pthread_mutex_unlock(&c->mu);
    mbuf o;
    mbuf_init(&o);
    while (fb) {
        mmsg m;
        int r = mconn_poll(k, 100, &m);
        uint64_t now = mnow_ms();
        if (r < 0) { if (c->local_close) reason = "disconnected"; break; }
        if (r == 1) {
            last_rx = now;
            pthread_mutex_lock(&c->mu);
            c->rx_bytes += m.len + M_HDR_LEN;
            pthread_mutex_unlock(&c->mu);
            if (m.chan == M_CH_CONTROL && m.type == M_PONG) {
                uint64_t ts = 0;
                if (tlv_get_u64(m.data, m.len, T_TS, &ts) == 1 && ts <= now) {   // 1 = found
                    pthread_mutex_lock(&c->mu);
                    c->rtt_ms = (int)(now - ts);
                    pthread_mutex_unlock(&c->mu);
                }
            } else if (m.chan == M_CH_VIDEO && m.type == M_FRAME) {
                uint32_t fid;
                int dx, dy, dw, dh;
                if (mdec_apply(fb, w, h, stride, m.data, m.len, &fid, &dx, &dy, &dw, &dh) == 0) {
                    if (cb && cb->frame && dw > 0) cb->frame(cb->ctx, fb, w, h, stride, dx, dy, dw, dh);
                } else {
                    mconn_queue(k, M_CH_CONTROL, M_KEYFRAME_REQ, NULL, 0);
                }
                mbuf_reset(&o);
                tlv_u32(&o, T_FRAMEID, fid);
                mconn_queue(k, M_CH_CONTROL, M_FRAME_ACK, o.p, (uint32_t)o.len);
            } else if (m.chan == M_CH_CONTROL && m.type == M_BYE) {
                reason = "host ended the session";
                break;
            } else if (m.chan == M_CH_CONTROL && m.type == M_ERROR) {
                reason = "host error";
                break;
            }
        }
        pthread_mutex_lock(&c->mu);
        int warm = c->last_input && now - c->last_input < M_WARM_MS;
        pthread_mutex_unlock(&c->mu);
        if (now - last_ping >= (warm ? M_PING_WARM_MS : M_PING_MS)) {
            mbuf_reset(&o);
            tlv_u64(&o, T_TS, now);
            mconn_queue(k, M_CH_CONTROL, M_PING, o.p, (uint32_t)o.len);
            last_ping = now;
        }
        if (now - last_rx > M_CLIENT_DEAD_MS) { reason = "host stopped responding"; break; }
    }
    mbuf_free(&o);
    free(fb);
    pthread_mutex_lock(&c->mu);
    c->conn = NULL;
    pthread_mutex_unlock(&c->mu);
    mconn_free(k);
    if (cb && cb->closed) cb->closed(cb->ctx, reason);
}
