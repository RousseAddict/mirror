# Phase 2 — host engine on real hardware (2a: iOS 6 4S, 2b: iOS 12 5s)

> Date: 2026-11-24 · Code: `host/mirrord/`, `host/mirrorctl/mirrorctl.c`, `host/agent/MirrorInput.c`,
> `host/layout/` · Build: `./build.sh native host` · Client used: `tools/mirror-cli` on the *other*
> phone over Wi-Fi · Raw: `raw/out-p2a-session1.txt`, `raw/out-p2b-session1.txt`

## 2a — iPhone 4S (iOS 6.1.3) as host, 5s as client ✅
| Step | Result |
|---|---|
| `mirrorctl on` (hash check of `mirrord` → launchd job in `/var/run/mirror/`) | ✅ daemon up: 640×960, global surface, HID direct, Bonjour registered |
| `mirrorctl api pair-open` | ✅ PIN shown, 120 s window |
| 5s pairs with the PIN over Wi-Fi | ✅ GRANTED in 0.69 s, first keyframe at 0.97 s |
| Wake + show-home intent → tap → screen | ✅ the tap opened the app at that position (VNC Viewer on page 2), frames show it live |
| Trusted reconnect + Home | ✅ 0.54 s, back to the home screen |
| `mirrorctl off` | ✅ `ok off verified process=0 plist=0 port=0 api=0` |

## 2b — iPhone 5s (iOS 12.4.8, checkra1n) as host, 4S as client ✅ (iOS 6 controlling iOS 12)
| Step | Result |
|---|---|
| `mirrorctl agent-install` + respring | ✅ `MirrorInput` agent connected to `mirrord` 2 s after the respring |
| `mirrorctl on` | ✅ 640×1136, **private** surface, entitlements from `codesign --entitlements` at build time work (no `ldid` needed) |
| First session | ❌→✅ **jetsam killed mirrord at session start** ("InactiveHard 7 MB"). Fix: `mirrord` lifts its own limit with `memorystatus_control` (HWM −1, memlimit 256 MB) → both calls return 0 |
| 4S pairs (PIN), then trusted reconnects | ✅ 0.38–0.45 s to GRANTED |
| Wake + show-home intent (agent: Home → dismiss cover sheet) | ✅ the 5s woke and showed its home screen on the 4S |
| Tap the Clock icon (agent) | ✅ Clock opened |
| Home (agent) | ✅ |
| `mirrorctl off` | ✅ verified; audit log has every session start/end with client fp, IP, method, role |

## Lessons (also in CLAUDE.md)
- **iOS 12 jetsam limits launchd daemons to ~7 MB by default.** Any capture daemon must raise its
  limit first thing.
- **Never overwrite a signed binary in place on iOS 12** (same inode → the cached signature no longer
  matches → SIGKILL at exec). Delete, then copy. `lab/run.sh push` does that now. The app install
  path (`ipainstaller`) writes new files, so it's unaffected.
- The agent stays installed (inert: it never listens, and connects out only when `mirrord`'s token
  file exists, which `mirrord` now deletes on shutdown). Removing it needs `mirrorctl agent-remove`
  + a respring.
- `launchctl remove` noise ("No such process") was harmless; mirrorctl now silences children.

## Not yet covered by 2a/2b (carried to Phase 3)
Kill switch during a live session (KS-3), frozen daemon (KS-4), app deleted while ON (KS-5),
10-minute endurance, fps under motion, passcode unlock (INP-8d), text entry (INP-6).
