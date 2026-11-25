// Full-screen capture with CARenderServerRenderDisplay into our own linear BGRA IOSurface.
// iOS 6: the surface must be IOSurfaceIsGlobal (private → black). iOS 12: private surface, and
// the binary carries com.apple.QuartzCore.global-capture (black without it). Measured 2026-11-24.
#include "platform.h"
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <mach/mach.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>

static IOSurfaceRef (*pCreate)(CFDictionaryRef);
static int (*pLock)(IOSurfaceRef, uint32_t, uint32_t *);
static int (*pUnlock)(IOSurfaceRef, uint32_t, uint32_t *);
static void *(*pBase)(IOSurfaceRef);
static size_t (*pBpr)(IOSurfaceRef);
static void (*pCARS)(kern_return_t, CFStringRef, IOSurfaceRef, int, int);

static IOSurfaceRef g_surf;
static uint8_t *g_copy;
static size_t g_bpr;
static int g_w, g_h;

static void set_int(CFMutableDictionaryRef d, const char *key, int v) {
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &v);
    CFDictionarySetValue(d, k, n);
    CFRelease(k);
    CFRelease(n);
}

// Panel size: IOMobileFramebuffer if it answers, else a model table.
static void panel_size(int *w, int *h) {
    void *iomfb = dlopen("/System/Library/PrivateFrameworks/IOMobileFramebuffer.framework/IOMobileFramebuffer", RTLD_NOW);
    int (*getMain)(void **) = iomfb ? dlsym(iomfb, "IOMobileFramebufferGetMainDisplay") : NULL;
    int (*getSize)(void *, CGSize *) = iomfb ? dlsym(iomfb, "IOMobileFramebufferGetDisplaySize") : NULL;
    void *fb = NULL;
    CGSize s = {0, 0};
    if (getMain && getSize && getMain(&fb) == 0 && fb && getSize(fb, &s) == 0 && s.width > 100 && s.height > 100) {
        *w = (int)s.width;
        *h = (int)s.height;
        if (*w > *h) { int t = *w; *w = *h; *h = t; }  // portrait
        return;
    }
    char m[32] = "";
    size_t l = sizeof m;
    sysctlbyname("hw.machine", m, &l, NULL, 0);
    if (!strncmp(m, "iPhone5", 7) || !strncmp(m, "iPhone6", 7) || !strncmp(m, "iPod5", 5)) { *w = 640; *h = 1136; }
    else if (!strncmp(m, "iPad2,5", 7) || !strncmp(m, "iPad2,6", 7) || !strncmp(m, "iPad2,7", 7)) { *w = 768; *h = 1024; }
    else { *w = 640; *h = 960; }
}

static int g_global, g_black_run, g_flipped;

// iOS 6 renders only into a global surface; iOS 12 wants a private one (measured). iOS 7-11 are
// unmeasured: start private and flip once to global if frames stay black (cap_grab).
static int make_surface(int global) {
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    set_int(d, "IOSurfaceBytesPerElement", 4);
    set_int(d, "IOSurfaceBytesPerRow", g_w * 4);
    set_int(d, "IOSurfaceWidth", g_w);
    set_int(d, "IOSurfaceHeight", g_h);
    set_int(d, "IOSurfacePixelFormat", 0x42475241);  // 'BGRA'
    set_int(d, "IOSurfaceAllocSize", g_w * 4 * g_h);
    if (global) CFDictionarySetValue(d, CFSTR("IOSurfaceIsGlobal"), kCFBooleanTrue);
    void *n = pCreate(d);
    CFRelease(d);
    if (!n) return -1;
    if (g_surf) CFRelease(g_surf);
    g_surf = n;
    g_global = global;
    g_bpr = pBpr ? pBpr(g_surf) : (size_t)g_w * 4;
    return 0;
}

int cap_init(int *w, int *h) {
    void *s = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_NOW);
    if (!s) s = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", RTLD_NOW);
    void *qc = dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", RTLD_NOW);
    if (!s || !qc) return -1;
    pCreate = dlsym(s, "IOSurfaceCreate");
    pLock = dlsym(s, "IOSurfaceLock");
    pUnlock = dlsym(s, "IOSurfaceUnlock");
    pBase = dlsym(s, "IOSurfaceGetBaseAddress");
    pBpr = dlsym(s, "IOSurfaceGetBytesPerRow");
    pCARS = dlsym(qc, "CARenderServerRenderDisplay");
    if (!pCreate || !pLock || !pUnlock || !pBase || !pCARS) return -1;
    panel_size(&g_w, &g_h);
    if (make_surface(g_ios6)) return -1;
    g_copy = malloc(g_bpr * (size_t)g_h);
    if (!g_copy) return -1;
    *w = g_w;
    *h = g_h;
    mlog("capture: %dx%d, %s surface, bpr %zu", g_w, g_h, g_global ? "global" : "private", g_bpr);
    return 0;
}

// Copies the frame out of the surface so the encoder never races the render server.
int cap_grab(const uint8_t **px, size_t *stride, int *black) {
    if (!g_surf) return -1;
    pCARS(0, CFSTR("LCD"), g_surf, 0, 0);
    pLock(g_surf, 1, NULL);
    memcpy(g_copy, pBase(g_surf), g_bpr * (size_t)g_h);
    pUnlock(g_surf, 1, NULL);
    // black-frame check on a sparse grid (screen off ⇒ all black)
    int lit = 0;
    for (int y = 8; y < g_h && !lit; y += 37)
        for (int x = 8; x < g_w; x += 29) {
            const uint8_t *p = g_copy + (size_t)y * g_bpr + (size_t)x * 4;
            if ((p[0] | p[1] | p[2]) > 0x10) { lit = 1; break; }
        }
    *black = !lit;
    g_black_run = lit ? 0 : g_black_run + 1;
    // iOS 7-11 only (CF 800..1499): ~2 s of black despite wakes -> try the other surface type, once
    if (g_black_run >= 20 && !g_flipped && kCFCoreFoundationVersionNumber >= 800 && kCFCoreFoundationVersionNumber < 1500) {
        g_flipped = 1;
        if (make_surface(!g_global) == 0) {
            uint8_t *nc = realloc(g_copy, g_bpr * (size_t)g_h);   // bpr may differ between types
            if (nc) g_copy = nc;
            mlog("capture: frames stay black, switched to a %s surface", g_global ? "global" : "private");
        }
    }
    *px = g_copy;
    *stride = g_bpr;
    return 0;
}

void cap_free(void) {
    if (g_surf) CFRelease(g_surf);
    g_surf = NULL;
    free(g_copy);
    g_copy = NULL;
}
