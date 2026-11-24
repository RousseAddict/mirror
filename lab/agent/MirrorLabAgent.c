// MirrorLabAgent — Phase 0 spike INP-2b: the smallest possible input agent *inside SpringBoard*
// for iOS 12, where events dispatched by a standalone daemon are ignored (spikes/INP-1-2.md).
// ZXTouch pattern: an IOHIDEventSystemClient created in SpringBoard's process dispatches
// digitizer / button events. No hooks, no Substrate API: a plain constructor.
//
// Lab-only control channel: TCP 127.0.0.1:47123, one line per connection:
//   "<token> ping" | "<token> home" | "<token> tap X Y" (normalised 0..1, portrait)
// The token is random per load, written to TOKEN_PATH (0600, owner mobile = SpringBoard's user),
// so other apps can't drive it. Creating DISABLE_PATH makes the agent inert at next load.
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <mach/mach_time.h>
#include <dispatch/dispatch.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <CoreFoundation/CoreFoundation.h>

#define PORT 47123
#define TOKEN_PATH "/var/mobile/Library/mirror-lab-agent.token"
#define DISABLE_PATH "/var/mobile/Library/mirror-lab-agent.disabled"

typedef struct __IOHIDEvent *IOHIDEventRef;
typedef struct __IOHIDEventSystemClient *IOHIDEventSystemClientRef;
#ifdef __LP64__
typedef double IOHIDFloat;
#else
typedef float IOHIDFloat;
#endif
enum { kTransducerHand = 3, kTypeDigitizer = 11 };
enum { kMaskRange = 0x01, kMaskTouch = 0x02, kMaskPosition = 0x04, kMaskIdentity = 0x20 };
enum { kFieldIsBuiltIn = 4, kFieldIsDisplayIntegrated = (11 << 16) + 25 };

static IOHIDEventSystemClientRef (*pCreate)(CFAllocatorRef);
static void (*pDispatch)(IOHIDEventSystemClientRef, IOHIDEventRef);
static void (*pSchedule)(IOHIDEventSystemClientRef, CFRunLoopRef, CFStringRef);
static void (*pRegister)(IOHIDEventSystemClientRef, void *, void *, void *);
static IOHIDEventRef (*pKeyboard)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, Boolean, uint32_t);
static IOHIDEventRef (*pDigitizer)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                   IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, Boolean, Boolean, uint32_t);
static IOHIDEventRef (*pFinger)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, uint32_t,
                                IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, Boolean, Boolean, uint32_t);
static void (*pAppend)(IOHIDEventRef, IOHIDEventRef, uint32_t);
static void (*pSetSender)(IOHIDEventRef, uint64_t);
static uint64_t (*pGetSender)(IOHIDEventRef);
static uint32_t (*pGetType)(IOHIDEventRef);
static void (*pSetInt)(IOHIDEventRef, uint32_t, long);

static IOHIDEventSystemClientRef gClient;
static volatile uint64_t gSender;  // learned from real touchscreen events
static char gToken[33];

// Observe real events only to learn the touchscreen's sender ID (ZXTouch does the same).
static void observe(void *target, void *refcon, void *service, IOHIDEventRef e) {
    (void)target; (void)refcon; (void)service;
    if (pGetType && pGetSender && pGetType(e) == kTypeDigitizer) {
        uint64_t s = pGetSender(e);
        if (s) gSender = s;
    }
}

static uint64_t gOverride;  // per-command sender override (0 = learned/none)

static void post(IOHIDEventRef e, int useSender) {
    uint64_t s = gOverride ? gOverride : (useSender ? gSender : 0);
    if (s && pSetSender) pSetSender(e, s);
    pDispatch(gClient, e);
    CFRelease(e);
}

static void home(void) {
    post(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), 0x0C, 0x40, 1, 0), 0);
    usleep(80 * 1000);
    post(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), 0x0C, 0x40, 0, 0), 0);
}

