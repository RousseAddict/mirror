// lockstate — INP-8d probe: can a root process tell whether the device has a passcode, and
// whether it is locked? Read-only. Prints what each private API returns, or "missing".
//   MobileKeyBag: MKBGetDeviceLockState (0 unlocked, 1 locked, 2 locking, 3 = no passcode),
//                 MKBDeviceUnlockedSinceBoot
//   SpringBoardServices: SBGetScreenLockStatus(port, &locked, &passcodeEnabled) (used on iOS 6)
#include <dlfcn.h>
#include <stdio.h>
#include <mach/mach.h>
#include <CoreFoundation/CoreFoundation.h>

int main(void) {
    void *mkb = dlopen("/System/Library/PrivateFrameworks/MobileKeyBag.framework/MobileKeyBag", RTLD_LAZY);
    int (*state)(CFDictionaryRef) = mkb ? (int (*)(CFDictionaryRef))dlsym(mkb, "MKBGetDeviceLockState") : NULL;
    int (*since)(void) = mkb ? (int (*)(void))dlsym(mkb, "MKBDeviceUnlockedSinceBoot") : NULL;
    if (state) printf("MKBGetDeviceLockState=%d\n", state(NULL)); else printf("MKBGetDeviceLockState missing\n");
    if (since) printf("MKBDeviceUnlockedSinceBoot=%d\n", since()); else printf("MKBDeviceUnlockedSinceBoot missing\n");

    void *sbs = dlopen("/System/Library/PrivateFrameworks/SpringBoardServices.framework/SpringBoardServices", RTLD_LAZY);
    mach_port_t (*port)(void) = sbs ? (mach_port_t (*)(void))dlsym(sbs, "SBSSpringBoardServerPort") : NULL;
    void (*lock)(mach_port_t, unsigned char *, unsigned char *) =
        sbs ? (void (*)(mach_port_t, unsigned char *, unsigned char *))dlsym(sbs, "SBGetScreenLockStatus") : NULL;
    if (port && lock) {
        unsigned char locked = 9, pc = 9;
        lock(port(), &locked, &pc);
        printf("SBGetScreenLockStatus locked=%d passcode=%d\n", locked, pc);
    } else printf("SBGetScreenLockStatus missing (port %s)\n", port ? "ok" : "missing");
    return 0;
}
