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
//   u                   unlock: wake if off; if locked, dismiss the cover sheet when there is no
//                       passcode, else behave like k (never dismiss it on a passcode device: SB aborts)
//   k                   wake if off; if locked, a Home press brings up the passcode keypad (unless shown)
//   K                   same, but through SpringBoard's setPasscodeLockVisible: (lab comparison)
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

// Does the device have a passcode? MobileKeyBag's lock state is 3 when there is none. Unknown
// counts as "yes": dismissing the cover sheet of a passcode-locked iOS 12 SpringBoard makes it
// assert and abort (Substrate then restarts it in Safe Mode). Measured 2026-11-25, INP-8d.
static int has_passcode(void) {
    static int (*state)(CFDictionaryRef);
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        void *h = dlopen("/System/Library/PrivateFrameworks/MobileKeyBag.framework/MobileKeyBag", RTLD_LAZY);
        if (h) state = (int (*)(CFDictionaryRef))dlsym(h, "MKBGetDeviceLockState");
    });
    return state ? state(NULL) != 3 : 1;
}

// iOS 10-12: SBLockScreenManager.sharedInstance.dashBoardViewController (nil if missing)
static id dashboard(void) {
    Class c = objc_getClass("SBLockScreenManager");
    SEL sh = sel_registerName("sharedInstance"), d = sel_registerName("dashBoardViewController");
    if (!c || !class_getClassMethod(c, sh)) return nil;
    id m = ((id (*)(Class, SEL))objc_msgSend)(c, sh);
    return m && class_respondsToSelector(object_getClass(m), d) ? ((id (*)(id, SEL))objc_msgSend)(m, d) : nil;
}

// Is the passcode keypad on screen? -1 unknown.
static int keypad_visible(void) {
    __block int r = -1;
    dispatch_sync(dispatch_get_main_queue(), ^{
        id db = dashboard();
        SEL v = sel_registerName("isPasscodeLockVisible");
        if (db && class_respondsToSelector(object_getClass(db), v)) r = ((BOOL (*)(id, SEL))objc_msgSend)(db, v) ? 1 : 0;
    });
    return r;
}

// SpringBoard's own "show the keypad" (what its Home-press handler ends up calling).
static void show_keypad_sb(void) {
    dispatch_async(dispatch_get_main_queue(), ^{
        id db = dashboard();
        SEL s = sel_registerName("setPasscodeLockVisible:animated:completion:");
        if (db && class_respondsToSelector(object_getClass(db), s))
            ((void (*)(id, SEL, BOOL, BOOL, id))objc_msgSend)(db, s, YES, YES, nil);
    });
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
    } else if (l[0] == 'u' || l[0] == 'k' || l[0] == 'K') {
        if (screen_on() != 1) { button(0x40); usleep(700 * 1000); }  // wake (700 ms: no double click)
        if (ui_locked() == 0) return;
        if (l[0] == 'u' && !has_passcode()) dismiss_cover_sheet();  // no passcode: straight to the home screen
        else if (l[0] == 'K') show_keypad_sb();
        else if (keypad_visible() != 1) button(0x40);  // passcode: Home on the lit lock screen shows the keypad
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

static int is_kind(id o, const char *cls) {
    Class want = objc_getClass(cls);
    for (Class c = o ? object_getClass(o) : Nil; want && c; c = class_getSuperclass(c)) if (c == want) return 1;
    return 0;
}

// Return. insertText:@"\n" is ignored by a single-line UITextField (Safari's address bar didn't go)
// and fires no key event in an iOS 6 web view. Do what the keyboard does first: ask
// keyboardInput:shouldInsertText:isMarkedText: (private, iOS 5-12; UITextField runs
// textFieldShouldReturn: + EditingDidEndOnExit there and answers NO). If the target lets the newline
// through, a text field gets the documented return path, anything else the newline. 2026-11-25.
static void send_return(id r, id kb) {
    SEL ask = sel_registerName("keyboardInput:shouldInsertText:isMarkedText:");
    if (class_respondsToSelector(object_getClass(r), ask) &&
        !((BOOL (*)(id, SEL, id, id, BOOL))objc_msgSend)(r, ask, kb ? kb : r, (id)CFSTR("\n"), NO))
        return;
    if (!is_kind(r, "UITextField")) {
        ((void (*)(id, SEL, id))objc_msgSend)(r, sel_registerName("insertText:"), (id)CFSTR("\n"));
        return;
    }
    id d = msg0(r, "delegate");
    SEL sr = sel_registerName("textFieldShouldReturn:");
    if (d && class_respondsToSelector(object_getClass(d), sr) && !((BOOL (*)(id, SEL, id))objc_msgSend)(d, sr, r)) return;
    ((void (*)(id, SEL, unsigned long))objc_msgSend)(r, sel_registerName("sendActionsForControlEvents:"), 1UL << 19);
}

// main queue: type into the first responder (UIKeyInput, public since iOS 3.2)
static void insert_text(const uint8_t *p, size_t n) {
    Class ua = objc_getClass("UIApplication");
    id app = ua ? ((id (*)(Class, SEL))objc_msgSend)(ua, sel_registerName("sharedApplication")) : nil;
    id win = app ? msg0(app, "keyWindow") : nil;
    // Text target, by measurement (2026-11-25): iOS 7+ (12) = the key window's first responder (the
    // keyboard's delegate can be stale: iOS 12 SpringBoard after a passcode unlock, Spotlight got
    // nothing). iOS 6 = UIKeyboardImpl's delegate (private, where key taps go): in Safari's address
    // bar the first responder isn't the edited field. Each falls back to the other.
    Class k = objc_getClass("UIKeyboardImpl");
    id kb = k && class_getClassMethod(k, sel_registerName("activeInstance"))
                ? ((id (*)(Class, SEL))objc_msgSend)(k, sel_registerName("activeInstance")) : nil;
    id d = responds(kb, "delegate") ? msg0(kb, "delegate") : nil;
    id f = responds(win, "firstResponder") ? msg0(win, "firstResponder") : nil;
    if (!responds(d, "insertText:")) d = nil;
    if (!responds(f, "insertText:")) f = nil;
    id r = kCFCoreFoundationVersionNumber >= 800 ? (f ? f : d) : (d ? d : f);
    if (!r) return;
    size_t start = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i < n && p[i] != 0x08 && p[i] != '\n') continue;
        if (i > start) {
            CFStringRef str = CFStringCreateWithBytes(kCFAllocatorDefault, p + start, (CFIndex)(i - start), kCFStringEncodingUTF8, false);
            if (str) { ((void (*)(id, SEL, id))objc_msgSend)(r, sel_registerName("insertText:"), (id)str); CFRelease(str); }
        }
        if (i < n && p[i] == '\n') send_return(r, kb);
        else if (i < n && responds(r, "deleteBackward")) msg0(r, "deleteBackward");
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
