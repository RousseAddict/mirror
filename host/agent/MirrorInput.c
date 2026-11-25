// MirrorInput: the host's in-process agent (D-19, docs/spikes/P3-text.md). Loaded by Substrate into
// every UIKit process (filter com.apple.UIKit). Fail-closed and passive: it never listens, it only
// connects OUT to mirrord on loopback, and it does nothing while the host is off.
//
// Input role (SpringBoard, iOS >= 7 only; iOS 6 injects from the daemon): connects to
// 127.0.0.1:5961, proves itself with the token in /var/mobile/Library/MirrorHost/agent.token
// (mobile-only), and executes one-line commands:
//   t <phase> <x> <y>   touch (0 down, 1 move, 2 up; x, y in 0..1 portrait)
//   b <usage>           consumer-page button (0x40 Home, 0x30 Power, 0xE9/0xEA volume)
//   w                   wake: Home press only if the screen is off (an unlocked, lit device is left
//                       alone: a Home press would throw the user out of their app; seen on the 5s)
//   u                   unlock: wake if off, then dismiss the cover sheet if locked (no passcode)
//   f                   reply "F <pid>": the frontmost app's pid, 0 on the home screen
//
// Text role (every UIKit app, SpringBoard included, iOS 6 and 12): connects to the root-only port
// 127.0.0.1:959 (proof that the listener is mirrord), says "hello-text <pid>[ sb]", and on
// "x <hex utf-8>" inserts the text into the first responder (UIKeyInput insertText:, 0x08 =
// deleteBackward). It connects only when kicked: app activation or mirrord's Darwin notification.
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <dispatch/dispatch.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <CoreFoundation/CoreFoundation.h>

#define AGENT_PORT 5961
#define TOKEN_PATH "/var/mobile/Library/MirrorHost/agent.token"

typedef struct __IOHIDEvent *IOHIDEventRef;
typedef struct __IOHIDEventSystemClient *IOHIDEventSystemClientRef;
typedef mach_port_t io_object_t;
#ifdef __LP64__
typedef double IOHIDFloat;
#else
typedef float IOHIDFloat;
#endif

static IOHIDEventSystemClientRef (*pCreate)(CFAllocatorRef);
static void (*pDispatch)(IOHIDEventSystemClientRef, IOHIDEventRef);
static IOHIDEventRef (*pKeyboard)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, Boolean, uint32_t);
static IOHIDEventRef (*pDigitizer)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                   IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, Boolean, Boolean, uint32_t);
static IOHIDEventRef (*pFinger)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, uint32_t,
                                IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, Boolean, Boolean, uint32_t);
static void (*pAppend)(IOHIDEventRef, IOHIDEventRef, uint32_t);
static void (*pSetSender)(IOHIDEventRef, uint64_t);
static void (*pSetInt)(IOHIDEventRef, uint32_t, long);

static IOHIDEventSystemClientRef g_client;
static uint64_t g_touch_sender, g_button_sender;

// Sender ID = registry entry ID of the service that produces real events (matching includes subclasses).
static uint64_t service_id(void *iokit, const char *cls) {
    CFMutableDictionaryRef (*matching)(const char *) = dlsym(iokit, "IOServiceMatching");
    io_object_t (*get)(mach_port_t, CFDictionaryRef) = dlsym(iokit, "IOServiceGetMatchingService");
    kern_return_t (*eid)(io_object_t, uint64_t *) = dlsym(iokit, "IORegistryEntryGetRegistryEntryID");
    kern_return_t (*rel)(io_object_t) = dlsym(iokit, "IOObjectRelease");
    if (!matching || !get || !eid) return 0;
    io_object_t s = get(0, matching(cls));  // consumes the matching dictionary
    uint64_t id = 0;
    if (s) { eid(s, &id); if (rel) rel(s); }
    return id;
}

static void post(IOHIDEventRef e, uint64_t sender) {
    if (sender && pSetSender) pSetSender(e, sender);
    pDispatch(g_client, e);
    CFRelease(e);
}

