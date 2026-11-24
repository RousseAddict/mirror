// cryptobench — Phase 0 spikes NET-1 (AEAD throughput) and NET-3 (SRP-6a 3072 + Argon2id
// timings) on the device, using the vendored OpenSSL 3.4.6 (built no-asm) that all the
// sibling apps embed. Pure computation: no network, no files.
#define OPENSSL_SUPPRESS_DEPRECATED 1  // SRP_* is deprecated in 3.x but still shipped
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mach/mach_time.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/rand.h>
#include <openssl/bn.h>
#include <openssl/srp.h>
#include <openssl/crypto.h>
#include <openssl/opensslv.h>

static double now_ms(void) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    return (double)mach_absolute_time() * tb.numer / tb.denom / 1e6;
}

static void aead(const char *name, const EVP_CIPHER *c, size_t buflen, int iters) {
    unsigned char key[32], iv[12], tag[16];
    RAND_bytes(key, sizeof key);
    RAND_bytes(iv, sizeof iv);
    unsigned char *in = calloc(1, buflen), *out = malloc(buflen + 32);
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int len;
    double t0 = now_ms();
    for (int i = 0; i < iters; i++) {
        iv[0] = (unsigned char)i;
        EVP_EncryptInit_ex(ctx, c, NULL, key, iv);
        EVP_EncryptUpdate(ctx, out, &len, in, (int)buflen);
        EVP_EncryptFinal_ex(ctx, out + len, &len);
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, tag);
    }
    double ms = now_ms() - t0;
    double mb = (double)buflen * iters / 1048576.0;
    printf("  %-20s %zu B x %d: %.1f MB in %.0f ms = %.1f MB/s\n", name, buflen, iters, mb, ms,
           mb / (ms / 1000));
    EVP_CIPHER_CTX_free(ctx);
    free(in);
    free(out);
}

static void keyops(void) {
    double t0 = now_ms();
    EVP_PKEY *ed = EVP_PKEY_Q_keygen(NULL, NULL, "ED25519");
    double t1 = now_ms();
    unsigned char msg[64] = {0}, sig[64];
    size_t siglen = sizeof sig;
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    EVP_DigestSignInit(md, NULL, NULL, NULL, ed);
    EVP_DigestSign(md, sig, &siglen, msg, sizeof msg);
    double t2 = now_ms();
    EVP_MD_CTX_reset(md);
    EVP_DigestVerifyInit(md, NULL, NULL, NULL, ed);
    int ok = EVP_DigestVerify(md, sig, siglen, msg, sizeof msg);
    double t3 = now_ms();
    printf("  ed25519 keygen %.1f ms, sign %.1f ms, verify %.1f ms (ok=%d)\n", t1 - t0, t2 - t1, t3 - t2, ok);
    EVP_MD_CTX_free(md);
    EVP_PKEY_free(ed);

    t0 = now_ms();
    EVP_PKEY *a = EVP_PKEY_Q_keygen(NULL, NULL, "X25519"), *b = EVP_PKEY_Q_keygen(NULL, NULL, "X25519");
    t1 = now_ms();
    EVP_PKEY_CTX *dc = EVP_PKEY_CTX_new(a, NULL);
    unsigned char sec[32];
    size_t seclen = sizeof sec;
    EVP_PKEY_derive_init(dc);
    EVP_PKEY_derive_set_peer(dc, b);
    ok = EVP_PKEY_derive(dc, sec, &seclen);
    t2 = now_ms();
    printf("  x25519 2x keygen %.1f ms, derive %.1f ms (ok=%d)\n", t1 - t0, t2 - t1, ok);
    EVP_PKEY_CTX_free(dc);
    EVP_PKEY_free(a);
    EVP_PKEY_free(b);
}

