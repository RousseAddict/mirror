# iOS 12 batch — iPhone 5s (iOS 12.4.8, checkra1n) over USB

> Date: 2026-11-24 · Device connected by USB by the user; reached with `iproxy 2222:44`
> (checkra1n's `dropbear_2020.81` on device port 44; port 22 has no sshd), root password stock.
> Lab dir `/usr/local/mirror-lab` (see the exec finding below); everything removed afterwards
> (verified). Raw outputs: `raw/out-*-5s*.txt`. Covers DEV-0, CAP-1, CAP-2, NET-1/3, PKG-2 and
> KS-1 for iOS 12. **The phone was in active use, so no input was injected.**

## Device facts (DEV-0)
| Item | Result |
|---|---|
| Model / OS | `iPhone6,1`, **iOS 12.4.8** (16G201), Darwin 18.7.0, arm64. ⚠️ Not the 12.5.8 / Amethyst device described in `../ios12-revival`: this one is jailbroken with **checkra1n** (`kjc.loader` installed), which is **semi-tethered** (re-run from a computer after every reboot) |
| Jailbreak bootstrap | Cydia (Elucubratus), `apt`, `dpkg`, CydiaSubstrate (6 tweaks), Filza (+ helper and WebDAV LaunchDaemons) |
| Tools | `launchctl` (**launchd 2**: `bootstrap`, `bootout`, `enable`, `disable`, `kickstart`, plus legacy `load`, `unload`, `remove`, `list`), `ldid`, `uiopen`, `uicache`, `sbreload`, `ldrestart`, `su`, `ps`, `killall`. **Absent:** `awk`, `switch` (Flipswitch), `activator`, `ipainstaller`, `appinst` |
| Mounts | `/` apfs **nosuid** (union over a read-only `/dev/md0`), `/private/var` apfs **nodev, nosuid**, `/binpack` (checkra1n) |
| Sibling apps already installed | `oldpipe`, `reddiold` (system apps in `/Applications`), `jellyold` (user app). **The family's IPAs already run on this iOS 12 arm64 device.** |
| Frameworks | IOSurface (private **and** public), **IOSurfaceAccelerator.framework** (separate on 12), IOMobileFramebuffer, MediaRemote, GraphicsServices, BackBoardServices, AXRuntime, VideoToolbox (public) |

## ⚠️ Exec location policy (new, important)
`dmesg`: `Sandbox: bash System Policy: deny(1) process-exec* /private/var/tmp/mirror-lab/capprobe …
killing capprobe`. On iOS 12 **no binary may be executed from `/private/var/tmp`**, even a copy of
`/bin/ls`, whatever its signature (`ldid -S` didn't help). Exec **is** allowed from the system
volume (`/usr/local/…`) and from `/private/var/containers/Bundle/…` (where IPA apps live).
⇒ `mirrord`/`mirrorctl` must run from the **app bundle** (or `/usr/…`), never from a temp or data
dir. `lab/run.sh` now uses `/usr/local/mirror-lab` for the 5s.

## CAP-1 — symbols on iOS 12.4.8 (61/69, raw `out-capprobe-5s.txt`)
Missing on 12: `CARenderServerRenderDisplayExcludeList`, **`CARenderServerGetDirtyFrameCount`**
(still absent on 12, so it's iOS 14+ as TrollVNC says), `UIGetScreenImage`,
`BKSHIDEventSendToProcess`, `BKSHIDEventGetBaseAttributes`, **`MobileInstallationLookup/Browse`**
(use `LSApplicationWorkspace`), `_AXUIElementCreateApplicationWithPresenterPid`,
`BKSHIDEventDigitizerAttributes` class.
Present beyond iOS 6: `CARenderServerCaptureDisplay`, `BKSHIDEventSendToFocusedProcess`,
`BKSHIDEventSetDigitizerInfo`, `AXElement` class, `SBSApplicationShortcutService`.
Everything else that iOS 6 has is still there: CARS, `GetFrameCounter`, IOSurfaceAccelerator,
IOMFB, GS*, IOHID*, SBS* incl. `SBSUndimScreen`, MediaRemote, VideoToolbox.

## CAP-2 — capture on iOS 12 needs one entitlement
| Binary | Non-black (screen on, same moment) |
|---|---|
| ad-hoc signed, no entitlements | **0.0%**, black (3 interleaved runs) |
| `ldid -S` with the full capture set (`lab/capture.entitlements`) | **98.3%**, real screen |
| only `com.apple.QuartzCore.secure-capture` | 0.0% |
| **only `com.apple.QuartzCore.global-capture`** | **98.3%** ✅ |
| only `com.apple.QuartzCore.secure-mode` | 0.0% |
| only `com.apple.QuartzCore.displayable-context` | 0.0% |
| only `platform-application` | 0.0% |

⇒ **`com.apple.QuartzCore.global-capture` is the required and sufficient entitlement for CARS
from a root process on iOS 12.4.8.** (Research had it only as an unverified 2015 forum guess.)
`secure-capture` may still matter for secure layers such as password fields and DRM; that's
for CAP-5. The captured frame was the live Settings screen, correct colours and orientation
(not archived: the phone was in personal use).

Timings (640×1136, 2.9 MB/frame, entitled): render 5.6 ms, lock+copy 5.9 ms, 64×64 diff 1.7 ms →
**~13 ms/frame, ~76 fps ceiling** burst. At 10 fps: 21 ms/frame, 5% of one core. Idle screen
0–2 of 180 tiles dirty. JPEG q0.5 full frame 67 KB / 24 ms; **zlib L1 full frame 89 KB / 21 ms
on this UI content** (flat white Settings UI: zlib is competitive and lossless, unlike the 4S
wallpaper). That confirms the per-tile JPEG-vs-zlib choice. A half-size surface **crops** on 12
too. `SBSUndimScreen` exists and returns.

Kernel log, worth heeding: `Security: Process capbench creating global IOSurfaces accessible to any
other process`. The daemon must **not** set `IOSurfaceIsGlobal` (shot6's property). Use a private
surface, and share by ID only where needed.

## NET-1 / NET-3 on the A7 (raw `out-cryptobench-5s.txt`, same no-asm OpenSSL, arm64)
| | A7 (5s) | A5 (4S) |
|---|---|---|
| ChaCha20-Poly1305, 16 KiB | **113 MB/s** | 29 MB/s |
| AES-128-GCM, 16 KiB | 48 MB/s | 7 MB/s |
| SRP-3072 host / client | 21 / 25 ms | 81 / 99 ms |
| Argon2id 16 MiB t=2 | 105 ms | 818 ms |
| Ed25519 sign / verify | 1.0 / 0.5 ms | 3.8 / 2.0 ms |

⇒ **ChaCha first on every device** (no ARMv8 AES instructions in a no-asm build). The Argon2id
minimum (16 MiB, t=2) is set by the slowest device (0.8 s on A5, 0.1 s on A7).

## PKG-2 — setuid and exec locations on iOS 12 (raw `out-setuid-5s.txt`)
| Test | Result |
|---|---|
| setuid copy of `/usr/bin/id` on the system volume (`/usr/local`), run as `mobile` | ✅ `euid=0`: setuid **honoured despite the `nosuid` mount flag** |
| same binary in `/private/var/containers/Bundle/…`, run as root | ✅ exec allowed there |
| same, run as `mobile` | ✅ `euid=0`: setuid honoured there too |
| `/bin/su` | setuid root, works |

⇒ checkra1n ignores `nosuid`. **A setuid `mirrorctl` inside the IPA's bundle works on this iOS 12
device as far as the filesystem goes.** Still open (KS-2): whether a *sandboxed app* may spawn it,
and whether the child inherits the app sandbox. That needs a real app.

## KS-1 — launchd 2 on iOS 12 (raw `out-kstest-5s.txt`, `out-kstest-5s-kill.txt`)
| Step | Result |
|---|---|
| load from `/var/run/…` | ✅ |
| `kill -9` with flag present → restart | ✅ |
| flag removed + `kill -9` → no restart | ✅ (`- -9 label`) |
| flag recreated → start | ✅ |
| delete plist while loaded → still running | same as iOS 6: yes, so the self-check is needed |
| `launchctl remove <label>` / `unload <plist>` | ✅ job and process gone |
| Note | the test job's `/bin/sh` (bash) ignored a plain SIGTERM, so `kill` alone didn't stop it. `mirrord` must install its own SIGTERM handler (launchd sends SIGTERM on unload) |

⇒ The kill-switch mechanism works the same on iOS 6 and iOS 12; legacy `load/unload/remove`
works on both, so `mirrorctl` can use one code path.

## Not done on the 5s (needs your go-ahead: the phone was in use)
- **INP-1/INP-2:** Home press and a tap from a root daemon via `IOHIDEventSystemClientDispatchEvent`
  (with and without the HID entitlements in `lab/capture.entitlements`). This is the biggest
  remaining iOS 7+ question. It will visibly press Home / tap on the phone.
