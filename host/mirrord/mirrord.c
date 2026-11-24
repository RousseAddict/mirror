// mirrord — the mirror host daemon (root, launchd-managed via mirrorctl).
//   mirrord --data DIR [--port N] [--fps N] [--label L] [--foreground]
// Network listener (TLS, libmirror), Bonjour, capture + input backends, a token-protected
// local API for the app, and the kill-switch self-checks (docs/host-kill-switch.md §2.4).
#include "platform.h"
#include "mirror/conn.h"
#include "mirror/crypto.h"
#include "mirror/host.h"
#include "mirror/proto.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>
#include <CoreFoundation/CoreFoundation.h>
#include <openssl/crypto.h>

extern char **environ;
int g_ios6;
static char g_data[512] = "/var/root/Library/MirrorHost", g_label[128] = "rousseaddict.mirror.mirrord";
static int g_port = M_PORT, g_fps = 10, g_fg;
static volatile sig_atomic_t g_stop;
static mhost *g_host;
static int g_w, g_h, g_lfd = -1, g_afd = -1;
static char g_token[65], g_model[48] = "iPhone", g_os[32] = "iOS", g_name[64] = "iPhone";
static FILE *g_log;
static pthread_mutex_t g_log_mu = PTHREAD_MUTEX_INITIALIZER;

void mlog(const char *fmt, ...) {
    char ts[32];
    time_t now = time(NULL);
    strftime(ts, sizeof ts, "%H:%M:%S", localtime(&now));
    pthread_mutex_lock(&g_log_mu);
    va_list ap;
    if (g_log) {
        fprintf(g_log, "%s ", ts);
        va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
        fputc('\n', g_log);
        fflush(g_log);
    }
    if (g_fg) {
        fprintf(stderr, "%s ", ts);
        va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
        fputc('\n', stderr);
    }
    pthread_mutex_unlock(&g_log_mu);
}

// ---------------------------------------------------------------- device facts
static void device_facts(void) {
    size_t l = sizeof g_model;
    sysctlbyname("hw.machine", g_model, &l, NULL, 0);
    CFURLRef u = CFURLCreateWithFileSystemPath(NULL, CFSTR("/System/Library/CoreServices/SystemVersion.plist"), kCFURLPOSIXPathStyle, false);
    CFReadStreamRef rs = CFReadStreamCreateWithFile(NULL, u);
    if (rs && CFReadStreamOpen(rs)) {
        CFPropertyListRef pl = CFPropertyListCreateWithStream(NULL, rs, 0, kCFPropertyListImmutable, NULL, NULL);
        if (pl && CFGetTypeID(pl) == CFDictionaryGetTypeID()) {
            CFStringRef v = CFDictionaryGetValue(pl, CFSTR("ProductVersion"));
            char ver[16] = "";
            if (v) CFStringGetCString(v, ver, sizeof ver, kCFStringEncodingUTF8);
            snprintf(g_os, sizeof g_os, "iOS %s", ver);
        }
        if (pl) CFRelease(pl);
        CFReadStreamClose(rs);
    }
    if (rs) CFRelease(rs);
    CFRelease(u);
    void *mg = dlopen("/usr/lib/libMobileGestalt.dylib", RTLD_NOW);
    CFTypeRef (*copy)(CFStringRef) = mg ? dlsym(mg, "MGCopyAnswer") : NULL;
    CFTypeRef n = copy ? copy(CFSTR("UserAssignedDeviceName")) : NULL;
    if (n && CFGetTypeID(n) == CFStringGetTypeID()) CFStringGetCString(n, g_name, sizeof g_name, kCFStringEncodingUTF8);
    if (n) CFRelease(n);
    g_ios6 = kCFCoreFoundationVersionNumber < 800.0;
}

// ---------------------------------------------------------------- host io callbacks
static uint64_t g_last_wake;
static int io_grab(void *ctx, const uint8_t **px, size_t *stride) {
    int black = 0;
    if (cap_grab(px, stride, &black)) return -1;
    uint64_t now = mnow_ms();
    if (black && now - g_last_wake > 3000) {  // screen went off during a session: wake it
        g_last_wake = now;
        in_wake();
    }
    return 0;
}

