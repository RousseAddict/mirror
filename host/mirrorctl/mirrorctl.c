// mirrorctl — the host kill switch (docs/host-kill-switch.md). setuid root, shipped in the app
// bundle next to mirrord. Fixed verbs; no caller-supplied paths; clean environment for children;
// its own location comes from the kernel (_NSGetExecutablePath), never argv[0].
//
// Design (2026-11-24, after testing from the app on the 4S): anything the app spawns inherits its
// sandbox and its bootstrap subset, so it can NOT load launchd jobs ("task_for_pid() failure").
// It CAN write root-owned files. So mirrord is ONE permanent, constant launchd job, gated by
// KeepAlive.PathState on flag files (measured on iOS 6 and 12, KS-1):
//   /var/run/mirror/enabled             session-only ON (cleared at boot)
//   /var/root/Library/MirrorHost/persist  ON across reboots
// The kill switch only creates/deletes those flags; mirrord also exits within ~1 s when they go.
// The job plist must be loaded once by something unsandboxed: a reboot after the first setup
// (launchd / the jailbreak loads /Library/LaunchDaemons at boot), a .deb postinst, or SSH.
//
//   mirrorctl status | token | api <cmd…>
//   mirrorctl install            (root/su, once) write the job plist, copy + verify the daemon
//   mirrorctl on [--persist]     refresh the verified daemon copy, raise the flag, wait for it
//   mirrorctl off                lower the flags, graceful shutdown, verify (no process, ports closed)
//   mirrorctl uninstall          off + remove job plist, daemon copy, agent
//   mirrorctl agent-install | agent-remove | respring
#include "mirror/crypto.h"
#include "mirror/proto.h"
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <mach-o/dyld.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#define LABEL "rousseaddict.mirror.mirrord"
#define DATA "/var/root/Library/MirrorHost"
#define JOB_PLIST "/Library/LaunchDaemons/" LABEL ".plist"
#define FLAG_DIR "/var/run/mirror"
#define FLAG_RUN FLAG_DIR "/enabled"
#define FLAG_PERSIST DATA "/persist"
#define BUNDLE_CONF DATA "/bundle.path"
#define JOB_MARK DATA "/job.boot"   /* written by mirrord when launchd starts it */
#define PID_FILE DATA "/mirrord.pid"
// Reaper: a second launchd job that SIGKILLs a hung mirrord when this helper can't (iOS 6: the
// container sandbox hides other processes and may deny the signal). launchd runs it, unsandboxed.
#define REAP_LABEL "rousseaddict.mirror.reaper"
#define REAP_PLIST "/Library/LaunchDaemons/" REAP_LABEL ".plist"
#define FLAG_REAP FLAG_DIR "/reap"
#define RUNBIN_DIR "/usr/local/libexec/mirror"
#define RUNBIN RUNBIN_DIR "/mirrord"
#define SUB_DIR "/Library/MobileSubstrate/DynamicLibraries"

static char g_bundle[1024];
static char *g_env[] = {"PATH=/usr/bin:/bin:/usr/sbin:/sbin", NULL};

static int run(const char *path, char *const argv[]) {
    pid_t pid;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    int e = posix_spawn(&pid, path, &fa, NULL, argv, g_env);
    posix_spawn_file_actions_destroy(&fa);
    if (e) return -1;
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int exists(const char *p) { struct stat s; return stat(p, &s) == 0; }

static int bundle_dir(void) {
    char p[1024], r[1024];
    uint32_t n = sizeof p;
    if (_NSGetExecutablePath(p, &n) || !realpath(p, r)) return -1;
    snprintf(g_bundle, sizeof g_bundle, "%s", dirname(r));
    return 0;
}

// pid from mirrord's pid file if that process still exists (kill(pid,0): EPERM also means it does)
static int pidfile_alive(pid_t *pid) {
    FILE *f = fopen(DATA "/mirrord.pid", "r");
    int p = 0;
    if (f) { if (fscanf(f, "%d", &p) != 1) p = 0; fclose(f); }
    if (p <= 1) return 0;
    *pid = p;
    return kill(p, 0) == 0 || errno == EPERM;
}

static int find_mirrord_sysctl(pid_t *out, int max);
// mirrord pids; falls back to the pid file where the sandbox hides the process list (iOS 6)
static int find_mirrord(pid_t *out, int max) {
    int n = find_mirrord_sysctl(out, max);
    if (n >= 0) return n;
    pid_t p;
    if (!pidfile_alive(&p)) return 0;
    out[0] = p;
    return 1;
}

static int find_mirrord_sysctl(pid_t *out, int max) {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0};
    size_t len = 0;
    if (sysctl(mib, 3, NULL, &len, NULL, 0)) return -1;  // -1: can't tell (sandbox)
    struct kinfo_proc *kp = malloc(len);
    if (!kp || sysctl(mib, 3, kp, &len, NULL, 0)) { free(kp); return -1; }
    int n = 0;
    for (size_t i = 0; i < len / sizeof *kp && n < max; i++)
        if (!strcmp(kp[i].kp_proc.p_comm, "mirrord")) out[n++] = kp[i].kp_proc.p_pid;
    free(kp);
    return n;
}

