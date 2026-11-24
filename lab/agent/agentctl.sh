#!/bin/bash
# agentctl.sh — run as root ON THE DEVICE (iOS 12 lab only). Installs / drives / removes
# MirrorLabAgent in SpringBoard.
#   agentctl.sh install     copy dylib+filter into DynamicLibraries, respring, wait for the agent
#   agentctl.sh cmd ...     send "<token> ..." to the agent (ping | home | tap X Y)
#   agentctl.sh uninstall   remove dylib+filter+token, respring, verify the port is closed
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
DL=/Library/MobileSubstrate/DynamicLibraries
TOKEN=/var/mobile/Library/mirror-lab-agent.token

send() {
  [ -r "$TOKEN" ] || { echo "no token file"; return 1; }
  exec 3<>/dev/tcp/127.0.0.1/47123 2>/dev/null || { echo "agent not listening"; return 1; }
  printf '%s %s\n' "$(cat "$TOKEN")" "$*" >&3
  read -r -t 5 reply <&3
  exec 3<&-
  echo "${reply:-no reply}"
}

case "${1:-}" in
install)
  rm -f /var/mobile/Library/mirror-lab-agent.disabled "$TOKEN"
  cp "$HERE/MirrorLabAgent.dylib" "$HERE/MirrorLabAgent.plist" "$DL/"
  chown root:wheel "$DL/MirrorLabAgent.dylib" "$DL/MirrorLabAgent.plist"
  chmod 644 "$DL/MirrorLabAgent.dylib" "$DL/MirrorLabAgent.plist"
  ldid -S "$DL/MirrorLabAgent.dylib"
  echo "installed; respringing"; sbreload >/dev/null 2>&1 || killall -9 SpringBoard
  for i in $(seq 1 30); do sleep 1; r=$(send ping 2>/dev/null); case "$r" in ok*) echo "agent up after ${i}s: $r"; exit 0;; esac; done
  echo "agent did not come up in 30s"; exit 1 ;;
cmd)
  shift; send "$@" ;;
uninstall)
  rm -f "$DL/MirrorLabAgent.dylib" "$DL/MirrorLabAgent.plist" "$TOKEN"
  echo "removed; respringing"; sbreload >/dev/null 2>&1 || killall -9 SpringBoard
  sleep 8
  (exec 3<>/dev/tcp/127.0.0.1/47123) 2>/dev/null && echo "WARNING: port still open" || echo "port 47123 closed"
  ls "$DL" | grep -c MirrorLabAgent ;;
*) sed -n '2,7p' "$0"; exit 1 ;;
esac
