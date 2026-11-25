# Phase 3, round 2: typing, viewer, reconnect, app flows, kill-switch edge cases

> Date: 2026-11-24 (evening) · Devices: iPhone 4S iOS 6.1.3 (Wi-Fi), iPhone 5s iOS 12.4.8 (USB)
> · Device actions: **1 respring of the 5s** (new agent; approved), several app reinstalls.
> No reboot. Screenshots `lab/out/u*`–`z*`, `off*`, `q*`, `w*`, `x*`, `y*`.

## Verdict

| Item | 4S / iOS 6 | 5s / iOS 12 |
|---|---|---|
| Remote typing, any Unicode ("Hé, ça va? ü€😀", backspace, return) | ✅ | ✅ |
| Typing from the app's own keyboard (viewer "Type") | ✅ 4S client → 5s host | (same code) |
| Pinch/pan zoom in the viewer, taps mapped correctly while zoomed | ✅ (2.6×, tap hit the zoomed button) | (same code) |
| Stats line (fps · KB/s · ping) | ✅ | ✅ |
| Auto-reconnect after a stalled link | ✅ 4S client: stall seen after 6 s, back 0.1 s after the host resumed | (same code) |
| Host password: generate in the host app → login from the client app | ✅ 4S host (`via=password`) | ✅ 5s client |
| Trusted list, revoke, "Not trusted anymore → Pair again", audit log, remove password | ✅ 4S host | ✅ 5s client |
| INP-8b: a new session wakes a fully-off screen | ✅ (`SBSUndimScreen`) | ✅ (agent Home, D-24) |
| KS-4: hung (SIGSTOP) daemon, OFF from the sandboxed helper | ✅ 4–5 s, both kill paths | (helper unsandboxed) |
| KS-5: delete the app while ON | ✅ stopped 2 s later, flags lowered, not restarted | — |
| App update while ON, then setup + ON at once | ❌ → ✅ (update handover) | ❌ → ✅ |
| Phase 4 (iPhone 5 / iPad mini) | ⛔ no SSH on the LAN | — |

## 1. Typing: why an in-app agent

`hidtest key/type` (hardware-keyboard events, page 0x07) from a root process reach **nothing**
on iOS 6: no sender ID (none, `deface`, `AppleM68Buttons`) and no client type (0–4) worked,
although taps from the same process do. There is no keyboard HID service on the 4S, and HID
couldn't type accents anyway (the 4S keyboard is French).

So `MirrorInput.dylib` is now loaded into **every UIKit app** (filter `com.apple.UIKit`, fat
armv7 + arm64) and gets a text role. It inserts with the public `UIKeyInput` protocol
(`insertText:`, `deleteBackward`) on the key window's first responder, or falls back to
`UIKeyboardImpl.activeInstance.delegate`. Any Unicode works, emoji included.

Trust model (D-25):
- Agents connect **out** to **127.0.0.1:959**. Only root can listen below 1024, so the agent
  knows it's mirrord. Agents never listen.
- Hello `hello-text <pid>[ sb]`. mirrord checks with `proc_pidinfo/proc_pidfdinfo` that the
  pid owns that very socket. The macOS SDK's `libproc.h`/`sys/proc_info.h` are copied at build
  time (`build/compat`, not committed); the functions exist on iOS 6 and 12 (`lab/front`).
- Text goes only to the **frontmost app's** agent. On iOS 6 the frontmost app comes from
  `SBSCopyFrontmostApplicationDisplayIdentifier` in mirrord. On iOS 12 that returns nothing in a
  daemon, so the SpringBoard agent answers `f` → `F <pid>` (`_accessibilityFrontMostApplication`).
- Agents connect only when kicked: app activation or the Darwin notification
  `rousseaddict.mirror.textagent` (posted when mirrord starts). No polling.

Measured: as soon as the app launched, its agent was connected; mirror-cli `-text` typed
"Hé, ça va? 123", 3 backspaces, then "ü€😀" into an alert's text field on both phones.

## 2. Viewer
- **Zoom:** two-finger pinch/pan zooms locally (1–4×), and a two-finger double tap resets it.
  The first finger is held back 120 ms so a second finger can turn the gesture local; quick taps
  are sent as down+up on release. The zoom is a transform on the screen view, and
  `location(in:)` ignores it, so the mapping stays exact. Verified: at 2.6× a tap on the zoomed
  "Cancel" dismissed the 5s alert.
- **Type:** a hidden `UITextField` whose delegate forwards every change (a zero-width sentinel
  keeps backspace reported; autocorrect and autocapitalisation off). The keyboard pushes the
  picture and toolbar up.
- **Stats line:** `fps · KB/s · ping ms · zoom`.
- The toolbar labels overflowed on iOS 6 ("HomeLockVol−Vol+UnlockType"), so they're now
  "Home Lock V− V+ Unlock Type".

## 3. Liveness, reconnect, latency
- The core already pinged. It's now 2 s, with drop after 8 s (client) / 10 s (host), previously
  5/20/30 s.
- **Bug found:** the RTT was never shown, because `tlv_get_u64` returns **1** on success and
  the code tested 0. A regression test now runs a session longer than one ping interval.
