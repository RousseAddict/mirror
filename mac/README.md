# Mirror for Mac

See and control your old iPhones from your Mac: the phone's screen in a window, your mouse as a
finger, your keyboard as its keyboard.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="screenshots/phones-dark.png">
    <img src="screenshots/phones-light.png" width="620" alt="The Mirror window: an iPhone 4S online and an iPhone 5s under My phones, an iPhone 5 not paired yet under Nearby, and a Connect button">
  </picture>
</p>

It's the Mac version of the client in the Mirror iPhone app. It speaks the same protocol, with the
same encryption and the same pairing, and its C core is the same code. The phone you control runs
Mirror with **Host** turned on (iOS 6 to 12, jailbroken, see [the project docs](../docs/README.md)).

- **Finds your phones by itself** on the Wi-Fi, and remembers the ones you've paired.
- **Pairs with the 6-digit code** the phone shows, or with the phone's password.
- **Shows the phone at full size**: one phone pixel per screen pixel on a Retina Mac.
- **Mouse, trackpad and keyboard**: click to tap, drag to swipe, scroll to scroll, and type in any
  language, emoji included.
- **Home, Sleep/Wake, Unlock and volume** from the toolbar or the keyboard.
- **Reconnects by itself** when the Wi-Fi drops for a moment.