// loopback connect with a timeout: fd >= 0 connected, -1 refused, -2 no answer (hung listener)
static int connect_to(int port, int timeout_ms) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_len = sizeof a;
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) { fcntl(fd, F_SETFL, fl); return fd; }
    if (errno != EINPROGRESS) { close(fd); return -1; }
    struct pollfd p = {fd, POLLOUT, 0};
    if (poll(&p, 1, timeout_ms) != 1) { close(fd); return -2; }   // a frozen daemon's full backlog
    int err = 0;
    socklen_t el = sizeof err;
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
    if (err) { close(fd); return -1; }
    fcntl(fd, F_SETFL, fl);
    return fd;
}

// "something holds the port": connected, or no answer at all (counts as NOT off)
static int port_open(int port) {
    int fd = connect_to(port, 400);
    if (fd >= 0) close(fd);
    return fd != -1;
}

static int read_token(char tok[65]) {
    int fd = open(DATA "/control.token", O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, tok, 64);
    close(fd);
    if (n != 64) return -1;
    tok[64] = 0;
    return 0;
}

static int api(const char *cmd, char *out, size_t cap) {
    char tok[65], line[256];
    out[0] = 0;
    if (read_token(tok)) return -1;
    int fd = connect_to(M_LOCAL_PORT, 1500);
    if (fd < 0) return -1;
    struct timeval tv = {3, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    snprintf(line, sizeof line, "%s %s\n", tok, cmd);
    send(fd, line, strlen(line), 0);
    size_t n = 0;
    ssize_t r;
    while (n < cap - 1 && (r = recv(fd, out + n, cap - 1 - n, 0)) > 0) n += (size_t)r;
    out[n] = 0;
    close(fd);
    return 0;
}

static int verify_hash(const char *p) {
#ifdef MIRRORD_SHA256
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)sz), h[32];
    int ok = buf && fread(buf, 1, (size_t)sz, f) == (size_t)sz && !msha256(buf, (size_t)sz, h);
    fclose(f);
    free(buf);
    char hx[65];
    mhex(h, 32, hx);
    return ok && !strcmp(hx, MIRRORD_SHA256) ? 0 : -1;
#else
    (void)p;
    fprintf(stderr, "warning: dev build, mirrord hash not pinned\n");
    return 0;
#endif
}

static int copy_file(const char *src, const char *dst, mode_t mode) {
    int in = open(src, O_RDONLY);
    if (in < 0) return -1;
    unlink(dst);  // fresh inode: an in-place overwrite keeps a stale cached code signature (iOS 12)
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (out < 0) { close(in); return -1; }
    char b[65536];
    ssize_t n;
    int ok = 1;
    while ((n = read(in, b, sizeof b)) > 0) if (write(out, b, (size_t)n) != n) { ok = 0; break; }
    close(in);
    close(out);
    chown(dst, 0, 0);
    chmod(dst, mode);
    return ok ? 0 : -1;
}

static int write_text(const char *path, const char *text, mode_t mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    int ok = write(fd, text, strlen(text)) == (ssize_t)strlen(text);
    close(fd);
    chown(path, 0, 0);
    chmod(path, mode);
    return ok ? 0 : -1;
}