static void touch(int phase, double x, double y) {
    uint64_t t = mach_absolute_time();
    int down = phase != 2;
    uint32_t mask = phase == 1 ? 0x04 : (0x01 | 0x02 | 0x20);
    IOHIDEventRef hand = pDigitizer(kCFAllocatorDefault, t, 3, 0, 0, mask, 0, (IOHIDFloat)x, (IOHIDFloat)y, 0, 0, 0, down, down, 0);
    if (pSetInt) { pSetInt(hand, 4, 1); pSetInt(hand, (11 << 16) + 25, 1); }
    IOHIDEventRef finger = pFinger(kCFAllocatorDefault, t, 1, 2, mask, (IOHIDFloat)x, (IOHIDFloat)y, 0, down ? 1 : 0, 0, down, down, 0);
    pAppend(hand, finger, 0);
    CFRelease(finger);
    post(hand, g_touch_sender);
}

static void button(uint32_t usage) {
    post(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), 0x0C, usage, 1, 0), g_button_sender);
    usleep(80 * 1000);
    post(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), 0x0C, usage, 0, 0), g_button_sender);
}

static void dismiss_cover_sheet(void) {
    dispatch_async(dispatch_get_main_queue(), ^{
        Class c = objc_getClass("SBCoverSheetPresentationManager");
        SEL sh = sel_registerName("sharedInstance"), s = sel_registerName("setCoverSheetPresented:animated:withCompletion:");
        if (!c || !class_getClassMethod(c, sh)) return;
        id m = ((id (*)(Class, SEL))objc_msgSend)(c, sh);
        if (m && class_getInstanceMethod(object_getClass(m), s))
            ((void (*)(id, SEL, BOOL, BOOL, id))objc_msgSend)(m, s, NO, YES, nil);
    });
}

// SpringBoard state, read on its main queue. -1 = unknown (class or selector missing).
static int sb_bool(const char *cls, const char *getter) {
    __block int r = -1;
    dispatch_sync(dispatch_get_main_queue(), ^{
        Class c = objc_getClass(cls);
        SEL sh = sel_registerName("sharedInstance"), g = sel_registerName(getter);
        if (!c || !class_getClassMethod(c, sh)) return;
        id m = ((id (*)(Class, SEL))objc_msgSend)(c, sh);
        if (m && class_getInstanceMethod(object_getClass(m), g)) r = ((BOOL (*)(id, SEL))objc_msgSend)(m, g) ? 1 : 0;
    });
    return r;
}
static int screen_on(void) { return sb_bool("SBBacklightController", "screenIsOn"); }
static int ui_locked(void) { return sb_bool("SBLockScreenManager", "isUILocked"); }

// frontmost app pid (SpringBoard main queue): > 0 app, 0 home screen, -1 unknown
static int front_pid(void) {
    __block int pid = -1;
    dispatch_sync(dispatch_get_main_queue(), ^{
        Class ua = objc_getClass("UIApplication");
        id app = ua ? ((id (*)(Class, SEL))objc_msgSend)(ua, sel_registerName("sharedApplication")) : nil;
        SEL fs = sel_registerName("_accessibilityFrontMostApplication");
        if (!app || !class_respondsToSelector(object_getClass(app), fs)) return;
        id front = ((id (*)(id, SEL))objc_msgSend)(app, fs);
        if (!front) { pid = 0; return; }
        SEL ps = sel_registerName("processState"), pp = sel_registerName("pid");
        if (class_respondsToSelector(object_getClass(front), ps)) {
            id st = ((id (*)(id, SEL))objc_msgSend)(front, ps);
            if (st && class_respondsToSelector(object_getClass(st), pp)) pid = ((int (*)(id, SEL))objc_msgSend)(st, pp);
        } else if (class_respondsToSelector(object_getClass(front), pp)) {
            pid = ((int (*)(id, SEL))objc_msgSend)(front, pp);
        }
    });
    return pid;
}

static void exec_line(int fd, char *l) {
    if (l[0] == 'f') {
        char r[24];
        snprintf(r, sizeof r, "F %d\n", front_pid());
        send(fd, r, strlen(r), 0);
        return;
    }
    if (l[0] == 't') {
        int ph; double x, y;
        if (sscanf(l + 1, "%d %lf %lf", &ph, &x, &y) == 3 && ph >= 0 && ph <= 2 && x >= 0 && x <= 1 && y >= 0 && y <= 1)
            touch(ph, x, y);
    } else if (l[0] == 'b') {
        unsigned u;
        if (sscanf(l + 1, "%u", &u) == 1 && (u == 0x40 || u == 0x30 || u == 0xE9 || u == 0xEA)) button(u);
    } else if (l[0] == 'w') {
        if (screen_on() != 1) button(0x40);
    } else if (l[0] == 'u') {
        if (screen_on() != 1) { button(0x40); usleep(300 * 1000); }  // wake
        if (ui_locked() != 0) dismiss_cover_sheet();  // no passcode: home screen; with one: the keypad
    }
}

