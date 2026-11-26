#!/bin/bash
# Mac client (Phase 5 spike) → build/mac/Mirror.app, built on this Mac with the Command Line Tools.
# The core (C) and the app glue are the iOS client's, unchanged: core/src + app/mirror/appbridge.c +
# app/mirror/Session.swift; the AppKit UI is in mac/.
#   OPENSSL   OpenSSL 3 prefix with static libssl.a/libcrypto.a (default: Homebrew openssl@3,
#             this Mac's architecture only; a universal build needs both slices)
#   ARCH      x86_64 or arm64 (default: this Mac)
#   MACOS_MIN deployment target (default 11.0; Homebrew's static OpenSSL is built for 11)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OPENSSL=${OPENSSL:-/usr/local/opt/openssl@3}
ARCH=${ARCH:-$(uname -m)}
MIN=${MACOS_MIN:-11.0}
OUT=$ROOT/build/mac
OBJ=$OUT/obj-$ARCH
APP=$OUT/Mirror.app
mkdir -p "$OBJ"

CFLAGS=(-std=gnu99 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
        -arch "$ARCH" -mmacosx-version-min="$MIN" -I"$ROOT/core/include" -I"$OPENSSL/include")
for f in buf crypto conn tile client; do
  clang "${CFLAGS[@]}" -c "$ROOT/core/src/$f.c" -o "$OBJ/$f.o"
done
clang "${CFLAGS[@]}" -I"$ROOT/app/mirror" -c "$ROOT/app/mirror/appbridge.c" -o "$OBJ/appbridge.o"

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
swiftc -O -g -target "$ARCH-apple-macos$MIN" \
  -import-objc-header "$ROOT/mac/Bridging-Header.h" \
  -Xcc -I"$ROOT/core/include" -Xcc -I"$ROOT/app/mirror" -Xcc -I"$OPENSSL/include" \
  "$ROOT/app/mirror/Session.swift" "$ROOT"/mac/*.swift \
  "$OBJ"/*.o "$OPENSSL/lib/libssl.a" "$OPENSSL/lib/libcrypto.a" -lz \
  -framework AppKit -framework CoreGraphics -framework ImageIO -framework SystemConfiguration \
  -o "$APP/Contents/MacOS/Mirror"
cp "$ROOT/mac/Info.plist" "$APP/Contents/Info.plist"

# Icon: mac/AppIcon.svg → AppIcon.icns (rsvg-convert, as scripts/build-icons.sh; skipped if missing)
if command -v rsvg-convert >/dev/null; then
  SET=$OUT/AppIcon.iconset
  rm -rf "$SET" && mkdir -p "$SET"
  for s in 16 32 128 256 512; do
    rsvg-convert -w $s -h $s "$ROOT/mac/AppIcon.svg" -o "$SET/icon_${s}x${s}.png"
    rsvg-convert -w $((s * 2)) -h $((s * 2)) "$ROOT/mac/AppIcon.svg" -o "$SET/icon_${s}x${s}@2x.png"
  done
  iconutil -c icns "$SET" -o "$APP/Contents/Resources/AppIcon.icns"
fi

# swiftc -g leaves Mirror.dSYM next to the binary: keep it out of the bundle
rm -rf "$OUT/Mirror.dSYM" && mv "$APP/Contents/MacOS/Mirror.dSYM" "$OUT/" 2>/dev/null || true

codesign --force --sign - "$APP"
# The bundle was deleted and recreated: refresh LaunchServices' record, or `open` right after the
# build can use the old one (its binary is gone) and fail with -10827 "executable is missing".
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$APP"
echo "built $APP ($ARCH, macOS $MIN+)"