- **Auto-reconnect** to saved hosts after "connection lost" or "host stopped responding": every
  2 s for 45 s. It stops on a host-key change or a revoke, and isn't attempted after BYE.
- **Wi-Fi drop simulation:** `ifconfig en0 down` has **no effect on iOS 12** (the interface stays
  UP). So the 5s's mirrord was frozen with SIGSTOP for 14 s instead. The 4S viewer showed
  "reconnecting…" at +6 s and was back at 19:05:51.9, 0.1 s after the host resumed.
- **Latency** (mirror-cli `-stats`, ping RTT once per second, 20 s):

| Direction | Link | RTT samples (ms) |
|---|---|---|
| 5s → 4S host | video flowing (151 frames) | 5–20, one 116 |
| 4S → 5s host | idle (1 frame), 2 s pings | 18 … 1772, median ~250 |
| 4S → 5s host | after a tap, warm pings | 30–190, median 88, one 1425 at the end |

  Idle links pay an 802.11 power-save wake-up. Now the client pings every 250 ms for 10 s after
  any input (D-27). The 03/S6 target (touch p95 ≤ 80 ms) is met while traffic flows, not yet on
  the 4S's idle radio.
- **Backpressure (03/S7):** the host keeps ≤ 2 un-ACKed frames, and newer screen state replaces
  older. On the 4S client the frame rate drops by itself (5–6 fps at 66–176 KB/s viewing the
  5s). A throttled-link test needs a link shaper we don't have on the phones; not run.

## 4. App flows (host and client UI, both phones)
- 4S host: This device → Password → **Generate** → shown once (a 10-character lab-only
  password, removed afterwards).
- 5s client: Connect by address → 192.168.0.40 → Host password → typed → Connect once. The
  viewer opened; the host audit log says `via=password`; the host app shows "A remote session
  is active: pairing and password changes are locked".
- 4S host: Trusted devices → "iPhone (2)" → Revoke. The 5s client's saved-host tap then gets
  **"Not trusted anymore → Pair"**. Pair → PIN (window opened on the host) → trusted again.
- **Core change:** revoke now also **ends the device's live session**. Before, it only blocked
  future connects. Test: session ended 311 ms after revoke.
- Audit log is now shown newest first and compact (`11-24 19:10 ▶ iPhone (2) · password · ip`).
- iOS 6 Setup section now shows the agent row (the agent matters there too now).
- Nearby no longer lists the device's own host. Bonjour duplicates are folded into one row.
- The reconnect message gets a dark backing (it was unreadable over a light picture).

## 5. Kill switch edge cases
- **KS-4 hang found:** with mirrord frozen, `mirrorctl off` hung for minutes. `port_open()` and
  the API used blocking `connect()`; a frozen listener's backlog fills and each probe waits
  ~75 s. Fix: non-blocking connect with 400 ms (probes) / 1.5 s (API) timeouts, where "no
  answer" counts as **still open**. Skip the graceful wait when `shutdown` gets no reply; time
  budgets instead of loop counts. The app's own port check got the same timeout.
- **Kill paths:** mirrord now writes `mirrord.pid`. The sandboxed iOS 6 helper can't list
  processes, but `kill(pid, SIGKILL)` on that pid works. If the process still lives (or no pid
  is known), the helper raises `/var/run/mirror/reap`. That starts the **reaper** launchd job
  (`rousseaddict.mirror.reaper`, `mirrord --reap`, unsandboxed): it SIGKILLs every other
  mirrord and lowers the flags. mirrord loads the reaper job itself at each start (it runs
  unsandboxed), so no extra restart is needed on iOS 6. Measured: direct path 5 s, reaper path
  4 s, reaper alone 1 s; all `ok off verified process=0 flag=0 port=0 api=0`.
- **KS-5:** `ipainstaller -u` while ON: mirrord logged "app bundle gone … flags lowered" and
  exited 2 s later; nothing listening; launchd didn't restart it.
- **Update race (found while restoring the phones):** install → setup → ON within ~2 s of an
  update made the *old* daemon (still listening, so `on` said ok) lower the new flag when it
  noticed its bundle was gone. Fix (D-28): on "bundle gone" the daemon re-reads `bundle.path`.
  If a newer install recorded another existing bundle, it exits **without** lowering the flags
  and launchd restarts the new binary ("app updated: handing over"). Verified on the 5s: still
  ON 10 s later. Without a new setup the host still goes OFF after an update.

## 6. Phase 4 discovery (no devices reachable)
ARP + a port check of the three non-randomised Apple hosts on the LAN: only `192.168.0.79`
answers, on **62078** (iOS lockdown), with no SSH on 22/44 and no mDNS name. Nothing else to try
without SSH. iOS 7–11 prep in the code: capture starts with a private surface and flips **once**
to a global one after ~2 s of black frames (CF 800–1499 only; 6 and 12 keep their measured
types); the agent's input role and frontmost reply cover iOS 7+ (`pid` fallback before
`processState`).

## Lab tools added
`lab/front` (frontmost app + its TCP sockets), `hidtest key|type|pinch|lock`, `mirror-cli -text
-stats`.
