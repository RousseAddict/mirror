// One TLS connection = one owner thread. All OpenSSL calls happen in mconn_poll()/handshake on
// that thread; other threads only call mconn_queue() (thread-safe, wakes the owner via a pipe).
#ifndef MIRROR_CONN_H
#define MIRROR_CONN_H
#include <stdint.h>
#include <stddef.h>
#include <openssl/ssl.h>

typedef struct mconn mconn;

typedef struct {
    uint8_t chan, type;
    uint32_t len;
    const uint8_t *data;  // valid until the next mconn_poll()
} mmsg;

int mnet_listen(int port, int loopback_only);                       // returns fd or -1
int mnet_connect(const char *host, int port, int timeout_ms);       // returns fd or -1
void mnet_peer_ip(int fd, char *out, size_t cap);
uint64_t mnow_ms(void);

mconn *mconn_new(int fd, SSL_CTX *ctx, int server);
void mconn_free(mconn *c);                       // closes the socket
int mconn_handshake(mconn *c, int timeout_ms);   // 0 ok
void mconn_set_maxlen(mconn *c, uint32_t maxlen);
int mconn_peer_fp(mconn *c, uint8_t fp[32]);
int mconn_exporter(mconn *c, uint8_t out[32]);
int mconn_fd(mconn *c);

// thread-safe; copies the payload
int mconn_queue(mconn *c, uint8_t chan, uint8_t type, const void *payload, uint32_t len);
// owner thread: flush the queue, then wait up to timeout_ms for one message.
// returns 1 (message in *out), 0 (timeout or woken), -1 (closed / error / protocol violation)
int mconn_poll(mconn *c, int timeout_ms, mmsg *out);
// owner thread: wait for a message of chan 0, skipping PINGs, until the absolute deadline
int mconn_expect(mconn *c, uint64_t deadline_ms, mmsg *out);
void mconn_wake(mconn *c);   // thread-safe: interrupt a waiting mconn_poll()
void mconn_close_soon(mconn *c);  // thread-safe: next poll returns -1

#endif