// ---- SpringBoard lock-state helpers (lab: INP-8c). All run synchronously on the main thread.
// None of these bypass a passcode: on a device WITH a passcode they fail; on a no-passcode
// device they dismiss the lock screen / cover sheet like "press home to open" would.
static id sb_shared(const char *cls) {
    Class c = objc_getClass(cls);
    SEL s = sel_registerName("sharedInstance");
    if (!c || !class_getClassMethod(c, s)) return nil;
    return ((id (*)(Class, SEL))objc_msgSend)(c, s);
}
static int sb_responds(id o, const char *sel) {
    return o && class_getInstanceMethod(object_getClass(o), sel_registerName(sel)) != NULL;
}
// returns 1 locked, 0 unlocked, -1 unknown
static int sb_locked(void) {
    __block int r = -1;
    dispatch_sync(dispatch_get_main_queue(), ^{
        id m = sb_shared("SBLockScreenManager");
        if (sb_responds(m, "isUILocked")) r = ((BOOL (*)(id, SEL))objc_msgSend)(m, sel_registerName("isUILocked"));
    });
    return r;
}
// "unlock N": -[SBLockScreenManager unlockUIFromSource:N withOptions:nil] → BOOL (or -1 if missing)
static int sb_unlock(int source) {
    __block int r = -1;
    dispatch_sync(dispatch_get_main_queue(), ^{
        id m = sb_shared("SBLockScreenManager");
        if (sb_responds(m, "unlockUIFromSource:withOptions:"))
            r = ((BOOL (*)(id, SEL, int, id))objc_msgSend)(m, sel_registerName("unlockUIFromSource:withOptions:"), source, nil);
    });
    return r;
}
// "attempt": -[SBLockScreenManager attemptUnlockWithPasscode:@""] → BOOL (or -1 if missing)
static int sb_attempt(void) {
    __block int r = -1;
    dispatch_sync(dispatch_get_main_queue(), ^{
        id m = sb_shared("SBLockScreenManager");
        if (sb_responds(m, "attemptUnlockWithPasscode:"))
            r = ((BOOL (*)(id, SEL, id))objc_msgSend)(m, sel_registerName("attemptUnlockWithPasscode:"), (id)CFSTR(""));
    });
    return r;
}
// "coversheet": -[SBCoverSheetPresentationManager setCoverSheetPresented:NO animated:YES withCompletion:nil]
static int sb_coversheet(void) {
    __block int r = 0;
    dispatch_sync(dispatch_get_main_queue(), ^{
        id m = sb_shared("SBCoverSheetPresentationManager");
        const char *sel = "setCoverSheetPresented:animated:withCompletion:";
        if (sb_responds(m, sel)) {
            ((void (*)(id, SEL, BOOL, BOOL, id))objc_msgSend)(m, sel_registerName(sel), NO, YES, nil);
            r = 1;
        }
    });
    return r;
}

static void touch_phase(int phase, IOHIDFloat x, IOHIDFloat y);
static void touch(int down, IOHIDFloat x, IOHIDFloat y) { touch_phase(down ? 0 : 2, x, y); }

// phase: 0 down, 1 move, 2 up
static void touch_phase(int phase, IOHIDFloat x, IOHIDFloat y) {
    uint64_t t = mach_absolute_time();
    int down = phase != 2;
    uint32_t mask = phase == 1 ? kMaskPosition : (kMaskRange | kMaskTouch | kMaskIdentity);
    IOHIDEventRef hand = pDigitizer(kCFAllocatorDefault, t, kTransducerHand, 0, 0, mask, 0, x, y, 0, 0, 0, down, down, 0);
    if (pSetInt) {
        pSetInt(hand, kFieldIsBuiltIn, 1);
        pSetInt(hand, kFieldIsDisplayIntegrated, 1);
    }
    IOHIDEventRef finger = pFinger(kCFAllocatorDefault, t, 1, 2, mask, x, y, 0, down ? 1 : 0, 0, down, down, 0);
    pAppend(hand, finger, 0);
    CFRelease(finger);
    post(hand, 1);
}