static int read_token(char tok[33]) {
    int fd = open(TOKEN_PATH, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, tok, 32);
    close(fd);
    if (n != 32) return -1;
    tok[32] = 0;
    return 0;
}

static void *link_thread(void *a) {
    (void)a;
    for (;;) {
        char tok[33];
        if (read_token(tok)) { sleep(3); continue; }  // host off
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_len = sizeof sa;
        sa.sin_family = AF_INET;
        sa.sin_port = htons(AGENT_PORT);
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(fd, (struct sockaddr *)&sa, sizeof sa)) { close(fd); sleep(3); continue; }
        char hello[48];
        snprintf(hello, sizeof hello, "hello %s\n", tok);
        send(fd, hello, strlen(hello), 0);
        char buf[512];
        size_t have = 0;
        for (;;) {
            ssize_t n = recv(fd, buf + have, sizeof buf - 1 - have, 0);
            if (n <= 0) break;
            have += (size_t)n;
            buf[have] = 0;
            char *start = buf, *nl;
            while ((nl = strchr(start, '\n'))) { *nl = 0; exec_line(fd, start); start = nl + 1; }
            have = strlen(start);
            memmove(buf, start, have);
            if (have >= sizeof buf - 1) have = 0;  // overlong garbage: drop
        }
        close(fd);
        sleep(1);
    }
    return NULL;
}

// ---------------------------------------------------------------- text role
static dispatch_semaphore_t g_kick;
static int g_is_sb;

static int responds(id o, const char *sel) { return o && class_respondsToSelector(object_getClass(o), sel_registerName(sel)); }
static id msg0(id o, const char *sel) { return ((id (*)(id, SEL))objc_msgSend)(o, sel_registerName(sel)); }

// main queue: type into the first responder (UIKeyInput, public since iOS 3.2)
static void insert_text(const uint8_t *p, size_t n) {
    Class ua = objc_getClass("UIApplication");
    id app = ua ? ((id (*)(Class, SEL))objc_msgSend)(ua, sel_registerName("sharedApplication")) : nil;
    id win = app ? msg0(app, "keyWindow") : nil;
    id r = responds(win, "firstResponder") ? msg0(win, "firstResponder") : nil;   // private, iOS 2-12
    if (!r) {
        Class k = objc_getClass("UIKeyboardImpl");
        id kb = k && class_getClassMethod(k, sel_registerName("activeInstance"))
                    ? ((id (*)(Class, SEL))objc_msgSend)(k, sel_registerName("activeInstance")) : nil;
        if (responds(kb, "delegate")) r = msg0(kb, "delegate");
    }
    if (!responds(r, "insertText:")) return;
    size_t start = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i < n && p[i] != 0x08) continue;
        if (i > start) {
            CFStringRef str = CFStringCreateWithBytes(kCFAllocatorDefault, p + start, (CFIndex)(i - start), kCFStringEncodingUTF8, false);
            if (str) { ((void (*)(id, SEL, id))objc_msgSend)(r, sel_registerName("insertText:"), (id)str); CFRelease(str); }
        }
        if (i < n && responds(r, "deleteBackward")) msg0(r, "deleteBackward");
        start = i + 1;
    }
}

static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static void text_line(const char *l) {
    if (l[0] != 'x' || l[1] != ' ') return;
    size_t hl = strlen(l + 2), n = hl / 2;
    if (!n || n > 512) return;
    uint8_t *p = malloc(n);
    if (!p) return;
    for (size_t i = 0; i < n; i++) {
        int a = hexval(l[2 + 2 * i]), b = hexval(l[3 + 2 * i]);
        if (a < 0 || b < 0) { free(p); return; }
        p[i] = (uint8_t)(a << 4 | b);
    }
    dispatch_async(dispatch_get_main_queue(), ^{ insert_text(p, n); free(p); });
}

