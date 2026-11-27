# Mac client: a connect window that explains itself (plan + mockup)

> Date: 2026-11-26 · Status: **implemented** (all of C1–C8, §5). The user tried the spike
> ("it's nice though the form versus save host is not intuitive") and asked for a plan and a
> mockup, then: "build it like the mock up it's perfect" (Q33, D-34).
> Mockup (private Design canvas, 9 frames, the main one clickable):
> https://claude.ai/artifact/D5XXhLNQHmGoMXUpPeJsJk
> Today's code: `mac/ConnectWindow.swift` (spike, [spikes/P5-mac-spike.md](../spikes/P5-mac-spike.md)).

## 1. Why today's window confuses
The spike put a saved-hosts table above a "New host" form, both always visible.
1. **Two areas, one Return key.** The window's default button is the form's "Pair and Connect".
   Return with a saved host selected starts a pairing with empty fields, and fails.
2. **Connecting to a saved host is hidden.** It's a small Connect button or a double-click, and
   nothing says so.
3. **Phones on the Wi-Fi aren't listed.** You must know the IP. The iPhone client already lists
   them under Nearby (Bonjour, `HostsVC.swift`).
4. **You choose PIN or Password before you need to.** The Remember box is greyed out for PIN, which
   reads as broken.
5. **The Key column is jargon** for everyday use (it matters only when something is wrong).
6. **Status sits at the bottom**, far from the phone it's about.

The iPhone client doesn't have these problems: one list (Nearby, Saved hosts, Connect by
address…), and a tap does the right thing for that row. The proposal brings that model to the Mac,
in macOS form.

## 2. Proposed changes
Each item stands alone; the order is the suggested build order.