static void io_input(void *ctx, uint8_t type, const uint8_t *p, uint32_t n) {
    if (type == M_TOUCH && n >= 5)
        in_touch(p[0], ((p[1] << 8) | p[2]) / 65535.0, ((p[3] << 8) | p[4]) / 65535.0);
    else if (type == M_BUTTON && n >= 1) in_button(p[0]);
    else if (type == M_INTENT && n >= 1) in_intent(p[0]);
}

static void io_session(void *ctx, int on, const char *client, int role) {
    mlog("session %s: \"%s\" role=%d", on ? "start" : "end", client, role);
    if (on) in_wake();
}

static mhost_io g_io;

typedef struct { int fd; } job;
static void *serve_thread(void *a) {
    job *j = a;
    mhost_serve(g_host, j->fd, &g_io);
    free(j);
    return NULL;
}

static void *listen_thread(void *a) {
    (void)a;
    while (!g_stop) {
        int fd = accept(g_lfd, NULL, NULL);
        if (fd < 0) { if (errno == EINTR) continue; if (g_stop) break; usleep(100000); continue; }
        job *j = malloc(sizeof *j);
        j->fd = fd;
        pthread_t t;
        if (pthread_create(&t, NULL, serve_thread, j)) { close(fd); free(j); continue; }
        pthread_detach(t);
    }
    return NULL;
}

// ---------------------------------------------------------------- local API (app ⇄ daemon)
static void reply(int fd, const char *fmt, ...) {
    char b[4096];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > 0) send(fd, b, (size_t)(n < (int)sizeof b ? n : (int)sizeof b - 1), 0);
}

static void api_handle(int fd, char *line) {
    line[strcspn(line, "\r\n")] = 0;
    if (strlen(line) < 65 || line[64] != ' ' || CRYPTO_memcmp(line, g_token, 64)) { reply(fd, "err denied\n"); return; }
    char *cmd = line + 65, *arg = strchr(cmd, ' ');
    if (arg) *arg++ = 0;
    if (!strcmp(cmd, "status")) {
        char st[512];
        mhost_status(g_host, st, sizeof st);
        reply(fd, "ok running=1 pid=%d sessions=%d agent=%d ios6=%d w=%d h=%d os=%s model=%s %s\n", getpid(),
              mhost_sessions(g_host), g_ios6 ? -1 : in_agent_connected(), g_ios6, g_w, g_h, g_os, g_model, st);
    } else if (!strcmp(cmd, "pair-open")) {
        char pin[7];
        if (mhost_sessions(g_host) > 0) reply(fd, "err locked: a remote session is active\n");
        else if (mhost_pair_open(g_host, pin)) reply(fd, "err\n");
        else reply(fd, "ok pin=%s ttl=%d\n", pin, M_PIN_WINDOW_S);
    } else if (!strcmp(cmd, "pair-close")) {
        mhost_pair_close(g_host);
        reply(fd, "ok\n");
    } else if (!strcmp(cmd, "trusted")) {
        char buf[3500];
        int n = mhost_trusted_dump(g_host, buf, sizeof buf);
        reply(fd, "ok n=%d\n%s", n, buf);
    } else if (!strcmp(cmd, "revoke") && arg) {
        reply(fd, "ok removed=%d\n", mhost_revoke(g_host, arg));
    } else if (!strcmp(cmd, "password-set") && arg) {
        if (mhost_sessions(g_host) > 0) reply(fd, "err locked: a remote session is active\n");
        else reply(fd, mhost_password_set(g_host, arg) ? "err too short (min 6)\n" : "ok\n");
    } else if (!strcmp(cmd, "password-gen")) {
        char pw[16];
        if (mhost_sessions(g_host) > 0) reply(fd, "err locked: a remote session is active\n");
        else if (mhost_password_gen(g_host, pw, sizeof pw)) reply(fd, "err\n");
        else reply(fd, "ok password=%s\n", pw);
    } else if (!strcmp(cmd, "password-clear")) {
        mhost_password_clear(g_host);
        reply(fd, "ok\n");
    } else if (!strcmp(cmd, "audit")) {
        char p[600], buf[3500] = "";
        snprintf(p, sizeof p, "%s/audit.log", g_data);
        FILE *f = fopen(p, "r");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f), from = sz > 3000 ? sz - 3000 : 0;
            fseek(f, from, SEEK_SET);
            size_t n = fread(buf, 1, sizeof buf - 1, f);
            buf[n] = 0;
            fclose(f);
        }
        reply(fd, "ok\n%s", buf);
    } else if (!strcmp(cmd, "shutdown")) {
        reply(fd, "ok shutting down\n");
        g_stop = 1;
    } else {
        reply(fd, "err unknown command\n");
    }
}

