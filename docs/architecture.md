# Architecture (proposed)

> Date: 2026-11-24 (rev. 2 same day: IPA flavours, kill switch, GPL, LAN-first confirmed) ·
> Status: **proposal, pending Phase 0 spikes**. Synthesised from `00-context.md` and
> `research/01`–`04`; user answers in `open-questions.md` → Answered.
> Decisions referenced as `D-n` are in `decisions.md`.

---

## 1. One app, two modes, but not one process

The user asked for "server and client embedded in the same app". From the user's point of
view they are: one install, one icon, one UI with a **Host** tab and a **Client** tab.

Underneath, the **host engine cannot live in the app process** (D-2):

| Constraint | Source |
|---|---|
| An iOS app is suspended shortly after it leaves the foreground. That is exactly when the host must work, while the user is in *other* apps. VoIP keep-alive is dead on iOS 10+ for our iOS-15-SDK binary. | research/02 §6.1 (Apple QA1938) |
| A sandboxed app can't capture other apps' pixels (before iOS 11 ReplayKit) or inject touches into them on any version. | research/01 §2, research/02 §2 |
| Input injection on iOS 7+ needs private HID entitlements and/or code in the HID owner process (backboardd/SpringBoard). | research/02 §2.3 |

So the **package** contains the Swift app *and* a root daemon (`mirrord`), plus, where a
version needs it, a tiny injected agent. The app is the UI for both modes. The daemon is
the server.

```
┌────────────────────────── HOST device (jailbroken) ─────────────────────────────┐
│                                                                                   │
│  mirror.app (Swift UI)                 mirrord  — root LaunchDaemon (C/ObjC)       │
│  ┌──────────────────────┐   local IPC   ┌───────────────────────────────────────┐ │
│  │ Host tab:            │◄────────────►│ net:     listener, Bonjour, TLS 1.3,   │ │
│  │  on/off, PIN window, │  (unix sock / │          pairing, sessions, rate limit │ │
│  │  trusted clients,    │   127.0.0.1)  │ capture: CARS | IOMFB | swap-hook      │ │
│  │  password, audit log │               │ encode:  dirty tiles → zlib | JPEG     │ │
│  │ Client tab: (below)  │               │          (+ VT H.264, iOS 8+↔8+)       │ │
│  └──────────────────────┘               │ input:   HID-direct | → agent          │ │
│                                          │ policy:  consent, indicator, keep-awake│ │
│                                          │ system adapter: apps, URLs, media,     │ │
│                                          │   clipboard, Activator, Flipswitch     │ │
│                                          │ adapter hub: 127.0.0.1 for MirrorKit   │ │
│                                          └───────┬───────────────────┬───────────┘ │
│                                                  │ local IPC         │ 127.0.0.1   │
│      MirrorInput.dylib  ◄────────────────────────┘                   │             │
│      (not needed on iOS 6, measured; SpringBoard                     ▼             │
│       on 12, measured need; 5.1 and 7/8 TBD)            sibling apps embedding     │
│      MirrorSB.dylib (optional: indicator, consent,      MirrorKit (jellyold,      │
│       wake, text insert)                                oldpipe, podcold, tvold)  │
└───────────────────────────────────────────────────────────────────────────────────┘
                     ▲  TLS 1.3 (mutual Ed25519 raw public keys) + SRP-6a for PIN/password
                     │  custom framed protocol: control | video | input | clip | file
┌────────────────────┴──────────── CLIENT device (any, no jailbreak needed) ────────┐
│  mirror.app, Client tab:                                                          │
│   host list (Bonjour + saved + manual IP) → pair/login → viewer                   │
│   viewer: tiles → CALayer, pinch-zoom; touches → TOUCH msgs; button bar           │
│     (home/lock/vol); keyboard → TEXT; remotes for app adapters                    │
│  libmirror (C core, shared with mirrord): sockets, TLS, pairing, framing, codecs  │
└───────────────────────────────────────────────────────────────────────────────────┘
```

**The client needs no jailbreak** (D-1): it's ordinary UIKit, networking and image decoding.
Only the host does.

---

## 2. Components

### 2.1 `libmirror`: shared C core (D-11)
Used by `mirrord` **and** the Swift app (through the bridging header). It's one implementation,
it's testable and fuzzable on macOS, and it avoids the Swift `Dispatch` overlay that crashes
on iOS 5.

