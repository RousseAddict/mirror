# 00 — Context: what we already have

> Date: 2026-11-24 · Status: **research** · Author: planning session
>
> Survey of the sibling projects in `~/Documents/perso/jellyold/` (and `../ios12-revival`)
> to find what **mirror** can reuse instead of rebuilding. Everything here was read
> locally from those repos; nothing was downloaded.

---

## 1. The idea in one paragraph

One app, two modes:

- **Host ("receive")**: runs a server on the device to be controlled. It streams the
  *whole device* screen (not just its own UI) and accepts remote touches, buttons and
  text. It also exposes higher-level actions that don't need pixels (launch an app,
  clipboard, media keys...).
- **Client ("control")**: discovers or dials a host, authenticates (one-time token,
  remembered client, or `clientId + password`), shows the remote screen and turns local
  touches into remote input.

Same template as the other `*old` apps: Swift UI built on SERV2, fat armv7 + arm64 IPA,
distributed through the RousseAddict Cydia repo.

Working name: **mirror** (bundle id `rousseaddict.mirror`). The other apps follow an
`xxxold` naming pattern, so `mirrold` could match them. That's still open (see `open-questions.md`).

---

## 2. Device fleet (all jailbroken)

| Device | SoC / arch | RAM | iOS | Jailbreak | Seen in |
|---|---|---|---|---|---|
| iPhone 4 (Light Touch emulator) | A4 · armv7 | 512 MB | **5.1.1** | yes (Cydia + AppSync) | `oldpipe` iOS 5 branch |
| iPhone 4S (**lab host**, `root@192.168.0.40`) | A5 · armv7 | 512 MB | **6.1.3** | p0sixspwn | `vpnold`, all `*old` apps; recon in `spikes/DEV-0-recon.md` |
| iPhone 5 | A6 · armv7s | 1 GB | **7.x** | yes | all `*old` apps |
| iPad mini 1st gen | A5 · armv7 | 512 MB | **8.x** | yes (Filza installs) | `jellyold`, `oldpipe` ios8 builds |
| iPhone 5s (**lab**, `192.168.0.59`, SSH **over USB only**: `iproxy 2222:44`) | A7 · **arm64** | 1 GB | **12.4.8** | **checkra1n** (semi-tethered, Cydia/Elucubratus) | lab results in `spikes/IOS12-5s.md`. Not the 12.5.8/Amethyst phone `../ios12-revival` describes |

**Range to support: iOS 5.1.1 → 12.5.8.** The private-API landscape for screen capture and
input changes at **iOS 7** (backboardd takes over HID from SpringBoard, GSEvent → IOHIDEvent)
and again around **iOS 9–11** (framebuffer access, 64-bit only). So the host needs
per-version backends. The client side is ordinary UIKit and is easy.

Implication: **the host requires a jailbreak.** No iOS version lets a sandboxed app inject
touches into other apps. Full-screen capture without a jailbreak only exists from iOS 11
(ReplayKit broadcast extension, view-only). Details in `research/01` and `research/02`.

---

## 3. Reusable assets from sibling projects

### 3.1 Build pipeline: reuse as-is
- `../CLAUDE.md` (template) + `../build.sh` (template): compile with Swift **5.6.3**
  (`org.swift.563202208261a`), ship the Swift **5.1.5** runtime dylibs, `vtool` down to
  `min 6.0`, ad-hoc sign, zip as IPA. Dual-target `IOS6_TARGET` / `IOS8_TARGET` flags.
- Shipped sibling IPAs are **fat armv7 + arm64**. Their rpaths are `/usr/lib/swift` first,
  then `@executable_path/Frameworks`. On iOS 12.2+ the OS Swift runtime is used, so one IPA
  family can cover the 4S through the 5s. (Verified on `oldpipe_ios8.ipa`: `lipo` reports
  `armv7 arm64`.)
- **iOS 5** is possible but expensive: `oldpipe` branch `ios5-experiment` needed a
  rebuilt 5.1.5 stdlib (Swift class-bit side table), a hand-written `start`, reexport
  shims, and **no Swift `Dispatch` overlay** (only the GCD C API). Lesson for mirror:
  **keep the host's privileged core in C/ObjC**, so iOS 5 support only costs the
  UI app's shims, not the capture/inject engine.

### 3.2 Embedded OpenSSL 3.4.6 + libcurl
- Fat static libs in `podcold/ThirdParty/curl/` (also copied into `vpnold/ThirdParty/openssl/`).
- Confirmed on iPhone 4S iOS 6 with hardware AES. Gives us TLS 1.3, AES-GCM,
  ChaCha20-Poly1305, X25519/Ed25519, HKDF, scrypt/PBKDF2 on every device.
- Known traps already solved: `atomic_stubs.S` (`__atomic_is_lock_free` must return 0 for
  size > 4 on armv7), `curl_global_init` once-init on a serial queue.

### 3.3 Root on the device: the `vpnold` pattern
- `vpnold` ships helper binaries **inside the .app** and makes them setuid-root after
  install: `chown root:wheel` + `chmod 4755`, done from an in-app "Fix permissions" step.
  That step runs `su` over a pty (`run_as_root()` in `root_helper.c`) with the root
  password typed into a `UIAlertView`. **Every install resets the bits**, so onboarding
  re-runs it.
- The Swift UI drives the privileged process over a **localhost management socket**
  (`127.0.0.1:7505`, `CFStreamCreatePairWithSocketToHost`). This is the same split we want:
  **mirror.app (UI) ⇄ mirrord (root engine)**.
