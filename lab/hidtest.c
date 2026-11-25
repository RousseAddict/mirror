// hidtest — Phase 0 spikes INP-1 (buttons) / INP-2 (touches) from a STANDALONE root process.
// Nothing is injected into backboardd/SpringBoard: events are handed to the HID event system
// with IOHIDEventSystemClientDispatchEvent (or, for `gshome`, GraphicsServices' system port).
//
//   hidtest home [sender]                    Home = consumer page 0x0C usage 0x40, down + up
//   hidtest lock                             Lock/power button (0x0C/0x30)
//   hidtest tap X Y [sender]                 tap at normalised portrait coords (0..1)
//   hidtest drag X0 Y0 X1 Y1 MS [sender]     one-finger drag over MS milliseconds (~60 Hz)
//   hidtest gshome                           Home via GSSendSystemEvent (iOS 5/6 path)
//   hidtest key USAGE [MODUSAGE]             keyboard page 0x07 key (hex), optionally with a held
//                                            modifier (0xE1 shift, 0xE2 option, 0xE3 cmd)
//   hidtest type TEXT                        ASCII text as hardware-keyboard events (US layout)
//   hidtest pinch CX CY D0 D1 [MS]           two-finger horizontal pinch, spread D0 -> D1
// sender: none (default) | deface (0xDEFACEDBEEFFECE5, SimulateTouch's) | 0x<hex>
//
// Event layout follows SimulateTouch (iOS 6/7) and WebKit's HIDEventGenerator: a "hand"
// digitizer event with one "finger" child, display-integrated + built-in flags set.
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <CoreFoundation/CoreFoundation.h>

typedef mach_port_t io_object_t;   // IOKit headers aren't in the iOS SDK
typedef io_object_t io_iterator_t;
typedef struct __IOHIDEvent *IOHIDEventRef;
typedef struct __IOHIDEventSystemClient *IOHIDEventSystemClientRef;
#ifdef __LP64__
typedef double IOHIDFloat;
#else
typedef float IOHIDFloat;
#endif

enum { kTransducerHand = 3 };
enum { kMaskRange = 0x01, kMaskTouch = 0x02, kMaskPosition = 0x04, kMaskIdentity = 0x20 };
#define FIELD_BASE(t) ((t) << 16)
enum {
    kFieldIsBuiltIn = FIELD_BASE(0) + 4,
    kFieldDigitizerIsDisplayIntegrated = FIELD_BASE(11) + 25,
};

static IOHIDEventSystemClientRef (*pClientCreate)(CFAllocatorRef);
static void (*pDispatch)(IOHIDEventSystemClientRef, IOHIDEventRef);
static IOHIDEventRef (*pKeyboard)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, Boolean, uint32_t);
static IOHIDEventRef (*pDigitizer)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                   IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, Boolean, Boolean, uint32_t);
static IOHIDEventRef (*pFinger)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, uint32_t,
                                IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, Boolean, Boolean, uint32_t);
static void (*pAppend)(IOHIDEventRef, IOHIDEventRef, uint32_t);
static void (*pSetSender)(IOHIDEventRef, uint64_t);
static void (*pSetInt)(IOHIDEventRef, uint32_t, long);

static IOHIDEventSystemClientRef client;
static uint64_t sender;
static void (*pBKSSend)(IOHIDEventRef);  // HID_VIA=bks: BKSHIDEventSendToFocusedProcess (iOS 7+)

static void send(IOHIDEventRef e) {
    if (sender && pSetSender) pSetSender(e, sender);
    if (pBKSSend) pBKSSend(e);
    else pDispatch(client, e);
    CFRelease(e);
}

static void button(uint32_t page, uint32_t usage) {
    send(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), page, usage, 1, 0));
    usleep(80 * 1000);
    send(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), page, usage, 0, 0));
}

