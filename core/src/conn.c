#include "mirror/conn.h"
#include "mirror/buf.h"
#include "mirror/proto.h"
#include "mirror/crypto.h"
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <openssl/err.h>

uint64_t mnow_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000 + (uint64_t)tv.tv_usec / 1000;
}

static void set_nonblock(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }

static void sock_opts(int fd) {
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}

int mnet_listen(int port, int loopback_only) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
#ifdef __APPLE__
    a.sin_len = sizeof a;
#endif
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(loopback_only ? INADDR_LOOPBACK : INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 8)) { close(fd); return -1; }
    return fd;
}

int mnet_connect(const char *host, int port, int timeout_ms) {
    char ps[8];
    snprintf(ps, sizeof ps, "%d", port);
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, ps, &hints, &res) || !res) return -1;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) { freeaddrinfo(res); return -1; }
    set_nonblock(fd);
    int r = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (r && errno != EINPROGRESS) { close(fd); return -1; }
    if (r) {
        struct pollfd p = {fd, POLLOUT, 0};
        if (poll(&p, 1, timeout_ms) != 1) { close(fd); return -1; }
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) { close(fd); return -1; }
    }
    sock_opts(fd);
    return fd;
}

void mnet_peer_ip(int fd, char *out, size_t cap) {
    struct sockaddr_in a;
    socklen_t l = sizeof a;
    if (getpeername(fd, (struct sockaddr *)&a, &l) || !inet_ntop(AF_INET, &a.sin_addr, out, (socklen_t)cap))
        snprintf(out, cap, "?");
}

// ---------------------------------------------------------------- queue
typedef struct qitem {
    struct qitem *next;
    size_t len, off;
    uint8_t data[];
} qitem;

#define NPRIO 4
static int prio_of(uint8_t chan) {
    switch (chan) {
    case M_CH_INPUT: return 0;
    case M_CH_CONTROL: return 1;
    case M_CH_VIDEO: return 2;
    default: return 3;
    }
}

struct mconn {
    int fd, server, closing;
    SSL *ssl;
    int wake[2];
    pthread_mutex_t mu;
    qitem *head[NPRIO], *tail[NPRIO];
    uint8_t *rbuf;
    size_t rlen, rcap, consumed;
    uint32_t maxlen;
};

mconn *mconn_new(int fd, SSL_CTX *ctx, int server) {
    mconn *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->fd = fd;
    c->server = server;
    c->maxlen = M_PREAUTH_MAX;
    c->wake[0] = c->wake[1] = -1;
    pthread_mutex_init(&c->mu, NULL);
    set_nonblock(fd);
    sock_opts(fd);
    if (pipe(c->wake)) { mconn_free(c); return NULL; }
    set_nonblock(c->wake[0]);
    set_nonblock(c->wake[1]);
    c->ssl = SSL_new(ctx);
    if (!c->ssl || SSL_set_fd(c->ssl, fd) != 1) { mconn_free(c); return NULL; }
    return c;
}

