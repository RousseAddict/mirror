// Input injection. iOS 6: IOHIDEventSystemClientDispatchEvent from this daemon works (measured:
// Home, taps, swipes, in-app). iOS ≥ 7 (measured on 12): ignored from a daemon, so commands go to
// the MirrorInput agent inside SpringBoard, which connects to us on 127.0.0.1:M_AGENT_PORT and
// proves itself with a token only mobile can read. No agent ⇒ input is dropped (fail-closed).
#include "platform.h"
#include "mirror/proto.h"
#include "mirror/conn.h"
#include "mirror/crypto.h"
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <CoreFoundation/CoreFoundation.h>

// ---------------------------------------------------------------- iOS 6: HID direct
typedef struct __IOHIDEvent *IOHIDEventRef;
typedef struct __IOHIDEventSystemClient *IOHIDEventSystemClientRef;
#ifdef __LP64__
typedef double IOHIDFloat;
#else
typedef float IOHIDFloat;
#endif
static IOHIDEventSystemClientRef (*pClientCreate)(CFAllocatorRef);
static void (*pDispatch)(IOHIDEventSystemClientRef, IOHIDEventRef);
static IOHIDEventRef (*pKeyboard)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, Boolean, uint32_t);
static IOHIDEventRef (*pDigitizer)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                   IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, Boolean, Boolean, uint32_t);
static IOHIDEventRef (*pFinger)(CFAllocatorRef, uint64_t, uint32_t, uint32_t, uint32_t,
                                IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, IOHIDFloat, Boolean, Boolean, uint32_t);
static void (*pAppend)(IOHIDEventRef, IOHIDEventRef, uint32_t);
static void (*pSetInt)(IOHIDEventRef, uint32_t, long);
static IOHIDEventSystemClientRef g_hid;
static void (*pUndim)(void);
static mach_port_t (*pSBPort)(void);
static void (*pLockStatus)(mach_port_t, unsigned char *, unsigned char *);
static CFStringRef (*pFrontID)(void);
static Boolean (*pPidForID)(CFStringRef, pid_t *);
static pthread_mutex_t g_hid_mu = PTHREAD_MUTEX_INITIALIZER;

static int hid_init(void) {
    void *iokit = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW);
    if (!iokit) return -1;
    pClientCreate = dlsym(iokit, "IOHIDEventSystemClientCreate");
    pDispatch = dlsym(iokit, "IOHIDEventSystemClientDispatchEvent");
    pKeyboard = dlsym(iokit, "IOHIDEventCreateKeyboardEvent");
    pDigitizer = dlsym(iokit, "IOHIDEventCreateDigitizerEvent");
    pFinger = dlsym(iokit, "IOHIDEventCreateDigitizerFingerEvent");
    pAppend = dlsym(iokit, "IOHIDEventAppendEvent");
    pSetInt = dlsym(iokit, "IOHIDEventSetIntegerValue");
    if (!pClientCreate || !pDispatch || !pKeyboard || !pDigitizer || !pFinger || !pAppend) return -1;
    g_hid = pClientCreate(kCFAllocatorDefault);
    return g_hid ? 0 : -1;
}

// SpringBoardServices, both paths: undim + lock status (iOS 6 and 12), frontmost app (iOS 6)
static void sbs_init(void) {
    void *sbs = dlopen("/System/Library/PrivateFrameworks/SpringBoardServices.framework/SpringBoardServices", RTLD_NOW);
    if (sbs) {
        pUndim = dlsym(sbs, "SBSUndimScreen");
        pSBPort = dlsym(sbs, "SBSSpringBoardServerPort");
        pLockStatus = dlsym(sbs, "SBGetScreenLockStatus");
        pFrontID = dlsym(sbs, "SBSCopyFrontmostApplicationDisplayIdentifier");
        pPidForID = dlsym(sbs, "SBSProcessIDForDisplayIdentifier");
    }
}

static void hid_post(IOHIDEventRef e) {
    pthread_mutex_lock(&g_hid_mu);
    pDispatch(g_hid, e);
    pthread_mutex_unlock(&g_hid_mu);
    CFRelease(e);
}

