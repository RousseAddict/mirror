// capbench — Phase 0 spikes CAP-2 (does capture work, how fast), CAP-4 (64x64 tile diff
// cost) and ENC-1 (JPEG / zlib encode cost) on the device, as root.
//
// Technique: CARenderServerRenderDisplay(0, "LCD", surface, 0, 0) into our own linear BGRA
// IOSurface, as in ios12-revival's shot6.c, re-implemented here. The render server
// re-composites the display into our surface; we lock it, copy the pixels out and measure.
// Nothing is injected; the only device writes are PNG samples in <outdir>.
//
// usage: capbench [outdir] [width height]     defaults: /var/tmp/mirror-lab 640 960
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/resource.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <zlib.h>

// IOSurfaceRef comes from CGBase.h in the iOS 15.2 SDK; the functions are resolved with dlsym
// because IOSurface is a *private* framework on iOS 6.
static IOSurfaceRef (*pIOSurfaceCreate)(CFDictionaryRef);
static int (*pIOSurfaceLock)(IOSurfaceRef, uint32_t, uint32_t *);
static int (*pIOSurfaceUnlock)(IOSurfaceRef, uint32_t, uint32_t *);
static void *(*pIOSurfaceGetBaseAddress)(IOSurfaceRef);
static size_t (*pIOSurfaceGetBytesPerRow)(IOSurfaceRef);
static void (*pCARS)(kern_return_t, CFStringRef, IOSurfaceRef, int, int);

#define TILE 64
#define FMT_BGRA 0x42475241u

static double now_ms(void) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    return (double)mach_absolute_time() * tb.numer / tb.denom / 1e6;
}

static double cpu_ms(void) {
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1e3 +
           (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1e3;
}

static void set_int(CFMutableDictionaryRef d, const char *key, int v) {
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &v);
    CFDictionarySetValue(d, k, n);
    CFRelease(k);
    CFRelease(n);
}

static IOSurfaceRef make_surface(int w, int h) {
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(d, CFSTR("IOSurfaceIsGlobal"), kCFBooleanTrue);
    set_int(d, "IOSurfaceBytesPerElement", 4);
    set_int(d, "IOSurfaceBytesPerRow", w * 4);
    set_int(d, "IOSurfaceWidth", w);
    set_int(d, "IOSurfaceHeight", h);
    set_int(d, "IOSurfacePixelFormat", (int)FMT_BGRA);
    set_int(d, "IOSurfaceAllocSize", w * 4 * h);
    IOSurfaceRef s = pIOSurfaceCreate(d);
    CFRelease(d);
    return s;
}

// Render the display into s and copy it to dst. Returns render ms; *copy_ms gets lock+copy.
static double grab(IOSurfaceRef s, uint8_t *dst, size_t bytes, double *copy_ms) {
    double t0 = now_ms();
    pCARS(0, CFSTR("LCD"), s, 0, 0);
    double t1 = now_ms();
    pIOSurfaceLock(s, 1 /* read-only */, NULL);
    memcpy(dst, pIOSurfaceGetBaseAddress(s), bytes);
    pIOSurfaceUnlock(s, 1, NULL);
    *copy_ms = now_ms() - t1;
    return t1 - t0;
}

static int tile_diff(const uint8_t *a, const uint8_t *b, int w, int h, size_t bpr) {
    int dirty = 0;
    for (int ty = 0; ty < h; ty += TILE)
        for (int tx = 0; tx < w; tx += TILE) {
            int tw = (tx + TILE > w ? w - tx : TILE) * 4;
            int th = ty + TILE > h ? h - ty : TILE;
            for (int y = 0; y < th; y++) {
                size_t off = (size_t)(ty + y) * bpr + (size_t)tx * 4;
                if (memcmp(a + off, b + off, tw)) { dirty++; break; }
            }
        }
    return dirty;
}

// Percentage of sampled pixels that are not (near) black. BGRA byte order.
static double nonblack_pct(const uint8_t *px, int w, int h, size_t bpr) {
    long hit = 0, n = 0;
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 4, n++) {
            const uint8_t *p = px + (size_t)y * bpr + (size_t)x * 4;
            if ((p[0] | p[1] | p[2]) > 0x10) hit++;
        }
    return n ? 100.0 * hit / n : 0;
}

static CGImageRef make_image(const uint8_t *px, int w, int h, size_t bpr) {
    CFDataRef data = CFDataCreate(NULL, px, (CFIndex)(bpr * h));
    CGDataProviderRef prov = CGDataProviderCreateWithCFData(data);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGImageRef img = CGImageCreate(w, h, 8, 32, bpr, cs,
                                   kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little,
                                   prov, NULL, false, kCGRenderingIntentDefault);
    CGColorSpaceRelease(cs);
    CGDataProviderRelease(prov);
    CFRelease(data);
    return img;
}

