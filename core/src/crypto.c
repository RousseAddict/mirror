#define OPENSSL_SUPPRESS_DEPRECATED 1  // SRP_* is deprecated in OpenSSL 3 but still shipped
#include "mirror/crypto.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/srp.h>
#include <openssl/x509.h>

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static int g_ok;
static void init_once(void) {
    g_ok = OPENSSL_init_ssl(0, NULL) == 1;
}
int mcrypto_init(void) {
    pthread_once(&g_once, init_once);
    return g_ok ? 0 : -1;
}

int mrand(void *p, size_t n) { return RAND_bytes(p, (int)n) == 1 ? 0 : -1; }

int mrand_digits(char *out, int nd) {
    for (int i = 0; i < nd; i++) {
        uint8_t r;
        do { if (mrand(&r, 1)) return -1; } while (r >= 250);  // unbiased mod 10
        out[i] = (char)('0' + r % 10);
    }
    out[nd] = 0;
    return 0;
}

int mrand_password(char *out, int nc) {
    static const char a[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";  // 31 symbols, no 0/O/1/I/L
    for (int i = 0; i < nc; i++) {
        uint8_t r;
        do { if (mrand(&r, 1)) return -1; } while (r >= 248);  // 248 = 8*31
        out[i] = a[r % 31];
    }
    out[nc] = 0;
    return 0;
}

void mhex(const uint8_t *p, size_t n, char *out) {
    static const char h[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { out[2 * i] = h[p[i] >> 4]; out[2 * i + 1] = h[p[i] & 15]; }
    out[2 * n] = 0;
}

int munhex(const char *s, uint8_t *out, size_t n) {
    if (strlen(s) != 2 * n) return -1;
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        if (sscanf(s + 2 * i, "%2x", &v) != 1) return -1;
        out[i] = (uint8_t)v;
    }
    return 0;
}

void mfp_short(const uint8_t fp[32], char out[10]) {
    char h[65];
    mhex(fp, 32, h);
    snprintf(out, 10, "%.4s-%.4s", h, h + 4);
    for (int i = 0; out[i]; i++) if (out[i] >= 'a' && out[i] <= 'f') out[i] -= 32;
}

int msha256(const void *p, size_t n, uint8_t out[32]) {
    unsigned int l = 32;
    return EVP_Digest(p, n, out, &l, EVP_sha256(), NULL) == 1 ? 0 : -1;
}

int mhmac256(const uint8_t *key, size_t klen, const uint8_t *p, size_t n, uint8_t out[32]) {
    size_t ol = 0;
    unsigned char *r = EVP_Q_mac(NULL, "HMAC", NULL, "SHA256", NULL, key, klen, p, n, out, 32, &ol);
    return (r && ol == 32) ? 0 : -1;
}

int mfp_of_pkey(EVP_PKEY *k, uint8_t out[32]) {
    unsigned char *der = NULL;
    int n = i2d_PUBKEY(k, &der);
    if (n <= 0) return -1;
    int r = msha256(der, (size_t)n, out);
    OPENSSL_free(der);
    return r;
}

static int write_private(const char *path, EVP_PKEY *k) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); return -1; }
    int ok = PEM_write_PrivateKey(f, k, NULL, NULL, 0, NULL, NULL);
    fclose(f);
    return ok ? 0 : -1;
}

static int write_cert(const char *path, X509 *c) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); return -1; }
    int ok = PEM_write_X509(f, c);
    fclose(f);
    return ok ? 0 : -1;
}

static X509 *make_cert(EVP_PKEY *k) {
    X509 *c = X509_new();
    if (!c) return NULL;
    uint8_t serial[8];
    mrand(serial, sizeof serial);
    serial[0] &= 0x7F;
    BIGNUM *sn = BN_bin2bn(serial, sizeof serial, NULL);
    BN_to_ASN1_INTEGER(sn, X509_get_serialNumber(c));
    BN_free(sn);
    X509_set_version(c, 2);
    X509_gmtime_adj(X509_getm_notBefore(c), -86400);
    X509_gmtime_adj(X509_getm_notAfter(c), 50L * 365 * 86400);
    X509_set_pubkey(c, k);
    X509_NAME *nm = X509_get_subject_name(c);
    X509_NAME_add_entry_by_txt(nm, "CN", MBSTRING_ASC, (const unsigned char *)"mirror", -1, -1, 0);
    X509_set_issuer_name(c, nm);
    if (!X509_sign(c, k, NULL)) { X509_free(c); return NULL; }  // Ed25519: no digest
    return c;
}

