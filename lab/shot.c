// shot — one full-screen capture to PNG (CARS into a private linear BGRA IOSurface).
// usage: shot <out.png> [w h]      defaults 640x960 (4S); 5s: 640 1136
// iOS 12 needs the com.apple.QuartzCore.global-capture entitlement (spikes/IOS12-5s.md).
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mach/mach.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

static void set_int(CFMutableDictionaryRef d, const char *key, int v) {
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &v);
    CFDictionarySetValue(d, k, n);
    CFRelease(k); CFRelease(n);
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "shot.png";
    int w = argc > 3 ? atoi(argv[2]) : 640, h = argc > 3 ? atoi(argv[3]) : 960;
    void *s = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_NOW);
    void *qc = dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", RTLD_NOW);
    IOSurfaceRef (*create)(CFDictionaryRef) = dlsym(s, "IOSurfaceCreate");
    int (*lock)(IOSurfaceRef, uint32_t, uint32_t *) = dlsym(s, "IOSurfaceLock");
    int (*unlock)(IOSurfaceRef, uint32_t, uint32_t *) = dlsym(s, "IOSurfaceUnlock");
    void *(*base)(IOSurfaceRef) = dlsym(s, "IOSurfaceGetBaseAddress");
    size_t (*bpr_of)(IOSurfaceRef) = dlsym(s, "IOSurfaceGetBytesPerRow");
    void (*cars)(kern_return_t, CFStringRef, IOSurfaceRef, int, int) = dlsym(qc, "CARenderServerRenderDisplay");
    if (!create || !lock || !base || !cars) { fprintf(stderr, "missing symbols\n"); return 1; }

    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    set_int(d, "IOSurfaceBytesPerElement", 4);
    set_int(d, "IOSurfaceBytesPerRow", w * 4);
    set_int(d, "IOSurfaceWidth", w);
    set_int(d, "IOSurfaceHeight", h);
    set_int(d, "IOSurfacePixelFormat", 0x42475241);  // 'BGRA'
    set_int(d, "IOSurfaceAllocSize", w * 4 * h);
    // iOS 6: the render server (backboardd) can only draw into a *global* surface; a private
    // one comes back black (measured on the 4S). iOS 12: private works and the kernel warns
    // about global ones (D-18). kCFCoreFoundationVersionNumber < 800 means iOS 6 or earlier.
    if (kCFCoreFoundationVersionNumber < 800.0)
        CFDictionarySetValue(d, CFSTR("IOSurfaceIsGlobal"), kCFBooleanTrue);
    IOSurfaceRef surf = create(d);
    CFRelease(d);
    if (!surf) { fprintf(stderr, "IOSurfaceCreate failed\n"); return 1; }

    cars(0, CFSTR("LCD"), surf, 0, 0);
    lock(surf, 1, NULL);
    size_t bpr = bpr_of ? bpr_of(surf) : (size_t)w * 4;
    CFDataRef px = CFDataCreate(NULL, base(surf), (CFIndex)(bpr * h));
    unlock(surf, 1, NULL);

    CGDataProviderRef prov = CGDataProviderCreateWithCFData(px);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGImageRef img = CGImageCreate(w, h, 8, 32, bpr, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little,
                                   prov, NULL, false, kCGRenderingIntentDefault);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)out, (CFIndex)strlen(out), false);
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
    CGImageDestinationAddImage(dst, img, NULL);
    bool ok = CGImageDestinationFinalize(dst);
    printf("%s %dx%d\n", ok ? out : "write failed", w, h);
    return ok ? 0 : 1;
}