## Contents
- [Install](#install)
- [Connect to a phone](#connect-to-a-phone)
- [Control the phone](#control-the-phone)
- [The phones window](#the-phones-window)
- [When something goes wrong](#when-something-goes-wrong)
- [Privacy and security](#privacy-and-security)
- [Limits](#limits)
- [For developers](#for-developers)

## Install

**Needs:** an Intel Mac with macOS 11 or later, Apple's Command Line Tools
(`xcode-select --install`) and Homebrew's OpenSSL (`brew install openssl@3`).
`rsvg-convert` (`brew install librsvg`) adds the app icon; without it the build still works.

```sh
./scripts/build-mac.sh          # → build/mac/Mirror.app
open build/mac/Mirror.app
```

You can drag `Mirror.app` to Applications. It's signed for this Mac only: on another Mac, the first
launch needs a right-click → **Open**.

## Connect to a phone

On the iPhone, open **Mirror → This device** and turn **Host** on. If it's on the same Wi-Fi as
the Mac, it appears under **Nearby** within a few seconds.

1. Select the phone and click **Pair…**.
2. On the phone, tap **Pair new device…**. It shows a 6-digit code, good for 2 minutes and 3 tries.
3. Type the code on the Mac and click **Pair**.

The phone's screen opens in its own window. The Mac is now remembered: it moves to **My phones**,
and next time you just double-click it.

<table>
  <tr>
    <td width="50%">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="screenshots/pair-code-dark.png">
        <img src="screenshots/pair-code-light.png" alt="The pairing sheet: three steps on the phone, the 6-digit code field, and a link to use the phone's password instead">
      </picture>
    </td>
    <td width="50%">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="screenshots/pair-password-dark.png">
        <img src="screenshots/pair-password-light.png" alt="The password sheet: a password field and a Remember this Mac checkbox">
      </picture>
    </td>
  </tr>
  <tr>
    <td><b>With the code</b> the phone shows. Nothing secret crosses the network.</td>
    <td><b>Or with the phone's password</b>, set in Mirror → This device → Password…, when you can't
    reach the phone to show a code. Untick <i>Remember this Mac</i> for a one-time session.</td>
  </tr>
</table>

**The phone isn't listed?** It may be on another network, or the router may block Bonjour. Click
**+** (or **Add by Address…**) and type its IP address, then use the code as above. On the
phone, the address is in Settings → Wi-Fi, behind the arrow or ⓘ next to your network. Add `:port`
only if the phone doesn't use the usual 5959.

## Control the phone

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="screenshots/viewer-dark.png">
  <img align="right" width="300" src="screenshots/viewer-light.png" alt="An iPhone 4S lock screen in a Mac window, with Home, Lock, Unlock and volume buttons in the toolbar and 10 fps · 42 KB/s · 2 ms in the title">
</picture>

| On the Mac | On the phone |
|---|---|
| Click | Tap |
| Drag | Swipe, or drag an icon or a slider |
| Scroll wheel or two fingers on the trackpad | Scroll. Your finger lifts when you stop, and the phone does its own flick |
| Type | Typing in the focused field, accents, dead keys, input methods and emoji included |
| Delete, Return, Tab | The same keys |
| ⌘V | Pastes the Mac's clipboard as typed text |

| Button or menu (Device) | Shortcut | What it does |
|---|---|---|
| Home | ⌘⇧H | The Home button |
| Sleep/Wake | ⌘L | The top button |
| Unlock | ⌘U | Wakes the phone and goes past the lock screen, or shows the passcode keypad |
| Volume Up / Down | ⌘↑ / ⌘↓ | The volume buttons |
| Refresh Screen | ⌘R | Asks for a fresh full picture |

The title bar shows the phone's name and how the link is doing: frames per second, data received
per second, and the round trip in milliseconds. It says **view only** if the phone lets you watch
but not control.

If the Wi-Fi drops, the window says *Reconnecting…* and tries again every 2 seconds for 45 seconds.
Close the window to end the session; the phone sees you leave at once.

<br clear="right">

## The phones window

**My phones** are the phones this Mac has paired with. **Nearby** are phones on this Wi-Fi with
Host on that you haven't paired yet. The button at the bottom right does what the selected phone
needs, and so do Return and a double-click.

| The row says | Meaning | The button |
|---|---|---|
| **Online** | Paired, and on this Wi-Fi now | Connect |
| **Not seen** · Last at … | Paired, not found on the Wi-Fi right now. Connect still tries its last address | Connect |
| **Not paired** | On this Wi-Fi, not paired yet | Pair… |
| **Connecting…** | | (wait) |
| **Viewer open** | Its window is open | Show Window |
| **Not reachable** | The last try failed; the line under the list says what to check | Try Again |

- **+** adds a phone by address; **−** forgets the selected phone (you'll need a new code to connect
  again).
- **Right-click a phone** for Connect, Pair Again…, Copy Address, Show Key and ID… and Forget….
- **One phone at a time** for now: while a phone's window is open, the others wait.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="screenshots/first-launch-dark.png">
    <img src="screenshots/first-launch-light.png" width="460" alt="First launch: No phones yet, with directions and an Add by Address button">
  </picture>
</p>

## When something goes wrong

| You see | What to do |
|---|---|
| The phone isn't under Nearby | On the phone, check that Host is on (Mirror → This device) and that it's on the same Wi-Fi. Or use **+** with its address. |
| **Couldn't reach … Check that Host is on…** | The phone may be asleep, off the Wi-Fi, or Host may be off. Wake it, then **Try Again**. |
| **Wrong code** | Check the code on the phone. It's good for 2 minutes and 3 tries. |
| **The phone isn't showing a code right now** | The 2 minutes or the 3 tries are used up, or the code was already used. Tap Pair new device… again. |
| **Too many tries. Try again in N seconds.** | The phone waits longer after each wrong password. Wait, then retype it. |
| **… doesn't trust this Mac anymore** | The Mac was removed on the phone (This device → Trusted devices). Click **Pair Again…**. |
| **…'s identity has changed** | The phone's key isn't the one this Mac saved. It happens if Mirror was reinstalled on the phone, or if another device pretends to be it. Only if you know why: Forget it (**−**), then pair again. |
| "Mirror can't be opened" on another Mac | Right-click the app → **Open**, once. |

## Privacy and security

- **Encrypted and authenticated both ways.** The Mac and the phone talk over TLS 1.3, each with its
  own key. After pairing, the Mac only connects to the phone that has the key it saved.
- **The pairing code and the password never cross the network.** Both sides prove they know them
  (SRP), and the result is tied to that connection.
- **Your phone decides.** Turning Host off on the phone stops everything, and the phone can remove
  this Mac from its trusted devices at any time.
- **Nothing leaves your network.** No account, no server, no analytics. The Mac's identity and its
  list of phones live in `~/Library/Application Support/mirror`. Delete that folder, with Mirror
  closed, to start over.

## Limits

- **Intel Macs, macOS 11 and later.** An Apple Silicon build needs OpenSSL built from source.
- **One phone at a time.**
- **One finger:** no pinch or two-finger gestures. Arrow keys and Escape aren't sent yet.
- **Not notarized:** it's built and signed on your own Mac.

## For developers

The app shares its C core and its session code with the iPhone client:

| Path | What |
|---|---|
| `mac/ConnectWindow.swift` | The phones window: list, default button, status line, right-click menu, alerts |
| `mac/PhoneSheet.swift` | The add / pairing code / password sheet |
| `mac/NearbyBrowser.swift` | Bonjour (`_mirror._tcp`) |
| `mac/PhoneCells.swift` | The list's rows |
| `mac/ViewerWindow.swift` | The phone's window: mouse, scroll, keyboard, toolbar, stats, reconnect |
| `mac/AppDelegate.swift`, `main.swift` | App and menus |
| `mac/SelfTest.swift` | `--selftest <script>`: drives the real windows from a script |
| `app/mirror/Session.swift`, `appbridge.c`, `core/` | Shared with the iPhone app |
| `scripts/build-mac.sh` | The build (Command Line Tools, no Xcode project) |
| `scripts/mac-screenshots.sh` | Regenerates the pictures in this README |

**Test without a phone**: start the test host, then drive the app with a script.

```sh
core/build/mirror-cli host /tmp/h -p 6959 -pin        # prints a PIN, e.g. "PIN 123456"
printf 'pair 127.0.0.1:6959 123456\ntap 0.5 0.5\ntype hello\nclose\nquit\n' > /tmp/t.txt   # that PIN
MIRROR_DATADIR=/tmp/c build/mac/Mirror.app/Contents/MacOS/Mirror --selftest /tmp/t.txt
```

The commands are listed at the top of `mac/SelfTest.swift`: `ui …` drives the phones window,
`expect` and `waitfor` check it, and `snapconnect` saves a picture of it. For tests and
screenshots:
- `MIRROR_NO_BONJOUR=1` hides the phones on the network;
- `MIRROR_BONJOUR_ONLY=Name1,Name2` shows only those;
- `MIRROR_APPEARANCE=light|dark` picks the theme.

**Screenshots**: `./scripts/mac-screenshots.sh` stages everything on this Mac and rewrites
`mac/screenshots/`. It uses test hosts named like phones, a fresh identity, and Bonjour records that
display 192.168.1.x addresses but are never contacted. It takes about a minute, and the app comes to
the front while it runs.

**Background:**
- [why a native Mac app](../docs/research/07-mac-and-web-client.md);
- [the phones window's design](../docs/research/08-mac-connect-window.md);
- [test results](../docs/spikes/P5-mac-spike.md).
