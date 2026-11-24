// ipainst.m — install / uninstall an IPA through installd (LSApplicationWorkspace) on iOS 8+.
// Ad-hoc signed IPAs need AppSync Unified (present on the checkra1n 5s). Lab only.
//
//   ipainst install /path/app.ipa <bundle-id>
//   ipainst uninstall <bundle-id>
//
// Needs the com.apple.private.mobileinstall.allowedSPI entitlement (lab/ipainst.entitlements).
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

@interface LSApplicationWorkspace : NSObject
+ (id)defaultWorkspace;
- (BOOL)installApplication:(NSURL *)url withOptions:(NSDictionary *)options error:(NSError **)error;
- (BOOL)uninstallApplication:(NSString *)bundleID withOptions:(NSDictionary *)options;
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 3) { fprintf(stderr, "usage: ipainst install <ipa> <bundle-id> | uninstall <bundle-id>\n"); return 2; }
        dlopen("/System/Library/Frameworks/MobileCoreServices.framework/MobileCoreServices", RTLD_NOW);
        Class W = NSClassFromString(@"LSApplicationWorkspace");
        id ws = [W defaultWorkspace];
        if (!ws) { fprintf(stderr, "no LSApplicationWorkspace\n"); return 1; }
        if (!strcmp(argv[1], "install") && argc >= 4) {
            NSError *e = nil;
            NSDictionary *o = @{@"CFBundleIdentifier": @(argv[3]), @"PackageType": @"Customer"};
            BOOL ok = [ws installApplication:[NSURL fileURLWithPath:@(argv[2])] withOptions:o error:&e];
            if (!ok) { fprintf(stderr, "install failed: %s\n", e.description.UTF8String); return 1; }
            printf("installed %s\n", argv[3]);
            return 0;
        }
        if (!strcmp(argv[1], "uninstall")) {
            BOOL ok = [ws uninstallApplication:@(argv[2]) withOptions:nil];
            printf(ok ? "uninstalled %s\n" : "uninstall failed: %s\n", argv[2]);
            return ok ? 0 : 1;
        }
        fprintf(stderr, "bad arguments\n");
        return 2;
    }
}
