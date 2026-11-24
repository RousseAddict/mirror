// Growable byte buffer, big-endian helpers and TLV encode/decode.
#ifndef MIRROR_BUF_H
#define MIRROR_BUF_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *p;
    size_t len, cap;
} mbuf;

void mbuf_init(mbuf *b);
void mbuf_free(mbuf *b);
void mbuf_reset(mbuf *b);
int mbuf_reserve(mbuf *b, size_t extra);
int mbuf_put(mbuf *b, const void *d, size_t n);
int mbuf_u8(mbuf *b, uint8_t v);
int mbuf_u16(mbuf *b, uint16_t v);
int mbuf_u32(mbuf *b, uint32_t v);
int mbuf_u64(mbuf *b, uint64_t v);

// TLV: tag u8, len u16 BE, value
int tlv_put(mbuf *b, uint8_t tag, const void *v, size_t n);
int tlv_u8(mbuf *b, uint8_t tag, uint8_t v);
int tlv_u16(mbuf *b, uint8_t tag, uint16_t v);
int tlv_u32(mbuf *b, uint8_t tag, uint32_t v);
int tlv_u64(mbuf *b, uint8_t tag, uint64_t v);
int tlv_str(mbuf *b, uint8_t tag, const char *s);

// Find the first value with `tag`. Returns 1 and sets *v/*n, 0 if absent, -1 if malformed.
int tlv_find(const uint8_t *p, size_t len, uint8_t tag, const uint8_t **v, size_t *n);
int tlv_get_u8(const uint8_t *p, size_t len, uint8_t tag, uint8_t *out);
int tlv_get_u16(const uint8_t *p, size_t len, uint8_t tag, uint16_t *out);
int tlv_get_u32(const uint8_t *p, size_t len, uint8_t tag, uint32_t *out);
int tlv_get_u64(const uint8_t *p, size_t len, uint8_t tag, uint64_t *out);
// copies a string value (NUL-terminated, truncated to cap-1); returns 1 if present
int tlv_get_str(const uint8_t *p, size_t len, uint8_t tag, char *out, size_t cap);

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

#endif
