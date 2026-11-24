// Identity keys, fingerprints, KDFs, SRP-6a and TLS contexts (OpenSSL 3.x).
#ifndef MIRROR_CRYPTO_H
#define MIRROR_CRYPTO_H
#include <stddef.h>
#include <stdint.h>
#include <openssl/ssl.h>
#include <openssl/bn.h>

int mcrypto_init(void);

typedef struct {
    EVP_PKEY *key;
    X509 *cert;
    uint8_t fp[32];  // SHA-256 of SubjectPublicKeyInfo
} mident;

// Loads <dir>/identity.key + identity.crt, or creates them (Ed25519, self-signed, 0600).
int mident_load_or_create(mident *id, const char *dir);
void mident_free(mident *id);
int mfp_of_pkey(EVP_PKEY *k, uint8_t out[32]);
void mhex(const uint8_t *p, size_t n, char *out);        // out: 2n+1
int munhex(const char *s, uint8_t *out, size_t n);       // exactly 2n hex chars
void mfp_short(const uint8_t fp[32], char out[10]);      // "XXXX-XXXX"
int mrand(void *p, size_t n);
int mrand_digits(char *out, int ndigits);                // NUL-terminated
int mrand_password(char *out, int nchars);               // unambiguous base32, NUL-terminated

int margon2id(const char *pw, const uint8_t *salt, size_t saltlen, uint32_t m_kib, uint32_t t, uint8_t out[32]);
int msha256(const void *p, size_t n, uint8_t out[32]);
int mhmac256(const uint8_t *key, size_t klen, const uint8_t *p, size_t n, uint8_t out[32]);

// ---- SRP-6a (RFC 5054 3072-bit group, OpenSSL SRP_Calc_* primitives) ----
const BIGNUM *msrp_N(void);
const BIGNUM *msrp_g(void);
BIGNUM *msrp_x_pin(const uint8_t salt[16], const char *pin);
BIGNUM *msrp_x_password(const uint8_t salt[16], const char *pw, uint32_t m_kib, uint32_t t);
BIGNUM *msrp_verifier(const BIGNUM *x);                  // g^x mod N
// host: random b, B = kv + g^b
int msrp_host_start(const BIGNUM *v, BIGNUM **b, BIGNUM **B);
// host: from A → K (rejects A % N == 0)
int msrp_host_key(const BIGNUM *A, const BIGNUM *v, const BIGNUM *b, const BIGNUM *B, uint8_t K[32]);
// client: from B, x → A (out) and K (rejects B % N == 0)
int msrp_client_key(const BIGNUM *B, const BIGNUM *x, BIGNUM **A, uint8_t K[32]);
// session-bound proofs (see docs/protocol.md)
int msrp_m1(const uint8_t K[32], const uint8_t E[32], const BIGNUM *A, const BIGNUM *B,
            const uint8_t fp_c[32], const uint8_t fp_h[32], uint8_t out[32]);
int msrp_m2(const uint8_t K[32], const uint8_t E[32], const uint8_t m1[32],
            const uint8_t fp_h[32], const uint8_t fp_c[32], uint8_t out[32]);
int mbn_to(const BIGNUM *bn, uint8_t *out, size_t cap); // returns length or -1

// TLS 1.3-only context presenting `id`; the peer's cert is accepted at the TLS layer
// (authorisation happens above it: pinned fp or SRP).
SSL_CTX *mtls_ctx(int server, const mident *id);

#endif