| Module | Responsibility |
|---|---|
| `mio` | BSD sockets + GCD **C API** `dispatch_source` read/write; non-blocking |
| `mtls` | OpenSSL 3.4.6 (vendored, see 00-context §3.2): TLS 1.3 only, X25519, ChaCha20-Poly1305 first; RFC 7250 raw-public-key Ed25519 on both sides; `SSL_export_keying_material` channel binding |
| `mpair` | SRP-6a (3072-bit, SHA-512, HAP-style) for PIN and password, bound to the TLS exporter; Argon2id password hardening; identity keys + fingerprints |
| `mframe` | 8-byte frame header, channels, fragmentation, priority scheduler, credit-based backpressure |
| `mtile` | tile codec: dirty-tile diff, zlib (system libz), JPEG (ImageIO) encode/decode helpers |
| `mtlv` | TLV encode/decode for control messages |

Verified locally on 2026-11-24 in the vendored `libcrypto.a`/`libssl.a` (armv7 + arm64):
`SRP_*`, Argon2id KDF, `SSL_CTX_set1_server_cert_type`/`SSL_get0_peer_rpk` (RPK),
`EVP_chacha20_poly1305`, `SSL_export_keying_material` are all present. The build is
**`no-asm`** (pure-C crypto). Measured on the 4S (spikes/NET-1-NET-3): ChaCha20-Poly1305
29 MB/s vs AES-128-GCM 7 MB/s per core, so **ChaCha first**; SRP-3072 < 0.1 s; Argon2id
16 MiB/t=2 = 0.82 s.

### 2.2 `mirrord`: the host engine (root LaunchDaemon, C/ObjC)
- launchd (as built, D-21): **one permanent job** in `/Library/LaunchDaemons`, `RunAtLoad`
  (boot marker run), `KeepAlive.PathState` on two flag files, `ThrottleInterval` 3 s, env
  `DISABLE_TWEAKS=1`. It runs a hash-verified copy in `/usr/local/libexec/mirror/`.
- **The process only exists while the Host toggle is on.** Toggle off (**kill switch**) = flags
  deleted → graceful API shutdown → stragglers SIGKILLed → verified by `mirrorctl` *and* the
  app. Driven by the setuid helper `mirrorctl` (fixed verbs). Full design:
  [`host-kill-switch.md`](host-kill-switch.md).
  Settings come from the app over local IPC.
- Signed ad-hoc with entitlements embedded by `codesign -s - --entitlements` (already in the
  pipeline) or `ldid -S`. Required on iOS 12: **`com.apple.QuartzCore.global-capture`**
  (measured: capture is black without it). Likely also `secure-capture` for secure layers
  (CAP-5) and the private HID client entitlements (iOS 7–12, INP-1).
- **Screen-state sequences run host-side, atomically.** The iOS 12 lock screen goes dark within
  seconds, and in the lab a client-paced wake → act sequence was too slow: the user saw the
  screen wake and go off before the next step. So the protocol carries intents (`WAKE`,
  `WAKE_AND_SHOW_HOME`, `UNLOCK_WITH_CODE`) that `mirrord` and the agent execute back to back,
  rather than one network round trip per step. Wake = `SBSUndimScreen` on iOS 6 (dimmed screen;
  fully-off still to verify) and the agent's Home press on iOS 12 (measured). On iOS 12,
  `WAKE_AND_SHOW_HOME` = agent Home → agent dismisses the cover sheet (measured, no passcode); with a
  passcode `mirrord` sends `k` instead: Home → keypad (D-30).
- Runs **from the app bundle only**: iOS 12 denies exec from `/private/var/tmp` (D-18).
  Capture surfaces are private, not global, and it has a SIGTERM handler.
- Backends are picked at runtime from `kCFCoreFoundationVersionNumber`, with each symbol
  `dlsym`-probed (no hard links to private frameworks).

### 2.3 Per-version backend matrix (primary → fallback)

