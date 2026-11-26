# Phase 0 spike results

One file per spike or spike group: setup, raw output (in `raw/`), verdict and design
consequences. The probes live in [`../../lab/`](../../lab/). `lab/run.sh build|push|run|fetch|clean`
builds on SERV2 (armv7, min iOS 6) and runs on the lab device over SSH.
Devices:
- **iPhone 4S**, iOS 6.1.3, over Wi-Fi (default).
- **iPhone 5s**, iOS 12.4.8 checkra1n, over USB: `DEV=5s DEV_SSH_PORT=44 lab/run.sh …`, which
  starts `iproxy`. The lab dir is `/usr/local/mirror-lab` because iOS 12 forbids exec from
  `/var/tmp`.

| Spike | Device | Date | Result | File |
|---|---|---|---|---|
| **Phase 5: Mac client spike** | this Mac + 4S (view only) | 2026-11-26 | ✅ AppKit app on the unchanged core: PIN pairing, screen in a window (pixel-exact at 2×), click/drag/wheel → touch, typing via the Cocoa text system (é, emoji, \b \n \t), ⌘V paste, Home/Unlock/keyframe, all checked against `mirror-cli`'s host by a `--selftest` script; 4S screen viewed. Intel-only, macOS 11+ for now (Homebrew static OpenSSL); input on real phones left to the user | [P5-mac-spike.md](P5-mac-spike.md) |
| **INP-8d passcode unlock + INP-6b typing across apps** | 5s (passcode) + 4S | 2026-11-25 | ✅ Unlock on a passcode 5s shows the keypad, 4 keypad taps unlock. Found and fixed: cover-sheet dismiss **crashed SpringBoard** on a passcode device (→ Safe Mode; now Home → keypad), `mirrord` couldn't read the lock state on 12, return ignored in text fields, iOS 6 text went to the wrong responder, a dead SpringBoard entry swallowed text after a respring. ⚠️ iOS 6 web pages that submit on an Enter key event; ⚠️ saved hosts by `.local` name unreachable while the 5s dozes. 5s: 1 crash + 4 resprings; 4S: 3 resprings | [P3-passcode-typing.md](P3-passcode-typing.md) |
| **Phase 3 UI (icons + full-screen viewer)** | 4S + 5s | 2026-11-25 | ✅ Phosphor icons in toolbar, tabs, rows; full screen with floating button on iOS 6 and 12. Fixed on iOS 6: tab icons black (private `setSelectedImage:` answers `respondsToSelector:`), black nav-bar close, cut switch labels; strip button under the floating button. 5 reinstalls, no respring | [P3-ui-icons.md](P3-ui-icons.md) |
| **Phase 3 round 2 (typing, viewer, reconnect, app flows, KS-4/5)** | 4S + 5s | 2026-11-24 | ✅ Unicode typing via in-app agent (HID keyboard ❌ on iOS 6); zoom; stats; auto-reconnect; password/revoke/audit through the UI; INP-8b ✅; KS-4 hang found and fixed (timeouts + reaper job); KS-5 ✅; update race fixed. 1 respring (5s). Phase 4 ⛔ no SSH | [P3-text.md](P3-text.md) |
| **Phase 3 app (kill switch + client + host)** | 4S + 5s | 2026-11-24 | ✅ app ON/OFF verified on iOS 6 and 12; 4S reboot → job back idle; client both directions (iOS 6↔12). Found and fixed: container sandbox by path (→ permanent flag-gated job + boot marker), iOS 12 `no-sandbox` entitlement, UISwitch spurious `.valueChanged` (host turned itself off), arm64 SDK 6.0 legacy-UI mode, session-start Home press. 1 reboot (4S), 1 respring (5s) | [P3-app-host.md](P3-app-host.md) |
| DEV-0 recon | 4S | 2026-11-24 | ✅ setuid OK in bundle; Flipswitch/libstatusbar/RocketBootstrap/SafeMode present; no Activator | [DEV-0-recon.md](DEV-0-recon.md) |
| DEV-0 recon | 5s (USB) | 2026-11-24 | ✅ iOS 12.4.8 **checkra1n**; `nosuid` mounts; launchd 2; no Flipswitch/Activator; sibling IPAs installed | [IOS12-5s.md](IOS12-5s.md) |
| CAP-1 symbols | 5s | 2026-11-24 | ✅ 61/69; no `GetDirtyFrameCount`, no MobileInstallation, no `UIGetScreenImage` | [IOS12-5s.md](IOS12-5s.md) |
| CAP-2 capture | 5s | 2026-11-24 | ✅ **with `com.apple.QuartzCore.global-capture` only**; black without it; ~13 ms/frame | [IOS12-5s.md](IOS12-5s.md) |
| NET-1/NET-3 | 5s (A7) | 2026-11-24 | ✅ ChaCha 113 MB/s vs AES-GCM 48 → ChaCha first everywhere; Argon2id 0.1 s | [IOS12-5s.md](IOS12-5s.md) |
| PKG-2 setuid/exec | 5s | 2026-11-24 | ✅ setuid honoured in `/usr` and `containers/Bundle` despite `nosuid`; ❌ **no exec from `/var/tmp`** | [IOS12-5s.md](IOS12-5s.md) |
| KS-1 launchd | 5s | 2026-11-24 | ✅ same behaviour as iOS 6 (PathState, remove/unload); job shell ignored SIGTERM | [IOS12-5s.md](IOS12-5s.md) |
| **INP-1/2 HID-direct** | **4S** | 2026-11-24 | ✅ **Home, tap, swipe, in-app tap from a plain root CLI**: no tweak, no entitlement, no sender ID | [INP-1-2.md](INP-1-2.md) |
| INP-1/2 HID-direct | 5s | 2026-11-24 | ❌ no effect: unsigned, HID entitlements, real sender IDs, client types 0–4, BKS routing all tried → iOS 12 needs a SpringBoard agent | [INP-1-2.md](INP-1-2.md) |
| **INP-2b SpringBoard agent** | 5s | 2026-11-24 | ✅ **from inside SpringBoard: Home wakes a fully-off screen; a swipe opens the Today view** (real touchscreen sender `0x10000025c`). ❌ "press home to open" and `unlockUIFromSource:0` don't unlock. Agent fully removed afterwards | [INP-2b-ios12-agent.md](INP-2b-ios12-agent.md) |
| **INP-8c unlock + INP-2d taps** | 5s | 2026-11-24 | ✅ **unlock (no passcode) by dismissing the cover sheet** (`SBCoverSheetPresentationManager`); taps on icons, in-app tabs and a system alert button; Home from apps. Two resprings, agent removed | [INP-2b-ios12-agent.md](INP-2b-ios12-agent.md) |
| **Phase 2 host engine** | 4S host / 5s host | 2026-11-24 | ✅ 2a iOS 6 + 2b iOS 12 end to end over Wi-Fi (pair, view, tap, Home, wake+unlock, trusted reconnect, kill switch verified); fixed iOS 12 jetsam 7 MB limit + in-place re-sign kill | [P2-host.md](P2-host.md) |
| **NET-2 + libmirror on device** | 4S + 5s | 2026-11-24 | ✅ test suite passes on iOS 6 armv7 and iOS 12 arm64; real Wi-Fi session 5s→4S: PIN pairing 1.1 s, trusted reconnect 35 ms, frames decoded correctly | [NET-2.md](NET-2.md) |
| CAP-2b surface type | 4S | 2026-11-24 | ⚠️ iOS 6 capture needs a **global** IOSurface (private = black); iOS 12 works with private | [INP-1-2.md](INP-1-2.md) |
| INP-8b wake from off | 4S | 2026-11-24 | ❓ inconclusive (earlier black frames were the private-surface bug) | [INP-1-2.md](INP-1-2.md) |
| CAP-1 symbols | 4S | 2026-11-24 | ✅ 61/69. CARS, IOSurfaceAccelerator (inside IOSurface), IOMFB, GS*, IOHID*, VideoToolbox, MediaRemote, AXRuntime, SBS* present; no `GetDirtyFrameCount`, no BKSHID* | [CAP-1.md](CAP-1.md) |
| CAP-2 capture | 4S | 2026-11-24 | ✅ real frames from a root CLI; ~26 ms/frame (38 fps ceiling); black when screen off | [CAP-2.md](CAP-2.md) |
| CAP-4 diff (partial) | 4S | 2026-11-24 | ✅ 9 ms full 64×64 compare; idle lock screen 1–4/150 dirty tiles | [CAP-2.md](CAP-2.md) |
| ENC-1 encode (partial) | 4S | 2026-11-24 | ✅ JPEG q0.5 full frame 42 ms/120 KB; zlib unusable on photo-like content | [CAP-2.md](CAP-2.md) |
| INP-8 wake (partial) | 4S | 2026-11-24 | ✅ `SBSUndimScreen()` from root wakes the display | [CAP-2.md](CAP-2.md) |
| KS-1 launchd | 4S | 2026-11-24 | ✅ PathState honoured; `/var/run` jobs; plist delete alone ≠ stop | [KS-1.md](KS-1.md) |
| NET-1 AEAD | 4S | 2026-11-24 | ✅ ChaCha20-Poly1305 29 MB/s vs AES-GCM 7 MB/s → ChaCha first | [NET-1-NET-3.md](NET-1-NET-3.md) |
| NET-3 SRP/Argon2 | 4S | 2026-11-24 | ✅ SRP-3072 < 0.1 s/side; Argon2id 16 MiB t=2 = 0.82 s | [NET-1-NET-3.md](NET-1-NET-3.md) |

## Next
- **5s, needs a go-ahead (passcode / agent work):** INP-8d (unlock with a passcode), INP-6 (text
  entry).
- **4S:** done (INP-8b, KS-4, KS-5 in P3-text.md).
- **Phase 4:** iPhone 5 / iOS 7 and iPad mini / iOS 8 need SSH (they'd also check the armv7
  legacy-UI look, D-23).
- **Lab tools added in Phase 3:** `lab/ipainst` (install an IPA through installd on iOS 8+,
  needs AppSync), `lab/agentdrv` (drive the iOS 12 agent while the host is off), `lab/front`
  (frontmost app + its sockets), `hidtest key|type|pinch|lock`, `mirror-cli -text -stats`.
