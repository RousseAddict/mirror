// Client side of libmirror: identity + saved hosts, connect/auth, frame loop, input.
#ifndef MIRROR_CLIENT_H
#define MIRROR_CLIENT_H
#include <stdint.h>
#include <stddef.h>

typedef struct mclient mclient;

typedef struct {
    int role, trusted, width, height;
    char host_id[16], host_name[64], host_model[48], host_os[32];
    uint8_t host_fp[32];
} mgrant;

typedef struct {
    void *ctx;
    // called on the session thread after each decoded frame; fb is valid only during the call
    void (*frame)(void *ctx, const uint8_t *fb, int w, int h, size_t stride, int dx, int dy, int dw, int dh);
    void (*closed)(void *ctx, const char *reason);
} mclient_cb;

mclient *mclient_open(const char *datadir, const char *name, const char *model, const char *os);
void mclient_free(mclient *c);
const uint8_t *mclient_fp(mclient *c);

// Blocking: TCP + TLS + auth. method = M_AUTH_TRUSTED / M_AUTH_PIN / M_AUTH_PASSWORD.
// expect_fp (32 bytes) pins the host key; NULL = first contact (pin learnt on success).
// Saves the host after PIN, or after password with remember=1. 0 = granted, else error code.
// With expect_fp, if `host` can't be reached, the IPv4 last saved for that key is tried too.
int mclient_connect(mclient *c, const char *host, int port, int method, const char *secret, int remember,
                    const uint8_t *expect_fp, mgrant *g, char *err, size_t errlen);
// Blocking frame loop until the session ends. Call after a successful connect.
void mclient_run(mclient *c, const mclient_cb *cb);
// thread-safe, no-ops when not connected
void mclient_touch(mclient *c, int phase, double x, double y);   // x, y in 0..1 portrait
void mclient_button(mclient *c, int code);
void mclient_intent(mclient *c, int code);
void mclient_keyframe(mclient *c);
void mclient_text(mclient *c, const char *utf8, size_t len);    // ≤ M_TEXT_MAX bytes per call
// Live numbers for a stats overlay: last ping round trip (-1 unknown), bytes received so far.
void mclient_stats(mclient *c, int *rtt_ms, uint64_t *rx_bytes);
void mclient_disconnect(mclient *c);

// saved hosts: lines "host_id fp_hex port addr last_ipv4|- name\n"
int mclient_saved_hosts(mclient *c, char *out, size_t cap);
int mclient_saved_fp(mclient *c, const char *host_id, uint8_t fp[32]);  // 0 found
int mclient_forget(mclient *c, const char *host_id);

#endif
