// wake — Phase 0 spikes INP-5 / INP-8 on iOS 5/6, from a standalone root process.
//   wake            try SBSUndimScreen() (SpringBoardServices) if it exists
//   wake home       send a Home (menu) button down/up via GSSendSystemEvent
// Nothing is injected into another process; GraphicsServices delivers the event to
// SpringBoard's purple system event port, exactly as a hardware press would be.
#include <dlfcn.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_time.h>

// GSEventRecord as used on iOS 3–6 (KennyTM's GSEvent.h; Activator's home-button code).
// armv7 Darwin aligns 64-bit fields to 4 bytes, hence pack(4).
#pragma pack(push, 4)
typedef struct {
    int32_t type;
    int32_t subtype;
    float location[2];
    float windowLocation[2];
    int32_t windowContextId;
    uint64_t timestamp;
    void *window;
    uint32_t flags;
    uint32_t senderPID;
    int32_t infoSize;
} GSEventRecord;
#pragma pack(pop)

enum { kGSEventMenuButtonDown = 1000, kGSEventMenuButtonUp = 1001 };

int main(int argc, char **argv) {
    void *sbs = dlopen("/System/Library/PrivateFrameworks/SpringBoardServices.framework/SpringBoardServices", RTLD_NOW);
    void *gs = dlopen("/System/Library/PrivateFrameworks/GraphicsServices.framework/GraphicsServices", RTLD_NOW);
    printf("sizeof(GSEventRecord)=%zu (expect 52)\n", sizeof(GSEventRecord));

    if (argc < 2) {
        void (*undim)(void) = sbs ? dlsym(sbs, "SBSUndimScreen") : NULL;
        printf("SBSUndimScreen: %s\n", undim ? "found, calling" : "missing");
        if (undim) undim();
        return undim ? 0 : 2;
    }
    if (!strcmp(argv[1], "home")) {
        void (*send)(GSEventRecord *) = gs ? dlsym(gs, "GSSendSystemEvent") : NULL;
        mach_port_t (*sysport)(void) = gs ? dlsym(gs, "GSGetPurpleSystemEventPort") : NULL;
        uint64_t (*ts)(void) = gs ? dlsym(gs, "GSCurrentEventTimestamp") : NULL;
        if (!send) { printf("GSSendSystemEvent missing\n"); return 2; }
        printf("purple system event port: %u\n", sysport ? sysport() : 0);
        GSEventRecord r;
        memset(&r, 0, sizeof r);
        r.type = kGSEventMenuButtonDown;
        r.timestamp = ts ? ts() : mach_absolute_time();
        send(&r);
        usleep(80 * 1000);
        r.type = kGSEventMenuButtonUp;
        r.timestamp = ts ? ts() : mach_absolute_time();
        send(&r);
        printf("home down/up sent\n");
        return 0;
    }
    printf("usage: wake [home]\n");
    return 1;
}