int mident_load_or_create(mident *id, const char *dir) {
    char kp[1024], cp[1024];
    memset(id, 0, sizeof *id);
    snprintf(kp, sizeof kp, "%s/identity.key", dir);
    snprintf(cp, sizeof cp, "%s/identity.crt", dir);
    FILE *f = fopen(kp, "r");
    if (f) {
        id->key = PEM_read_PrivateKey(f, NULL, NULL, NULL);
        fclose(f);
        f = fopen(cp, "r");
        if (f) { id->cert = PEM_read_X509(f, NULL, NULL, NULL); fclose(f); }
    }
    if (!id->key || !id->cert) {
        EVP_PKEY_free(id->key);
        X509_free(id->cert);
        id->key = EVP_PKEY_Q_keygen(NULL, NULL, "ED25519");
        if (!id->key) return -1;
        id->cert = make_cert(id->key);
        if (!id->cert || write_private(kp, id->key) || write_cert(cp, id->cert)) {
            mident_free(id);
            return -1;
        }
    }
    return mfp_of_pkey(id->key, id->fp);
}

void mident_free(mident *id) {
    EVP_PKEY_free(id->key);
    X509_free(id->cert);
    memset(id, 0, sizeof *id);
}

int margon2id(const char *pw, const uint8_t *salt, size_t saltlen, uint32_t m_kib, uint32_t t, uint8_t out[32]) {
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "ARGON2ID", NULL);
    if (!kdf) return -1;
    EVP_KDF_CTX *k = EVP_KDF_CTX_new(kdf);
    uint32_t lanes = 1, threads = 1;
    OSSL_PARAM p[] = {
        OSSL_PARAM_construct_octet_string("pass", (void *)pw, strlen(pw)),
        OSSL_PARAM_construct_octet_string("salt", (void *)salt, saltlen),
        OSSL_PARAM_construct_uint32("iter", &t),
        OSSL_PARAM_construct_uint32("lanes", &lanes),
        OSSL_PARAM_construct_uint32("threads", &threads),
        OSSL_PARAM_construct_uint32("memcost", &m_kib),
        OSSL_PARAM_construct_end(),
    };
    int ok = k && EVP_KDF_derive(k, out, 32, p) == 1;
    EVP_KDF_CTX_free(k);
    EVP_KDF_free(kdf);
    return ok ? 0 : -1;
}

// ---------------------------------------------------------------- SRP
static SRP_gN *gN(void) {
    static SRP_gN *g;
    if (!g) g = SRP_get_default_gN("3072");
    return g;
}
const BIGNUM *msrp_N(void) { return gN() ? gN()->N : NULL; }
const BIGNUM *msrp_g(void) { return gN() ? gN()->g : NULL; }

static BIGNUM *bn_from_hash(const uint8_t h[32]) { return BN_bin2bn(h, 32, NULL); }

BIGNUM *msrp_x_pin(const uint8_t salt[16], const char *pin) {
    uint8_t buf[16 + 10 + 32], h[32];
    size_t pl = strlen(pin);
    if (pl > 32) return NULL;
    memcpy(buf, salt, 16);
    memcpy(buf + 16, "mirror-pin", 10);
    memcpy(buf + 26, pin, pl);
    if (msha256(buf, 26 + pl, h)) return NULL;
    return bn_from_hash(h);
}

BIGNUM *msrp_x_password(const uint8_t salt[16], const char *pw, uint32_t m_kib, uint32_t t) {
    uint8_t h[32];
    if (margon2id(pw, salt, 16, m_kib, t, h)) return NULL;
    return bn_from_hash(h);
}

BIGNUM *msrp_verifier(const BIGNUM *x) {
    BIGNUM *v = BN_new();
    BN_CTX *ctx = BN_CTX_new();
    if (!v || !ctx || !BN_mod_exp(v, msrp_g(), x, msrp_N(), ctx)) { BN_free(v); v = NULL; }
    BN_CTX_free(ctx);
    return v;
}

static BIGNUM *rand_exp(void) {
    BIGNUM *r = BN_new();
    if (r && !BN_rand(r, 256, BN_RAND_TOP_ANY, BN_RAND_BOTTOM_ANY)) { BN_free(r); r = NULL; }
    return r;
}

static int key_from_S(BIGNUM *S, uint8_t K[32]) {
    int n = BN_num_bytes(S);
    if (n <= 0 || n > 512) return -1;
    uint8_t buf[512];
    BN_bn2bin(S, buf);
    int r = msha256(buf, (size_t)n, K);
    OPENSSL_cleanse(buf, sizeof buf);
    return r;
}

int msrp_host_start(const BIGNUM *v, BIGNUM **b, BIGNUM **B) {
    *b = rand_exp();
    *B = *b ? SRP_Calc_B(*b, msrp_N(), msrp_g(), v) : NULL;
    if (!*B) { BN_free(*b); *b = NULL; return -1; }
    return 0;
}

