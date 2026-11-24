# KS-1 — launchd behaviour for the kill switch (iPhone 4S, iOS 6.1.3)

> Date: 2026-11-24 · Script: [`lab/kstest.sh`](../../lab/kstest.sh) · Raw:
> [`raw/out-kstest-4s.txt`](raw/out-kstest-4s.txt) · A harmless temporary job
> (`/bin/sh` sleep loop) loaded from `/var/run/mirror-lab`, fully removed afterwards (verified).

## Verdict
✅ Every launchd behaviour the kill-switch design (D-15, `host-kill-switch.md`) relies on works on
iOS 6.1.3.

| Step | Expected | Observed |
|---|---|---|
| Load a job from **`/var/run/…`** (not `/Library/LaunchDaemons`) | runs | ✅ pid 4156 |
| Kill it while the PathState flag file exists | launchd restarts it | ✅ new pid 4169 |
| Remove the flag, kill it | **not** restarted | ✅ `-  -15  label` (loaded, not running) |
| Recreate the flag | launchd starts it again | ✅ pid 4186 |
| **Delete the plist while loaded** | ? | ⚠️ **the job keeps running**: launchd holds the config in memory |
| `launchctl remove <label>` | job + process gone | ✅ |
| `launchctl unload <plist>` | job + process gone | ✅ |
| Cleanup | nothing left | ✅ `/var/run/mirror-lab` removed, 0 jobs |
| `/var/run` contents vs boot time (boot 2026-11-13 13:08) | cleared at boot? | ✅ consistent: every entry is dated at boot or later |

## Consequences
- **`KeepAlive.PathState` is honoured** on iOS 6 launchd, so the job template can use
  `PathState` on the bundle's `mirrord`: deleting the app stops respawns.
- **Deleting the plist alone doesn't stop the daemon.** `mirrorctl off` must `launchctl remove`
  or `unload` (then delete), and the daemon's own "is my plist still there?" self-check (every
  10 s) is a necessary second layer, not an optional one.
- **Session-only ON from `/var/run`** works, and `/var/run` looks cleared at boot, so the default
  "host off after reboot" (Q18) needs no extra code. A real reboot test is left for later.
- iOS 6 `launchctl` has `load/unload/remove/list` (no `bootout`). The iOS 12 syntax needs its own
  check (Phase 4).
