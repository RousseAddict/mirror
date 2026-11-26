# Phase 3 leftovers: passcode unlock (INP-8d) and typing across apps (INP-6b)

> Date: 2026-11-25 · Devices: iPhone 5s iOS 12.4.8 (USB) with a **temporary 4-digit passcode set
> by the user for this test**, iPhone 4S iOS 6.1.3 (Wi-Fi, no passcode). Driven with `mirror-cli`
> against each phone's own host (5s: `cli5`; 4S: a temporary self-pairing, revoked afterwards).
>
> **Device actions:**
> - **5s:** SpringBoard restarted 5 times.
>   - 1 was **unplanned**: our unlock call crashed SpringBoard, and Substrate restarted it in Safe Mode (finding 1).
>   - 4 were deliberate (`sbreload`): leave Safe Mode, and load agent builds into SpringBoard.
>   - About 7 app reinstalls.
> - **4S:** 3 resprings (`killall SpringBoard`) and 5 app reinstalls.
>   - The host went OFF after 3 of the updates (D-28's "no setup in time"); `mirrorctl on` brought it back.
> - No reboot.
> - The iOS 12.5.8 **Software Update alert came back** after the resprings. It was closed with
>   **Details** only (measured on a full-resolution frame), then Home. "Install Now" was never touched.
> - Old lab screenshots in the phones' lab folders were deleted. The new screenshots stay in the
>   session scratchpad only.
> - Privacy: the Spotlight queries were nonsense strings, so no personal results showed. Safari's
>   suggestion list did briefly show earlier searches; they are not recorded here.

## Verdict

| Check | 5s / iOS 12 (passcode) | 4S / iOS 6 |
|---|---|---|
| "Unlock" on a passcode-locked phone | ❌ **SpringBoard aborted** → ✅ keypad shown (Home press) | n/a (no passcode; slide-to-unlock ✅) |
| Passcode by keypad taps (INP-8d) | ✅ 4 taps → home screen | — |
| Passcode by typed text | ❌ the keypad isn't a text field: tap it | — |
| Safari address bar: text | ✅ | ❌ → ✅ (wrong target, fixed) |
| Safari address bar: return = Go | ❌ → ✅ (fixed) | ❌ → ✅ |
| Web page field (Google): Unicode, emoji, backspace | ✅ | ✅ |
| Web page field: return submits | ✅ | ⚠️ inserts a newline; Google's box submits on an Enter *key event* (see 6) |
| Settings search (`UISearchBar`), text + return | ✅ | (no Settings search on iOS 6) |
| Spotlight (typed by SpringBoard's agent) | ✅ after the routing fix (7) | ✅ |
| Spotlight right after a respring, same `mirrord` | ✅ after the fix (7) | ✅ after the fix |

## Findings

1. **iOS 12 with a passcode: dismissing the cover sheet makes SpringBoard abort.**
   - **What happened:** the agent's unlock call (`setCoverSheetPresented:NO`) worked without a passcode (INP-8c). With one, SpringBoard hit an assertion (`SIGABRT`, crash report `SpringBoard-2026-11-25-145510.ips`).
   - **Consequence:** MobileSafety (Substrate Safe Mode) restarted SpringBoard with no tweaks, so no agent and no input.
   - **Not a bypass:** the phone stayed locked.
   - **Fix:**
     - `mirrord` now reads `SBGetScreenLockStatus` on iOS 12 too.
     - When a passcode is needed it sends the new agent command **`k`**: wake, then one Home press on the lit lock screen, which shows the keypad just as the user's own press would. If the keypad is already up, it doesn't press.
     - The agent's `u` checks MobileKeyBag (`MKBGetDeviceLockState` ≠ 3 means a passcode is set) and never dismisses the cover sheet on such a device.
     - Agents built before this ignore `k`, so an updated host is safe even before its next respring.
     - A lab command `K` (SpringBoard's own `setPasscodeLockVisible:`) exists for comparison and is unused.
2. **`mirrord` loaded SpringBoardServices only on the iOS 6 path**, so on iOS 12 it logged `locked=-1`.
   - It still did the safe thing (`k`), but a phone without a passcode would have lost the measured cover-sheet unlock.
   - Now both paths load it.
   - Measured with `lab/lockstate`, from a root process:
     - 5s locked with a passcode: `SBGetScreenLockStatus` 1/1, keybag state 1;
     - 5s unlocked: 0/0, keybag state 0;
     - 4S (no passcode): 1/0, keybag state 3.
3. **Return in a single-line `UITextField` was ignored** (`insertText:@"\n"`), so Safari's address bar didn't go.
   - The agent now does what the keyboard does: it asks `keyboardInput:shouldInsertText:isMarkedText:` (private, iOS 5–12). A `UITextField` runs `textFieldShouldReturn:` and EditingDidEndOnExit there and answers NO.
   - If the target lets the newline through: a text field gets the documented return path, anything else gets the newline.
4. **Which object gets the text depends on the iOS version.**
   - **iOS 6:** in Safari's address bar, the key window's `firstResponder` is *not* the field being edited, so text went nowhere. `UIKeyboardImpl.activeInstance.delegate` (where key taps go) is the right target. It also works for iOS 6 Spotlight and web fields.
   - **iOS 12:** in SpringBoard after a passcode unlock, that delegate is stale: Spotlight got nothing while `firstResponder` was right.
   - An "isFirstResponder" heuristic didn't fix the iOS 12 case. So the order is now **per version**:
     - iOS 7+ uses the first responder, then the delegate;
     - iOS 6 uses the delegate, then the first responder.
   - Each order is the one measured to work on its version.
5. **Cosmetic:** the host's on-screen keyboard doesn't notice inserted text, so its Go key can stay greyed. The viewer sends its own return, so it doesn't matter.
6. **iOS 6 web views fire no key event for an inserted return.**
   - A page that submits on an Enter `keydown` (Google's `<textarea>` box) only gets a newline. iOS 12's WebKit does fire the event.
   - Workaround: tap the page's own search button. Not fixed: it would need synthetic `WebEvent`s.
7. **`mirrord` text routing kept a dead SpringBoard.**
   - Home-screen text goes to the first agent flagged SpringBoard. After a respring, the dead SpringBoard's entry stayed ahead of the new one:
     - the first message went into the dead socket and vanished silently;
     - the next one failed to send, and the loop stopped there and logged "no agent", although the new SpringBoard agent was connected further down the list.
   - It hid behind `mirrord` restarts in earlier tests.
   - **Fix:**
     - a new SpringBoard agent replaces any older one (one entry per pid);
     - sending goes newest first;
     - dead pids (`kill(pid, 0)` = `ESRCH`) and failed sends are dropped, and the search goes on.
   - Verified: after a 4S respring with the same `mirrord` (pid unchanged), the very first message reached Spotlight.
8. **Connectivity (not fixed, new item):** the two-way run (4S app as client → passcode-locked 5s) stopped at "Couldn't connect: cannot reach host".
   - Saved hosts keep the Bonjour name (`iPhone-2.local.`), and `mnet_connect` resolves IPv4 only.
   - A locked, idle 5s answered neither ARP nor mDNS IPv4 queries:
     - the Mac got "Host is down", and only an IPv6 link-local for the name;
     - once the 5s sent a packet itself, it answered pings again, at 3–5 s.
   - Proposal: keep the last IPv4 with each saved host and try it when the name fails, and retry longer while the host's radio wakes. See open-questions.md.
   - **2026-11-26: the IPv4 fallback is done (D-31).**
     - Tested in `core` unit tests, and on both phones with `mirror-cli`'s synthetic host and an unanswered `.local` name.
     - Without a saved IP the connect fails after 5–7 s; with one it connects in ~5 s, almost all of it the failed name lookup.
     - The retry for a host that answers no ARP is still open.
9. The 5s has **no SIM** (Settings → Cellular: "No SIM"), which is half of Q29.
10. **Lab:**
    - The 5s's AssistiveTouch button sits at the top centre. A tap there opens its menu, which covered the update alert; it was closed with a bottom-edge tap.
    - `mirror-cli` actions now run in command-line order: `-tap -drag -text -home -lock -wake -unlock -wait -gap -snap`.
    - `lab/lockstate` is new.

## What the remote user does on a passcode phone
"Unlock" in the viewer shows the keypad. Then tap the digits in the viewer (typing them with "Type" does nothing there).
