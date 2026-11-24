#!/bin/sh
# kstest.sh — Phase 0 spike KS-1: how launchd behaves for the kill-switch design.
# Loads a HARMLESS temporary job (a shell that sleeps) from /var/run, exercises
# KeepAlive/PathState, unload, plist deletion and `launchctl remove`, then removes
# everything. Run as root on the device. No reboot, no SpringBoard/backboardd changes.
D=/var/run/mirror-lab
L=rousseaddict.mirror.kstest
P=$D/$L.plist
F=$D/enabled

say() { echo "--- $*"; }
job() { launchctl list | grep "$L" || echo "(no job)"; }
procs() { ps ax | grep "mirror-kstest" | grep -v grep || echo "(no process)"; }
pid_of() { launchctl list | grep "$L" | cut -f1; }   # no awk on the iOS 12 device

SLEEP=$(command -v sleep)
[ -z "$SLEEP" ] && { echo "no sleep binary"; exit 1; }

mkdir -p $D
write_plist() {
cat > $P <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>Label</key><string>$L</string>
  <key>ProgramArguments</key><array>
    <string>/bin/sh</string><string>-c</string>
    <string>while :; do $SLEEP 5; done # mirror-kstest</string>
  </array>
  <key>KeepAlive</key><dict><key>PathState</key><dict><key>$F</key><true/></dict></dict>
  <key>ThrottleInterval</key><integer>1</integer>
</dict></plist>
EOF
}

say "env"; echo "boottime: $(sysctl -n kern.boottime)"; echo "now: $(date)"
say "/var/run contents (mtimes vs boot time: is it cleared at boot?)"; ls -la /var/run | head -20

say "1. flag present, load"; write_plist; touch $F; launchctl load $P; sleep 3; job; procs
P1=$(pid_of)
say "2. kill pid $P1 with flag present -> expect restart"; kill $P1 2>/dev/null; sleep 4; job
P2=$(pid_of)
say "3. remove flag, kill pid $P2 -> expect NO restart (PathState false)"; rm -f $F; kill $P2 2>/dev/null; sleep 4; job; procs
say "4. recreate flag -> expect start (PathState true)"; touch $F; sleep 4; job
say "5. delete plist while loaded -> is the job still loaded?"; rm -f $P; sleep 2; job
say "6. launchctl remove by label"; launchctl remove $L; sleep 3; job; procs
say "7. load again, then 'launchctl unload <plist>'"; write_plist; launchctl load $P; sleep 3; job; launchctl unload $P; sleep 3; job; procs
say "cleanup"; rm -rf $D; launchctl list | grep -c "$L"; ls -d $D 2>/dev/null || echo "$D removed"
say "done"
