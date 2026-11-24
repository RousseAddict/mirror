#!/bin/bash
# build.sh — drive the SERV2 build from this Mac (thin wrapper; the real work is tracked in
# scripts/*.sh so a clone can build without this file). Credentials: lab/.env (git-ignored).
#
#   ./build.sh native [core|host|all]   C parts for iOS → build/ios/ (libmirror.a, tools, host)
#   ./build.sh app [full|client] [ios6|ios8]   Swift app IPA(s) → build/ (Phase 3)
#   ./build.sh test                      macOS unit tests (local, no SERV2)
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/lab/.env"
SERV=srv-admin@192.168.0.101
RDIR=Documents/ios6-app/mirror
OPTS=(-o IdentitiesOnly=yes -o PubkeyAuthentication=no -o StrictHostKeyChecking=accept-new -o ConnectTimeout=15)

sync_up() {
  sshpass -p "$SERV_PASS" rsync -a --delete -e "ssh ${OPTS[*]}" \
    --exclude build/ --exclude ThirdParty/ --exclude lab/bin/ --exclude lab/.env --exclude '.git/' \
    --exclude 'core/build/' --exclude 'app/build/' \
    "$HERE/core" "$HERE/tools" "$HERE/host" "$HERE/scripts" "$HERE/app" "$SERV:$RDIR/" 2>/dev/null ||
  { sshpass -p "$SERV_PASS" ssh "${OPTS[@]}" "$SERV" "mkdir -p $RDIR" &&
    sshpass -p "$SERV_PASS" rsync -a --delete -e "ssh ${OPTS[*]}" --exclude build/ --exclude 'core/build/' \
      "$HERE/core" "$HERE/tools" "$HERE/host" "$HERE/scripts" "$HERE/app" "$SERV:$RDIR/"; }
}
remote() { sshpass -p "$SERV_PASS" ssh "${OPTS[@]}" "$SERV" "cd $RDIR && $*"; }
fetch() { mkdir -p "$HERE/$2"; sshpass -p "$SERV_PASS" rsync -a -e "ssh ${OPTS[*]}" "$SERV:$RDIR/$1" "$HERE/$2"; }

case "${1:-}" in
  native)
    sync_up
    remote "bash scripts/build-native.sh ${2:-all}"
    fetch "build/ios/" "build/ios/" ;;
  app)
    sync_up
    remote "bash scripts/build-app.sh ${2:-full}"
    fetch "build/ipa/" "build/ipa/" ;;
  test)
    make -C "$HERE/core" && "$HERE/core/build/test_core" ;;
  *) sed -n '2,9p' "$0"; exit 1 ;;
esac
