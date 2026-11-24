// Host side of libmirror: persistent host state + one client session.
// Platform specifics (capture, input injection, indicator) come in through mhost_io.
#ifndef MIRROR_HOST_H
#define MIRROR_HOST_H
#include <stdint.h>
#include <stddef.h>
#include <openssl/ssl.h>

typedef struct mhost mhost;

typedef struct {
    void *ctx;
    int width, height, fps;
    const char *model, *os;
    // capture: BGRA pixels valid until the next call; 0 ok, <0 skip this frame
    int (*grab)(void *ctx, const uint8_t **px, size_t *stride);
    // channel-2 message from a client with the control role
    void (*input)(void *ctx, uint8_t type, const uint8_t *p, uint32_t len);
    // session started (active=1) / ended (0)
    void (*session)(void *ctx, int active, const char *client, int role);
} mhost_io;

// datadir must exist and be private (0700). Creates identity, host id, files on first use.
mhost *mhost_open(const char *datadir, const char *name);
void mhost_close(mhost *h);
const char *mhost_id(mhost *h);
const char *mhost_name(mhost *h);
const uint8_t *mhost_fp(mhost *h);

int mhost_pair_open(mhost *h, char pin[7]);              // new PIN, 120 s, 3 tries
void mhost_pair_close(mhost *h);
int mhost_password_set(mhost *h, const char *pw);        // stores salt + SRP verifier only
int mhost_password_gen(mhost *h, char *out, size_t cap); // 10 chars ≈ 50 bits, returned once
void mhost_password_clear(mhost *h);
int mhost_trusted_dump(mhost *h, char *out, size_t cap); // "XXXX-XXXX <hex> <role> <name>\n"...
int mhost_revoke(mhost *h, const char *fp_prefix);       // hex prefix ≥ 8 chars; returns count
int mhost_status(mhost *h, char *out, size_t cap);       // one line, key=value
void mhost_audit(mhost *h, const char *fmt, ...);

// Serves one TCP client on the calling thread until it disconnects (or mhost_kick_all).
void mhost_serve(mhost *h, int fd, const mhost_io *io);
void mhost_kick_all(mhost *h);
int mhost_sessions(mhost *h);

#endif