// Encode img (q > 0 → lossy quality). Returns byte count; writes to path if non-NULL.
static long encode(CGImageRef img, CFStringRef type, float q, const char *path) {
    CFMutableDataRef d = CFDataCreateMutable(NULL, 0);
    CGImageDestinationRef dst = CGImageDestinationCreateWithData(d, type, 1, NULL);
    if (!dst) { CFRelease(d); return -1; }
    CFDictionaryRef opts = NULL;
    if (q > 0) {
        CFNumberRef n = CFNumberCreate(NULL, kCFNumberFloatType, &q);
        const void *k[] = {kCGImageDestinationLossyCompressionQuality};
        const void *v[] = {n};
        opts = CFDictionaryCreate(NULL, k, v, 1, &kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks);
        CFRelease(n);
    }
    CGImageDestinationAddImage(dst, img, opts);
    bool ok = CGImageDestinationFinalize(dst);
    long len = ok ? (long)CFDataGetLength(d) : -1;
    if (ok && path) {
        FILE *f = fopen(path, "wb");
        if (f) { fwrite(CFDataGetBytePtr(d), 1, (size_t)len, f); fclose(f); }
    }
    if (opts) CFRelease(opts);
    CFRelease(dst);
    CFRelease(d);
    return len;
}

typedef struct { double sum, min, max; int n; } stat_t;
static void st_add(stat_t *s, double v) {
    if (!s->n || v < s->min) s->min = v;
    if (!s->n || v > s->max) s->max = v;
    s->sum += v; s->n++;
}
static void st_print(const char *name, stat_t *s) {
    printf("  %-10s avg %7.2f ms  min %7.2f  max %7.2f  (n=%d)\n", name,
           s->n ? s->sum / s->n : 0, s->min, s->max, s->n);
}

