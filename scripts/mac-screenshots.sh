#!/bin/bash
# README screenshots of the Mac client (mac/README.md) → mac/screenshots/*-{light,dark}.png.
#
# Everything is staged on this Mac, no phone is involved:
# - two test hosts (core/build/mirror-cli) named "iPhone 4S" and "iPhone 5s", paired with a fresh
#   client identity in a temporary folder; the 4S serves its iOS 6 lock screen
#   (docs/spikes/img/cap2-4s-lockscreen.jpg, captured by the host in Phase 0) as its screen;
# - Bonjour records published with dns-sd for about a minute: the 4S as "online", and an "iPhone 5"
#   not paired yet. Their 192.168.1.x addresses are only displayed, never contacted (connections go
#   to 127.0.0.1); MIRROR_BONJOUR_ONLY keeps real phones on the network out of the pictures.
#
# The app comes to the front while it runs (key windows draw their accent colour): don't type
# meanwhile. Takes about a minute.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$ROOT/mac/screenshots
APP=$ROOT/build/mac/Mirror.app/Contents/MacOS/Mirror
CLI=$ROOT/core/build/mirror-cli
T=$(mktemp -d)
PIDS=()
cleanup() { for p in "${PIDS[@]:-}"; do [ -n "$p" ] && kill "$p" 2>/dev/null || true; done; rm -rf "$T"; }
trap cleanup EXIT
exec 3>&2   # keep stderr for messages

make -C "$ROOT/core" build/mirror-cli >/dev/null
[ -x "$APP" ] || "$ROOT/scripts/build-mac.sh"
mkdir -p "$OUT"

# The lock screen as a raw 640x960 BGRA frame for `mirror-cli host -screen`
cat > "$T/bgra.swift" <<'SWIFT'
import Foundation
import CoreGraphics
import ImageIO
let a = CommandLine.arguments
guard let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: a[1]) as CFURL, nil),
      let img = CGImageSourceCreateImageAtIndex(src, 0, nil),
      let ctx = CGContext(data: nil, width: 640, height: 960, bitsPerComponent: 8, bytesPerRow: 640 * 4,
                          space: CGColorSpaceCreateDeviceRGB(),
                          bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue)
else { fatalError("cannot read \(a[1])") }
ctx.interpolationQuality = .high
ctx.draw(img, in: CGRect(x: 0, y: 0, width: 640, height: 960))
try! Data(bytes: ctx.data!, count: 640 * 960 * 4).write(to: URL(fileURLWithPath: a[2]))
SWIFT
swift "$T/bgra.swift" "$ROOT/docs/spikes/img/cap2-4s-lockscreen.jpg" "$T/screen.bgra"

host() {   # host <dir> <port> <name> [extra args]: start a test host, wait for its banner
  local dir=$1 port=$2 name=$3; shift 3
  "$CLI" host "$T/$dir" -p "$port" -pin -name "$name" "$@" > "$T/$dir.log" 2>&1 &
  PIDS+=($!)
  for _ in $(seq 1 20); do grep -q '^listening' "$T/$dir.log" 2>/dev/null && return; sleep 0.2; done
  echo "test host $name didn't start" >&2; cat "$T/$dir.log" >&2; exit 1
}
run() {    # run <script> [env...]: the app in self-test mode; fails the whole script on FAIL
  local script=$1; shift
  env "$@" "$APP" --selftest "$script" 2>&1 | tee "$T/last.log" | grep -E 'shot ' || true
  if grep -q FAIL "$T/last.log"; then sed -n '/FAIL/,$p' "$T/last.log" >&2; exit 1; fi
}

# 1. Pair both test hosts with a fresh identity
host h4s 6959 "iPhone 4S" -screen "$T/screen.bgra"
host h5s 6960 "iPhone 5s"
H5S_PID=${PIDS[${#PIDS[@]}-1]}   # bash 3.2: no negative index
PIN4=$(awk '/^PIN/{print $2}' "$T/h4s.log")
PIN5=$(awk '/^PIN/{print $2}' "$T/h5s.log")
ID4=$(sed -n 's/^host id=\([0-9]*\).*/\1/p' "$T/h4s.log")
printf 'pair 127.0.0.1:6959 %s\nclose\nwait 600\npair 127.0.0.1:6960 %s\nclose\nwait 600\nquit\n' "$PIN4" "$PIN5" > "$T/pair.txt"
run "$T/pair.txt" MIRROR_NO_BONJOUR=1 MIRROR_DATADIR="$T/client"

# The 5s is away: it was last at a home-network address (displayed only, never contacted)
kill "$H5S_PID"
sed -i '' 's/ 6960 127\.0\.0\.1 / 6960 192.168.1.22 /' "$T/client/hosts.txt"   # "id fp port addr[,ip] name"
[ -n "${DEBUG:-}" ] && awk "{\$2=substr(\$2,1,8); print}" "$T/client/hosts.txt" >&2

# 2. Bonjour: the 4S is around (merges with its saved row), an iPhone 5 isn't paired yet
dns-sd -P "Mirror demo 4S" _mirror._tcp local 6959 mirror-demo-4s.local 192.168.1.20 v=1 "id=$ID4" > /dev/null 2>&1 &
PIDS+=($!)
dns-sd -P "iPhone 5" _mirror._tcp local 5959 mirror-demo-5.local 192.168.1.31 v=1 id=100200300 > /dev/null 2>&1 &
PIDS+=($!)

for theme in light dark; do
  cat > "$T/phones.txt" <<EOF
activate
waitfor 10 iPhone 4S · Online · 192.168.1.20
waitfor 10 iPhone 5 · Not paired · 192.168.1.31
expect iPhone 5s · Not seen · Last at 192.168.1.22
ui select iPhone 4S
wait 600
shot connect $OUT/phones-$theme.png
ui select iPhone 5
ui primary
ui code 482915
wait 700
shot connect $OUT/pair-code-$theme.png
ui password correct-horse
wait 700
shot connect $OUT/pair-password-$theme.png
ui cancel
quit
EOF
  run "$T/phones.txt" MIRROR_APPEARANCE=$theme MIRROR_DATADIR="$T/client" "MIRROR_BONJOUR_ONLY=Mirror demo 4S,iPhone 5"

  # The viewer, on the 4S's saved address (127.0.0.1: Bonjour off, so its demo address isn't used)
  printf 'trusted 127.0.0.1\nactivate\nwait 2500\nshot viewer %s\nclose\nwait 500\nquit\n' "$OUT/viewer-$theme.png" > "$T/viewer.txt"
  run "$T/viewer.txt" MIRROR_APPEARANCE=$theme MIRROR_DATADIR="$T/client" MIRROR_NO_BONJOUR=1

  # First launch: a new identity, nothing around
  printf 'activate\nwait 800\nexpect (empty state)\nshot connect %s\nquit\n' "$OUT/first-launch-$theme.png" > "$T/empty.txt"
  run "$T/empty.txt" MIRROR_APPEARANCE=$theme MIRROR_DATADIR="$T/fresh" MIRROR_NO_BONJOUR=1
done
ls -la "$OUT"
