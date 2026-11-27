# Phase 5 spike: the client as a native Mac app

> Date: 2026-11-26 · Built and run on this Mac (Intel, macOS 11.7.10, Command Line Tools only:
> Swift 5.5.2, macOS 12.1 SDK). Hosts: `mirror-cli`'s synthetic host on this Mac, and the 4S
> (iOS 6.1.3, Wi-Fi), **view only**.
> Research: [research/07](../research/07-mac-and-web-client.md) §2.
>
> **Device actions:**
> - **4S:** a 120 s pairing window was opened over SSH (`mirrorctl api pair-open`). A throwaway
>   test identity paired with it and viewed the lock screen for ~6 s with no input sent. The
>   identity was then **revoked**: fingerprint `59F4-9854`, checked against its certificate. The 4S
>   is back to its 2 trusted iPhones.
> - **5s:** not used. A session start can press Home on iOS 12 (D-24), and the user uses that phone.

## Verdict

| Check | Result |
|---|---|
| Core + app glue build for macOS, unchanged except two small `#if` blocks | ✅ first try |
| PIN pairing from the connect window, host saved with its key | ✅ synthetic host and 4S |
| Screen in a window at the phone's aspect ratio, 1 host pixel per Retina pixel | ✅ 640×960 at 2× (the window snapshot is 640 px wide) |
| Stats in the title bar | ✅ synthetic host: 9 fps, 23 KB/s, 2 ms. 4S idle: 8 fps, 477 KB/s, 1.25 s RTT (dozing Wi-Fi with no input, D-27) |
| Click = tap, drag = swipe | ✅ DOWN/MOVE/UP at the right normalised points |
| Scroll wheel / trackpad = drag from the pointer | ✅ wheel path: DOWN at the pointer, MOVEs, UP 150 ms after the last event. Trackpad phases: written, **not yet tried by hand** |
| Typing through the Cocoa text system | ✅ `H`, `é`, `🙂` as text; Delete → `\b`, Return → `\n`, Tab → `\t` |
| ⌘V paste | ✅ one TEXT message ("pasted text") |
| Home, Unlock, Refresh (keyframe) | ✅ BUTTON 1, INTENT 2 received; the keyframe redraws |
| Close = BYE | ✅ the host logs "session end" |
| Input on a real phone | ⏳ left to the user (lab rule: ask before driving the phones) |

## What was built
- **`mac/`** (≈940 lines of Swift, a quarter of it the self-test):
  - `AppDelegate.swift`: menus, including a **Device** menu: Home ⌘⇧H, Sleep/Wake ⌘L, Unlock ⌘U,
    Volume ⌘↑/⌘↓, Refresh Screen ⌘R.
  - `ConnectWindow.swift`: saved hosts (double-click = trusted connect, Forget) and a "New host"
    form (address, PIN or host password, "Remember this Mac").
  - `ViewerWindow.swift`:
    - `ScreenView`: mouse, scroll and keyboard. Implements `NSTextInputClient`, so dead keys, IME
      and emoji arrive as finished text.
    - The viewer window: toolbar, stats subtitle, and the iOS viewer's reconnect rule (a dropped
      link reconnects to a saved host, a refusal doesn't).
  - `SelfTest.swift`: a `--selftest <script>` mode that drives the real views with synthetic
    `NSEvent`s and logs to stderr. It doesn't take the focus.
  - `Info.plist`, `AppIcon.svg` (the app icon in a macOS 11 rounded square).
- **`scripts/build-mac.sh`** → `build/mac/Mirror.app`:
  - steps: `clang` for the core and `appbridge.c`, `swiftc` for the Swift files, `iconutil`, and
    an ad-hoc `codesign`;
  - 5.9 MB; the debug symbols (`Mirror.dSYM`, 3.8 MB) stay next to it in `build/mac/`;
  - no dynamic libraries outside the system.
- **Shared with the iOS app, not copied:**
  - `app/mirror/Session.swift` gained `#if os(macOS)`:
    - identity in `~/Library/Application Support/mirror`, or `MIRROR_DATADIR` for tests;
    - the name from `SCDynamicStoreCopyComputerName`;
    - the model from `hw.model`;
    - the OS as `macOS x.y.z`.
  - `Session.swift` also got `keyframe()`.
  - `appbridge.c`: the launch-breadcrumb file (`~/Documents/mirror-launch.log`) is iOS-only now,
    so the Mac app writes nothing in Documents.
- **`mirror-cli` test host** prints TEXT payloads in full (`\b \n \t` escaped).
- **The iOS IPA still builds** on SERV2 with the shared changes (`./build.sh app full`, 2026-11-26).
  It wasn't reinstalled: on iOS only an unused `keyframe()` was added.

## Findings
1. **The protocol suits a mouse.** One touch point maps one-to-one, and the phone does its own
   scroll deceleration. Ignoring macOS momentum events is the right call: a wheel scroll ends
   with a finger lift, and the phone flings from the last moves.
2. **Key events with any `characters` go through `interpretKeyEvents` as typed text** (even
   with key code 0), so the text system handles non-ASCII without per-layout code.
3. **`CGWindowListCreateImage` of the app's own window needs no screen-recording permission**,
   so the self-test can check what's actually drawn.