static void handle(char *line, char *out, size_t outlen) {
    char *nl = strpbrk(line, "\r\n");
    if (nl) *nl = 0;
    if (strncmp(line, gToken, 32) || line[32] != ' ') { snprintf(out, outlen, "denied\n"); return; }
    char *cmd = line + 33;
    gOverride = 0;
    if (!strcmp(cmd, "ping")) {
        snprintf(out, outlen, "ok pid=%d sender=0x%llx\n", getpid(), (unsigned long long)gSender);
    } else if (!strncmp(cmd, "home", 4)) {            // "home [hexsender]"
        if (cmd[4] == ' ') gOverride = strtoull(cmd + 5, NULL, 16);
        home();
        snprintf(out, outlen, "ok home sender=0x%llx\n", (unsigned long long)gOverride);
    } else if (!strncmp(cmd, "tap ", 4)) {            // "tap X Y [hexsender]"
        double x = 0, y = 0;
        char hex[24] = "";
        int n = sscanf(cmd + 4, "%lf %lf %23s", &x, &y, hex);
        if (n < 2 || x < 0 || x > 1 || y < 0 || y > 1) {
            snprintf(out, outlen, "bad tap\n");
            return;
        }
        if (n == 3) gOverride = strtoull(hex, NULL, 16);
        touch(1, x, y);
        usleep(60 * 1000);
        touch(0, x, y);
        snprintf(out, outlen, "ok tap %.3f %.3f sender=0x%llx\n", x, y,
                 (unsigned long long)(gOverride ? gOverride : gSender));
    } else if (!strcmp(cmd, "state")) {
        snprintf(out, outlen, "ok locked=%d\n", sb_locked());
    } else if (!strncmp(cmd, "unlock", 6)) {           // "unlock [source]"
        int src = cmd[6] == ' ' ? atoi(cmd + 7) : 0;
        int r = sb_unlock(src);
        snprintf(out, outlen, "ok unlock source=%d returned=%d locked=%d\n", src, r, sb_locked());
    } else if (!strcmp(cmd, "attempt")) {
        int r = sb_attempt();
        snprintf(out, outlen, "ok attempt returned=%d locked=%d\n", r, sb_locked());
    } else if (!strcmp(cmd, "coversheet")) {
        int r = sb_coversheet();
        usleep(600 * 1000);
        snprintf(out, outlen, "ok coversheet called=%d locked=%d\n", r, sb_locked());
    } else if (!strncmp(cmd, "drag ", 5)) {           // "drag X0 Y0 X1 Y1 MS [hexsender]"
        double x0, y0, x1, y1;
        int ms = 0;
        char hex[24] = "";
        int n = sscanf(cmd + 5, "%lf %lf %lf %lf %d %23s", &x0, &y0, &x1, &y1, &ms, hex);
        if (n < 5 || ms < 16 || ms > 3000) { snprintf(out, outlen, "bad drag\n"); return; }
        if (n == 6) gOverride = strtoull(hex, NULL, 16);
        int steps = ms / 16;
        touch_phase(0, x0, y0);
        for (int i = 1; i <= steps; i++) {
            usleep(16 * 1000);
            touch_phase(1, x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
        }
        touch_phase(2, x1, y1);
        snprintf(out, outlen, "ok drag sender=0x%llx\n", (unsigned long long)(gOverride ? gOverride : gSender));
    } else {
        snprintf(out, outlen, "unknown\n");
    }
}

static void *server(void *arg) {
    (void)arg;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return NULL;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_len = sizeof a;
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // loopback only
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4)) { close(s); return NULL; }
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        char buf[256], out[160];
        ssize_t n = recv(c, buf, sizeof buf - 1, 0);
        if (n > 0) {
            buf[n] = 0;
            handle(buf, out, sizeof out);
            send(c, out, strlen(out), 0);
        }
        close(c);
    }
    return NULL;
}

static int make_token(void) {
    unsigned char r[16];
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0 || read(fd, r, sizeof r) != (ssize_t)sizeof r) { if (fd >= 0) close(fd); return -1; }
    close(fd);
    for (int i = 0; i < 16; i++) snprintf(gToken + i * 2, 3, "%02x", r[i]);
    fd = open(TOKEN_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    write(fd, gToken, 32);
    close(fd);
    return 0;
}

__attribute__((constructor)) static void agent_init(void) {
    if (strcmp(getprogname(), "SpringBoard")) return;  // belt and braces beyond the filter plist
    if (access(DISABLE_PATH, F_OK) == 0) return;
    void *iokit = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW);
    if (!iokit) return;
    pCreate = dlsym(iokit, "IOHIDEventSystemClientCreate");
    pDispatch = dlsym(iokit, "IOHIDEventSystemClientDispatchEvent");
    pSchedule = dlsym(iokit, "IOHIDEventSystemClientScheduleWithRunLoop");
    pRegister = dlsym(iokit, "IOHIDEventSystemClientRegisterEventCallback");
    pKeyboard = dlsym(iokit, "IOHIDEventCreateKeyboardEvent");
    pDigitizer = dlsym(iokit, "IOHIDEventCreateDigitizerEvent");
    pFinger = dlsym(iokit, "IOHIDEventCreateDigitizerFingerEvent");
    pAppend = dlsym(iokit, "IOHIDEventAppendEvent");
    pSetSender = dlsym(iokit, "IOHIDEventSetSenderID");
    pGetSender = dlsym(iokit, "IOHIDEventGetSenderID");
    pGetType = dlsym(iokit, "IOHIDEventGetType");
    pSetInt = dlsym(iokit, "IOHIDEventSetIntegerValue");
    if (!pCreate || !pDispatch || !pKeyboard || !pDigitizer || !pFinger || !pAppend) return;  // fail closed
    gClient = pCreate(kCFAllocatorDefault);
    if (!gClient) return;
    if (pSchedule && pRegister) {
        pSchedule(gClient, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
        pRegister(gClient, (void *)observe, NULL, NULL);
    }
    if (make_token()) return;
    pthread_t th;
    if (pthread_create(&th, NULL, server, NULL) == 0) pthread_detach(th);
}