static void srp(const char *group) {
    SRP_gN *gN = SRP_get_default_gN(group);
    if (!gN) { printf("  srp %s: group missing\n", group); return; }
    const char *user = "mirror", *pass = "123456";
    BIGNUM *s = NULL, *v = NULL;
    double t0 = now_ms();
    SRP_create_verifier_BN(user, pass, &s, &v, gN->N, gN->g);
    double tv = now_ms() - t0;

    BIGNUM *a = BN_new(), *b = BN_new();
    BN_rand(a, 256, BN_RAND_TOP_ANY, BN_RAND_BOTTOM_ANY);
    BN_rand(b, 256, BN_RAND_TOP_ANY, BN_RAND_BOTTOM_ANY);

    t0 = now_ms();
    BIGNUM *B = SRP_Calc_B(b, gN->N, gN->g, v);                 // host
    double tB = now_ms() - t0;
    t0 = now_ms();
    BIGNUM *A = SRP_Calc_A(a, gN->N, gN->g);                    // client
    BIGNUM *u = SRP_Calc_u(A, B, gN->N);
    BIGNUM *x = SRP_Calc_x(s, user, pass);
    BIGNUM *Kc = SRP_Calc_client_key(gN->N, B, gN->g, x, a, u);
    double tc = now_ms() - t0;
    t0 = now_ms();
    BIGNUM *Ks = SRP_Calc_server_key(A, v, u, b, gN->N);       // host
    double ts = now_ms() - t0;
    printf("  srp-%s: verifier %.0f ms | host B %.0f ms + key %.0f ms | client A+key %.0f ms | keys match=%d\n",
           group, tv, tB, ts, tc, Kc && Ks && !BN_cmp(Kc, Ks));
    BN_free(s); BN_free(v); BN_free(a); BN_free(b); BN_free(A); BN_free(B);
    BN_free(u); BN_free(x); BN_free(Kc); BN_free(Ks);
}

static void argon2(uint32_t mem_kib, uint32_t iter) {
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "ARGON2ID", NULL);
    if (!kdf) { printf("  argon2id: not available\n"); return; }
    EVP_KDF_CTX *k = EVP_KDF_CTX_new(kdf);
    unsigned char salt[16], out[32];
    RAND_bytes(salt, sizeof salt);
    const char *pw = "correct horse battery staple";
    uint32_t lanes = 1, threads = 1;
    OSSL_PARAM p[] = {
        OSSL_PARAM_construct_octet_string("pass", (void *)pw, strlen(pw)),
        OSSL_PARAM_construct_octet_string("salt", salt, sizeof salt),
        OSSL_PARAM_construct_uint32("iter", &iter),
        OSSL_PARAM_construct_uint32("lanes", &lanes),
        OSSL_PARAM_construct_uint32("threads", &threads),
        OSSL_PARAM_construct_uint32("memcost", &mem_kib),
        OSSL_PARAM_construct_end(),
    };
    double t0 = now_ms();
    int ok = EVP_KDF_derive(k, out, sizeof out, p);
    printf("  argon2id m=%u MiB t=%u: %.0f ms (ok=%d)\n", mem_kib / 1024, iter, now_ms() - t0, ok);
    EVP_KDF_CTX_free(k);
    EVP_KDF_free(kdf);
}

int main(void) {
    printf("# cryptobench v1 — %s\n", OpenSSL_version(OPENSSL_VERSION));
    printf("## NET-1 AEAD (one core)\n");
    aead("chacha20-poly1305", EVP_chacha20_poly1305(), 16384, 128);
    aead("aes-128-gcm", EVP_aes_128_gcm(), 16384, 128);
    aead("aes-256-gcm", EVP_aes_256_gcm(), 16384, 64);
    aead("chacha20-poly1305", EVP_chacha20_poly1305(), 1024, 1024);
    printf("## keys\n");
    keyops();
    printf("## NET-3 SRP-6a\n");
    srp("2048");
    srp("3072");
    printf("## NET-3 Argon2id (lanes=1, threads=1)\n");
    argon2(8 * 1024, 3);
    argon2(16 * 1024, 2);
    argon2(32 * 1024, 2);
    printf("# done\n");
    return 0;
}
