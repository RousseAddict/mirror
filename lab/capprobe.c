// capprobe — Phase 0 spike CAP-1 (+ADP/INP symbol inventory).
// Read-only: dlopen()s system frameworks by path and reports which private/public
// symbols and ObjC classes exist, and in which image. Nothing is called.
// Build: see lab/run.sh. Run as root on the device: ./capprobe
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <objc/runtime.h>

static const char *frameworks[] = {
    "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation",
    "/System/Library/Frameworks/QuartzCore.framework/QuartzCore",
    "/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface",
    "/System/Library/Frameworks/IOSurface.framework/IOSurface",
    "/System/Library/PrivateFrameworks/IOSurfaceAccelerator.framework/IOSurfaceAccelerator",
    "/System/Library/PrivateFrameworks/IOMobileFramebuffer.framework/IOMobileFramebuffer",
    "/System/Library/Frameworks/IOKit.framework/IOKit",
    "/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit",
    "/System/Library/Frameworks/UIKit.framework/UIKit",
    "/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox",
    "/System/Library/PrivateFrameworks/VideoToolbox.framework/VideoToolbox",
    "/System/Library/Frameworks/CoreMedia.framework/CoreMedia",
    "/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote",
    "/System/Library/PrivateFrameworks/GraphicsServices.framework/GraphicsServices",
    "/System/Library/PrivateFrameworks/BackBoardServices.framework/BackBoardServices",
    "/System/Library/PrivateFrameworks/SpringBoardServices.framework/SpringBoardServices",
    "/System/Library/PrivateFrameworks/AXRuntime.framework/AXRuntime",
    "/System/Library/PrivateFrameworks/MobileInstallation.framework/MobileInstallation",
    "/System/Library/Frameworks/MobileCoreServices.framework/MobileCoreServices",
    "/System/Library/Frameworks/ImageIO.framework/ImageIO",
    "/System/Library/Frameworks/AVFoundation.framework/AVFoundation",
    "/System/Library/Frameworks/MediaPlayer.framework/MediaPlayer",
    "/System/Library/PrivateFrameworks/Celestial.framework/Celestial",
    "/usr/lib/libz.dylib",
};