static void *api_thread(void *a) {
    (void)a;
    while (!g_stop) {
        int fd = accept(g_afd, NULL, NULL);
        if (fd < 0) { if (g_stop) break; continue; }
        struct timeval tv = {2, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
        char line[512];
        ssize_t n = recv(fd, line, sizeof line - 1, 0);
        if (n > 0) { line[n] = 0; api_handle(fd, line); }
        close(fd);
    }
    return NULL;
}

static int write_control_token(void) {
    uint8_t r[32];
    if (mrand(r, 32)) return -1;
    mhex(r, 32, g_token);
    char p[600];
    snprintf(p, sizeof p, "%s/control.token", g_data);
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    int ok = write(fd, g_token, 64) == 64;
    close(fd);
    return ok ? 0 : -1;
}

// ---------------------------------------------------------------- lifecycle
static void on_signal(int s) { (void)s; g_stop = 1; }

// iOS 12 gives launchd daemons a ~7 MB jetsam limit ("InactiveHard 7 MB"): two 640×1136 BGRA
// frames alone exceed it and mirrord was killed at session start (measured on the 5s).
// As root we may lift our own limit; iOS 6 has no such limit and no symbol issue matters.
static void raise_memory_limit(void) {
    int (*mc)(uint32_t, int32_t, uint32_t, void *, size_t) = dlsym(RTLD_DEFAULT, "memorystatus_control");
    if (!mc) return;
    int r1 = mc(5 /* SET_JETSAM_HIGH_WATER_MARK */, getpid(), (uint32_t)-1, NULL, 0);
    struct { int32_t active; uint32_t active_attr; int32_t inactive; uint32_t inactive_attr; } p = {256, 0, 256, 0};
    int r2 = mc(7 /* SET_MEMLIMIT_PROPERTIES */, getpid(), 0, &p, sizeof p);
    mlog("memory limit: high-water-mark=%d memlimit-properties=%d (0 = ok)", r1, r2);
}


int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--data") && i + 1 < argc) snprintf(g_data, sizeof g_data, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) g_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) g_fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--label") && i + 1 < argc) snprintf(g_label, sizeof g_label, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--foreground")) g_fg = 1;
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    umask(077);
    mkdir(g_data, 0700);
    char lp[600];
    snprintf(lp, sizeof lp, "%s/mirrord.log", g_data);
    struct stat st;
    if (!stat(lp, &st) && st.st_size > 256 * 1024) unlink(lp);
    g_log = fopen(lp, "a");

    if (!g_fg) {
        // launchd ran us, so the job is loaded in this boot. Record it: mirrorctl called from the app
        // can't ask launchd (the container sandbox hides the job list, see docs/spikes/P3-app-host.md).
        struct timeval bt = {0, 0};
        size_t bn = sizeof bt;
        int mib[2] = {CTL_KERN, KERN_BOOTTIME};
        char mp[600], mb[32];
        snprintf(mp, sizeof mp, "%s/job.boot", g_data);
        snprintf(mb, sizeof mb, "%ld\n", sysctl(mib, 2, &bt, &bn, NULL, 0) ? 0L : (long)bt.tv_sec);
        FILE *mf = fopen(mp, "w");
        if (mf) { fputs(mb, mf); fclose(mf); }
        // Gate before anything listens: RunAtLoad starts us at every load/boot just for the marker,
        // and the kill switch must hold even if launchd starts us without a flag.
        char fp[600];
        snprintf(fp, sizeof fp, "%s/persist", g_data);
        if (access("/var/run/mirror/enabled", F_OK) && access(fp, F_OK)) {
            mlog("job loaded (boot %ld), host flag down: idle", (long)bt.tv_sec);
            return 0;
        }
        // app deleted while a flag was up (e.g. "keep on after restart"): never listen, lower the flags
        char bc[600], bb[1100] = "";
        snprintf(bc, sizeof bc, "%s/bundle.path", g_data);
        FILE *bf = fopen(bc, "r");
        if (bf) {
            char b[1024] = "";
            if (fgets(b, sizeof b, bf)) { b[strcspn(b, "\n")] = 0; snprintf(bb, sizeof bb, "%s/mirrord", b); }
            fclose(bf);
        }
        if (bb[0] && access(bb, F_OK)) {
            unlink("/var/run/mirror/enabled");
            unlink(fp);
            mlog("app bundle gone (%s): flags lowered, not starting", bb);
            return 0;
        }
    }
    device_facts();
    mlog("mirrord starting: %s %s \"%s\" pid=%d", g_model, g_os, g_name, getpid());
    raise_memory_limit();

    if (write_control_token()) { mlog("cannot write control token"); return 1; }
    g_host = mhost_open(g_data, g_name);
    if (!g_host) { mlog("cannot open host state"); return 1; }
    if (cap_init(&g_w, &g_h)) { mlog("capture init failed"); return 1; }
    in_init("/var/mobile/Library/MirrorHost/agent.token");
    g_io = (mhost_io){NULL, g_w, g_h, g_fps, g_model, g_os, io_grab, io_input, io_session};

    g_lfd = mnet_listen(g_port, 0);
    g_afd = mnet_listen(M_LOCAL_PORT, 1);
    if (g_lfd < 0 || g_afd < 0) { mlog("cannot listen (port %d / %d)", g_port, M_LOCAL_PORT); return 1; }
    pthread_t t1, t2;
    pthread_create(&t1, NULL, listen_thread, NULL);
    pthread_create(&t2, NULL, api_thread, NULL);
    bj_register(g_name, mhost_id(g_host), g_port);
    char sh[10];
    mfp_short(mhost_fp(g_host), sh);
    mlog("ready: id=%s fp=%s port=%d fps=%d", mhost_id(g_host), sh, g_port, g_fps);

    // Kill-switch self-checks (mirrorctl gates the launchd job with PathState flags):
    // no flag → stop; the app bundle recorded by mirrorctl is gone (app deleted) → lower the
    // flags so launchd won't restart us, then stop. --foreground (lab) skips both.
    char flag_persist[600], bundle_conf[600], bundle_bin[1100] = "";
    snprintf(flag_persist, sizeof flag_persist, "%s/persist", g_data);
    snprintf(bundle_conf, sizeof bundle_conf, "%s/bundle.path", g_data);
    FILE *bf = fopen(bundle_conf, "r");
    if (bf) {
        char b[1024] = "";
        if (fgets(b, sizeof b, bf)) { b[strcspn(b, "\n")] = 0; snprintf(bundle_bin, sizeof bundle_bin, "%s/mirrord", b); }
        fclose(bf);
    }
    int missing = 0;
    while (!g_stop) {
        sleep(1);
        if (g_fg) continue;
        int gone = 0;
        if (access("/var/run/mirror/enabled", F_OK) && access(flag_persist, F_OK)) gone = 1;
        if (bundle_bin[0] && access(bundle_bin, F_OK)) gone = 2;
        missing = gone ? missing + 1 : 0;
        if (missing >= 2) {
            if (gone == 2) {
                unlink("/var/run/mirror/enabled");
                unlink(flag_persist);
                mlog("app bundle gone (%s): flags lowered, stopping", bundle_bin);
            } else {
                mlog("host flag lowered: stopping");
            }
            break;
        }
    }
    mlog("shutting down");
    bj_unregister();
    mhost_kick_all(g_host);
    shutdown(g_lfd, SHUT_RDWR);
    close(g_lfd);
    shutdown(g_afd, SHUT_RDWR);
    close(g_afd);
    in_shutdown();
    for (int i = 0; i < 30 && mhost_sessions(g_host) > 0; i++) usleep(100000);
    char p[600];
    snprintf(p, sizeof p, "%s/control.token", g_data);
    unlink(p);
    mlog("stopped");
    return 0;
}