int msrp_host_key(const BIGNUM *A, const BIGNUM *v, const BIGNUM *b, const BIGNUM *B, uint8_t K[32]) {
    if (!SRP_Verify_A_mod_N(A, msrp_N())) return -1;  // A % N != 0
    BIGNUM *u = SRP_Calc_u(A, B, msrp_N());
    BIGNUM *S = u ? SRP_Calc_server_key(A, v, u, b, msrp_N()) : NULL;
    int r = S ? key_from_S(S, K) : -1;
    BN_clear_free(S);
    BN_free(u);
    return r;
}

int msrp_client_key(const BIGNUM *B, const BIGNUM *x, BIGNUM **A, uint8_t K[32]) {
    *A = NULL;
    if (!SRP_Verify_B_mod_N(B, msrp_N())) return -1;  // B % N != 0
    BIGNUM *a = rand_exp();
    if (!a) return -1;
    *A = SRP_Calc_A(a, msrp_N(), msrp_g());
    BIGNUM *u = *A ? SRP_Calc_u(*A, B, msrp_N()) : NULL;
    BIGNUM *S = u ? SRP_Calc_client_key(msrp_N(), B, msrp_g(), x, a, u) : NULL;
    int r = S ? key_from_S(S, K) : -1;
    BN_clear_free(S);
    BN_free(u);
    BN_clear_free(a);
    if (r) { BN_free(*A); *A = NULL; }
    return r;
}

int mbn_to(const BIGNUM *bn, uint8_t *out, size_t cap) {
    int n = BN_num_bytes(bn);
    if (n <= 0 || (size_t)n > cap) return -1;
    BN_bn2bin(bn, out);
    return n;
}

int msrp_m1(const uint8_t K[32], const uint8_t E[32], const BIGNUM *A, const BIGNUM *B,
            const uint8_t fp_c[32], const uint8_t fp_h[32], uint8_t out[32]) {
    uint8_t buf[9 + 32 + 384 + 384 + 64];
    size_t n = 0;
    memcpy(buf, "mirror-M1", 9); n = 9;
    memcpy(buf + n, E, 32); n += 32;
    int l = mbn_to(A, buf + n, 384); if (l < 0) return -1; n += (size_t)l;
    l = mbn_to(B, buf + n, 384); if (l < 0) return -1; n += (size_t)l;
    memcpy(buf + n, fp_c, 32); n += 32;
    memcpy(buf + n, fp_h, 32); n += 32;
    return mhmac256(K, 32, buf, n, out);
}

int msrp_m2(const uint8_t K[32], const uint8_t E[32], const uint8_t m1[32],
            const uint8_t fp_h[32], const uint8_t fp_c[32], uint8_t out[32]) {
    uint8_t buf[9 + 32 * 4];
    memcpy(buf, "mirror-M2", 9);
    memcpy(buf + 9, E, 32);
    memcpy(buf + 41, m1, 32);
    memcpy(buf + 73, fp_h, 32);
    memcpy(buf + 105, fp_c, 32);
    return mhmac256(K, 32, buf, sizeof buf, out);
}

// ---------------------------------------------------------------- TLS
static int accept_any(int ok, X509_STORE_CTX *x) {
    (void)ok; (void)x;
    return 1;  // identity is checked above TLS (pinned fp / SRP proofs bound to the exporter)
}

SSL_CTX *mtls_ctx(int server, const mident *id) {
    if (mcrypto_init()) return NULL;
    SSL_CTX *c = SSL_CTX_new(server ? TLS_server_method() : TLS_client_method());
    if (!c) return NULL;
    SSL_CTX_set_min_proto_version(c, TLS1_3_VERSION);
    SSL_CTX_set_max_proto_version(c, TLS1_3_VERSION);
    SSL_CTX_set_ciphersuites(c, "TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256");
    SSL_CTX_set1_groups_list(c, "X25519");
    SSL_CTX_set1_sigalgs_list(c, "ed25519");
    SSL_CTX_set_options(c, SSL_OP_NO_TICKET | SSL_OP_CIPHER_SERVER_PREFERENCE | SSL_OP_PRIORITIZE_CHACHA);
    SSL_CTX_set_mode(c, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    SSL_CTX_set_session_cache_mode(c, SSL_SESS_CACHE_OFF);
    if (SSL_CTX_use_certificate(c, id->cert) != 1 || SSL_CTX_use_PrivateKey(c, id->key) != 1) {
        SSL_CTX_free(c);
        return NULL;
    }
    SSL_CTX_set_verify(c, SSL_VERIFY_PEER | (server ? SSL_VERIFY_FAIL_IF_NO_PEER_CERT : 0), accept_any);
    return c;
}
