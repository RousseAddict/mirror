#!/bin/bash
# build-native.sh — runs ON SERV2 (or any Mac with Xcode 13 + the iOS 15.2 SDK).
# Builds every native (C/ObjC) part of mirror for iOS: fat armv7 + arm64, armv7 slice
# patched to min iOS 6.0. Output: build/ios/.
#
#   scripts/build-native.sh [core|host|all]     (default all)
#
# OpenSSL 3.4.6 (no-asm) comes from ThirdParty/openssl (copied once from vpnold on SERV2).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$ROOT/build/ios
OBJ=$ROOT/build/ios-obj
SSL=$ROOT/ThirdParty/openssl
mkdir -p "$OUT" "$OBJ"
if [ ! -f "$SSL/lib/libcrypto.a" ]; then
  mkdir -p "$ROOT/ThirdParty"
  cp -R ~/Documents/ios6-app/vpnold/ThirdParty/openssl "$SSL"
fi

CFLAGS_COMMON="-std=gnu99 -O2 -Wall -Wno-unused-parameter -Wno-missing-field-initializers -Wno-deprecated-declarations
  -fvisibility=default -I$ROOT/core/include -I$SSL/include -miphoneos-version-min=7.0"
FRAMEWORKS="-lz -framework CoreFoundation -framework CoreGraphics -framework ImageIO"
CORE_SRC="buf crypto conn tile host client"

cc_arch() { local arch=$1; shift; xcrun -sdk iphoneos clang -arch "$arch" $CFLAGS_COMMON "$@"; }

ssl_libs() {  # arch → link flags for OpenSSL (+ armv7 atomic shim)
  local l="$SSL/lib/libssl.a $SSL/lib/libcrypto.a"
  [ "$1" = armv7 ] && l="$l $SSL/lib/libatomicshim.a"
  echo "$l"
}

build_core() {
  for arch in armv7 arm64; do
    mkdir -p "$OBJ/$arch"
    local objs=""
    for s in $CORE_SRC; do
      cc_arch $arch -c "$ROOT/core/src/$s.c" -o "$OBJ/$arch/$s.o"
      objs="$objs $OBJ/$arch/$s.o"
    done
    rm -f "$OBJ/$arch/libmirror.a"
    ar rcs "$OBJ/$arch/libmirror.a" $objs
  done
  lipo -create -output "$OUT/libmirror.a" "$OBJ/armv7/libmirror.a" "$OBJ/arm64/libmirror.a"
  echo "libmirror.a: $(lipo -info "$OUT/libmirror.a" | sed 's/.*: //')"
}

# exe <name> <entitlements|-> <sources...> -- <extra link flags...>
exe() {
  local name=$1 ents=$2; shift 2
  local srcs=() extra=()
  while [ $# -gt 0 ] && [ "$1" != "--" ]; do srcs+=("$1"); shift; done
  [ "${1:-}" = "--" ] && shift
  extra=("$@")
  for arch in armv7 arm64; do
    cc_arch $arch "${srcs[@]}" "$OBJ/$arch/libmirror.a" $(ssl_libs $arch) $FRAMEWORKS ${extra[@]+"${extra[@]}"} \
      -o "$OBJ/$arch/$name"
  done
  vtool -set-version-min ios 6.0 6.0 -output "$OBJ/armv7/$name" "$OBJ/armv7/$name"
  lipo -create -output "$OUT/$name" "$OBJ/armv7/$name" "$OBJ/arm64/$name"
  if [ "$ents" != "-" ]; then codesign -f -s - --entitlements "$ents" "$OUT/$name" 2>/dev/null
  else codesign -f -s - "$OUT/$name" 2>/dev/null; fi
  echo "$name: $(lipo -info "$OUT/$name" | sed 's/.*: //')"
}

build_tools() {
  exe test_core - "$ROOT/core/tests/test_core.c"
  exe mirror-cli - "$ROOT/tools/mirror-cli.c"
}

build_host() {
  [ -d "$ROOT/host/mirrord" ] && [ -n "$(ls "$ROOT"/host/mirrord/*.c 2>/dev/null)" ] || { echo "no host sources yet"; return 0; }
  # text.c needs libproc.h + sys/proc_info.h: not in the iOS SDK, the macOS SDK's match the kernel ABI
  local COMPAT="$ROOT/build/compat" MACSDK
  MACSDK=$(xcrun -sdk macosx --show-sdk-path)
  rm -rf "$COMPAT" && mkdir -p "$COMPAT/sys" "$COMPAT/net"
  for h in libproc.h sys/proc_info.h sys/kern_control.h net/route.h; do cp "$MACSDK/usr/include/$h" "$COMPAT/$h"; done
  exe mirrord "$ROOT/host/layout/mirrord.entitlements" "$ROOT"/host/mirrord/*.c -- -I"$ROOT/host/mirrord" -I"$COMPAT"
  # pin the final (signed) mirrord into mirrorctl: `mirrorctl on` refuses a swapped binary
  local H
  H=$(shasum -a 256 "$OUT/mirrord" | cut -d' ' -f1)
  exe mirrorctl "$ROOT/host/layout/mirrorctl.entitlements" "$ROOT"/host/mirrorctl/*.c -- "-DMIRRORD_SHA256=\"$H\""
  cp "$ROOT/host/layout/MirrorInput.plist" "$OUT/MirrorInput.plist"
  # Agent dylib, loaded into every UIKit app (text role, iOS 6 and 12) and SpringBoard (also the
  # iOS 12 input role, D-19). Fat: armv7 (iOS 6, vtool'd to 6.0) + arm64.
  for arch in armv7 arm64; do
    xcrun -sdk iphoneos clang -arch $arch $CFLAGS_COMMON -fblocks -dynamiclib -framework CoreFoundation -lobjc \
      -o "$OBJ/$arch/MirrorInput.dylib" "$ROOT"/host/agent/*.c
  done
  vtool -set-version-min ios 6.0 6.0 -output "$OBJ/armv7/MirrorInput.dylib" "$OBJ/armv7/MirrorInput.dylib"
  lipo -create -output "$OUT/MirrorInput.dylib" "$OBJ/armv7/MirrorInput.dylib" "$OBJ/arm64/MirrorInput.dylib"
  codesign -f -s - "$OUT/MirrorInput.dylib" 2>/dev/null
  echo "MirrorInput.dylib: $(lipo -info "$OUT/MirrorInput.dylib" | sed 's/.*: //')"
}

case "${1:-all}" in
  core) build_core; build_tools ;;
  host) build_host ;;
  all)  build_core; build_tools; build_host ;;
  *) echo "usage: $0 [core|host|all]"; exit 1 ;;
esac