static void hid_touch(int phase, double x, double y) {
    uint64_t t = mach_absolute_time();
    int down = phase != M_PHASE_UP;
    uint32_t mask = phase == M_PHASE_MOVE ? 0x04 : (0x01 | 0x02 | 0x20);  // position : range|touch|identity
    IOHIDEventRef hand = pDigitizer(kCFAllocatorDefault, t, 3 /* hand */, 0, 0, mask, 0,
                                    (IOHIDFloat)x, (IOHIDFloat)y, 0, 0, 0, down, down, 0);
    if (pSetInt) {
        pSetInt(hand, 4, 1);                  // IsBuiltIn
        pSetInt(hand, (11 << 16) + 25, 1);    // DigitizerIsDisplayIntegrated
    }
    IOHIDEventRef finger = pFinger(kCFAllocatorDefault, t, 1, 2, mask, (IOHIDFloat)x, (IOHIDFloat)y, 0,
                                   down ? 1.0f : 0.0f, 0, down, down, 0);
    pAppend(hand, finger, 0);
    CFRelease(finger);
    hid_post(hand);
}

static void hid_key(uint32_t page, uint32_t usage) {
    hid_post(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), page, usage, 1, 0));
    usleep(80 * 1000);
    hid_post(pKeyboard(kCFAllocatorDefault, mach_absolute_time(), page, usage, 0, 0));
}

// SBGetScreenLockStatus: also answers on iOS 12 from a root daemon (lab/lockstate, 2026-11-25)
static int lock_status(int *passcode) {
    unsigned char locked = 0, pc = 0;
    if (!pSBPort || !pLockStatus) return -1;
    pLockStatus(pSBPort(), &locked, &pc);
    *passcode = pc;
    return locked;
}

// ---------------------------------------------------------------- iOS ≥ 7: agent link
static int g_agent_fd = -1, g_listen_fd = -1;
static char g_token[33];
static pthread_mutex_t g_ag_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_stop;

static void agent_send(const char *line) {
    pthread_mutex_lock(&g_ag_mu);
    if (g_agent_fd >= 0) {
        ssize_t n = send(g_agent_fd, line, strlen(line), 0);
        if (n < 0) { close(g_agent_fd); g_agent_fd = -1; mlog("agent link lost"); }
    }
    pthread_mutex_unlock(&g_ag_mu);
}