// group|symbol — group is only used for readable output
static const char *symbols[] = {
    "capture|CARenderServerRenderDisplay",
    "capture|CARenderServerRenderDisplayExcludeList",
    "capture|CARenderServerCaptureDisplay",
    "capture|CARenderServerGetDirtyFrameCount",
    "capture|CARenderServerGetFrameCounter",
    "capture|CARenderServerGetServerPort",
    "capture|CARenderServerRenderLayer",
    "capture|IOSurfaceCreate",
    "capture|IOSurfaceLookup",
    "capture|IOSurfaceGetID",
    "capture|IOSurfaceLock",
    "capture|IOSurfaceGetBaseAddress",
    "capture|IOSurfaceGetBytesPerRow",
    "capture|IOSurfaceGetSeed",
    "capture|IOSurfaceAlignProperty",
    "capture|IOSurfaceAcceleratorCreate",
    "capture|IOSurfaceAcceleratorTransferSurface",
    "capture|IOSurfaceAcceleratorGetRunLoopSource",
    "capture|IOMobileFramebufferGetMainDisplay",
    "capture|IOMobileFramebufferOpen",
    "capture|IOMobileFramebufferGetLayerDefaultSurface",
    "capture|IOMobileFramebufferGetDisplaySize",
    "capture|IOMobileFramebufferSwapSetLayer",
    "capture|IOMobileFramebufferSwapBegin",
    "capture|UIGetScreenImage",
    "capture|_UICreateScreenUIImage",
    "codec|VTCompressionSessionCreate",
    "codec|VTCompressionSessionEncodeFrame",
    "codec|VTDecompressionSessionCreate",
    "codec|CVPixelBufferCreateWithIOSurface",
    "codec|CGImageDestinationCreateWithData",
    "codec|compress2",
    "input|GSSendEvent",
    "input|GSSendSystemEvent",
    "input|GSCopyPurpleNamedPort",
    "input|GSGetPurpleSystemEventPort",
    "input|GSGetPurpleApplicationPort",
    "input|GSEventCreateKeyEvent",
    "input|GSEventGetType",
    "input|IOHIDEventSystemCreate",
    "input|IOHIDEventSystemOpen",
    "input|IOHIDEventSystemClientCreate",
    "input|IOHIDEventSystemClientDispatchEvent",
    "input|IOHIDEventCreateDigitizerEvent",
    "input|IOHIDEventCreateDigitizerFingerEvent",
    "input|IOHIDEventCreateKeyboardEvent",
    "input|IOHIDEventAppendEvent",
    "input|IOHIDEventSetSenderID",
    "input|BKSHIDEventSendToProcess",
    "input|BKSHIDEventSendToFocusedProcess",
    "input|BKSHIDEventGetBaseAttributes",
    "input|BKSHIDEventSetDigitizerInfo",
    "system|SBSSpringBoardServerPort",
    "system|SBSLaunchApplicationWithIdentifier",
    "system|SBSCopyFrontmostApplicationDisplayIdentifier",
    "system|SBSCopyApplicationDisplayIdentifiers",
    "system|SBSCopyLocalizedApplicationNameForDisplayIdentifier",
    "system|SBFrontmostApplicationDisplayIdentifier",
    "system|MobileInstallationLookup",
    "system|MobileInstallationBrowse",
    "system|CFUserNotificationCreate",
    "system|CFUserNotificationDisplayAlert",
    "media|MRMediaRemoteSendCommand",
    "media|MRMediaRemoteGetNowPlayingInfo",
    "media|MRMediaRemoteRegisterForNowPlayingNotifications",
    "media|MRMediaRemoteGetNowPlayingApplicationIsPlaying",
    "ax|AXUIElementCreateSystemWide",
    "ax|_AXUIElementCreateApplicationWithPresenterPid",
    "ax|AXUIElementCopyElementAtPosition",
};

static const char *classes[] = {
    "CAWindowServer", "CAWindowServerDisplay", "UIKeyboardImpl",
    "LSApplicationWorkspace", "LSApplicationProxy", "AXElement",
    "BKSHIDEventDigitizerAttributes", "SBSApplicationShortcutService",
    "MPMusicPlayerController", "AVCaptureMetadataOutput", "AVSampleBufferDisplayLayer",
};

int main(void) {
    printf("# capprobe v1\n## frameworks\n");
    for (size_t i = 0; i < sizeof frameworks / sizeof *frameworks; i++) {
        void *h = dlopen(frameworks[i], RTLD_LAZY | RTLD_GLOBAL);
        printf("%s\t%s\n", h ? "loaded" : "absent", frameworks[i]);
    }
    printf("## symbols\n");
    int found = 0, total = 0;
    for (size_t i = 0; i < sizeof symbols / sizeof *symbols; i++, total++) {
        const char *bar = strchr(symbols[i], '|');
        const char *name = bar + 1;
        void *p = dlsym(RTLD_DEFAULT, name);
        Dl_info info;
        const char *img = "-";
        if (p && dladdr(p, &info) && info.dli_fname) {
            img = strrchr(info.dli_fname, '/');
            img = img ? img + 1 : info.dli_fname;
        }
        if (p) found++;
        printf("%-7.*s\t%s\t%s\t%s\n", (int)(bar - symbols[i]), symbols[i],
               p ? "FOUND" : "missing", name, img);
    }
    printf("## classes\n");
    for (size_t i = 0; i < sizeof classes / sizeof *classes; i++)
        printf("%s\t%s\n", objc_getClass(classes[i]) ? "FOUND" : "missing", classes[i]);
    printf("## summary %d/%d symbols found\n", found, total);
    return 0;
}