// verified copy of the bundle's mirrord at RUNBIN + the bundle path for mirrord's self-check
static int install_binary(void) {
    char p[1100];
    snprintf(p, sizeof p, "%s/mirrord", g_bundle);
    if (!exists(p)) { printf("err mirrord missing in bundle\n"); return -1; }
    if (verify_hash(p)) { printf("err mirrord hash mismatch: refusing to install it as root\n"); return -1; }
    mkdir("/usr/local", 0755);
    mkdir("/usr/local/libexec", 0755);
    mkdir(RUNBIN_DIR, 0755);
    mkdir("/var/root/Library", 0755);
    mkdir(DATA, 0700);
    if (copy_file(p, RUNBIN, 0755) || verify_hash(RUNBIN)) {
        unlink(RUNBIN);
        printf("err cannot install the daemon binary\n");
        return -1;
    }
    char b[1100];
    snprintf(b, sizeof b, "%s\n", g_bundle);
    return write_text(BUNDLE_CONF, b, 0600);
}

static const char *job_plist_text(void) {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
           "<plist version=\"1.0\"><dict>\n"
           "  <key>Label</key><string>" LABEL "</string>\n"
           "  <key>ProgramArguments</key><array>\n"
           "    <string>" RUNBIN "</string>\n"
           "    <string>--data</string><string>" DATA "</string>\n"
           "    <string>--label</string><string>" LABEL "</string>\n"
           "  </array>\n"
           "  <key>RunAtLoad</key><true/>\n"
           "  <key>KeepAlive</key><dict><key>PathState</key><dict>\n"
           "    <key>" FLAG_RUN "</key><true/>\n"
           "    <key>" FLAG_PERSIST "</key><true/>\n"
           "  </dict></dict>\n"
           "  <key>ThrottleInterval</key><integer>3</integer>\n"
           "  <key>EnvironmentVariables</key><dict><key>DISABLE_TWEAKS</key><string>1</string></dict>\n"
           "  <key>StandardErrorPath</key><string>" DATA "/mirrord.stderr</string>\n"
           "</dict></plist>\n";
}

static const char *reap_plist_text(void) {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
           "<plist version=\"1.0\"><dict>\n"
           "  <key>Label</key><string>" REAP_LABEL "</string>\n"
           "  <key>ProgramArguments</key><array><string>" RUNBIN "</string><string>--reap</string></array>\n"
           "  <key>RunAtLoad</key><false/>\n"
           "  <key>KeepAlive</key><dict><key>PathState</key><dict><key>" FLAG_REAP "</key><true/></dict></dict>\n"
           "  <key>ThrottleInterval</key><integer>1</integer>\n"
           "  <key>EnvironmentVariables</key><dict><key>DISABLE_TWEAKS</key><string>1</string></dict>\n"
           "</dict></plist>\n";
}

static int job_listed(void) {   // only meaningful outside the app sandbox (SSH / postinst)
    char *argv[] = {"launchctl", "list", LABEL, NULL};
    return run("/bin/launchctl", argv) == 0;
}

static long boot_time(void) {
    struct timeval tv;
    size_t n = sizeof tv;
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    return sysctl(mib, 2, &tv, &n, NULL, 0) ? 0 : (long)tv.tv_sec;
}

// Loaded in launchd during this boot? From the app, launchctl can't see the job (container sandbox),
// so also accept the marker mirrord writes each time launchd starts it (RunAtLoad).
static int job_active(void) {
    if (job_listed()) return 1;
    char b[32] = "";
    int fd = open(JOB_MARK, O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return 0;
    b[n] = 0;
    long bt = boot_time();
    return bt && atol(b) == bt;
}

static void print_status(void) {
    pid_t p[8];
    int n = find_mirrord(p, 8);
    char st[1024] = "";
    int api_up = port_open(M_LOCAL_PORT);
    if (api_up) api("status", st, sizeof st);
    st[strcspn(st, "\n")] = 0;
    printf("running=%d job=%s flag=%s listening=%d api=%d agent_installed=%d bundle=%s %s\n",
           n > 0 ? (int)p[0] : n == 0 ? 0 : (api_up ? 1 : 0), job_active() ? "active" : exists(JOB_PLIST) ? "installed" : "none",
           exists(FLAG_PERSIST) ? "persist" : exists(FLAG_RUN) ? "session" : "none", port_open(M_PORT), api_up,
           exists(SUB_DIR "/MirrorInput.dylib"), g_bundle, st);
}

static int same_text(const char *path, const char *text) {
    char b[4096];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n < 0) return 0;
    b[n] = 0;
    return !strcmp(b, text);
}