static void run_phase(const char *name, int frames, int pace_ms, IOSurfaceRef s, uint8_t **cur,
                      uint8_t **prev, int w, int h, size_t bpr) {
    stat_t render = {0}, copy = {0}, diff = {0}, total = {0}, dirty = {0};
    size_t bytes = bpr * (size_t)h;
    double cpu0 = cpu_ms(), wall0 = now_ms();
    for (int i = 0; i < frames; i++) {
        double t0 = now_ms(), cms;
        double rms = grab(s, *cur, bytes, &cms);
        double td = now_ms();
        int d = tile_diff(*cur, *prev, w, h, bpr);
        double dms = now_ms() - td;
        st_add(&render, rms); st_add(&copy, cms); st_add(&diff, dms);
        st_add(&total, now_ms() - t0);
        if (i > 0) st_add(&dirty, d);
        uint8_t *t = *prev; *prev = *cur; *cur = t;
        double left = pace_ms - (now_ms() - t0);
        if (left > 0) usleep((useconds_t)(left * 1000));
    }
    double wall = now_ms() - wall0, cpu = cpu_ms() - cpu0;
    printf("## phase %s: %d frames, pace %d ms, wall %.0f ms, our CPU %.0f ms (%.0f%% of one core)\n",
           name, frames, pace_ms, wall, cpu, 100.0 * cpu / wall);
    st_print("render", &render); st_print("lock+copy", &copy); st_print("tilediff", &diff);
    st_print("total", &total);
    printf("  dirty tiles/frame (of %d): avg %.1f  min %.0f  max %.0f\n",
           ((w + TILE - 1) / TILE) * ((h + TILE - 1) / TILE),
           dirty.n ? dirty.sum / dirty.n : 0, dirty.min, dirty.max);
    printf("  => max capture rate ~%.1f fps (render+copy+diff, single thread)\n",
           total.n ? 1000.0 / (total.sum / total.n) : 0);
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "/var/tmp/mirror-lab";
    int w = argc > 3 ? atoi(argv[2]) : 640, h = argc > 3 ? atoi(argv[3]) : 960;
    char path[512];

    void *iosurf = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_NOW);
    if (!iosurf) iosurf = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", RTLD_NOW);
    void *qc = dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", RTLD_NOW);
    if (!iosurf || !qc) { fprintf(stderr, "dlopen failed (IOSurface %p, QuartzCore %p)\n", iosurf, qc); return 1; }
    pIOSurfaceCreate = dlsym(iosurf, "IOSurfaceCreate");
    pIOSurfaceLock = dlsym(iosurf, "IOSurfaceLock");
    pIOSurfaceUnlock = dlsym(iosurf, "IOSurfaceUnlock");
    pIOSurfaceGetBaseAddress = dlsym(iosurf, "IOSurfaceGetBaseAddress");
    pIOSurfaceGetBytesPerRow = dlsym(iosurf, "IOSurfaceGetBytesPerRow");
    pCARS = dlsym(qc, "CARenderServerRenderDisplay");
    if (!pIOSurfaceCreate || !pIOSurfaceLock || !pIOSurfaceUnlock || !pIOSurfaceGetBaseAddress || !pCARS) {
        fprintf(stderr, "missing symbol\n");
        return 1;
    }

    printf("# capbench v1  %dx%d  out=%s\n", w, h, out);
    IOSurfaceRef s = make_surface(w, h);
    if (!s) { fprintf(stderr, "IOSurfaceCreate failed\n"); return 1; }
    size_t bpr = pIOSurfaceGetBytesPerRow ? pIOSurfaceGetBytesPerRow(s) : (size_t)w * 4;
    size_t bytes = bpr * (size_t)h;
    printf("surface bytesPerRow=%zu frame=%zu bytes\n", bpr, bytes);
    uint8_t *cur = malloc(bytes), *prev = calloc(1, bytes);
    if (!cur || !prev) return 1;

    // first frame: is it real?
    double cms;
    double rms = grab(s, cur, bytes, &cms);
    printf("first frame: render %.2f ms, copy %.2f ms, non-black %.1f%%\n", rms, cms,
           nonblack_pct(cur, w, h, bpr));
    CGImageRef img = make_image(cur, w, h, bpr);
    snprintf(path, sizeof path, "%s/frame-full.png", out);
    printf("png full: %ld bytes -> %s\n", encode(img, CFSTR("public.png"), 0, path), path);
    CGImageRelease(img);
    memcpy(prev, cur, bytes);

    run_phase("burst", 30, 0, s, &cur, &prev, w, h, bpr);
    run_phase("paced100", 30, 100, s, &cur, &prev, w, h, bpr);

    // ENC-1 on the latest frame (in prev after the final swap)
    printf("## encode (latest frame, non-black %.1f%%)\n", nonblack_pct(prev, w, h, bpr));
    img = make_image(prev, w, h, bpr);
    float qs[] = {0.5f, 0.7f};
    for (int qi = 0; qi < 2; qi++) {
        stat_t t = {0};
        long len = 0;
        for (int r = 0; r < 3; r++) {
            double t0 = now_ms();
            snprintf(path, sizeof path, "%s/frame-q%d.jpg", out, (int)(qs[qi] * 10));
            len = encode(img, CFSTR("public.jpeg"), qs[qi], r == 0 ? path : NULL);
            st_add(&t, now_ms() - t0);
        }
        printf("  jpeg q%.1f full frame: %ld bytes, avg %.1f ms (min %.1f)\n", qs[qi], len,
               t.sum / t.n, t.min);
    }
    CGImageRelease(img);
    {
        uLongf cap = compressBound((uLong)bytes), len = cap;
        Bytef *z = malloc(cap);
        double t0 = now_ms();
        int rc = compress2(z, &len, prev, (uLong)bytes, 1);
        printf("  zlib L1 full frame: rc=%d %lu bytes, %.1f ms\n", rc, (unsigned long)len, now_ms() - t0);
        // per-tile zlib (what a dirty-tile encoder would do for a full refresh)
        uint8_t tile[TILE * TILE * 4];
        unsigned long tot = 0; int tiles = 0;
        t0 = now_ms();
        for (int ty = 0; ty < h; ty += TILE)
            for (int tx = 0; tx < w; tx += TILE, tiles++) {
                int tw = (tx + TILE > w ? w - tx : TILE), th = ty + TILE > h ? h - ty : TILE;
                for (int y = 0; y < th; y++)
                    memcpy(tile + (size_t)y * tw * 4, prev + (size_t)(ty + y) * bpr + (size_t)tx * 4, (size_t)tw * 4);
                uLongf tl = cap;
                compress2(z, &tl, tile, (uLong)(tw * th * 4), 1);
                tot += tl;
            }
        printf("  zlib L1 per %dx%d tile: %d tiles, %lu bytes total, %.1f ms total\n", TILE, TILE,
               tiles, tot, now_ms() - t0);
        free(z);
    }

    // Does CARS scale into a half-size surface, crop, or fail?
    IOSurfaceRef hs = make_surface(w / 2, h / 2);
    if (hs) {
        size_t hbpr = pIOSurfaceGetBytesPerRow ? pIOSurfaceGetBytesPerRow(hs) : (size_t)w * 2;
        uint8_t *hb = malloc(hbpr * (size_t)(h / 2));
        rms = grab(hs, hb, hbpr * (size_t)(h / 2), &cms);
        printf("## half-size surface %dx%d: render %.2f ms, non-black %.1f%%\n", w / 2, h / 2, rms,
               nonblack_pct(hb, w / 2, h / 2, hbpr));
        img = make_image(hb, w / 2, h / 2, hbpr);
        snprintf(path, sizeof path, "%s/frame-half.png", out);
        encode(img, CFSTR("public.png"), 0, path);
        CGImageRelease(img);
        free(hb);
        CFRelease(hs);
    }
    CFRelease(s);
    printf("# done\n");
    return 0;
}
