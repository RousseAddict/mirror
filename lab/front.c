// front.c — can a root process (1) learn the frontmost app's pid and (2) list that pid's TCP
// sockets? Both are needed to hand typed text only to the frontmost app's own connection.
//   front            frontmost app via SpringBoardServices, then its TCP sockets
//   front PID        TCP sockets of PID
// Built with the macOS SDK's sys/proc_info.h + libproc.h copied to an include dir (not in the iOS SDK).
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <mach/mach.h>
#include <CoreFoundation/CoreFoundation.h>
#include "libproc.h"
#include "sys/proc_info.h"

static void sockets(int pid) {
    int n = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, NULL, 0);
    if (n <= 0) { printf("PROC_PIDLISTFDS failed for %d (%d)\n", pid, n); return; }
    struct proc_fdinfo *fds = malloc((size_t)n);
    n = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, fds, n) / (int)sizeof *fds;
    int tcp = 0;
    for (int i = 0; i < n; i++) {
        if (fds[i].proc_fdtype != PROX_FDTYPE_SOCKET) continue;
        struct socket_fdinfo si;
        if (proc_pidfdinfo(pid, fds[i].proc_fd, PROC_PIDFDSOCKETINFO, &si, sizeof si) != sizeof si) continue;
        if (si.psi.soi_kind != SOCKINFO_TCP) continue;
        struct in_sockinfo *in = &si.psi.soi_proto.pri_tcp.tcpsi_ini;
        printf("  fd %d tcp lport %d fport %d\n", fds[i].proc_fd, ntohs((uint16_t)in->insi_lport), ntohs((uint16_t)in->insi_fport));
        tcp++;
    }
    printf("pid %d: %d fds, %d tcp\n", pid, n, tcp);
    free(fds);
}

int main(int argc, char **argv) {
    if (argc > 1) { sockets(atoi(argv[1])); return 0; }
    void *sbs = dlopen("/System/Library/PrivateFrameworks/SpringBoardServices.framework/SpringBoardServices", RTLD_NOW);
    mach_port_t (*port)(void) = sbs ? dlsym(sbs, "SBSSpringBoardServerPort") : NULL;
    CFStringRef (*front)(void) = sbs ? dlsym(sbs, "SBSCopyFrontmostApplicationDisplayIdentifier") : NULL;
    Boolean (*pidFor)(CFStringRef, pid_t *) = sbs ? dlsym(sbs, "SBSProcessIDForDisplayIdentifier") : NULL;
    printf("symbols: port=%p front=%p pidFor=%p\n", (void *)port, (void *)front, (void *)pidFor);
    if (!front) return 1;
    CFStringRef bid = front();
    char b[256] = "(none)";
    if (bid) CFStringGetCString(bid, b, sizeof b, kCFStringEncodingUTF8);
    pid_t pid = 0;
    Boolean ok = bid && pidFor ? pidFor(bid, &pid) : 0;
    printf("frontmost: %s pid=%d (ok=%d)\n", b, (int)pid, (int)ok);
    if (pid > 0) sockets(pid);
    return 0;
}
