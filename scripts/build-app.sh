#!/bin/bash
# build-app.sh — runs ON SERV2 after build-native.sh. Builds the Swift app and packages an IPA.
#   scripts/build-app.sh [full|client]
# full   → build/ipa/mirror_ios6.ipa        (client + host payload: mirrord, mirrorctl, agent)
# client → build/ipa/mirror-client_ios6.ipa (client only, -D MIRROR_CLIENT_ONLY)
# One fat armv7+arm64 binary, min iOS 6.0, covers iOS 6 → 12 (the rpath prefers the OS Swift
# runtime on 12.2+, the bundled 5.1.5 runtime below that). Pipeline per ../CLAUDE.md.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
FLAVOR=${1:-full}
T515=/Library/Developer/Toolchains/swift-5.1.5-RELEASE.xctoolchain/usr/lib/swift/iphoneos
DD=$ROOT/build/dd-$FLAVOR
OUT=$ROOT/build/ipa
NATIVE=$ROOT/build/ios
SWIFT_FLAGS="-D IOS6_TARGET"
NAME=mirror_ios6.ipa
if [ "$FLAVOR" = client ]; then SWIFT_FLAGS="$SWIFT_FLAGS -D MIRROR_CLIENT_ONLY"; NAME=mirror-client_ios6.ipa; fi
[ -f "$NATIVE/libmirror.a" ] || { echo "run scripts/build-native.sh first"; exit 1; }

echo "[1/6] xcodebuild ($FLAVOR)"
cd "$ROOT/app"
xcodebuild -project mirror.xcodeproj -target mirror -sdk iphoneos -configuration Debug \
  -toolchain org.swift.563202208261a SYMROOT="$DD" OBJROOT="$DD/obj" \
  ARCHS="armv7 arm64" ONLY_ACTIVE_ARCH=NO OTHER_SWIFT_FLAGS="$SWIFT_FLAGS" \
  CODE_SIGN_IDENTITY="" CODE_SIGNING_REQUIRED=NO CODE_SIGNING_ALLOWED=NO 2>&1 |
  grep -E "error:|BUILD SUCCEEDED|BUILD FAILED" | grep -v "^ld: warning" | tail -25
APP="$DD/Debug-iphoneos/mirror.app"
[ -x "$APP/mirror" ] || { echo "build failed"; exit 1; }
FW="$APP/Frameworks"

echo "[2/6] Swift 5.1.5 runtime, no Metal"
rm -f "$FW/libswiftMetal.dylib"
for f in "$FW"/*.dylib; do n=$(basename "$f"); [ -f "$T515/$n" ] && cp "$T515/$n" "$f"; done

echo "[3/6] host payload"
if [ "$FLAVOR" = full ]; then
  for f in mirrord mirrorctl MirrorInput.dylib MirrorInput.plist; do cp "$NATIVE/$f" "$APP/$f"; done
  echo "      $(lipo -info "$APP/mirrord" | sed 's/.*: //') mirrord + mirrorctl + agent"
fi

echo "[4/6] min iOS 6.0, Info.plist"
for f in "$FW"/*.dylib; do vtool -set-version-min ios 6.0 6.0 -output "$f" "$f" 2>/dev/null || true; done
# Main binary: armv7 slice only. vtool's second number is the SDK version; UIKit keys its
# compatibility behaviour on it. On arm64 (iOS 7+ only) "sdk 6.0" made iOS 12 run the app in
# legacy-UI mode (black bars, invisible 79x27 UISwitch). arm64 keeps Xcode's min 7.0 / SDK 15.2.
# armv7 keeps 6.0/6.0: iOS 6 needs the min, and iOS 7-10 armv7 devices get the iOS 6 look.
lipo "$APP/mirror" -thin armv7 -output "$DD/mirror.armv7"
vtool -set-version-min ios 6.0 6.0 -output "$DD/mirror.armv7" "$DD/mirror.armv7"
lipo "$APP/mirror" -replace armv7 "$DD/mirror.armv7" -output "$APP/mirror"
rm -f "$DD/mirror.armv7"
PB=/usr/libexec/PlistBuddy
$PB -c "Set :MinimumOSVersion 6.0" "$APP/Info.plist"
# UIViewControllerBasedStatusBarAppearance=false: the full-screen viewer hides the status bar with
# UIApplication.setStatusBarHidden on every iOS version (iOS 6 has no per-controller appearance).
for kv in "CFBundleIconFile string Icon" "UIPrerenderedIcon bool true" "UIRequiresPersistentWiFi bool true" \
          "UIViewControllerBasedStatusBarAppearance bool false"; do
  set -- $kv
  $PB -c "Add :$1 $2 $3" "$APP/Info.plist" 2>/dev/null || $PB -c "Set :$1 $3" "$APP/Info.plist"
done

echo "[5/6] ad-hoc sign (dylibs, then the bundle; mirrord keeps its own signature + entitlements)"
for f in "$FW"/*.dylib; do codesign --force --sign - "$f" 2>/dev/null; done
if [ "$FLAVOR" = full ]; then codesign --force --sign - --entitlements "$ROOT/host/layout/app.entitlements" "$APP"
else codesign --force --sign - "$APP"; fi

echo "[6/6] package"
mkdir -p "$OUT"
rm -rf "$OUT/Payload" "$OUT/$NAME"
mkdir -p "$OUT/Payload"
cp -R "$APP" "$OUT/Payload/"
(cd "$OUT" && zip -qr "$NAME" Payload && rm -rf Payload)
echo "      $OUT/$NAME ($(du -h "$OUT/$NAME" | cut -f1))"
