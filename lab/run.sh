#!/bin/bash
# lab/run.sh — Phase 0 probe runner: build on SERV2, run on a lab device over SSH.
#
#   lab/run.sh build                 compile lab/*.c on SERV2 (fat armv7+arm64, min iOS 6) -> lab/bin/
#   lab/run.sh push                  copy lab/bin/* + lab/*.sh to <device>:/var/tmp/mirror-lab
#   lab/run.sh run <cmd> [args...]   run a probe as root on the device, print its output
#   lab/run.sh fetch                 copy /var/tmp/mirror-lab/*.{png,jpg} back to lab/out/
#   lab/run.sh clean                 delete /var/tmp/mirror-lab on the device
#
# Credentials come from lab/.env (git-ignored): SERV_PASS=..., DEV_PASS=...
# Devices:
#   4S over Wi-Fi (default):  lab/run.sh ...                       (DEV_IP=192.168.0.40)
#   5s over USB:              DEV=5s lab/run.sh ...                (starts iproxy 2222 -> device
#                             port DEV_SSH_PORT, default 22; checkra1n's dropbear uses 44)
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
[ -f "$HERE/.env" ] && . "$HERE/.env"
: "${SERV_PASS:?set SERV_PASS in lab/.env}" "${DEV_PASS:?set DEV_PASS in lab/.env}"
SERV=srv-admin@192.168.0.101
OPTS=(-o IdentitiesOnly=yes -o PubkeyAuthentication=no -o StrictHostKeyChecking=accept-new
      -o ConnectTimeout=15 -o ServerAliveInterval=5 -o ServerAliveCountMax=6)
DDIR=/var/tmp/mirror-lab
if [ "${DEV:-4s}" = "5s" ]; then
  DEV_IP=127.0.0.1; DEV_PORT=2222
  # iOS 12's platform sandbox policy refuses exec from /private/var/tmp (even /bin/ls copies):
  # "System Policy: deny(1) process-exec* /private/var/tmp/…". Run from the system volume.
  DDIR=/usr/local/mirror-lab
  # localhost:2222 is a different host key per forwarded device; don't pollute known_hosts
  OPTS+=(-o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o LogLevel=ERROR)
else
  DEV_IP=${DEV_IP:-192.168.0.40}; DEV_PORT=${DEV_PORT:-22}
fi
TARGET=root@$DEV_IP
RDIR=Documents/ios6-app/mirror/lab
PROBES=(capprobe capbench wake cryptobench hidtest shot agentdrv front lockstate)

serv() { sshpass -p "$SERV_PASS" ssh "${OPTS[@]}" "$SERV" "$@"; }
dev()  { sshpass -p "$DEV_PASS" ssh "${OPTS[@]}" -p "$DEV_PORT" "$TARGET" "$@"; }
dcp()  { sshpass -p "$DEV_PASS" scp "${OPTS[@]}" -P "$DEV_PORT" "$@"; }
wake() {
  if [ "$DEV_IP" = 127.0.0.1 ]; then   # USB: make sure an iproxy forward is up
    nc -z -G 2 127.0.0.1 "$DEV_PORT" 2>/dev/null ||
      { iproxy "$DEV_PORT:${DEV_SSH_PORT:-22}" >/dev/null 2>&1 & sleep 2; }
  else                                 # Wi-Fi: the 4S naps when idle
    ping -c 2 -t 4 "$DEV_IP" >/dev/null 2>&1 || true; sleep 2
  fi
}

