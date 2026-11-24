#!/bin/bash
# unlocktest.sh — INP-8c on iOS 12 (no passcode) through MirrorLabAgent, run ON THE DEVICE.
# Runs everything back to back (the iOS 12 lock screen goes dark within seconds) and stops at
# the first method after which SpringBoard reports isUILocked == NO.
cd "$(dirname "$0")"
A="./agentctl.sh cmd"
wake() { $A home 1000001d3 >/dev/null; sleep 0.3; }
done_if_unlocked() {  # $1 = method name, $2 = agent reply
  echo "$1 -> $2"
  case "$2" in *locked=0*) echo "UNLOCKED BY: $1"; sleep 0.8; ./shot u1-unlocked.png 640 1136 >/dev/null; exit 0;; esac
}
wake
echo "start: $($A state)"
./shot u0-locked.png 640 1136 >/dev/null
done_if_unlocked coversheet "$($A coversheet)"
wake; done_if_unlocked "attemptUnlockWithPasscode:\"\"" "$($A attempt)"
for s in $(seq 0 30); do
  [ $((s % 4)) -eq 0 ] && wake
  done_if_unlocked "unlockUIFromSource:$s" "$($A unlock $s)"
done
echo "NOT UNLOCKED"; ./shot u1-still-locked.png 640 1136 >/dev/null; exit 1