// ---- hardware keyboard (usage page 0x07), US layout
static void kbd(uint32_t usage, int down) {
    send(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), 0x07, usage, down, 0));
}
static void key(uint32_t usage, uint32_t mod) {
    if (mod) { kbd(mod, 1); usleep(15 * 1000); }
    kbd(usage, 1);
    usleep(15 * 1000);
    kbd(usage, 0);
    if (mod) { usleep(15 * 1000); kbd(mod, 0); }
    usleep(25 * 1000);
}
// ASCII -> usage (US layout); *shift set when the character needs Shift. 0 = not typeable.
static uint32_t ascii_usage(char ch, int *shift) {
    static const char base[] = "1234567890";
    static const char sh_digits[] = "!@#$%^&*()";
    static const struct { char c, s; uint32_t u; } punct[] = {
        {'\n', 0, 0x28}, {'\t', 0, 0x2B}, {' ', 0, 0x2C}, {'\b', 0, 0x2A},
        {'-', '_', 0x2D}, {'=', '+', 0x2E}, {'[', '{', 0x2F}, {']', '}', 0x30}, {'\\', '|', 0x31},
        {';', ':', 0x33}, {'\'', '"', 0x34}, {'`', '~', 0x35}, {',', '<', 0x36}, {'.', '>', 0x37},
        {'/', '?', 0x38},
    };
    *shift = 0;
    if (ch >= 'a' && ch <= 'z') return 0x04 + (uint32_t)(ch - 'a');
    if (ch >= 'A' && ch <= 'Z') { *shift = 1; return 0x04 + (uint32_t)(ch - 'A'); }
    for (int i = 0; i < 10; i++) {
        if (ch == base[i]) return 0x1E + (uint32_t)i;
        if (ch == sh_digits[i]) { *shift = 1; return 0x1E + (uint32_t)i; }
    }
    for (unsigned i = 0; i < sizeof punct / sizeof *punct; i++) {
        if (ch == punct[i].c) return punct[i].u;
        if (punct[i].s && ch == punct[i].s) { *shift = 1; return punct[i].u; }
    }
    return 0;
}

// two fingers (index 1 and 2) in one hand event; phase as below
static void touch2(int phase, IOHIDFloat x1, IOHIDFloat y1, IOHIDFloat x2, IOHIDFloat y2) {
    uint64_t t = mach_absolute_time();
    uint32_t mask = phase == 1 ? kMaskPosition : (kMaskRange | kMaskTouch | kMaskIdentity);
    Boolean down = phase != 2;
    IOHIDEventRef hand = pDigitizer(kCFAllocatorDefault, t, kTransducerHand, 0, 0, mask, 0,
                                    (x1 + x2) / 2, (y1 + y2) / 2, 0, 0, 0, down, down, 0);
    if (pSetInt) {
        pSetInt(hand, kFieldIsBuiltIn, 1);
        pSetInt(hand, kFieldDigitizerIsDisplayIntegrated, 1);
    }
    IOHIDEventRef f1 = pFinger(kCFAllocatorDefault, t, 1, 2, mask, x1, y1, 0, down ? 1.0f : 0.0f, 0, down, down, 0);
    IOHIDEventRef f2 = pFinger(kCFAllocatorDefault, t, 2, 3, mask, x2, y2, 0, down ? 1.0f : 0.0f, 0, down, down, 0);
    pAppend(hand, f1, 0);
    pAppend(hand, f2, 0);
    CFRelease(f1);
    CFRelease(f2);
    send(hand);
}

// phase: 0 = down, 1 = move, 2 = up
static void touch(int phase, IOHIDFloat x, IOHIDFloat y) {
    uint64_t t = mach_absolute_time();
    uint32_t mask = phase == 1 ? kMaskPosition : (kMaskRange | kMaskTouch | kMaskIdentity);
    Boolean down = phase != 2;
    IOHIDEventRef hand = pDigitizer(kCFAllocatorDefault, t, kTransducerHand, 0, 0, mask, 0,
                                    x, y, 0, 0, 0, down, down, 0);
    if (pSetInt) {
        pSetInt(hand, kFieldIsBuiltIn, 1);
        pSetInt(hand, kFieldDigitizerIsDisplayIntegrated, 1);
    }
    IOHIDEventRef finger = pFinger(kCFAllocatorDefault, t, 1, 2, mask, x, y, 0,
                                   down ? 1.0f : 0.0f, 0, down, down, 0);
    pAppend(hand, finger, 0);
    CFRelease(finger);
    if (pBKSSend) {  // BKS routing reads per-event digitizer info; neutral values (context 0)
        static void (*setInfo)(IOHIDEventRef, uint32_t, uint8_t, uint8_t, CFStringRef, double, float);
        if (!setInfo) setInfo = dlsym(RTLD_DEFAULT, "BKSHIDEventSetDigitizerInfo");
        if (setInfo) setInfo(hand, 0, 0, 0, NULL, 0, 0);
    }
    send(hand);
}

// GSEventRecord (iOS 3–6), see wake.c
#pragma pack(push, 4)
typedef struct {
    int32_t type, subtype;
    float location[2], windowLocation[2];
    int32_t windowContextId;
    uint64_t timestamp;
    void *window;
    uint32_t flags, senderPID;
    int32_t infoSize;
} GSEventRecord;
#pragma pack(pop)

