// Text delivery to the host's frontmost app (docs/spikes/P3-text.md).
//
// Hardware-keyboard HID events from a root process don't reach text fields on iOS 6 (measured),
// and they couldn't type accents anyway. So the agent dylib (host/agent/MirrorInput.c, text
// role) runs inside every UIKit app and inserts text with the public UIKeyInput protocol
// (insertText: / deleteBackward) on the first responder.
//
// Trust, both ways:
// - Agents connect OUT to 127.0.0.1:M_TEXT_PORT (959). Only root can listen below 1024, so
//   that proves to the agent it talks to mirrord. Agents never listen.
// - An agent says "hello-text <pid>[ sb]". We check with proc_pidfdinfo that <pid> really owns
//   the connecting socket, so nobody can claim another app's identity.
// - Typed text goes only to the frontmost app's verified agent (SpringBoard's when no app is
//   frontmost). A background or malicious app connected here never receives anything.
#include "platform.h"
#include "mirror/proto.h"
#include "mirror/conn.h"
#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <netinet/in.h>
#include <notify.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "libproc.h"        // from the macOS SDK at build time (not in the iOS SDK)
#include "sys/proc_info.h"

#define MAX_AGENTS 24

static struct { int fd, pid, sb; } g_ag[MAX_AGENTS];
static int g_nag, g_lfd = -1;
static volatile int g_stop;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

// does <pid> own a TCP socket whose local port is <lport> and remote port M_TEXT_PORT?
static int pid_owns(int pid, int lport) {
    int n = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, NULL, 0);
    if (n <= 0) return 0;
    struct proc_fdinfo *fds = malloc((size_t)n);
    if (!fds) return 0;
    n = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, fds, n) / (int)sizeof *fds;
    int ok = 0;
    for (int i = 0; i < n && !ok; i++) {
        if (fds[i].proc_fdtype != PROX_FDTYPE_SOCKET) continue;
        struct socket_fdinfo si;
        if (proc_pidfdinfo(pid, fds[i].proc_fd, PROC_PIDFDSOCKETINFO, &si, sizeof si) != sizeof si) continue;
        if (si.psi.soi_kind != SOCKINFO_TCP) continue;
        struct in_sockinfo *in = &si.psi.soi_proto.pri_tcp.tcpsi_ini;
        if (ntohs((uint16_t)in->insi_lport) == lport && ntohs((uint16_t)in->insi_fport) == M_TEXT_PORT) ok = 1;
    }
    free(fds);
    return ok;
}

static void drop_locked(int i) {
    close(g_ag[i].fd);
    g_ag[i] = g_ag[--g_nag];
}

static void *accept_thread(void *a) {
    (void)a;
    while (!g_stop) {
        struct sockaddr_in peer;
        socklen_t pl = sizeof peer;
        int fd = accept(g_lfd, (struct sockaddr *)&peer, &pl);
        if (fd < 0) { if (g_stop) break; if (errno != EINTR) usleep(100000); continue; }
        struct timeval tv = {1, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
        char buf[64] = "";
        ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
        buf[n > 0 ? n : 0] = 0;
        int pid = 0;
        char flag[8] = "";
        if (sscanf(buf, "hello-text %d %7s", &pid, flag) < 1 || pid <= 1 || !pid_owns(pid, ntohs(peer.sin_port))) {
            mlog("text: rejected an agent (claimed pid %d)", pid);
            close(fd);
            continue;
        }
        int sb = !strcmp(flag, "sb");
        pthread_mutex_lock(&g_mu);
        // one entry per pid, and one SpringBoard: after a respring the dead one would otherwise
        // keep matching "home screen" and swallow the text (seen on the 5s, 2026-11-25)
        for (int i = g_nag - 1; i >= 0; i--) if (g_ag[i].pid == pid || (sb && g_ag[i].sb)) drop_locked(i);
        if (g_nag == MAX_AGENTS) drop_locked(0);
        g_ag[g_nag].fd = fd;
        g_ag[g_nag].pid = pid;
        g_ag[g_nag].sb = sb;
        g_nag++;
        pthread_mutex_unlock(&g_mu);
    }
    return NULL;
}

int tx_init(void) {
    g_lfd = mnet_listen(M_TEXT_PORT, 1);
    if (g_lfd < 0) { mlog("text: cannot listen on %d", M_TEXT_PORT); return -1; }
    pthread_t t;
    pthread_create(&t, NULL, accept_thread, NULL);
    pthread_detach(t);
    notify_post("rousseaddict.mirror.textagent");   // agents already running connect now
    mlog("text: listening on 127.0.0.1:%d", M_TEXT_PORT);
    return 0;
}

void tx_text(const uint8_t *p, uint32_t n) {
    if (!n || n > M_TEXT_MAX) return;
    int front = in_front_pid();   // > 0 app; 0 home screen (SpringBoard); < 0 unknown
    char line[16 + 2 * M_TEXT_MAX];
    int k = snprintf(line, sizeof line, "x ");
    for (uint32_t i = 0; i < n; i++) k += snprintf(line + k, sizeof line - (size_t)k, "%02x", p[i]);
    line[k++] = '\n';
    pthread_mutex_lock(&g_mu);
    int sent = 0;
    for (int i = g_nag - 1; i >= 0 && !sent; i--) {   // newest first
        if (!(front > 0 ? g_ag[i].pid == front : front == 0 && g_ag[i].sb)) continue;
        // a dead process's socket can still take one send: check the pid first, keep looking after a failure
        if ((kill(g_ag[i].pid, 0) && errno == ESRCH) || send(g_ag[i].fd, line, (size_t)k, 0) != k) { drop_locked(i); continue; }
        sent = 1;
    }
    pthread_mutex_unlock(&g_mu);
    if (!sent) mlog("text: no agent in the frontmost app (pid %d); %u bytes dropped", front, n);
}

void tx_shutdown(void) {
    g_stop = 1;
    if (g_lfd >= 0) { shutdown(g_lfd, SHUT_RDWR); close(g_lfd); g_lfd = -1; }
    pthread_mutex_lock(&g_mu);
    while (g_nag) drop_locked(0);
    pthread_mutex_unlock(&g_mu);
}