- `vpnold/RESEARCH.md` already worked out cross-compiling C for armv7 iOS 6 and copying
  stripped SDK headers (`net/route.h`, `sys/kern_control.h`) from the macOS SDK.

### 3.4 Screen capture prior art: `shot6.c` (ios12-revival vendor tree)
`../../ios12-revival/vendor/WAClassic/tools/shot6/shot6.c` is a root CLI screenshot tool for
**iOS 6**:
- `dlopen`s `IOSurface.framework` (private on iOS 6) and `QuartzCore`.
- Creates a **linear** BGRA `IOSurface` ("the framebuffer is tiled", so it doesn't read the
  hardware surface directly).
- Calls `CARenderServerRenderDisplay(0, CFSTR("LCD"), surface, 0, 0)`, then wraps the
  pixels in a `CGImage` → PNG.

That's the seed of mirror's iOS 6 capture backend. It's upstream vendored code (not
written in-house), so treat it as a strong lead, not a device-verified fact, until spike
S1 runs.

### 3.5 VNC client plan: `archive/vncold/Plan.md`
An unbuilt plan for an **RFB/VNC viewer on iOS 6**: RFB 3.3 handshake, VNC DES auth,
Raw → Hextile → ZRLE decoders, `CGBitmapContext` framebuffer in a zoomable `UIScrollView`,
touch → `PointerEvent`, offscreen `UITextField` → `KeyEvent`. It contains milestones, a file
layout and a risk table. **The mirror client can absorb most of it**, whether or not the
wire protocol ends up being RFB (see `research/03`).

### 3.6 WebRTC compiled for iOS 6: `stoatold`
- `stoatold/docs/compiling-webrtc-for-ios6.md`: Google WebRTC built armv7 + arm64, deployment
  7.0 → binary-patched to 6.0, weak-linked `VideoToolbox`/`Metal`/`Network`.
- **Two-way voice confirmed** on iPhone 4S iOS 6 and iPhone 5 iOS 7. Video paths compile
  but have never run.
- Relevance: an *optional* later path for **internet mode**, using ICE/STUN/TURN NAT
  traversal plus DTLS, with the screen stream on a data channel or video track. It's heavy.
  LAN mode should not depend on it.

### 3.7 Relay/bridge pattern
- `archive/signold/relay.py`, `stoatold/bridge/` (TypeScript): a small server bridges what
  old iOS can't do. For mirror this becomes the **rendezvous + relay** for internet use (both
  devices dial *out* to it, so no port forwarding is needed).

### 3.8 Test harness
- **Light Touch emulator** (`../../LightTouchMac-bigsur`, `tools/lt-device.py`): iPhone 4 on
  iOS 5.1.1, jailbroken, SSH via usbmux forward. `idevicescreenshot` works.
  Two emulated devices could even test host ⇄ client locally.
- `oldpipe` automation URL scheme (`oldpipe://tap/0`, `oldpipe://press/playTapped`,
  `snapshot`, `back`, `scroll/<y>`) driven by `uiopen` from a root shell. That's a ready-made
  precedent for **"connect to an app directly"** (research/04).

### 3.9 Distribution
- `cydia/apps.conf` + GitHub Actions → flat APT repo. IPAs are wrapped into debs with
  `firmware` bounds per build (`_ios6`, `_ios8`, …).
- A host that needs a **LaunchDaemon** may need the deb to carry a
  `/Library/LaunchDaemons/*.plist` + `postinst`, beyond the current IPA-in-a-deb
  wrapping. That's a packaging change to plan for (see `plan.md`).

---

## 4. Rules inherited from the siblings (apply from day 1)

From `oldpipe/CLAUDE.md` and `stoatold/CLAUDE.md` (all confirmed crashes or jank on iOS 6):

- No `UIAlertController`, `NSURLSession`, `NSStream getStreamsToHost` (iOS 8), `tintColor`
  (iOS 7), `addingPercentEncoding`, `DispatchQueue.global()` (compiles to iOS 8 `qos:` form).
- `static let` serial queues only. Each `DispatchQueue(label:)` is a thread, and the 4S dies
  of thread-stack OOM.
- `as? Int` on `NSNumber` returns nil on the 5.1.5 runtime; go through `NSNumber`.
- `UILabel.backgroundColor = .clear`, `UIButton(type: .custom)`, no post-2012 Unicode glyphs.
- `viewDidLoad` minimal, heavy layout in `viewDidAppear`; `UIScreen.main.bounds` for width.
- Don't use the variadic `UIAlertView(... otherButtonTitles:)` convenience init (it traps on
  the 5.1.5 runtime); build alerts property-by-property like `vpnold/RootFix.swift`.
- Any new open-source dependency gets a **security scan before it is cloned/used** (org
  policy; see how `vpnold/RESEARCH.md` documents the OpenVPN scan).

---

## 5. What this means for mirror (summary)

| Need | Already have | Gap |
|---|---|---|
| Build/package for iOS 6–12 | template pipeline, fat IPA | LaunchDaemon packaging in deb |
| Crypto/TLS on iOS 6 | OpenSSL 3.4.6 | pairing protocol design (research/03) |
| Root execution | vpnold setuid helper + `su` pty | long-running daemon (launchd) vs spawn-on-demand |
| Screen capture | `shot6.c` (iOS 6, CARenderServer) | iOS 5, 7, 8, 12 backends; streaming rate; encoding (research/01) |
| Input injection | — | everything (research/02) |
| Client viewer | vncold plan | decoder for whatever encoding we choose |
| Internet reachability | relay pattern, WebRTC build | rendezvous/relay server (research/03) |
| Testing | Light Touch iOS 5 emulator, uiopen automation | two-device harness |