static int cmd_install(void) {
    if (install_binary()) return 1;
    // the reaper job (loaded where possible; otherwise at the next boot, like the main job)
    if (!same_text(REAP_PLIST, reap_plist_text())) {
        write_text(REAP_PLIST, reap_plist_text(), 0644);
        char *ru[] = {"launchctl", "unload", REAP_PLIST, NULL}, *rl[] = {"launchctl", "load", REAP_PLIST, NULL};
        run("/bin/launchctl", ru);
        run("/bin/launchctl", rl);
    }
    const char *text = job_plist_text();
    if (same_text(JOB_PLIST, text) && job_active()) { printf("ok installed and active\n"); return 0; }
    if (write_text(JOB_PLIST, text, 0644)) { printf("err cannot write " JOB_PLIST "\n"); return 1; }
    // Works from SSH / a .deb postinst; silently fails inside the app sandbox (then: one restart).
    // Right after a `launchctl remove`/`unload` of the same label, launchd can refuse the first
    // load (seen on the 4S): retry a few times before falling back to "restart once".
    char *unl[] = {"launchctl", "unload", JOB_PLIST, NULL};
    char *ld[] = {"launchctl", "load", JOB_PLIST, NULL};
    if (job_listed()) run("/bin/launchctl", unl);   // plist changed: reload it
    for (int i = 0; i < 4 && !job_listed(); i++) {
        if (i) sleep(1);
        run("/bin/launchctl", ld);
    }
    printf(job_listed() ? "ok installed and active\n" : "ok installed: restart the device once to activate\n");
    return 0;
}

static int cmd_on(int persist) {
    if (!exists(JOB_PLIST)) { printf("err not set up: run Set up host engine\n"); return 1; }
    if (install_binary()) return 1;
    mkdir(FLAG_DIR, 0755);
    if (write_text(FLAG_RUN, "1\n", 0644)) { printf("err cannot raise the flag\n"); return 1; }
    if (persist) write_text(FLAG_PERSIST, "1\n", 0600); else unlink(FLAG_PERSIST);
    for (int i = 0; i < 80; i++) {
        if (port_open(M_LOCAL_PORT) && port_open(M_PORT)) { printf("ok on\n"); print_status(); return 0; }
        usleep(100000);
    }
    unlink(FLAG_RUN);
    unlink(FLAG_PERSIST);
    printf(job_active() ? "err the host did not start: see " DATA "/mirrord.log\n"
                        : "err the host job is not active yet: restart the device once after setup\n");
    return 1;
}

static int cmd_off(void) {
    unlink(FLAG_RUN);         // launchd stops considering the job (PathState false)
    unlink(FLAG_PERSIST);
    char out[256];
    // graceful: BYE to clients, Bonjour goodbye. No "ok" back = hung or gone: skip the wait.
    int graceful = api("shutdown", out, sizeof out) == 0 && !strncmp(out, "ok", 2);
    struct timeval t0, t;
    gettimeofday(&t0, NULL);
    while (graceful && (port_open(M_PORT) || port_open(M_LOCAL_PORT))) {
        gettimeofday(&t, NULL);
        if ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_usec - t0.tv_usec) / 1000 > 3000) break;
        usleep(100000);
    }
    pid_t pids[8];
    int n = find_mirrord(pids, 8);
    for (int i = 0; i < n; i++) kill(pids[i], SIGKILL);  // stragglers (may be denied in the iOS 6 sandbox)
    if (n > 0) usleep(300000);
    n = find_mirrord(pids, 8);
    if (n > 0 || port_open(M_PORT) || port_open(M_LOCAL_PORT)) {
        // still there (hung, or not ours to signal): ask launchd's reaper job to SIGKILL it
        mkdir(FLAG_DIR, 0755);
        write_text(FLAG_REAP, "1\n", 0644);
        gettimeofday(&t0, NULL);
        for (;;) {   // ≤ 4 s: a hung listener makes each probe cost its timeout
            usleep(150000);
            n = find_mirrord(pids, 8);
            if (n <= 0 && !port_open(M_PORT) && !port_open(M_LOCAL_PORT)) break;
            gettimeofday(&t, NULL);
            if ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_usec - t0.tv_usec) / 1000 > 4000) break;
        }
        unlink(FLAG_REAP);
    }
    int ok = n <= 0 && !exists(FLAG_RUN) && !exists(FLAG_PERSIST) && !port_open(M_PORT) && !port_open(M_LOCAL_PORT);
    printf("%s process=%d flag=%d port=%d api=%d\n", ok ? "ok off verified" : "err still running", n,
           exists(FLAG_RUN) || exists(FLAG_PERSIST), port_open(M_PORT), port_open(M_LOCAL_PORT));
    return ok ? 0 : 1;
}

