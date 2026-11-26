#include "appbridge.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <util.h>
#include <netinet/in.h>
#include <arpa/inet.h>

extern char **environ;

int mb_run(const char *path, const char *a1, const char *a2, const char *a3, char *out, int cap) {
    if (cap > 0) out[0] = 0;
    int p[2];
    if (pipe(p)) return -1;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_adddup2(&fa, p[1], 2);
    posix_spawn_file_actions_addclose(&fa, p[0]);
    char *argv[5] = {(char *)path, (char *)a1, (char *)a2, (char *)a3, NULL};
    pid_t pid;
    // clean environment: the app's DYLD_* (tweak injection) would only make dyld complain about a setuid child
    char *env[] = {"PATH=/usr/bin:/bin:/usr/sbin:/sbin", NULL};
    int e = posix_spawn(&pid, path, &fa, NULL, argv, env);
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]);
    if (e) { close(p[0]); if (cap > 0) snprintf(out, (size_t)cap, "spawn failed: %s", strerror(e)); return -1; }
    int used = 0;
    ssize_t n;
    char buf[1024];
    while ((n = read(p[0], buf, sizeof buf)) > 0) {
        int room = cap - 1 - used;
        if (room > 0) { int t = n < room ? (int)n : room; memcpy(out + used, buf, (size_t)t); used += t; out[used] = 0; }
    }
    close(p[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int mb_run_as_root(const char *password, const char *command, char *out, int outlen) {
    if (!password || !command || !out || outlen < 2) return -EINVAL;
    out[0] = 0;
    int master = -1;
    pid_t pid = forkpty(&master, NULL, NULL, NULL);
    if (pid < 0) return -errno;
    if (pid == 0) {
        execl("/usr/bin/su", "su", "root", "-c", command, (char *)0);
        execl("/bin/su", "su", "root", "-c", command, (char *)0);
        _exit(127);
    }
    int used = 0, sent = 0;
    time_t deadline = time(NULL) + 30;
    for (;;) {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(master, &r);
        struct timeval tv = {1, 0};
        int s = select(master + 1, &r, NULL, NULL, &tv);
        if (s > 0) {
            char b[512];
            ssize_t n = read(master, b, sizeof b);
            if (n <= 0) break;
            int room = outlen - 1 - used;
            if (room > 0) { int t = n < room ? (int)n : room; memcpy(out + used, b, (size_t)t); used += t; out[used] = 0; }
            if (!sent && strstr(out, "assword")) {
                (void)!write(master, password, strlen(password));
                (void)!write(master, "\n", 1);
                sent = 1;
            }
        } else if (s < 0 && errno != EINTR) break;
        if (time(NULL) > deadline) { kill(pid, SIGKILL); break; }
    }
    close(master);
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -errno;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -ECHILD;
}

int mb_port_open(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_len = sizeof a;
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    // non-blocking with a timeout: a hung daemon's full backlog never answers, and that must count
    // as "still open" (not verified off) instead of blocking the OFF check for ~75 s
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int ok;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) ok = 1;
    else if (errno != EINPROGRESS) ok = 0;
    else {
        struct pollfd p = {fd, POLLOUT, 0};
        if (poll(&p, 1, 400) != 1) ok = 1;
        else { int err = 0; socklen_t el = sizeof err; getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el); ok = err == 0; }
    }
    close(fd);
    return ok;
}

void mb_machine(char *out, int cap) {
    size_t l = (size_t)cap;
    if (sysctlbyname("hw.machine", out, &l, NULL, 0)) snprintf(out, (size_t)cap, "iPhone");
}

// ---------------------------------------------------------------- session glue
typedef struct {
    mclient *c;
    void *ctx;
    mb_frame_fn on_frame;
    mb_closed_fn on_closed;
} sess;

static volatile int g_busy;           // an image is on its way to / being drawn by the UI
static volatile int g_dirty;          // a newer frame arrived while busy
static uint8_t *g_last;               // last frame copy (for re-delivery after a skipped one)
static int g_lw, g_lh;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static sess *g_cur;
static CGColorSpaceRef g_cs;

static void release_buf(void *info, const void *data, size_t size) { (void)info; (void)size; free((void *)data); }

static void deliver(sess *s, const uint8_t *fb, int w, int h, size_t stride) {
    size_t n = stride * (size_t)h;
    uint8_t *copy = malloc(n);
    if (!copy) return;
    memcpy(copy, fb, n);
    if (!g_cs) g_cs = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef p = CGDataProviderCreateWithData(NULL, copy, n, release_buf);
    CGImageRef img = CGImageCreate((size_t)w, (size_t)h, 8, 32, stride, g_cs,
                                   kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, p, NULL, false,
                                   kCGRenderingIntentDefault);
    CGDataProviderRelease(p);
    if (img) s->on_frame(s->ctx, img, w, h);  // ownership (+1) passes to Swift
}