| # | Change | Fixes | Mockup frame |
|---|---|---|---|
| C1 | **One list.** "My phones" (saved) and "Nearby" (found by Bonjour, not paired yet), merged by host ID. A saved phone seen on Bonjour shows **Online** and uses the live address; otherwise **Not seen · Last at …**. | 3 | Proposed: one list |
| C2 | **One default button that follows the selection**: Connect (saved), Pair… (nearby), Show Window (viewer open), Try Again (after an error). Return and double-click do the same thing. | 1, 2 | all |
| C3 | **Pairing is a sheet, code first.** It lists the three steps on the phone and has one large 6-digit field; Pair is enabled at 6 digits. A link, "Use the phone's password instead", swaps in a password field and **Remember this Mac** (on by default, with its meaning spelled out: unchecked = one-time session). | 4 | Pair… with the code / …or with the password |
| C4 | **"+" = Add a phone by address** (a sheet). Next connects if the address belongs to a saved phone, else opens the C3 sheet. **"−" = Forget…** (today's confirm). | 3 | + Add by address |
| C5 | **Status where it happens.** The row shows Online, Not seen, Connecting…, Viewer open or Not reachable, always with a word as well as a dot. A line under the list explains the selected row; errors carry their fix: unreachable → Try Again with a hint; `M_E_UNKNOWN` → "doesn't trust this Mac anymore" alert with **Pair Again…** (as on iOS); `M_E_HOSTKEY` → warning alert (forget only if you know why). | 6 | Not reachable / No longer trusts |
| C6 | **Empty state**: "No phones yet", how to make one appear (Mirror → Host on the phone, same Wi-Fi), and an Add by Address… button. | 3 | First launch |
| C7 | **Key and host ID leave the list**: they move to a right-click menu (Connect, Pair Again…, Copy Address, Show Key and ID…, Forget…) and a tooltip. | 5 | (not drawn) |
| C8 | **One phone at a time, made visible.** While a viewer is open its row says Viewer open and offers Show Window; for the others the line explains why they wait. It goes away with multi-session (spike finding 5). | — | One phone at a time |

## 3. How it would be built
- **All in `mac/`.** The core, `Session.swift`, `appbridge.c` and the iOS app are unchanged, so the
  IPA doesn't need rebuilding.
- **Bonjour (C1):** `NetServiceBrowser` for `_mirror._tcp.`, ported from `HostsVC`:
  - dedupe by service name (Bonjour reports a service once per interface);
  - resolve each service and read `id` from its TXT record.
  - `Info.plist` already declares the service and the local-network reason.
- **List (C1, C5, C7):**
  - **List control:** an `NSTableView` with group rows ("My phones", "Nearby") and a cell view per
    row: icon, name, a detail line, and the status word with its dot.
  - **Row state:** the controller tracks connecting, open and error per host ID.
  - **Menu:** a context menu replaces the Key column.
- **Default action (C2):** a single `primaryAction()` behind the default button, the table's
  `doubleAction` and Return. The button title is updated on every selection or state change.
- **Sheets (C3, C4):** two small `NSWindow` sheets.
  - **Code field:** monospaced digits and a formatter limiting it to 6 digits.
  - **Password variant:** the same `Session.connect` call with `M_AUTH_PASSWORD` and `remember`.
- **Errors (C5):** `Session.connect` already returns the error code; map it as in the iOS
  `connectTrusted`.
- **Viewer link (C8):** the app delegate tells the connect window when a viewer opens and closes.
- **Self-test:** `pair`, `password` and `trusted` keep working through test hooks on the new sheets.
  Add `nearby <name>` to wait for a Bonjour row (the `mirror-cli` host doesn't advertise Bonjour,
  so this one is tried on the phones).
- **Size:** about 400–500 lines replacing `ConnectWindow.swift`'s 236; one session of work.
- **Not in this plan:**
  - Cancel while connecting: a connect can block for seconds (an unanswered `.local` lookup took
    about 5 s on iOS; not measured on the Mac), and stopping it from the UI needs a way to abort
    `mclient_connect`.
  - Auto-connecting to the last phone at launch.
  - Several phones at once.

## 4. Choices for the user (Q33)
- Which of C1–C8 to apply (all, or a subset such as C1 + C2 + C3).
- **Wording.**
  - The mockup says "phone", "pairing code" and "the phone's password", where the iPhone client
    says "host", "PIN" and "host password".
  - Options: keep the Mac wording and align iOS later, or keep "host"/"PIN" everywhere.
- **Submitting the code.** Pair on 6 digits automatically, or wait for the button? The mockup
  waits.

## 5. Implemented (2026-11-26)
Built as the mockup: all of C1–C8 and the mockup's wording, with no auto-submit at 6 digits.
Tests: [spikes/P5-mac-spike.md](../spikes/P5-mac-spike.md), round 2.
- **Code:**
  - `mac/ConnectWindow.swift`: list, default button, status line, context menu, alerts;
  - `mac/PhoneSheet.swift`: add / code / password sheet;
  - `mac/NearbyBrowser.swift`: Bonjour;
  - `mac/PhoneCells.swift`: rows.
  - The core, `Session.swift` and the iOS app are unchanged.
- **Where it differs from the mockup:**
  - **The pairing sheet stays open while pairing** (spinner) and closes only on success. A wrong
    code, an expired pairing window or a refused password shows in red in the sheet, so the user
    can retype. In the mockup, the sheet closed straight away.
  - **Menu path on the phone: "Mirror → This device"**, the iPhone app's real tab name. The mockup
    said "Mirror → Host". The password lives under "This device → Password…", and the trusted list
    under "This device → Trusted devices".
  - **Too many wrong passwords:** the phone doubles its wait after each one (2 s, 4 s, 8 s…). The
    sheet says exactly how long, e.g. "Too many tries. Try again in 2 seconds." libmirror passes
    the delay on as "(retry in N s)".
  - **Bonjour addresses:** a phone found by Bonjour connects to its IPv4 address (no `.local`
    lookup). Before that resolves, it shows the host name without the trailing dot.
- **Error mapping:**
  - Trusted connect:
    - `M_E_PROTO` (no route, TLS, no reply) → **Not reachable** row + Try Again;
    - `M_E_UNKNOWN` → **doesn't trust this Mac anymore** alert with Pair Again…;
    - `M_E_HOSTKEY` → **identity has changed** alert;
    - anything else → a plain alert.
  - Pairing, shown in the sheet:
    - `M_E_AUTH` → wrong code or password;
    - `M_E_WINDOW` → the phone isn't showing a code;
    - `M_E_NOMETHOD` → no password set on the phone;
    - `M_E_RATE` → the wait.
- **macOS refuses to quit while a sheet is attached.** That's standard; the self-test's `quit`
  cancels the sheet first.
