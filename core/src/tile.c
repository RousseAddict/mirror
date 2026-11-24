#include "mirror/tile.h"
#include "mirror/proto.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

#define TILE 64
#define BMP_INFO (kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little)

struct menc {
    int w, h;
    uint8_t *prev;      // last *sent* source pixels, tightly packed (w*4 stride)
    uint8_t *scratch;   // rect staging
    uint8_t *dirty;     // per-tile flags
    int tw, th;
    float q;
    CGColorSpaceRef cs;
};

menc *menc_new(int w, int h) {
    menc *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->w = w;
    e->h = h;
    e->tw = (w + TILE - 1) / TILE;
    e->th = (h + TILE - 1) / TILE;
    e->prev = calloc((size_t)w * h, 4);
    e->scratch = malloc((size_t)w * TILE * 4);
    e->dirty = calloc((size_t)e->tw * e->th, 1);
    e->q = 0.6f;
    e->cs = CGColorSpaceCreateDeviceRGB();
    if (!e->prev || !e->scratch || !e->dirty || !e->cs) { menc_free(e); return NULL; }
    return e;
}

void menc_free(menc *e) {
    if (!e) return;
    free(e->prev);
    free(e->scratch);
    free(e->dirty);
    if (e->cs) CGColorSpaceRelease(e->cs);
    free(e);
}

void menc_set_quality(menc *e, float q) { e->q = q; }

// Few distinct colours ⇒ flat UI ⇒ zlib (lossless, small). Otherwise JPEG.
static int is_flat(const uint8_t *px, int w, int h) {
    uint32_t seen[48];
    int ns = 0;
    int step = (w * h) / 256 + 1;
    for (int i = 0; i < w * h; i += step) {
        uint32_t v;
        memcpy(&v, px + (size_t)i * 4, 4);
        v &= 0x00F8F8F8;  // ignore tiny gradients / the X byte
        int found = 0;
        for (int k = 0; k < ns; k++) if (seen[k] == v) { found = 1; break; }
        if (!found) {
            if (ns == 48) return 0;
            seen[ns++] = v;
        }
    }
    return ns <= 24;
}

static int put_jpeg(menc *e, const uint8_t *px, int w, int h, mbuf *out) {
    CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, px, (CFIndex)w * h * 4, kCFAllocatorNull);
    CGDataProviderRef prov = CGDataProviderCreateWithCFData(data);
    CGImageRef img = CGImageCreate((size_t)w, (size_t)h, 8, 32, (size_t)w * 4, e->cs, BMP_INFO, prov, NULL,
                                   false, kCGRenderingIntentDefault);
    CFMutableDataRef jd = CFDataCreateMutable(NULL, 0);
    CGImageDestinationRef dst = CGImageDestinationCreateWithData(jd, CFSTR("public.jpeg"), 1, NULL);
    CFNumberRef qn = CFNumberCreate(NULL, kCFNumberFloatType, &e->q);
    const void *k[] = {kCGImageDestinationLossyCompressionQuality};
    const void *v[] = {qn};
    CFDictionaryRef opts = CFDictionaryCreate(NULL, k, v, 1, &kCFTypeDictionaryKeyCallBacks,
                                              &kCFTypeDictionaryValueCallBacks);
    int ok = img && dst;
    if (ok) {
        CGImageDestinationAddImage(dst, img, opts);
        ok = CGImageDestinationFinalize(dst);
    }
    if (ok) {
        if (mbuf_u32(out, (uint32_t)CFDataGetLength(jd)) ||
            mbuf_put(out, CFDataGetBytePtr(jd), (size_t)CFDataGetLength(jd))) ok = 0;
    }
    CFRelease(opts);
    CFRelease(qn);
    if (dst) CFRelease(dst);
    CFRelease(jd);
    if (img) CGImageRelease(img);
    CGDataProviderRelease(prov);
    CFRelease(data);
    return ok ? 0 : -1;
}

static int put_zlib(const uint8_t *px, int w, int h, mbuf *out) {
    uLong src = (uLong)w * h * 4;
    uLongf cap = compressBound(src);
    size_t at = out->len;
    if (mbuf_u32(out, 0) || mbuf_reserve(out, cap)) return -1;
    uLongf zl = cap;
    if (compress2(out->p + out->len, &zl, px, src, 1) != Z_OK) return -1;
    out->len += zl;
    wr32(out->p + at, (uint32_t)zl);
    return 0;
}

