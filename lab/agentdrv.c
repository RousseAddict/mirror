// agentdrv.c — lab stand-in for mirrord's agent link (iOS 12): lets the SpringBoard agent
// (host/agent/MirrorInput.c) tap the device while the host is OFF, e.g. to press the app's own
// Host switch. Writes a token, listens on 127.0.0.1:5961, waits for the agent, sends commands.
//
//   agentdrv tap X Y [X Y ...]     taps (normalised 0..1), 1.2 s apart
//   agentdrv home | wake           Home button / wake + dismiss the cover sheet
//
// Refuses to run while mirrord holds the port. Removes its token on exit. Lab only.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define TOKEN_PATH "/var/mobile/Library/MirrorHost/agent.token"

static void say(int fd, const char *s) { (void)!send(fd, s, strlen(s), 0); }

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: agentdrv tap X Y [X Y ...] | home | wake\n"); return 2; }
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_len = sizeof sa;
    sa.sin_family = AF_INET;
    sa.sin_port = htons(5961);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(ls, (struct sockaddr *)&sa, sizeof sa) || listen(ls, 1)) { fprintf(stderr, "port 5961 busy (mirrord running?)\n"); return 1; }

    char tok[33];
    srandom((unsigned)time(NULL) ^ (unsigned)getpid());
    for (int i = 0; i < 32; i++) tok[i] = "0123456789abcdef"[random() % 16];
    tok[32] = 0;
    mkdir("/var/mobile/Library/MirrorHost", 0700);
    chown("/var/mobile/Library/MirrorHost", 501, 501);
    int tf = open(TOKEN_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (tf < 0 || write(tf, tok, 32) != 32) { fprintf(stderr, "cannot write token\n"); return 1; }
    close(tf);
    chown(TOKEN_PATH, 501, 501);

    struct timeval tv = {12, 0};   // the agent polls every 3 s
    setsockopt(ls, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int fd = accept(ls, NULL, NULL);
    if (fd < 0) { fprintf(stderr, "agent did not connect\n"); unlink(TOKEN_PATH); return 1; }
    char hello[64] = "";
    (void)!recv(fd, hello, sizeof hello - 1, 0);
    printf("agent connected\n");

    if (!strcmp(argv[1], "home")) say(fd, "b 64\n");
    else if (!strcmp(argv[1], "wake")) say(fd, "u\n");
    else if (!strcmp(argv[1], "tap")) {
        for (int i = 2; i + 1 < argc; i += 2) {
            char l[64];
            snprintf(l, sizeof l, "t 0 %s %s\n", argv[i], argv[i + 1]);
            say(fd, l);
            usleep(60 * 1000);
            snprintf(l, sizeof l, "t 2 %s %s\n", argv[i], argv[i + 1]);
            say(fd, l);
            printf("tap %s,%s\n", argv[i], argv[i + 1]);
            if (i + 3 < argc) usleep(1200 * 1000);
        }
    }
    usleep(300 * 1000);
    close(fd);
    close(ls);
    unlink(TOKEN_PATH);
    return 0;
}
