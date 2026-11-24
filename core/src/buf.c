#include "mirror/buf.h"
#include <stdlib.h>
#include <string.h>

void mbuf_init(mbuf *b) { b->p = NULL; b->len = b->cap = 0; }
void mbuf_free(mbuf *b) { free(b->p); mbuf_init(b); }
void mbuf_reset(mbuf *b) { b->len = 0; }

int mbuf_reserve(mbuf *b, size_t extra) {
    if (b->len + extra <= b->cap) return 0;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->len + extra) cap *= 2;
    uint8_t *p = realloc(b->p, cap);
    if (!p) return -1;
    b->p = p;
    b->cap = cap;
    return 0;
}

int mbuf_put(mbuf *b, const void *d, size_t n) {
    if (mbuf_reserve(b, n)) return -1;
    if (n) memcpy(b->p + b->len, d, n);
    b->len += n;
    return 0;
}
int mbuf_u8(mbuf *b, uint8_t v) { return mbuf_put(b, &v, 1); }
int mbuf_u16(mbuf *b, uint16_t v) { uint8_t t[2]; wr16(t, v); return mbuf_put(b, t, 2); }
int mbuf_u32(mbuf *b, uint32_t v) { uint8_t t[4]; wr32(t, v); return mbuf_put(b, t, 4); }
int mbuf_u64(mbuf *b, uint64_t v) {
    uint8_t t[8];
    for (int i = 0; i < 8; i++) t[i] = (uint8_t)(v >> (56 - 8 * i));
    return mbuf_put(b, t, 8);
}

int tlv_put(mbuf *b, uint8_t tag, const void *v, size_t n) {
    if (n > 0xFFFF) return -1;
    if (mbuf_u8(b, tag) || mbuf_u16(b, (uint16_t)n)) return -1;
    return mbuf_put(b, v, n);
}
int tlv_u8(mbuf *b, uint8_t tag, uint8_t v) { return tlv_put(b, tag, &v, 1); }
int tlv_u16(mbuf *b, uint8_t tag, uint16_t v) { uint8_t t[2]; wr16(t, v); return tlv_put(b, tag, t, 2); }
int tlv_u32(mbuf *b, uint8_t tag, uint32_t v) { uint8_t t[4]; wr32(t, v); return tlv_put(b, tag, t, 4); }
int tlv_u64(mbuf *b, uint8_t tag, uint64_t v) {
    uint8_t t[8];
    for (int i = 0; i < 8; i++) t[i] = (uint8_t)(v >> (56 - 8 * i));
    return tlv_put(b, tag, t, 8);
}
int tlv_str(mbuf *b, uint8_t tag, const char *s) { return tlv_put(b, tag, s, s ? strlen(s) : 0); }

int tlv_find(const uint8_t *p, size_t len, uint8_t tag, const uint8_t **v, size_t *n) {
    size_t i = 0;
    while (i < len) {
        if (len - i < 3) return -1;
        uint8_t t = p[i];
        size_t l = rd16(p + i + 1);
        if (len - i - 3 < l) return -1;
        if (t == tag) {
            *v = p + i + 3;
            *n = l;
            return 1;
        }
        i += 3 + l;
    }
    return 0;
}

int tlv_get_u8(const uint8_t *p, size_t len, uint8_t tag, uint8_t *out) {
    const uint8_t *v; size_t n;
    if (tlv_find(p, len, tag, &v, &n) != 1 || n != 1) return 0;
    *out = v[0];
    return 1;
}
int tlv_get_u16(const uint8_t *p, size_t len, uint8_t tag, uint16_t *out) {
    const uint8_t *v; size_t n;
    if (tlv_find(p, len, tag, &v, &n) != 1 || n != 2) return 0;
    *out = rd16(v);
    return 1;
}
int tlv_get_u32(const uint8_t *p, size_t len, uint8_t tag, uint32_t *out) {
    const uint8_t *v; size_t n;
    if (tlv_find(p, len, tag, &v, &n) != 1 || n != 4) return 0;
    *out = rd32(v);
    return 1;
}
int tlv_get_u64(const uint8_t *p, size_t len, uint8_t tag, uint64_t *out) {
    const uint8_t *v; size_t n;
    if (tlv_find(p, len, tag, &v, &n) != 1 || n != 8) return 0;
    uint64_t r = 0;
    for (int i = 0; i < 8; i++) r = (r << 8) | v[i];
    *out = r;
    return 1;
}
int tlv_get_str(const uint8_t *p, size_t len, uint8_t tag, char *out, size_t cap) {
    const uint8_t *v; size_t n;
    if (!cap || tlv_find(p, len, tag, &v, &n) != 1) return 0;
    if (n > cap - 1) n = cap - 1;
    memcpy(out, v, n);
    out[n] = 0;
    return 1;
}