static void *agent_accept(void *arg) {
    (void)arg;
    while (!g_stop) {
        int fd = accept(g_listen_fd, NULL, NULL);
        if (fd < 0) continue;
        struct timeval tv = {3, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        char buf[80] = "";
        ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
        buf[n > 0 ? n : 0] = 0;
        if (n < 39 || strncmp(buf, "hello ", 6) || strncmp(buf + 6, g_token, 32)) {
            mlog("agent link: rejected a connection without the token");
            close(fd);
            continue;
        }
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
        pthread_mutex_lock(&g_ag_mu);
        if (g_agent_fd >= 0) close(g_agent_fd);
        g_agent_fd = fd;
        pthread_mutex_unlock(&g_ag_mu);
        mlog("agent connected (SpringBoard)");
    }
    return NULL;
}

// Frontmost app pid: > 0 an app, 0 the home screen (SpringBoard), -1 unknown.
// iOS 6: SpringBoardServices from this root daemon works. iOS 12: it returns nothing here (no
// entitlement), so the SpringBoard agent answers "f" with "F <pid>" (0 = home screen).
int in_front_pid(void) {
    if (g_ios6) {
        if (!pFrontID) return -1;
        CFStringRef id = pFrontID();
        if (!id) return 0;
        pid_t pid = 0;
        Boolean ok = pPidForID && pPidForID(id, &pid);
        CFRelease(id);
        return ok && pid > 0 ? (int)pid : -1;
    }
    int pid = -1;
    pthread_mutex_lock(&g_ag_mu);
    if (g_agent_fd >= 0 && send(g_agent_fd, "f\n", 2, 0) == 2) {
        struct timeval tv = {0, 500 * 1000};
        setsockopt(g_agent_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        char b[32] = "";
        size_t have = 0;
        while (have < sizeof b - 1 && !strchr(b, '\n')) {
            ssize_t n = recv(g_agent_fd, b + have, sizeof b - 1 - have, 0);
            if (n <= 0) break;
            have += (size_t)n;
            b[have] = 0;
        }
        if (sscanf(b, "F %d", &pid) != 1) pid = -1;
    }
    pthread_mutex_unlock(&g_ag_mu);
    return pid;
}

int in_agent_connected(void) {
    pthread_mutex_lock(&g_ag_mu);
    int c = g_agent_fd >= 0;
    pthread_mutex_unlock(&g_ag_mu);
    return c;
}

// The token file lives where SpringBoard (mobile) can read it and sandboxed apps can't.
static int write_agent_token(const char *path) {
    uint8_t r[16];
    if (mrand(r, 16)) return -1;
    mhex(r, 16, g_token);
    char dir[512];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir(dir, 0700); chown(dir, 501, 501); chmod(dir, 0700); }
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    if (write(fd, g_token, 32) != 32) { close(fd); return -1; }
    fchown(fd, 501, 501);  // mobile
    close(fd);
    return 0;
}

static char g_token_path[512];

// ---------------------------------------------------------------- API
int in_init(const char *agent_token_path) {
    snprintf(g_token_path, sizeof g_token_path, "%s", agent_token_path);
    sbs_init();
    if (g_ios6) {
        if (hid_init()) { mlog("input: IOHID unavailable"); return -1; }
        mlog("input: HID direct (iOS 6 path)");
        return 0;
    }
    if (write_agent_token(agent_token_path)) { mlog("input: cannot write agent token"); return -1; }
    g_listen_fd = mnet_listen(M_AGENT_PORT, 1);
    if (g_listen_fd < 0) { mlog("input: cannot listen for the agent"); return -1; }
    pthread_t t;
    pthread_create(&t, NULL, agent_accept, NULL);
    pthread_detach(t);
    mlog("input: waiting for the SpringBoard agent on 127.0.0.1:%d", M_AGENT_PORT);
    return 0;
}

void in_touch(int phase, double x, double y) {
    if (g_ios6) { if (g_hid) hid_touch(phase, x, y); return; }
    char l[64];
    snprintf(l, sizeof l, "t %d %.5f %.5f\n", phase, x, y);
    agent_send(l);
}

void in_button(int code) {
    uint32_t usage = code == M_BTN_HOME ? 0x40 : code == M_BTN_LOCK ? 0x30 : code == M_BTN_VOLUP ? 0xE9 :
                     code == M_BTN_VOLDOWN ? 0xEA : 0;
    if (!usage) return;
    if (g_ios6) { if (g_hid) hid_key(0x0C, usage); return; }
    char l[32];
    snprintf(l, sizeof l, "b %u\n", usage);
    agent_send(l);
}

void in_wake(void) {
    if (g_ios6) { if (pUndim) pUndim(); return; }
    agent_send("w\n");
}

void in_intent(int code) {
    if (code == M_INTENT_WAKE) { in_wake(); return; }
    if (code != M_INTENT_WAKE_HOME) return;
    if (!g_ios6) {
        // agent: Home (wake), then unlock. Never "u" on a passcode device: dismissing the cover sheet
        // there makes SpringBoard abort (INP-8d). "k" = wake + Home → keypad; older agents ignore it.
        int pc = 1, locked = lock_status(&pc);
        agent_send(locked >= 0 && pc == 0 ? "u\n" : "k\n");
        mlog("intent: unlock via agent (locked=%d passcode=%d)", locked, pc);
        return;
    }
    // iOS 6: undim, then slide-to-unlock if locked without a passcode (with one: show the keypad)
    if (pUndim) pUndim();
    int pc = 0, locked = lock_status(&pc);
    if (locked == 1 && g_hid) {
        usleep(300 * 1000);
        hid_touch(M_PHASE_DOWN, 0.17, 0.90);
        for (int i = 1; i <= 18; i++) { usleep(16 * 1000); hid_touch(M_PHASE_MOVE, 0.17 + 0.68 * i / 18.0, 0.90); }
        hid_touch(M_PHASE_UP, 0.85, 0.90);
        mlog("intent: slide to unlock (passcode=%d)", pc);
    }
}

void in_shutdown(void) {
    g_stop = 1;
    if (!g_ios6 && g_token_path[0]) unlink(g_token_path);  // the agent idles once its token is gone
    if (g_listen_fd >= 0) { shutdown(g_listen_fd, SHUT_RDWR); close(g_listen_fd); g_listen_fd = -1; }
    pthread_mutex_lock(&g_ag_mu);
    if (g_agent_fd >= 0) { close(g_agent_fd); g_agent_fd = -1; }
    pthread_mutex_unlock(&g_ag_mu);
}