static int gshome(void) {
    void *gs = dlopen("/System/Library/PrivateFrameworks/GraphicsServices.framework/GraphicsServices", RTLD_NOW);
    void (*sendSys)(GSEventRecord *) = gs ? dlsym(gs, "GSSendSystemEvent") : NULL;
    if (!sendSys) { printf("GSSendSystemEvent missing\n"); return 2; }
    GSEventRecord r;
    memset(&r, 0, sizeof r);
    r.type = 1000; r.timestamp = mach_absolute_time(); sendSys(&r);  // MenuButtonDown
    usleep(80 * 1000);
    r.type = 1001; r.timestamp = mach_absolute_time(); sendSys(&r);  // MenuButtonUp
    printf("gshome sent\n");
    return 0;
}

// `hidtest services`: list IOHIDEventService instances. A HID event's sender ID is the
// registry entry ID of the service that produced it, so this finds the real touchscreen's
// and buttons' sender IDs without waiting for a physical touch.
static int services(void *iokit, const char *cls_name) {
    CFMutableDictionaryRef (*matching)(const char *) = dlsym(iokit, "IOServiceMatching");
    kern_return_t (*getServices)(mach_port_t, CFDictionaryRef, io_iterator_t *) = dlsym(iokit, "IOServiceGetMatchingServices");
    io_object_t (*next)(io_iterator_t) = dlsym(iokit, "IOIteratorNext");
    kern_return_t (*entryID)(io_object_t, uint64_t *) = dlsym(iokit, "IORegistryEntryGetRegistryEntryID");
    CFTypeRef (*prop)(io_object_t, CFStringRef, CFAllocatorRef, uint32_t) = dlsym(iokit, "IORegistryEntryCreateCFProperty");
    kern_return_t (*className)(io_object_t, char *) = dlsym(iokit, "IOObjectGetClass");
    if (!matching || !getServices || !next || !entryID || !prop) { printf("IOKit registry symbols missing\n"); return 2; }
    io_iterator_t it = 0;
    if (getServices(0, matching(cls_name), &it) != 0) { printf("no services\n"); return 2; }
    io_object_t svc;
    while ((svc = next(it))) {
        uint64_t id = 0;
        entryID(svc, &id);
        char cls[128] = "?";
        if (className) className(svc, cls);
        int page = -1, usage = -1;
        CFTypeRef p = prop(svc, CFSTR("PrimaryUsagePage"), kCFAllocatorDefault, 0);
        CFTypeRef u = prop(svc, CFSTR("PrimaryUsage"), kCFAllocatorDefault, 0);
        if (p) { CFNumberGetValue(p, kCFNumberIntType, &page); CFRelease(p); }
        if (u) { CFNumberGetValue(u, kCFNumberIntType, &usage); CFRelease(u); }
        printf("sender=0x%llx  page=0x%02x usage=0x%02x  %s\n", (unsigned long long)id, page, usage, cls);
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: see source header\n"); return 1; }
    if (!strcmp(argv[1], "gshome")) return gshome();

    void *iokit = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW);
    if (!iokit) iokit = dlopen("/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit", RTLD_NOW);
    if (!strcmp(argv[1], "services")) return services(iokit, argc > 2 ? argv[2] : "IOHIDEventService");
    pClientCreate = dlsym(iokit, "IOHIDEventSystemClientCreate");
    pDispatch = dlsym(iokit, "IOHIDEventSystemClientDispatchEvent");
    pKeyboard = dlsym(iokit, "IOHIDEventCreateKeyboardEvent");
    pDigitizer = dlsym(iokit, "IOHIDEventCreateDigitizerEvent");
    pFinger = dlsym(iokit, "IOHIDEventCreateDigitizerFingerEvent");
    pAppend = dlsym(iokit, "IOHIDEventAppendEvent");
    pSetSender = dlsym(iokit, "IOHIDEventSetSenderID");
    pSetInt = dlsym(iokit, "IOHIDEventSetIntegerValue");
    if (!pClientCreate || !pDispatch || !pKeyboard || !pDigitizer || !pFinger || !pAppend) {
        fprintf(stderr, "missing IOHID symbols\n");
        return 1;
    }
    // HID_TYPE=<n>: use IOHIDEventSystemClientCreateWithType (0 admin, 1 monitor, 2 passive,
    // 3 rate-controlled, 4 simple) instead of the default constructor.
    const char *ty = getenv("HID_TYPE");
    IOHIDEventSystemClientRef (*createWithType)(CFAllocatorRef, int, CFDictionaryRef) =
        dlsym(iokit, "IOHIDEventSystemClientCreateWithType");
    client = (ty && createWithType) ? createWithType(kCFAllocatorDefault, atoi(ty), NULL)
                                    : pClientCreate(kCFAllocatorDefault);
    if (!client) { fprintf(stderr, "HID client creation returned NULL\n"); return 1; }
    if (ty) printf("client type %s via CreateWithType\n", ty);
    const char *via = getenv("HID_VIA");
    if (via && !strcmp(via, "bks")) {
        void *bks = dlopen("/System/Library/PrivateFrameworks/BackBoardServices.framework/BackBoardServices", RTLD_NOW);
        pBKSSend = bks ? dlsym(bks, "BKSHIDEventSendToFocusedProcess") : NULL;
        printf("via BKSHIDEventSendToFocusedProcess: %s\n", pBKSSend ? "yes" : "MISSING");
        if (!pBKSSend) return 2;
    }
    usleep(500 * 1000);  // give the client's connection to the HID server time to come up

    const char *s = NULL;
    if (!strcmp(argv[1], "home")) s = argc > 2 ? argv[2] : NULL;
    else if (!strcmp(argv[1], "tap")) s = argc > 4 ? argv[4] : NULL;
    else if (!strcmp(argv[1], "drag")) s = argc > 7 ? argv[7] : NULL;
    if (getenv("HID_SENDER")) s = getenv("HID_SENDER");   // for key/type
    if (s && !strcmp(s, "deface")) sender = 0xDEFACEDBEEFFECE5ULL;
    else if (s && strcmp(s, "none")) sender = strtoull(s, NULL, 16);
    printf("client=%p sender=0x%llx\n", (void *)client, (unsigned long long)sender);

    if (!strcmp(argv[1], "home")) {
        button(0x0C, 0x40);
        printf("home down/up dispatched\n");
    } else if (!strcmp(argv[1], "lock")) {
        button(0x0C, 0x30);
        printf("lock (power) down/up dispatched\n");
    } else if (!strcmp(argv[1], "tap") && argc > 3) {
        IOHIDFloat x = atof(argv[2]), y = atof(argv[3]);
        touch(0, x, y);
        usleep(60 * 1000);
        touch(2, x, y);
        printf("tap (%.3f, %.3f) dispatched\n", (double)x, (double)y);
    } else if (!strcmp(argv[1], "drag") && argc > 6) {
        IOHIDFloat x0 = atof(argv[2]), y0 = atof(argv[3]), x1 = atof(argv[4]), y1 = atof(argv[5]);
        int ms = atoi(argv[6]), steps = ms / 16 > 1 ? ms / 16 : 1;
        touch(0, x0, y0);
        for (int i = 1; i <= steps; i++) {
            usleep(16 * 1000);
            touch(1, x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
        }
        touch(2, x1, y1);
        printf("drag (%.2f,%.2f)->(%.2f,%.2f) %d ms dispatched\n", (double)x0, (double)y0, (double)x1, (double)y1, ms);
    } else if (!strcmp(argv[1], "pinch") && argc > 5) {   // pinch CX CY D0 D1 MS: horizontal spread D0 -> D1
        IOHIDFloat cx = atof(argv[2]), cy = atof(argv[3]), d0 = atof(argv[4]), d1 = atof(argv[5]);
        int ms = argc > 6 ? atoi(argv[6]) : 400, steps = ms / 16 > 1 ? ms / 16 : 1;
        touch2(0, cx - d0 / 2, cy, cx + d0 / 2, cy);
        for (int i = 1; i <= steps; i++) {
            usleep(16 * 1000);
            IOHIDFloat d = d0 + (d1 - d0) * i / steps;
            touch2(1, cx - d / 2, cy, cx + d / 2, cy);
        }
        touch2(2, cx - d1 / 2, cy, cx + d1 / 2, cy);
        printf("pinch %.2f -> %.2f dispatched\n", (double)d0, (double)d1);
    } else if (!strcmp(argv[1], "key") && argc > 2) {
        uint32_t u = (uint32_t)strtoul(argv[2], NULL, 16), m = argc > 3 ? (uint32_t)strtoul(argv[3], NULL, 16) : 0;
        key(u, m);
        printf("key 0x%02x mod 0x%02x dispatched\n", u, m);
    } else if (!strcmp(argv[1], "type") && argc > 2) {
        int n = 0;
        for (const char *c = argv[2]; *c; c++) {
            int sh;
            uint32_t u = ascii_usage(*c, &sh);
            if (!u) { printf("skip 0x%02x\n", (unsigned char)*c); continue; }
            key(u, sh ? 0xE1 : 0);
            n++;
        }
        printf("typed %d keys\n", n);
    } else {
        fprintf(stderr, "bad arguments\n");
        return 1;
    }
    usleep(1000 * 1000);  // let the event system drain before the client goes away
    return 0;
}