case "${1:-}" in
build)
  serv "mkdir -p $RDIR"
  sshpass -p "$SERV_PASS" scp "${OPTS[@]}" "$HERE"/*.c "$SERV:$RDIR/"
  serv bash -s <<'REMOTE'
set -e
cd ~/Documents/ios6-app/mirror/lab
# Xcode 13 refuses a deployment target below 7.0; build for 7.0, then vtool to 6.0
# (same trick as the app pipeline in ../CLAUDE.md). armv7 for iOS 5–10, arm64 for the 5s.
SSL=~/Documents/ios6-app/vpnold/ThirdParty/openssl   # OpenSSL 3.4.6 no-asm, fat
FLAGS="-miphoneos-version-min=7.0 -O2 -Wall -Wno-deprecated-declarations"
build() {  # build <name> <extra args...>
  local n=$1; shift
  xcrun -sdk iphoneos clang -arch armv7 $FLAGS -o "$n.armv7" "$n.c" "$@"
  vtool -set-version-min ios 6.0 6.0 -output "$n.armv7" "$n.armv7"   # armv7 slice only
  # the atomic shim is armv7-only (arm64 has native 64-bit atomics)
  xcrun -sdk iphoneos clang -arch arm64 $FLAGS -o "$n.arm64" "$n.c" ${@/-latomicshim/}
  lipo -create -output "$n" "$n.armv7" "$n.arm64" && rm -f "$n.armv7" "$n.arm64"
  codesign -f -s - "$n"
}
build capprobe -lobjc
build capbench -framework CoreFoundation -framework CoreGraphics -framework ImageIO -lz
build wake
build cryptobench -I$SSL/include -L$SSL/lib -lssl -lcrypto -latomicshim
build hidtest -framework CoreFoundation
build shot -framework CoreFoundation -framework CoreGraphics -framework ImageIO
build agentdrv
# proc_info.h / libproc.h aren't in the iOS SDK; the macOS SDK's copies match the kernel ABI
MACSDK=$(xcrun -sdk macosx --show-sdk-path)
rm -rf compat && mkdir -p compat/sys compat/net
for h in libproc.h sys/proc_info.h sys/kern_control.h net/route.h; do cp "$MACSDK/usr/include/$h" "compat/$h"; done
build front -framework CoreFoundation -Icompat
build lockstate -framework CoreFoundation
for b in capprobe capbench wake cryptobench hidtest shot agentdrv front lockstate; do echo "$b: $(lipo -info $b | sed 's/.*: //')"; done
REMOTE
  mkdir -p "$HERE/bin"
  for p in "${PROBES[@]}"; do
    sshpass -p "$SERV_PASS" scp "${OPTS[@]}" "$SERV:$RDIR/$p" "$HERE/bin/"
  done
  ls -l "$HERE/bin" ;;
push)
  wake
  # delete first: overwriting a signed Mach-O in place keeps the kernel's cached code signature
  # for that inode, and the next exec is SIGKILLed (seen on iOS 12, 2026-11-24)
  dev "mkdir -p $DDIR && cd $DDIR && rm -f test_core mirror-cli mirrord mirrorctl MirrorInput.dylib capprobe capbench wake cryptobench hidtest shot hidtest-ent"
  dcp "$HERE"/bin/* "$HERE"/kstest.sh "$HERE"/*.entitlements "$HERE"/agent/MirrorLabAgent.plist \
      "$HERE"/agent/agentctl.sh "$HERE"/agent/unlocktest.sh "$TARGET:$DDIR/"
  # product binaries from ./build.sh native (core tests, CLI, host) when present
  for f in test_core mirror-cli mirrord mirrorctl MirrorInput.dylib MirrorInput.plist; do
    [ -f "$HERE/../build/ios/$f" ] && dcp "$HERE/../build/ios/$f" "$TARGET:$DDIR/"
  done
  dev "chmod 755 $DDIR/*"
  # iOS 12: capture needs com.apple.QuartzCore.global-capture. A push overwrites the binaries,
  # so re-apply it every time (forgetting this produced black frames on 2026-11-24).
  if [ "$DEV_IP" = 127.0.0.1 ]; then
    dev "cd $DDIR && for b in shot capbench; do ldid -Scapture.entitlements \$b; done &&
         cp hidtest hidtest-ent && ldid -Shid.entitlements hidtest-ent && echo 'entitlements applied'"
  fi ;;
sh)   # lab/run.sh sh '<shell command>' — runs in the lab dir, no ./ prefix
  shift; wake
  dev "cd $DDIR && $*" ;;
run)
  shift; wake
  dev "cd $DDIR && ./$*" ;;
fetch)
  wake; mkdir -p "$HERE/out"
  dcp "$TARGET:$DDIR/*.png" "$HERE/out/" || true
  dcp "$TARGET:$DDIR/*.jpg" "$HERE/out/" || true
  ls -l "$HERE/out" ;;
clean)
  wake; dev "rm -rf $DDIR && echo removed $DDIR" ;;
*)
  sed -n '2,14p' "$0"; exit 1 ;;
esac
