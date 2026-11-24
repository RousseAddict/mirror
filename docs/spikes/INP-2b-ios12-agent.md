# INP-2b — iOS 12 input through a minimal SpringBoard agent (iPhone 5s, iOS 12.4.8)

> Date: 2026-11-24 · User go-ahead: Q21 ("yes go ahead, the 5s is free"); the user watched the
> phone during the run. Code: [`lab/agent/MirrorLabAgent.c`](../../lab/agent/MirrorLabAgent.c) (plain C
> dylib, no hooks, Substrate filter = SpringBoard only),
> [`lab/agent/agentctl.sh`](../../lab/agent/agentctl.sh) (install / command / uninstall on the device).
> Control channel: TCP 127.0.0.1:47123 with a random per-load token in a mobile-only 0600 file.
> **Fully removed afterwards (verified):** dylib and filter gone from `DynamicLibraries`, port
> closed, token deleted, SpringBoard running normally. Frames were checked visually, not archived.

## Verdict
✅ **Input on iOS 12 works when dispatched from inside SpringBoard**, the same
`IOHIDEventSystemClientDispatchEvent` calls that do nothing from a standalone daemon
(INP-1-2.md). This confirms D-19: iOS 12 needs a small SpringBoard agent; the daemon does
everything else.

| Test (agent in SpringBoard) | Result |
|---|---|
| **Home** (consumer 0x0C/0x40) with the real button sender `AppleM68Buttons` `0x1000001d3`, display **fully off** | ✅ **wakes the screen** (lock screen shows "90% Charged"; also seen by the user) |
| Home again on the lit lock screen ("Press home to open", no passcode) | ❌ doesn't open; the lock screen stays |
| **Swipe right** on the lock screen (drag 0.1→0.9, 300 ms, ~60 Hz moves) with the touchscreen sender `AppleMultitouchN1SPI` `0x10000025c` | ✅ **Today widgets opened** (unambiguous: Home alone never does this) |
| Swipe left with a dummy sender `0x1` | ✅ back to the lock screen, but **ambiguous**: a Home press preceded it, and that may have dismissed the widgets |
| `SBLockScreenManager unlockUIFromSource:0 withOptions:nil` (main thread) | ❌ no unlock on 12.4.8 with source 0 |
| Tap (down/up, no moves) | ✅ confirmed in session 2 (below) |

## Other findings
- **`SBSUndimScreen()` doesn't wake a fully-off iOS 12 screen** (black frames with a correctly
  entitled capture right after it). On iOS 12 the agent's Home press is the wake mechanism.
- **The iOS 12 lock screen turns itself off within a few seconds** if nothing happens. A remote
  session must chain wake → action quickly. The user saw early attempts wake, then go dark before
  the next command arrived. The mirror protocol should do this host-side: one `WAKE_AND_UNLOCK`
  intent, not a client round trip per step.
- **The touchscreen's sender ID can be read from the registry:** `AppleMultitouchN1SPI` (it isn't an
  `IOHIDEventService` on 12; `hidtest services AppleMultitouchN1SPI` finds it). There's no need
  to wait for a real touch as ZXTouch does.
- `sbreload` on iOS 12 also restarts **backboardd**. Respring took about 1–10 s. **Four resprings**
  happened (install, two reinstalls to add commands, uninstall), not the two announced: the
  agent needed `home <sender>`, `drag` and `unlock` added during the test.
- **Lab slip:** `lab/run.sh push` overwrote the `ldid`-entitled `shot`, so three frames were black
  for that reason, not because of the screen. `push` now re-applies the entitlements on the 5s
  automatically.

## Session 2 (same day): INP-8c unlock + INP-2d taps, ✅
User go-ahead: "go ahead with the unlock and tap tests on the 5s". Exactly **two resprings**
(load, unload), as announced. Agent v4 adds `state` (`-[SBLockScreenManager isUILocked]`),
`coversheet`, `attempt` and `unlock N`, all run synchronously on SpringBoard's main thread and
replying with the resulting lock state. Script: [`lab/agent/unlocktest.sh`](../../lab/agent/unlocktest.sh)
(stops at the first method that unlocks). Raw: `raw/out-unlocktest-5s.txt`.

| Step (all from the agent, chained on-device) | Result |
|---|---|
| Home (wake) → `state` | `locked=1` (lock screen) |
| **`-[SBCoverSheetPresentationManager setCoverSheetPresented:NO animated:YES withCompletion:nil]`** | ✅ **`locked=0`, home screen shown**. The first method tried, so `attemptUnlockWithPasscode:` and `unlockUIFromSource:N` weren't needed |
| Tap **"Details"** on a system alert ("Software Update: iOS 12.5.8 … Install Now / Later / Details") | ✅ Settings › Software Update opened ("Checking for Update…"). The tap point was measured to stay ~140 px clear of "Install Now"; nothing else was tapped there |
| Home (from inside Settings) | ✅ home screen |
| Tap the Clock icon | ✅ Clock opened |
| Tap the Stopwatch tab (in-app) | ✅ Stopwatch selected |
| Home | ✅ home screen, `locked=0` |

⇒ **iOS 12 input is complete through the agent**: wake, unlock (no passcode), taps on icons, taps
inside apps, taps on system alerts, swipes, Home from anywhere.
**Not a passcode bypass:** this device has no passcode. With one, dismissing the cover sheet is
expected to show the keypad, and the remote user types the code with taps (INP-8d, untested).

⚠️ **Design note:** a remote controller can tap system alerts, including ones like "Install
Now" for an iOS update, which would remove the jailbreak. That's inherent to full control. The
client UI could flag known-dangerous system alerts and require a confirmation before forwarding
a tap inside them (a later nice-to-have).

## Consequences
- **iOS 12 host input = SpringBoard agent** (C, ~250 lines, no hooks, fail-closed, local channel
  with a token). `mirrord` keeps capture, network, policy and the kill switch. The agent is
  removed by the kill switch (`host-kill-switch.md` G6) and goes inert without the daemon.
- **Unlock without a passcode on iOS 12 = dismiss the cover sheet** from the agent (session 2).
  The host intent `WAKE_AND_SHOW_HOME` = agent Home (wake) → `setCoverSheetPresented:NO`, run
  back to back. With a passcode: keypad taps (INP-8d).
- **iOS 6** needs no agent (INP-1-2). **iOS 7/8** is still unmeasured.