int main(int argc, char **argv) {
    if (geteuid() != 0) { printf("err not root: run \"Set up host engine\" again (setuid bit lost)\n"); return 2; }
    setgid(0);
    setuid(0);
    if (bundle_dir()) { printf("err cannot locate bundle\n"); return 2; }
    const char *v = argc > 1 ? argv[1] : "status";
    if (!strcmp(v, "status")) { print_status(); return 0; }
    if (!strcmp(v, "token")) {
        char t[65];
        if (read_token(t)) { printf("err host not running\n"); return 1; }
        printf("%s\n", t);
        return 0;
    }
    if (!strcmp(v, "api") && argc > 2) {   // relay one local-API command (same reach as `token`)
        char cmd[256] = "", out[4096];
        for (int i = 2; i < argc; i++) {
            strncat(cmd, argv[i], sizeof cmd - strlen(cmd) - 2);
            if (i + 1 < argc) strncat(cmd, " ", sizeof cmd - strlen(cmd) - 1);
        }
        if (api(cmd, out, sizeof out)) { printf("err host not running\n"); return 1; }
        fputs(out, stdout);
        return strncmp(out, "ok", 2) ? 1 : 0;
    }
    if (!strcmp(v, "install")) return cmd_install();
    if (!strcmp(v, "on")) return cmd_on(argc > 2 && !strcmp(argv[2], "--persist"));
    if (!strcmp(v, "off")) return cmd_off();
    if (!strcmp(v, "uninstall")) {
        cmd_off();
        char *argv2[] = {"launchctl", "unload", JOB_PLIST, NULL};
        run("/bin/launchctl", argv2);
        unlink(JOB_PLIST);
        char *argv3[] = {"launchctl", "unload", REAP_PLIST, NULL};
        run("/bin/launchctl", argv3);
        unlink(REAP_PLIST);
        unlink(RUNBIN);
        unlink(BUNDLE_CONF);
        unlink(JOB_MARK);
        unlink(SUB_DIR "/MirrorInput.dylib");
        unlink(SUB_DIR "/MirrorInput.plist");
        // iOS 12 (no-sandbox helper): the unload above works. iOS 6 (sandboxed helper): launchd keeps
        // the job until the next reboot, but it can't start anything: the daemon copy is gone.
        // The host identity, trusted list and audit log stay in DATA (re-setup keeps pairings).
        printf("ok uninstalled (if launchd still holds the job it goes at the next reboot; it can't start: daemon removed)\n");
        return 0;
    }
    if (!strcmp(v, "agent-install")) {
        char s1[1100], s2[1100];
        snprintf(s1, sizeof s1, "%s/MirrorInput.dylib", g_bundle);
        snprintf(s2, sizeof s2, "%s/MirrorInput.plist", g_bundle);
        if (copy_file(s1, SUB_DIR "/MirrorInput.dylib", 0644) || copy_file(s2, SUB_DIR "/MirrorInput.plist", 0644)) {
            printf("err cannot install agent\n");
            return 1;
        }
        char *ld[] = {"ldid", "-S", SUB_DIR "/MirrorInput.dylib", NULL};
        if (exists("/usr/bin/ldid")) run("/usr/bin/ldid", ld);
        printf("ok agent installed: respring to load it\n");
        return 0;
    }
    if (!strcmp(v, "agent-remove")) {
        unlink(SUB_DIR "/MirrorInput.dylib");
        unlink(SUB_DIR "/MirrorInput.plist");
        printf("ok agent removed: inert until the next respring\n");
        return 0;
    }
    if (!strcmp(v, "respring")) {
        char *a[] = {"sbreload", NULL};
        if (!exists("/usr/bin/sbreload") || run("/usr/bin/sbreload", a)) {
            char *k[] = {"killall", "-9", "SpringBoard", NULL};
            run("/usr/bin/killall", k);
        }
        printf("ok\n");
        return 0;
    }
    printf("err usage: mirrorctl status|token|api|install|on [--persist]|off|uninstall|agent-install|agent-remove|respring\n");
    return 2;
}