| iOS | Capture (research/01 §9) | Touch & buttons (research/02 §6.3) | Text | Spikes that decide it |
|---|---|---|---|---|
| **5.1.1** | CARS from daemon → CARS inside SpringBoard | **agent in SpringBoard**: GSEvent via `clientPortAtPosition:` + `GSSendSystemEvent` | GSEvent key events → `insertText:` tweak | CAP-1/2, INP-4 (emulator caveats) |
| **6.x** | ✅ **CARS from daemon, measured** (CAP-2: real frames from a root CLI, ~26 ms/frame; wake with `SBSUndimScreen()`); IOSurfaceAccelerator lives in IOSurface.framework for downscaling | ✅ **HID-direct from the daemon, measured** (INP-1-2): `IOHIDEventSystemClientDispatchEvent` drives Home, taps, swipes and in-app taps from a plain root process, no entitlements → **no agent on iOS 6** (D-19). Capture surface must be **global** on 6 | `insertText:` tweak (or HID keyboard events, untested) | INP-6, INP-8b |
| **7.x / 8.x** | CARS from daemon (**verify not black**) → IOMFB `GetLayerDefaultSurface` + accelerator | **HID-direct from daemon** if entitled dispatch works → else agent in backboardd | HID page 7 / `insertText:` | CAP-2, INP-1/2 |
| **9–10** (nice-to-have) | CARS from daemon → backboardd swap hook | HID-direct → agent | same | same |
| **12.x** (lab 5s: **12.4.8 checkra1n**, rootful, semi-tethered) | ✅ **CARS from daemon, measured**: requires **`com.apple.QuartzCore.global-capture`** (black without it); ~13 ms/frame; `SBSUndimScreen` present; private (non-global) surfaces | ❌ HID-direct from a daemon (measured ineffective) → ✅ **SpringBoard agent, measured** (INP-2b): the same IOHID dispatch from inside SpringBoard wakes the screen (Home) and delivers swipes and taps (icons, in-app, system alerts), using the registry-read touchscreen sender `AppleMultitouchN1SPI`. **Unlock (no passcode) = dismiss the cover sheet** (`SBCoverSheetPresentationManager`), measured; **with a passcode never dismiss it** (SpringBoard aborts): Home → keypad, the user taps the code (D-30) | `insertText:` in the same agent | INP-6, INP-8d, KS-2 |

Rule for agents (D-3): **C/ObjC only, no Swift runtime inside SpringBoard/backboardd, fail
closed** (do nothing if `mirrord` is absent), smallest possible hook surface. A crash in
backboardd restarts the whole UI.

### 2.4 `mirror.app`: the Swift UI (both modes)
Built with the standard sibling pipeline (fat armv7 + arm64, `IOS6_TARGET`/`IOS8_TARGET`,
5.1.5 runtime). It follows every rule in `00-context.md` §4.

- **Host tab** (hidden in the client-only flavour): the **Host master toggle = kill switch**
  with its "OFF ✓ verified" line (also in Settings); "Set up host engine"; "Pair new device"
  opens a 120 s window with a 6-digit PIN
  (QR later); trusted-clients list (rename, role, ask/unattended, revoke); password
  (set / generate / disable, allow-remember); audit log; capability toggles (files, shell,
  clipboard…); daemon health (installed, running, version, backend chosen per subsystem).
- **Client tab:** host list (Bonjour `_mirror._tcp` + saved hosts + manual IP); pair (PIN) or
  login (host ID + password, "remember this device"); viewer; per-host "remotes" from
  adapters.
- **Viewer:** a single `CALayer`-backed bitmap at host panel resolution. Dirty tiles are
  decoded off-main on one `static let` serial queue and blitted, with pinch-zoom/pan. The
  client rotates the layer from the `orientation` field. A bottom bar of icons: Home,
  Sleep/Wake, Vol−/Vol+, Unlock, Type, Full screen (App Switcher and an "apps" sheet later).
  **Full screen** (D-29) hides the status bar, title bar and toolbar; a draggable see-through
  button toggles a strip with the same controls, the stats and "leave full screen".
- **Icons** (D-29): Phosphor (MIT), listed in `app/icons/icons.txt`, rendered to PNG masks by
  `scripts/build-icons.sh`; `Icons.swift` tints them (rows: white on coloured tiles).
- **Touch mapping:** client view point → host panel-native normalised `0..65535`. Moves are
  coalesced to ≤ 60 Hz; **down/up are never dropped**. Host timestamps at dispatch.

### 2.5 Adapters: "beyond mirroring" (research/04 §8)
`mirrord` routes non-pixel requests to adapters, all over the same session (control channel,
TLV/JSON payloads):

| Adapter | Lives in | Examples |
|---|---|---|
| **system** | `mirrord` | list/launch/kill apps, open URL, frontmost app, device info, clipboard, full-res screenshot, alerts via `CFUserNotification` |
| **activator / flipswitch** | `mirrord` shelling out to `activator send …`, `switch …`, `uiopen` | home, switcher, lock, respring, media keys, Wi-Fi/BT toggles (with auto-revert guard) |
| **sibling apps** | **MirrorKit** embedded in jellyold/oldpipe/podcold/tvold, connecting to `mirrord` on 127.0.0.1 with a per-boot token passed in the wake URL | TV-style remote: now playing, play/pause/seek, d-pad, lists, search. Costs ~1 KB/s instead of a video stream |
| **generic UI tree** (later) | injected UIKit tweak | dump accessibility/view tree of any app, act on elements |

