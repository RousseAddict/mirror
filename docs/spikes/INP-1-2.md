# INP-1 / INP-2 (+ INP-7 partial) — Input injection from a standalone root process

> Date: 2026-11-24 · Probes: [`lab/hidtest.c`](../../lab/hidtest.c) (Home, tap, drag; GS or IOHID;
> sender IDs; HID client types; optional BKS routing), [`lab/shot.c`](../../lab/shot.c) (screenshot
> to verify each action) · User go-ahead: Q20 · **Nothing was injected into SpringBoard or
> backboardd**; probes were plain root CLIs. Both phones were cleaned afterwards. Frames were
> checked visually during the run and not archived (they showed the user's home screens).
> Raw: `raw/out-hidservices-{4s,5s}.txt`, `raw/out-hidtypes-5s.txt`.

## Verdict
| | iPhone 4S, iOS 6.1.3 | iPhone 5s, iOS 12.4.8 (checkra1n) |
|---|---|---|
| **Home** via `IOHIDEventSystemClientDispatchEvent` (consumer 0x0C/0x40) | ✅ **works**: page 1 → Spotlight, Spotlight → page 1, Clock → home screen | ❌ no effect |
| **Tap** (hand + finger digitizer event) | ✅ **works**: opened Clock from its icon; selected the Alarm tab inside Clock | ❌ no effect |
| **Drag / swipe** (16 ms moves) | ✅ **works**: home screen swiped to page 2 | not tried (taps failed) |
| Signing / entitlements needed | **none**: ad-hoc signed, root, no entitlements, no sender ID | tried with private HID entitlements (`lab/hid.entitlements`) → still ❌ |
| Home via `GSSendSystemEvent` (iOS 5/6 path) | inconclusive (see the measurement bug below) | n/a |

**iOS 6: a standalone root daemon can drive the whole UI** (buttons, taps, swipes, in-app taps)
through the IOHID event system, with **no tweak and no entitlement**. With CAP-2, that means
**capture + input on iOS 6 need no code inside SpringBoard or backboardd at all.**

## iOS 12: what was tried (all ❌)
| Variant | Result |
|---|---|
| Unsigned (ad-hoc), tap on Clock | no effect |
| `ldid -S` with `com.apple.private.hid.client.{admin,event-dispatch,event-filter,event-monitor,service-protected}`, `com.apple.private.hid.manager.client`, `com.apple.backboard.client`, `platform-application`, `no-sandbox` | no effect (Home or tap) |
| Sender ID = WebKit's `0x10000027F` | no effect |
| Sender ID = the **real** button service registry IDs (`AppleM68Buttons` `0x1000001d3`; the 5s touchscreen isn't an `IOHIDEventService`) | no effect |
| `IOHIDEventSystemClientCreateWithType` types 0–4 (admin, monitor, passive, rate-controlled, simple) | no effect (page-dot crop identical across all) |
| 0.5 s settle after client creation, 1 s before exit | no effect |
| `BKSHIDEventSendToFocusedProcess` | throws `NSInvalidArgumentException` (nil in a dictionary) without digitizer info; with neutral `BKSHIDEventSetDigitizerInfo(…, 0, …)` it runs but has no effect |

No sandbox or HID denial appeared in `dmesg`. The events seem to be accepted and then not
routed. That fits the prior art: on iOS 11–14 ZXTouch had to dispatch **from inside
SpringBoard**, and TrollVNC's standalone daemon is iOS 14+ only. **iOS 12 needs an in-process
agent** (SpringBoard tweak, ZXTouch pattern, research/02 §6.3). Running it requires injecting a
dylib into SpringBoard, which needs the user's go-ahead (Q21).

## Side findings
- **iOS 6 capture needs a *global* IOSurface.** `shot` first used a private surface (per D-18) and
  got pure black on the 4S while `capbench` (global surface) got 97.9% non-black at the same
  moment. On iOS 12 private works, and the kernel warns about global surfaces. `shot` now sets
  `IOSurfaceIsGlobal` only when `kCFCoreFoundationVersionNumber < 800`. ⇒ **D-18 is per-version.**
- **Measurement bug, corrected:** four 4S screenshots taken *before* the fix were black because of
  the private surface, not because the screen was off. So "`SBSUndimScreen`, `gshome` and IOHID
  Home don't wake a sleeping 4S" is **not established**. Wake-from-off on iOS 6 is
  **inconclusive** and must be re-tested (INP-8b). (Earlier in the day `SBSUndimScreen` did
  produce a live lock screen in CAP-2.)
- Whole-screen comparisons give false "changed" results: the iOS 12 Clock icon is live (its
  second hand moves). Compare a stable crop (page dots) instead.
- HID service sender IDs: 4S buttons `AppleM68Buttons` = `0x10000017d`; 5s = `0x1000001d3`.
  `0x10000027F` (WebKit's constant) is a PMU voltage sensor on the 4S, so it's meaningless there.

## Consequences
- **Input backend, iOS 6:** HID-direct from `mirrord` (`IOHIDEventSystemClientDispatchEvent`). No
  agent. The backboardd agent planned for iOS 6 (INP-3) is **no longer needed**.
- **Input backend, iOS 12:** a minimal **SpringBoard agent** that receives input commands from
  `mirrord` over local IPC and dispatches them in-process (ZXTouch-style). It must be C/ObjC,
  fail-closed and tiny (D-3). Next spike: INP-2b on the 5s (needs go-ahead).
- **iOS 7/8:** unknown. Can a daemon dispatch there (closer to iOS 6) or not (like 12)? Test when an
  iOS 7/8 device is reachable over SSH.