static void on_frame(void *ctx, const uint8_t *fb, int w, int h, size_t stride, int dx, int dy, int dw, int dh) {
    sess *s = ctx;
    pthread_mutex_lock(&g_mu);
    if (g_busy) {            // UI still drawing: remember we owe it a frame, don't queue
        g_dirty = 1;
        size_t n = stride * (size_t)h;
        if (!g_last || g_lw != w || g_lh != h) { free(g_last); g_last = malloc(n); g_lw = w; g_lh = h; }
        if (g_last) memcpy(g_last, fb, n);
        pthread_mutex_unlock(&g_mu);
        return;
    }
    g_busy = 1;
    pthread_mutex_unlock(&g_mu);
    deliver(s, fb, w, h, stride);
}

void mb_frame_done(void) {
    pthread_mutex_lock(&g_mu);
    if (g_dirty && g_last && g_cur) {
        g_dirty = 0;
        uint8_t *copy = malloc((size_t)g_lw * 4 * g_lh);
        if (copy) memcpy(copy, g_last, (size_t)g_lw * 4 * g_lh);
        sess *s = g_cur;
        int w = g_lw, h = g_lh;
        pthread_mutex_unlock(&g_mu);
        if (copy) { deliver(s, copy, w, h, (size_t)w * 4); free(copy); }
        return;
    }
    g_busy = 0;
    pthread_mutex_unlock(&g_mu);
}

static void on_closed(void *ctx, const char *why) {
    sess *s = ctx;
    if (s->on_closed) s->on_closed(s->ctx, why);
}

static void *run_thread(void *a) {
    sess *s = a;
    mclient_cb cb = {s, on_frame, on_closed};
    mclient_run(s->c, &cb);
    pthread_mutex_lock(&g_mu);
    if (g_cur == s) g_cur = NULL;
    g_busy = 0;
    g_dirty = 0;
    pthread_mutex_unlock(&g_mu);
    free(s);
    return NULL;
}

int mb_session_start(mclient *c, void *ctx, mb_frame_fn f, mb_closed_fn cl) {
    sess *s = calloc(1, sizeof *s);
    if (!s) return -1;
    s->c = c;
    s->ctx = ctx;
    s->on_frame = f;
    s->on_closed = cl;
    pthread_mutex_lock(&g_mu);
    g_cur = s;
    g_busy = 0;
    g_dirty = 0;
    pthread_mutex_unlock(&g_mu);
    pthread_t t;
    if (pthread_create(&t, NULL, run_thread, s)) { free(s); return -1; }
    pthread_detach(t);
    return 0;
}

// ---------------------------------------------------------------- launch breadcrumbs
// Written to $HOME/Documents/mirror-launch.log (the app container). Cheap, and the only way to
// see how far a silently-dying launch gets on a device without syslog (iOS 6 4S).
static int g_crumb_fd = -1;
void mb_crumb(const char *s) {
    if (g_crumb_fd < 0) return;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    struct tm tm;
    localtime_r(&tv.tv_sec, &tm);
    char ts[24];
    int n = snprintf(ts, sizeof ts, "%02d:%02d:%02d.%03d ", tm.tm_hour, tm.tm_min, tm.tm_sec, (int)(tv.tv_usec / 1000));
    (void)!write(g_crumb_fd, ts, (size_t)n);
    (void)!write(g_crumb_fd, s, strlen(s));
    (void)!write(g_crumb_fd, "\n", 1);
}
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE   // the Mac client has a real log; no file in ~/Documents there
static void crumb_signal(int sig) {
    char b[32];
    int n = snprintf(b, sizeof b, "signal %d\n", sig);
    if (g_crumb_fd >= 0) (void)!write(g_crumb_fd, b, (size_t)n);
    signal(sig, SIG_DFL);
    raise(sig);
}
__attribute__((constructor)) static void crumb_init(void) {
    const char *home = getenv("HOME");
    if (!home) return;
    char p[1024];
    snprintf(p, sizeof p, "%s/Documents/mirror-launch.log", home);
    g_crumb_fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    mb_crumb("loaded (constructor)");
    int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGTRAP, SIGFPE};
    for (unsigned i = 0; i < sizeof sigs / sizeof *sigs; i++) signal(sigs[i], crumb_signal);
}
#endif