The client renders adapters with a few **fixed templates** (media remote, d-pad, list
browser, search, generic form), driven by each control's `role`.

---

## 3. Protocol (summary; full draft in research/03 §7)

```
TCP (LAN | relay splice)
 └ TLS 1.3 only · X25519 · ChaCha20-Poly1305 (AES-128-GCM if NET-1 shows it wins on A7)
   · both sides present Ed25519 raw public keys · no 0-RTT
   └ HELLO exchange → one of:
       mode 1  PIN pairing      SRP-6a(PIN) bound to TLS exporter → host accept prompt → trust?
       mode 2  trusted client   pinned keys, nothing else sent → policy: unattended | ask
       mode 3  host password    SRP-6a(Argon2id(password)) → policy → optional "remember"
     └ SESSION_GRANTED{role: view | control}
       └ frames: [chan u8][type u8][flags u8][rsv u8][len u32] payload
           chan 0 control · 1 video · 2 input · 3 clipboard · 4 file · 5 audio(reserved)
           priority: input > control > clipboard > video > file
           video credit-gated (≤ 2 un-ACKed frames, newest wins)
```

**Video payload v1** (D-5): `VIDEO_FRAME{frame_id, ts_ms, n_rects, n×{x, y, w, h, codec, len,
bytes}}`, where `codec ∈ {RAW, ZLIB, JPEG}` (later `COPYRECT` for scrolls). Tiles are 64×64
and adjacent dirty tiles are coalesced. Every frame is panel-native, plus `SCREEN_INFO{w, h,
scale, orientation}` on change. Optional `H264` codec when host and client are both iOS 8+.

**Pairing UX mapping** to the user's request:
- "creating and sharing some token": **mode 1**, a 6-digit PIN shown on the host (QR later).
- "the client is saved": **mode 2**, the host keeps a trusted-clients table and the client
  keeps saved hosts. Both are pinned keys, so no password is stored anywhere.
- "clientid/password, password generated or typed on the server side": **mode 3**. The host
  shows its **host ID** (random 9 digits, a lookup handle, not a secret) and has a password
  that is either generated (~50 bits, shown once) or typed. The host stores only an SRP
  verifier hardened with Argon2id. The client types *host ID + password*. "Remember this
  device" promotes it to mode 2.

---

## 4. Security model (essentials)

- **Who can connect:** only clients that prove a secret (PIN or password, through a PAKE, so
  nothing is brute-forceable offline from a sniffed session) or hold a pinned key. **No
  plaintext or "dev mode" listener in release builds.**
- **Host-side visibility:** every session shows an indicator on the host (overlay or status
  bar item) and is written to the audit log. Pairing always needs a host-side action (opening
  the pairing window), so a device can't be enrolled silently.
- **Per-client role & policy:** `view` / `control`; `ask` / `unattended`.
- **High-risk capabilities** (shell, file write, IPA install, camera/mic/location,
  notification reading) are **off by default**. Each needs a host-side toggle, and
  sensitive ones show their own indicator.
- **Pre-auth hardening:** pre-auth frames ≤ 4 KiB, a 60 s deadline, unknown → close; per-IP,
  per-key and global rate limits; the pairing window allows 3 PIN tries.