int menc_frame(menc *e, const uint8_t *px, size_t stride, int keyframe, uint32_t frame_id, mbuf *out) {
    mbuf_reset(out);
    // 1. dirty tiles
    int ndirty = 0;
    for (int ty = 0; ty < e->th; ty++)
        for (int tx = 0; tx < e->tw; tx++) {
            int x = tx * TILE, y = ty * TILE;
            int w = x + TILE > e->w ? e->w - x : TILE, h = y + TILE > e->h ? e->h - y : TILE;
            int d = keyframe;
            for (int r = 0; r < h && !d; r++)
                d = memcmp(px + (size_t)(y + r) * stride + (size_t)x * 4,
                           e->prev + ((size_t)(y + r) * e->w + x) * 4, (size_t)w * 4) != 0;
            e->dirty[ty * e->tw + tx] = (uint8_t)d;
            ndirty += d;
        }
    if (!ndirty) return 0;
    // 2. header, rect count patched at the end
    if (mbuf_u32(out, frame_id) || mbuf_u16(out, (uint16_t)e->w) || mbuf_u16(out, (uint16_t)e->h) ||
        mbuf_u16(out, 0)) return -1;
    int nrect = 0;
    // 3. one rect per run of dirty tiles in a tile row
    for (int ty = 0; ty < e->th; ty++) {
        int tx = 0;
        while (tx < e->tw) {
            if (!e->dirty[ty * e->tw + tx]) { tx++; continue; }
            int t0 = tx;
            while (tx < e->tw && e->dirty[ty * e->tw + tx]) tx++;
            int x = t0 * TILE, y = ty * TILE;
            int w = (tx * TILE > e->w ? e->w : tx * TILE) - x;
            int h = y + TILE > e->h ? e->h - y : TILE;
            for (int r = 0; r < h; r++) {
                const uint8_t *src = px + (size_t)(y + r) * stride + (size_t)x * 4;
                memcpy(e->scratch + (size_t)r * w * 4, src, (size_t)w * 4);
                memcpy(e->prev + ((size_t)(y + r) * e->w + x) * 4, src, (size_t)w * 4);
            }
            int codec = is_flat(e->scratch, w, h) ? M_CODEC_ZLIB : M_CODEC_JPEG;
            if (mbuf_u16(out, (uint16_t)x) || mbuf_u16(out, (uint16_t)y) || mbuf_u16(out, (uint16_t)w) ||
                mbuf_u16(out, (uint16_t)h) || mbuf_u8(out, (uint8_t)codec)) return -1;
            int r = codec == M_CODEC_ZLIB ? put_zlib(e->scratch, w, h, out) : put_jpeg(e, e->scratch, w, h, out);
            if (r) return -1;
            nrect++;
        }
    }
    wr16(out->p + 8, (uint16_t)nrect);
    return nrect;
}

// ---------------------------------------------------------------- decoder
static int draw_jpeg(uint8_t *fb, int fbw, int fbh, size_t stride, const uint8_t *d, uint32_t n,
                     int x, int y, int w, int h) {
    CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, d, n, kCFAllocatorNull);
    CGImageSourceRef src = CGImageSourceCreateWithData(data, NULL);
    CGImageRef img = src ? CGImageSourceCreateImageAtIndex(src, 0, NULL) : NULL;
    int ok = img != NULL;
    if (ok) {
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(fb, (size_t)fbw, (size_t)fbh, 8, stride, cs, BMP_INFO);
        if (ctx) {
            CGContextSetBlendMode(ctx, kCGBlendModeCopy);
            CGContextDrawImage(ctx, CGRectMake(x, fbh - y - h, w, h), img);
            CGContextRelease(ctx);
        } else ok = 0;
        CGColorSpaceRelease(cs);
        CGImageRelease(img);
    }
    if (src) CFRelease(src);
    CFRelease(data);
    return ok ? 0 : -1;
}

int mdec_apply(uint8_t *fb, int fbw, int fbh, size_t stride, const uint8_t *p, uint32_t len,
               uint32_t *frame_id, int *dx, int *dy, int *dw, int *dh) {
    if (len < 10) return -1;
    *frame_id = rd32(p);
    if (rd16(p + 4) != fbw || rd16(p + 6) != fbh) return -1;
    int n = rd16(p + 8);
    size_t i = 10;
    int x0 = fbw, y0 = fbh, x1 = 0, y1 = 0;
    for (int k = 0; k < n; k++) {
        if (len - i < 13) return -1;
        int x = rd16(p + i), y = rd16(p + i + 2), w = rd16(p + i + 4), h = rd16(p + i + 6);
        int codec = p[i + 8];
        uint32_t dl = rd32(p + i + 9);
        i += 13;
        if (len - i < dl || w <= 0 || h <= 0 || x + w > fbw || y + h > fbh) return -1;
        const uint8_t *d = p + i;
        i += dl;
        if (codec == M_CODEC_RAW) {
            if (dl != (uint32_t)w * h * 4) return -1;
            for (int r = 0; r < h; r++) memcpy(fb + (size_t)(y + r) * stride + (size_t)x * 4, d + (size_t)r * w * 4, (size_t)w * 4);
        } else if (codec == M_CODEC_ZLIB) {
            uLongf ol = (uLongf)w * h * 4;
            uint8_t *tmp = malloc(ol);
            if (!tmp) return -1;
            if (uncompress(tmp, &ol, d, dl) != Z_OK || ol != (uLongf)w * h * 4) { free(tmp); return -1; }
            for (int r = 0; r < h; r++) memcpy(fb + (size_t)(y + r) * stride + (size_t)x * 4, tmp + (size_t)r * w * 4, (size_t)w * 4);
            free(tmp);
        } else if (codec == M_CODEC_JPEG) {
            if (draw_jpeg(fb, fbw, fbh, stride, d, dl, x, y, w, h)) return -1;
        } else return -1;
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x + w > x1) x1 = x + w;
        if (y + h > y1) y1 = y + h;
    }
    if (x1 <= x0) { *dx = *dy = *dw = *dh = 0; } else { *dx = x0; *dy = y0; *dw = x1 - x0; *dh = y1 - y0; }
    return 0;
}