void mconn_free(mconn *c) {
    if (!c) return;
    if (c->ssl) { SSL_shutdown(c->ssl); SSL_free(c->ssl); }
    if (c->fd >= 0) close(c->fd);
    if (c->wake[0] >= 0) close(c->wake[0]);
    if (c->wake[1] >= 0) close(c->wake[1]);
    for (int p = 0; p < NPRIO; p++)
        for (qitem *q = c->head[p], *n; q; q = n) { n = q->next; free(q); }
    free(c->rbuf);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

int mconn_fd(mconn *c) { return c->fd; }
void mconn_set_maxlen(mconn *c, uint32_t m) { c->maxlen = m; }

void mconn_wake(mconn *c) {
    char b = 1;
    (void)!write(c->wake[1], &b, 1);
}
void mconn_close_soon(mconn *c) {
    pthread_mutex_lock(&c->mu);
    c->closing = 1;
    pthread_mutex_unlock(&c->mu);
    mconn_wake(c);
}

// Wait for the socket per SSL's want; -1 on timeout/error.
static int wait_io(mconn *c, int want, uint64_t deadline) {
    uint64_t now = mnow_ms();
    if (now >= deadline) return -1;
    struct pollfd p = {c->fd, (short)(want == SSL_ERROR_WANT_WRITE ? POLLOUT : POLLIN), 0};
    int r = poll(&p, 1, (int)(deadline - now));
    return r == 1 ? 0 : -1;
}

int mconn_handshake(mconn *c, int timeout_ms) {
    uint64_t deadline = mnow_ms() + (uint64_t)timeout_ms;
    for (;;) {
        ERR_clear_error();
        int r = c->server ? SSL_accept(c->ssl) : SSL_connect(c->ssl);
        if (r == 1) return 0;
        int e = SSL_get_error(c->ssl, r);
        if ((e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) || wait_io(c, e, deadline)) return -1;
    }
}

int mconn_peer_fp(mconn *c, uint8_t fp[32]) {
    X509 *x = SSL_get1_peer_certificate(c->ssl);
    if (!x) return -1;
    EVP_PKEY *k = X509_get0_pubkey(x);
    int r = k ? mfp_of_pkey(k, fp) : -1;
    X509_free(x);
    return r;
}

int mconn_exporter(mconn *c, uint8_t out[32]) {
    static const char label[] = "EXPORTER-mirror-auth-v1";
    return SSL_export_keying_material(c->ssl, out, 32, label, sizeof label - 1, NULL, 0, 0) == 1 ? 0 : -1;
}

int mconn_queue(mconn *c, uint8_t chan, uint8_t type, const void *payload, uint32_t len) {
    qitem *q = malloc(sizeof *q + M_HDR_LEN + len);
    if (!q) return -1;
    q->next = NULL;
    q->off = 0;
    q->len = M_HDR_LEN + len;
    q->data[0] = chan;
    q->data[1] = type;
    q->data[2] = 0;
    q->data[3] = 0;
    wr32(q->data + 4, len);
    if (len) memcpy(q->data + M_HDR_LEN, payload, len);
    int p = prio_of(chan);
    pthread_mutex_lock(&c->mu);
    if (c->tail[p]) c->tail[p]->next = q; else c->head[p] = q;
    c->tail[p] = q;
    pthread_mutex_unlock(&c->mu);
    mconn_wake(c);
    return 0;
}

static qitem *pop_head(mconn *c) {
    qitem *q = NULL;
    pthread_mutex_lock(&c->mu);
    for (int p = 0; p < NPRIO && !q; p++) {
        if ((q = c->head[p])) {
            c->head[p] = q->next;
            if (!c->head[p]) c->tail[p] = NULL;
        }
    }
    pthread_mutex_unlock(&c->mu);
    return q;
}

// Write every queued message (whole messages, highest priority first). 0 ok, -1 error.
static int flush(mconn *c) {
    qitem *q;
    while ((q = pop_head(c))) {
        uint64_t deadline = mnow_ms() + 15000;
        while (q->off < q->len) {
            ERR_clear_error();
            int w = SSL_write(c->ssl, q->data + q->off, (int)(q->len - q->off));
            if (w > 0) { q->off += (size_t)w; continue; }
            int e = SSL_get_error(c->ssl, w);
            if ((e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) || wait_io(c, e, deadline)) {
                free(q);
                return -1;
            }
        }
        free(q);
    }
    return 0;
}

// Parse one message from rbuf. 1 = got it, 0 = need more, -1 = violation.
static int parse(mconn *c, mmsg *out) {
    if (c->consumed) {
        memmove(c->rbuf, c->rbuf + c->consumed, c->rlen - c->consumed);
        c->rlen -= c->consumed;
        c->consumed = 0;
    }
    if (c->rlen < M_HDR_LEN) return 0;
    uint32_t len = rd32(c->rbuf + 4);
    if (len > c->maxlen) return -1;
    if (c->rlen < M_HDR_LEN + (size_t)len) return 0;
    out->chan = c->rbuf[0];
    out->type = c->rbuf[1];
    out->len = len;
    out->data = c->rbuf + M_HDR_LEN;
    c->consumed = M_HDR_LEN + (size_t)len;
    return 1;
}

// Read whatever TLS has. 1 = read something, 0 = nothing yet, -1 = closed/error.
static int fill(mconn *c) {
    int got = 0;
    for (;;) {
        if (c->rcap - c->rlen < 16384) {
            size_t cap = c->rcap ? c->rcap * 2 : 65536;
            if (cap > (size_t)c->maxlen + 65536 + M_HDR_LEN) cap = (size_t)c->maxlen + 65536 + M_HDR_LEN;
            if (cap <= c->rcap) return got ? 1 : -1;
            uint8_t *n = realloc(c->rbuf, cap);
            if (!n) return -1;
            c->rbuf = n;
            c->rcap = cap;
        }
        ERR_clear_error();
        int r = SSL_read(c->ssl, c->rbuf + c->rlen, (int)(c->rcap - c->rlen));
        if (r > 0) { c->rlen += (size_t)r; got = 1; if (!SSL_pending(c->ssl)) break; continue; }
        int e = SSL_get_error(c->ssl, r);
        if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) return got;
        return -1;
    }
    return 1;
}

int mconn_poll(mconn *c, int timeout_ms, mmsg *out) {
    int r = parse(c, out);
    if (r) return r;
    pthread_mutex_lock(&c->mu);
    int closing = c->closing;
    pthread_mutex_unlock(&c->mu);
    if (closing) { flush(c); return -1; }
    if (flush(c)) return -1;
    if (!SSL_pending(c->ssl)) {
        struct pollfd p[2] = {{c->fd, POLLIN, 0}, {c->wake[0], POLLIN, 0}};
        int n = poll(p, 2, timeout_ms < 0 ? 0 : timeout_ms);
        if (n < 0) return errno == EINTR ? 0 : -1;
        if (p[1].revents) { char b[64]; while (read(c->wake[0], b, sizeof b) > 0) {} }
        if (!(p[0].revents & (POLLIN | POLLHUP | POLLERR))) return 0;
    }
    r = fill(c);
    if (r < 0) return -1;
    return parse(c, out);
}

int mconn_expect(mconn *c, uint64_t deadline, mmsg *out) {
    for (;;) {
        uint64_t now = mnow_ms();
        if (now >= deadline) return -1;
        int r = mconn_poll(c, (int)(deadline - now), out);
        if (r < 0) return -1;
        if (r == 0) continue;
        if (out->chan != M_CH_CONTROL) return -1;      // nothing else is allowed before auth
        if (out->type == M_PING) continue;
        return 1;
    }
}