- **Local IPC** (app ⇄ daemon) must not let *other* local apps drive the daemon. With the
  IPA-first packaging the app is AppSync-installed and sandboxed. Proposal: the daemon listens
  on `127.0.0.1` (reachable from the sandbox) and requires a **per-boot random token**. The app
  gets the token from `mirrorctl status` on stdout (it's spawned by the app; sandboxed App
  Store apps can't exec it). Unix socket `root:mobile 0660` is the alternative if the sandbox
  allows it. Verified by spike PKG-3.
- **Remote sessions can't weaken the host.** While a remote session is active, the host app
  locks the pairing window, trusted-client edits, password changes and risky-capability
  toggles. A controller who can see the screen could otherwise read a fresh PIN and enrol
  another device. Turning the host **off** always stays available
  ([`host-kill-switch.md`](host-kill-switch.md)).

---

## 5. Packaging & install (D-9, revised 2026-11-24 after the user's answer)

The user prefers **IPAs** (one bundle if possible). The plan is **two flavours from the same
Xcode project**:

| Artifact | Contents | For | Root setup |
|---|---|---|---|
| **`mirror_iosN.ipa`** (full) | app (Client + Host tabs) + host payload in the bundle: `mirrord`, `mirrorctl`, `MirrorInput.dylib` + filter plist, launchd plist template | any jailbroken device that may be controlled | one-time **"Set up host engine"** (root password, `su` over pty: vpnold `RootFix` pattern), repeated after each reinstall |
| **`mirror-client_iosN.ipa`** | app with the Client tab only; no host payload | devices that must never be controllable (e.g. the travel 5s), or non-jailbroken devices | none |
| `mirror.deb` (optional, later) | full flavour + `mirrorctl` in `/usr/libexec/mirror/` | Cydia/Sileo users; the cleanest path on iOS 12 if the bundle is `nosuid` | none (postinst) |

- **One bundle is enough.** The full IPA is the one bundle: the host payload sits dormant
  inside the `.app` and **nothing runs in the background until the Host toggle is turned on**
  (see [`host-kill-switch.md`](host-kill-switch.md)). The client-only flavour exists so a
  device can be made *incapable* of being controlled, not just "switched off".
- `N` follows the siblings: `ios6` (iOS 6/7) and `ios8` (iOS 8+, also the 5s on 12). Both are
  fat armv7 + arm64. `ios5` is optional, later.
- Build: `./build.sh [full|client|all] [ios6|ios8|all]`. The client flavour sets
  `-D MIRROR_CLIENT_ONLY` (hides the Host tab) and skips copying the payload.
- **Verified 2026-11-24 on the 4S (iOS 6.1.3):** `/private/var` is not mounted `nosuid`, so
  the setuid `mirrorctl` inside the bundle works there, as vpnold's `ovpnroot` does
  (`spikes/DEV-0-recon.md`).
- **Verified 2026-11-24 on the 5s (iOS 12.4.8, checkra1n):** `/private/var` *is* mounted `nosuid`,
  yet a setuid binary under `/private/var/containers/Bundle` still runs with `euid=0`; the
  jailbreak ignores the flag (`spikes/IOS12-5s.md`).
- **KS-2 answered (Phase 3):** app-container executables are sandboxed by path, so the helper
  can't drive launchd from the bundle on iOS 6, and on iOS 12 the app can't even spawn it
  without `no-sandbox` (D-22). Hence the permanent flag-gated job (D-21).
- `mirrord` runs from a copy outside the bundle (a container executable would be sandboxed),
  but it checks every second that the bundle's `mirrord` still exists. Deleting the app
  lowers the flags and stops the host (kill switch §2.6).
- **iOS 12** jailbreaks here are rootful (`/Library/...` paths). The lab 5s uses checkra1n, which
  is **semi-tethered**: after a reboot the host stays offline until checkra1n is re-run from a
  computer (Amethyst would be re-run from the phone). The UI says so.

---

## 6. Proposed repo layout

```
mirror/
  CLAUDE.md            from ../CLAUDE.md template + mirror specifics (once Phase 0 settles)
  build.sh             [full|client] × [ios6|ios8] IPAs; full embeds mirrord/mirrorctl/agent
  LICENSE              GPL-3.0-or-later (D-16, pending Q19)
  docs/                this folder
  core/                libmirror (C) + macOS test/fuzz harness
  host/
    mirrord/           daemon: capture/, input/, encode/, session/, adapters/
    agents/            MirrorInput (SB/backboardd), MirrorSB (optional)
    layout/            LaunchDaemon plist, entitlements, DEBIAN/{control,postinst,prerm}
  app/mirror/          Xcode project (Swift UI, both modes)
  kit/MirrorKit/       Swift source for sibling apps (iOS 6-safe)
  lab/                 Phase 0 probes: capprobe, capbench, hidtest, encbench, nettest
  tools/               Mac-side helpers (test viewer, later the relay)
```

---

## 7. What is deliberately *not* in v1
- Non-jailbroken host. iOS 12 ReplayKit view-only is possible later, but it is user-started,
  has a 50 MB extension cap and gives no control.
- Internet reachability: the LAN comes first. Then a tiny self-hosted relay (both ends dial
  out; the relay only sees ciphertext). WebRTC (stoatold's build) is a heavier option for P2P.
- RFB/VNC interop with desktop viewers: optional module later. It needs its own weak-auth
  story. GPL is accepted (2026-11-24), so libvncserver is allowed license-wise after a security
  scan.
- Audio streaming, multi-viewer, file transfer, generic UI-tree tweak: these are later phases.
