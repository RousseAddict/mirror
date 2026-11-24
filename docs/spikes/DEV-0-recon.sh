# Read-only device reconnaissance for mirror Phase 0 (no writes, no installs).
echo "== id"; id
echo "== machine"; sysctl -n hw.machine 2>/dev/null; sysctl -n kern.osversion 2>/dev/null; uname -r
echo "== product version"; grep -A1 ProductVersion /System/Library/CoreServices/SystemVersion.plist 2>/dev/null | grep string
echo "== mounts"; mount
echo "== tools"; for t in launchctl ldid uiopen uicache activator switch ipainstaller appinst dpkg apt ps killall plutil sbreload ldrestart su sudo codesign jtool; do p=$(command -v $t 2>/dev/null); echo "$t: ${p:--}"; done
echo "== launchctl help"; launchctl help 2>&1 | grep -i -E "load|unload|enable|disable|bootstrap|bootout|kickstart|list" | head -12
echo "== LaunchDaemons (non-Apple)"; ls /Library/LaunchDaemons 2>/dev/null
echo "== Substrate / hookers"; ls -d /Library/MobileSubstrate/DynamicLibraries /usr/lib/TweakInject /usr/lib/libhooker.dylib /usr/lib/libsubstitute.dylib /Library/Frameworks/CydiaSubstrate.framework 2>/dev/null
echo "== dylib count"; ls /Library/MobileSubstrate/DynamicLibraries 2>/dev/null | grep -c dylib
echo "== packages of interest"; dpkg -l 2>/dev/null | grep -i -E "activator|flipswitch|appsync|substrate|substitute|libhooker|libstatusbar|ldid|uikittools|openssh|rocketbootstrap|veency|simulatetouch|zxtouch|appinst|ipainstaller|filza|newterm|amethyst|procursus" | awk '{print $2, $3}'
echo "== app container roots"; ls -d /var/mobile/Applications /private/var/containers/Bundle/Application /Applications 2>/dev/null
echo "== screen services present"; for f in /System/Library/PrivateFrameworks/IOSurface.framework /System/Library/Frameworks/IOSurface.framework /System/Library/PrivateFrameworks/IOMobileFramebuffer.framework /System/Library/PrivateFrameworks/IOSurfaceAccelerator.framework /System/Library/PrivateFrameworks/MediaRemote.framework /System/Library/PrivateFrameworks/GraphicsServices.framework /System/Library/PrivateFrameworks/BackBoardServices.framework /System/Library/PrivateFrameworks/AXRuntime.framework /System/Library/Frameworks/VideoToolbox.framework /System/Library/PrivateFrameworks/VideoToolbox.framework; do [ -e "$f" ] && echo "yes $f" || echo "no  $f"; done
echo "== backboardd/springboard running"; ls /System/Library/CoreServices/SpringBoard.app/SpringBoard /usr/libexec/backboardd 2>/dev/null
echo "== done"