static void *text_thread(void *a) {
    (void)a;
    for (;;) {
        dispatch_semaphore_wait(g_kick, DISPATCH_TIME_FOREVER);
        while (dispatch_semaphore_wait(g_kick, DISPATCH_TIME_NOW) == 0) {}
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) continue;
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_len = sizeof sa;
        sa.sin_family = AF_INET;
        sa.sin_port = htons(959);   // M_TEXT_PORT: root-only, so the listener is mirrord
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(fd, (struct sockaddr *)&sa, sizeof sa)) { close(fd); continue; }   // host off
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
        char hello[48];
        snprintf(hello, sizeof hello, "hello-text %d%s\n", (int)getpid(), g_is_sb ? " sb" : "");
        send(fd, hello, strlen(hello), 0);
        char buf[1200];
        size_t have = 0;
        for (;;) {
            ssize_t n = recv(fd, buf + have, sizeof buf - 1 - have, 0);
            if (n <= 0) break;
            have += (size_t)n;
            buf[have] = 0;
            char *start = buf, *nl;
            while ((nl = strchr(start, '\n'))) { *nl = 0; text_line(start); start = nl + 1; }
            have = strlen(start);
            memmove(buf, start, have);
            if (have >= sizeof buf - 1) have = 0;
        }
        close(fd);
    }
    return NULL;
}

static void kick(CFNotificationCenterRef c, void *o, CFStringRef n, const void *obj, CFDictionaryRef u) {
    (void)c; (void)o; (void)n; (void)obj; (void)u;
    dispatch_semaphore_signal(g_kick);
}

static void text_role_start(void) {
    CFBundleRef mb = CFBundleGetMainBundle();
    if (!objc_getClass("UIApplication") || !mb || !CFBundleGetIdentifier(mb)) return;   // apps only
    g_kick = dispatch_semaphore_create(0);
    pthread_t t;
    if (pthread_create(&t, NULL, text_thread, NULL)) return;
    pthread_detach(t);
    CFNotificationCenterAddObserver(CFNotificationCenterGetDarwinNotifyCenter(), NULL, kick,
                                    CFSTR("rousseaddict.mirror.textagent"), NULL, CFNotificationSuspensionBehaviorCoalesce);
    CFNotificationCenterAddObserver(CFNotificationCenterGetLocalCenter(), NULL, kick,
                                    CFSTR("UIApplicationDidBecomeActiveNotification"), NULL, CFNotificationSuspensionBehaviorCoalesce);
    if (g_is_sb) dispatch_semaphore_signal(g_kick);   // SpringBoard never "becomes active"
}

// ---------------------------------------------------------------- roles
static void input_role_start(void) {
    if (kCFCoreFoundationVersionNumber < 800) return;   // iOS 6: mirrord injects input itself
    void *iokit = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW);
    if (!iokit) return;
    pCreate = dlsym(iokit, "IOHIDEventSystemClientCreate");
    pDispatch = dlsym(iokit, "IOHIDEventSystemClientDispatchEvent");
    pKeyboard = dlsym(iokit, "IOHIDEventCreateKeyboardEvent");
    pDigitizer = dlsym(iokit, "IOHIDEventCreateDigitizerEvent");
    pFinger = dlsym(iokit, "IOHIDEventCreateDigitizerFingerEvent");
    pAppend = dlsym(iokit, "IOHIDEventAppendEvent");
    pSetSender = dlsym(iokit, "IOHIDEventSetSenderID");
    pSetInt = dlsym(iokit, "IOHIDEventSetIntegerValue");
    if (!pCreate || !pDispatch || !pKeyboard || !pDigitizer || !pFinger || !pAppend) return;
    g_client = pCreate(kCFAllocatorDefault);
    if (!g_client) return;
    g_touch_sender = service_id(iokit, "AppleMultitouchSPI");
    g_button_sender = service_id(iokit, "AppleM68Buttons");
    pthread_t t;
    if (pthread_create(&t, NULL, link_thread, NULL) == 0) pthread_detach(t);
}

__attribute__((constructor)) static void mirror_input_init(void) {
    g_is_sb = !strcmp(getprogname(), "SpringBoard");
    if (g_is_sb) input_role_start();
    text_role_start();
}
