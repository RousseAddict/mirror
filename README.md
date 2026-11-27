# Mirror

See and control an old iPhone from another old iPhone, or from your Mac, over your own Wi-Fi.
It works with iOS 6 to iOS 12. There's no account, no server and no cloud.

<table>
  <tr>
    <td align="center" width="33%">
      <img src="docs/screenshots/ios12-viewer.jpg" width="240" alt="An iPhone 5s on iOS 12 showing an iPhone 4S's iOS 6 home screen, with Home, Sleep/Wake, volume, Unlock, keyboard and full-screen buttons below">
    </td>
    <td align="center" width="33%">
      <img src="docs/screenshots/ios6-this-device.png" width="240" alt="The This device tab on iOS 6: Allow remote control is on, the host is waiting, with its ID and key">
    </td>
    <td align="center" width="33%">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="mac/screenshots/viewer-dark.png">
        <img src="mac/screenshots/viewer-light.png" width="240" alt="The Mac app showing an iPhone 4S lock screen in a window">
      </picture>
    </td>
  </tr>
  <tr>
    <td>An <b>iPhone 5s on iOS 12</b> controlling an <b>iPhone 4S on iOS 6</b>.</td>
    <td>On the phone being controlled, one switch allows it. It's off by default.</td>
    <td>The same thing from a Mac, with the <a href="mac/README.md">Mac app</a>.</td>
  </tr>
</table>

Mirror is one app with two tabs:
- **Control** finds the phones on your Wi-Fi, pairs with them and shows their screen. Your
  finger drives the other phone.
- **This device** lets this phone be seen and controlled. It needs a jailbreak, and it does
  nothing until you turn **Allow remote control** on.

Any phone can do both. A phone you never want controlled can get the Control-only build.