4. **Homebrew's static OpenSSL is x86_64 and built for macOS 11.** So this build is Intel-only,
   macOS 11+.
   - A universal build (Apple Silicon) or an older macOS target needs OpenSSL built from source
     for both slices.
   - That means a fresh OpenSSL source download, which needs the security scan first (org policy,
     Q15). SERV2 only has the iOS build output, no source.
5. **One session at a time, for now.**
   - `appbridge.c`'s frame glue uses globals, and one `mclient` holds one connection.
   - Several viewer windows would need per-session glue and one `mclient` per window.
6. **Cosmetic:** in a narrow window the stats subtitle is cut off ("… 1253…"). It needs a shorter
   form or its own label.
7. **`open` right after a rebuild failed with -10827 "The executable is missing"** (the user's
   first try).
   - The build deletes and recreates the bundle. LaunchServices still had the old record, whose
     binary was gone; the bundle on disk was fine and correctly signed.
   - The self-tests never saw this: they run the binary directly, not through `open`.
   - Fix: `build-mac.sh` runs `lsregister -f` on the new bundle. It also moves `Mirror.dSYM` out of
     `Contents/MacOS` to `build/mac/`. Rebuild + `open` then worked.

## How to try it
```
./scripts/build-mac.sh && open build/mac/Mirror.app
```
1. On the phone: Mirror → Host → **Pair new device…** shows a PIN for 2 minutes.
2. On the Mac: type the phone's address and the PIN → **Pair and Connect**.
3. Next time, double-click the saved host.
4. The app is ad-hoc signed: it opens directly when built on this Mac. Copied to another Mac, the
   first launch needs right-click → Open.

## Round 2: the phones window (2026-11-26)
The connect window was rebuilt as the mockup ([research/08](../research/08-mac-connect-window.md),
C1–C8, D-34). Tested on this Mac:
- **Hosts:** `mirror-cli host <dir> -p 6959 -pin -password …`.
- **Phones on the network:** two services advertised with `dns-sd -R` (one with the test host's
  ID, one unknown), for about 30 s.
- **Checks:** the new self-test commands (`ui`, `expect`, `waitfor`, `waitframe`, `snapconnect`,
  `dump`), with window snapshots checked by eye.
- **The real phones were never contacted:** Bonjour browsing only, so the 5s showed up in Nearby
  as "iPhone (2)".

| Check | Result |
|---|---|
| First launch, nothing around (`MIRROR_NO_BONJOUR=1`) | ✅ "No phones yet", Add by Address…, Connect disabled |
| "+" → address → Next → code sheet "Pair with 127.0.0.1" | ✅ |
| Wrong code | ✅ "Wrong code…" in the sheet, the sheet stays open |
| Code ↔ password links | ✅ |
| Right code | ✅ pairs, viewer opens; the phone is now under My phones |
| Phones window while the viewer is open | ✅ row "Viewer open", button **Show Window**, line "One phone at a time for now" |
| Wrong password, then right one at once | ✅ "Too many tries. Try again in 2 seconds." (the host's backoff); after 2.5 s it connects |
| Password, "Remember this Mac" off | ✅ session works, nothing saved |
| Password, remembered | ✅ saved |
| Saved phone, host down | ✅ row **Not reachable**, line "Couldn't reach … Check that Host is on…", **Try Again**; selecting another row clears it |
| Host forgot this Mac (its `trusted.txt` moved away) | ✅ alert "doesn't trust this Mac anymore" → **Pair Again…** → code sheet → pairs |
| Host with a new identity on the same port | ✅ alert "identity has changed" |
| Bonjour: the saved host's ID advertised | ✅ the saved row shows **Online** and Connect uses Bonjour's address (trusted session in the host log) |
| Bonjour: an unknown phone | ✅ under Nearby, "Not paired", button **Pair…**, sheet "Pair with Kitchen iPhone" |
| Forget → Cancel / Forget | ✅ kept / removed (and it reappears under Nearby, since Bonjour still sees it) |
| Viewer input after the rewrite | ✅ tap, "Hé" + Return, Home received by the test host |

**Findings:**
1. **Bonjour services this Mac registers itself resolve to 127.0.0.1.** A real phone resolves to its
   LAN address (the 5s: 192.168.0.59). The first resolve can return the host name before the IPv4.
2. **macOS won't quit while a sheet is attached** (`NSApp.terminate` does nothing). A test that
   leaves a sheet open hangs at `quit`; the self-test now cancels the sheet first, then fails after
   3 s if the app is still up.
3. **The host's password backoff counts per IP** and survives across sessions until the host
   restarts. Repeated tests from 127.0.0.1 hit it.
4. **The saved-hosts file moves a phone to its end at every connect** (the line is rewritten), so
   the list reshuffled. Found while taking the README screenshots; both sections are now sorted
   by name. Also fixed then: the default button sits flush right, the password-sheet link no
   longer truncates (the idle spinner took its room), and the cursor goes after a typed code.
5. **Not tried by hand:** the right-click menu (Show Key and ID…, Copy Address, Pair Again…), the
   Return key and double-click with a real mouse, and pairing with a real phone.

## Next (Phase 5, Mac)
- Try it by hand on both phones: trackpad scrolling feel, typing in apps, the 5s.
- ~~A clearer connect window, Bonjour included~~: done (round 2 above).
- A shorter stats display.
- A universal OpenSSL (scan, then build x86_64 + arm64) and a decision on the oldest macOS (Q31).
- Optional: several hosts at once (per-session glue).