## Contents
- [What it does](#what-it-does)
- [Screens](#screens)
- [Install](#install)
- [Use it](#use-it)
- [Security and privacy](#security-and-privacy)
- [What's tested](#whats-tested)
- [How it works](#how-it-works)
- [Build it](#build-it)
- [Repository](#repository)

## What it does

- **The whole screen, live.** The host sends only the parts of the screen that changed, so a
  still screen costs nothing.
- **Touch, buttons and typing.** Tap, swipe and drag on the other phone. Press Home,
  Sleep/Wake, the volume buttons, or **Unlock**, which wakes it and goes past the lock screen (or
  shows the passcode keypad). Type into its apps from your keyboard: accents and emoji included.
- **Finds phones by itself** on the Wi-Fi (Bonjour), or connect by IP address.
- **Pairs once.** Type the 6-digit PIN the other phone shows, or its password. After that it
  reconnects with one tap, and it reconnects by itself if the Wi-Fi drops for a moment.
- **Zoom and full screen.** Pinch with two fingers to zoom in on the other screen. Full screen
  hides every bar; a floating button brings the controls back.
- **A kill switch you can trust.** Turning the host off stops it and then checks that it's
  gone: no process, no open port.
- **Also on the Mac.** A native Mac app with the same pairing: see [`mac/README.md`](mac/README.md).

## Screens

The iPhone pictures are real screens of the two lab phones (an iPhone 4S on iOS 6.1.3 and an
iPhone 5s on iOS 12.4.8), captured by Mirror's host itself. The Mac pictures are staged on the
Mac with test hosts ([how](mac/README.md#for-developers)).

### Control another phone

<table>
  <tr>
    <td align="center"><img src="docs/screenshots/ios6-control.png" width="220" alt="Control tab on iOS 6: iPhone (2) under Nearby and Saved hosts, and Connect by address"></td>
    <td align="center"><img src="docs/screenshots/ios12-control.png" width="220" alt="Control tab on iOS 12: miniPhone under Nearby and Saved hosts, and Connect by address"></td>
    <td align="center"><img src="docs/screenshots/ios12-fullscreen.jpg" width="220" alt="Full screen on iOS 12: the 4S's home screen fills the screen, with a strip of controls and the stats above a floating close button"></td>
  </tr>
  <tr>
    <td><b>Control</b> on iOS 6. <b>Nearby</b> lists the phones on this Wi-Fi with their host on.
    <b>Saved hosts</b> reconnect without a PIN.</td>
    <td>The same on iOS 12. Tap a phone to see its screen.</td>
    <td><b>Full screen</b>. The floating button opens the controls and the stats: frames per
    second, data per second and the round trip. They say 0 fps here because nothing moves on the
    4S, and a still screen sends nothing.</td>
  </tr>
</table>

In the viewer (first picture at the top), the toolbar has **Home**, **Sleep/Wake**, **Volume
down / up**, **Unlock**, **Keyboard** and **Full screen**. Above the picture, the stats line
shows how the link is doing. **×** ends the session.

| On your phone | On the other phone |
|---|---|
| Tap | Tap |
| Drag | Swipe, scroll, drag an icon or a slider |
| Two-finger pinch / pan | Zooms and moves *your* view (nothing is sent) |
| Two-finger double tap | Back to the whole screen |
| Keyboard button, then type | Text in the field that has the focus, in any app. Return and delete work too |

### Let this phone be controlled

<table>
  <tr>
    <td align="center"><img src="docs/screenshots/ios12-this-device.png" width="220" alt="This device tab on iOS 12: Allow remote control on, ON · waiting, Keep on after restart off, Host engine set up, Agent installed"></td>
    <td align="center"><img src="docs/screenshots/ios6-pairing.png" width="220" alt="This device on iOS 6, scrolled: Pair new device, Password not set, two trusted devices, Audit log"></td>
  </tr>
  <tr>
    <td><b>This device</b> on iOS 12. <b>Allow remote control</b> is the kill switch. <b>Keep on
    after restart</b> is off unless you want it. Setup is done once after installing.</td>
    <td>Further down: <b>Pair new device…</b>, an optional <b>Password…</b>, the <b>Trusted
    devices</b> (tap one to revoke it) and the <b>Audit log</b>.</td>
  </tr>
</table>

### Pair two phones

<table>
  <tr>
    <td align="center"><img src="docs/screenshots/ios6-pin.png" width="220" alt="On the 4S (iOS 6): an alert with PIN 437083, the host ID and key, valid 2 minutes, 3 tries"></td>
    <td align="center"><img src="docs/screenshots/ios12-pin-entry.png" width="220" alt="On the 5s (iOS 12): the PIN alert with 437083 typed in, and Cancel and Pair buttons"></td>
  </tr>
  <tr>
    <td><b>1.</b> On the phone to control: <b>This device → Pair new device…</b> shows a
    6-digit PIN, good for 2 minutes and 3 tries.</td>
    <td><b>2.</b> On your phone: <b>Control</b>, tap the phone (or <b>Connect by address…</b>),
    choose <b>PIN</b> and type it. Done: it's saved.</td>
  </tr>
</table>

Or set a **password** on the phone to control (This device → Password…, generated or typed),
and connect with its host ID and that password when you can't reach it to read a PIN.

### On the Mac

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="mac/screenshots/phones-dark.png">
    <img src="mac/screenshots/phones-light.png" width="520" alt="The Mac app's phones window: an iPhone 4S online and an iPhone 5s under My phones, an iPhone 5 under Nearby, and a Connect button">
  </picture>
</p>

The Mac app has the same pairing, and adds mouse, trackpad, keyboard and menu shortcuts. Its
guide, with more pictures, is [`mac/README.md`](mac/README.md).

## Install

**The phone to control** needs a jailbreak (iOS 6 to 12) and **the full app**. **Your phone**
needs only the app, and the Control-only build is enough. Both are ready to download in
[`build/ipa/`](build/ipa/), built from this version of the code.

| File | What's in it | For |
|---|---|---|
| [`mirror_ios6.ipa`](build/ipa/mirror_ios6.ipa) | Control + This device + the host engine | phones that may be controlled (iOS 6 to 12; the 5s on iOS 12 runs it too) |
| [`mirror-client_ios6.ipa`](build/ipa/mirror-client_ios6.ipa) | Control only, no host engine at all | phones that must never be controlled |

1. Install the IPA the way your jailbreak installs unsigned apps (AppSync Unified with Filza, or
   `ipainstaller` over SSH).
2. On the phone to control, open **Mirror → This device → Set up host engine…** and enter the
   root password (stock: `alpine`). Do this once after each install or update.
   - iOS 6: the first time, restart the phone once.
   - iOS 12: respring when asked; it loads the input agent into SpringBoard.
3. Turn **Allow remote control** on. Turn it off when you're done.

The IPAs are only ad-hoc signed. The Control-only build shouldn't need the jailbreak itself, but
on a phone without one you would have to sign it yourself (not tried yet).

## Use it

1. Both phones on the same Wi-Fi; the host on (**This device → Allow remote control**).
2. On your phone: **Control**, tap the other phone under **Nearby**.
3. The first time, pair (above). Next times, it opens straight away.
4. **×** ends the session. On the other phone, turning the host off ends it too.

The phone isn't under Nearby? Use **Connect by address…** with its IP address (Settings → Wi-Fi
→ the ⓘ or arrow next to the network). The port is 5959.

## Security and privacy

- **Off by default.** Nothing runs in the background until you turn the host on. Turning it off
  stops the service and checks it's gone (*No process · flag down · port closed*). Deleting the
  app stops it too. *Keep on after restart* is off unless you turn it on.
- **Encrypted and authenticated both ways.** TLS 1.3 (ChaCha20-Poly1305), and each side has its
  own key. Your phone remembers the other phone's key from the pairing and won't connect if it
  changes.
- **The PIN and the password never cross the network.** Both sides prove they know them with
  SRP, bound to that connection. The host keeps only an Argon2id-hardened verifier of the
  password. A PIN works for 2 minutes and 3 tries, and wrong passwords make it wait longer each
  time.
- **The phone being controlled stays in charge.** A PIN only exists while someone at that phone
  shows it, and a password only works if one was set there. You can revoke any trusted device, and the audit log lists who connected. During a remote session,
  pairing and password changes are locked, so someone watching the screen can't enrol another
  device; turning the host off always works.
- **Nothing leaves your network.** No account, no relay, no analytics.

Details: [`docs/architecture.md`](docs/architecture.md) §4 and
[`docs/host-kill-switch.md`](docs/host-kill-switch.md).

## What's tested

| | As host (controlled) | As client (controlling) |
|---|---|---|
| iPhone 4S, iOS 6.1.3 (p0sixspwn) | ✅ | ✅ |
| iPhone 5s, iOS 12.4.8 (checkra1n) | ✅ including a passcode (Unlock shows the keypad, you tap the code) | ✅ |
| Mac, Intel, macOS 11 | — | ✅ ([`mac/README.md`](mac/README.md)) |
| iOS 7 to 11 | not tried yet | not tried yet |
| iOS 5.1.1 | not supported yet | not supported yet |

**Limits for now:** same Wi-Fi only (no VPN or relay yet); one finger on the other phone (two
fingers zoom your own view); no sound. On a semi-tethered jailbreak
(checkra1n) the host is off after a reboot until you jailbreak again.

Results of every test are in [`docs/spikes/`](docs/spikes/README.md).

## How it works

```
 your phone (Control)                        the phone being controlled (host)
┌──────────────────────┐   Wi-Fi, TLS 1.3   ┌──────────────────────────────────────────────┐
│ Mirror app           │◄───── screen ──────│ mirrord  root daemon, shipped in the app     │
│ libmirror (C core)   │────── input ──────►│  ├ capture  CARenderServer → JPEG/zlib tiles │
└──────────────────────┘                    │  ├ input    iOS 6: HID events from mirrord   │
 the Mac app: same core                     │  │          iOS 12: agent in SpringBoard     │
                                            │  ├ typing   agent in each app                │
                                            │  └ Bonjour  _mirror._tcp, port 5959          │
                                            │ mirrorctl  setuid helper: on / off / status  │
                                            │ Mirror app  This device tab → mirrorctl      │
                                            └──────────────────────────────────────────────┘
```

- **`libmirror`** (C99, in `core/`) does everything both sides share: framing, TLS 1.3, SRP
  pairing, the stores of keys and trusted devices, and the screen tiles. The iPhone app, the Mac
  app and the host all use it.
- **`mirrord`** is shipped inside the app and runs as root only while the host is on. It captures
  the screen with `CARenderServerRenderDisplay`, sends the tiles that changed, and injects
  input: straight from the daemon on iOS 6, through a tiny agent inside SpringBoard on iOS 12
  (which ignores input from daemons). Typing goes through the agent in each app, into the text
  field that has the focus.
- **`mirrorctl`** is the kill switch: a setuid helper the app calls to turn the host on and off,
  set it up, and check it really stopped.

The design and the reasons behind it: [`docs/architecture.md`](docs/architecture.md) and the
decision log, [`docs/decisions.md`](docs/decisions.md).

## Build it

The iOS parts build on a Mac with **Xcode 13.2.1**, the **Swift 5.6.3** toolchain (to compile)
and the **Swift 5.1.5** runtime (shipped in the IPA so it runs on iOS 6), plus OpenSSL 3 built for
iOS. Here, that Mac is a build server driven over SSH by `build.sh`. The steps themselves are in
[`scripts/build-native.sh`](scripts/build-native.sh) and [`scripts/build-app.sh`](scripts/build-app.sh)
(compile, swap in the 5.1.5 runtime, set the minimum to iOS 6, ad-hoc sign, package).

```sh
./build.sh native host     # C parts for iOS: libmirror, mirrord, mirrorctl, the agent
./build.sh app full        # → build/ipa/mirror_ios6.ipa
./build.sh app client      # → build/ipa/mirror-client_ios6.ipa
./build.sh test            # core unit tests on macOS (Homebrew OpenSSL 3)
./scripts/build-mac.sh     # the Mac app → build/mac/Mirror.app
```

No third-party code is used without a security scan first. The icons are
[Phosphor](https://phosphoricons.com) (MIT), rendered by `scripts/build-icons.sh`.

## Repository

| Path | What |
|---|---|
| [`app/`](app/) | The iPhone app (Swift): Control, This device, the viewer |
| [`core/`](core/) | `libmirror`, the shared C core, and its tests |
| [`host/`](host/) | `mirrord` (host daemon), `mirrorctl` (kill switch), the iOS 12 input agent, launchd files |
| [`mac/`](mac/) | The Mac app ([guide](mac/README.md)) |
| [`tools/`](tools/) | `mirror-cli`: test host and test client on the Mac or a phone |
| [`lab/`](lab/) | The probes that measured each iOS version before the app was written |
| [`scripts/`](scripts/) | Build scripts, icons, Mac screenshots |
| [`docs/`](docs/README.md) | Research, architecture, plan, decisions, test results. **Start with [`docs/README.md`](docs/README.md)** |

The pictures in this README: [`docs/screenshots/README.md`](docs/screenshots/README.md) says how
they were taken.

## License

GPL-3.0-or-later ([`LICENSE.txt`](LICENSE.txt)). Phosphor icons: MIT
(`app/icons/LICENSE-phosphor.txt`).
