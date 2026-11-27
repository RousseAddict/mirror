# Plan

> Date: 2026-11-24 · **Rev. 2 (end of day): Phase 0 is done for the two lab phones**, so
> Phases 2–4 were re-sequenced from measured results. Architecture: `architecture.md` ·
> Decisions: `decisions.md` · Results: `spikes/README.md`.

**Principle: de-risk on hardware before writing the app.** Done for iOS 6 and iOS 12:

| | Capture | Input | Wake / unlock |
|---|---|---|---|
| **iOS 6** (4S) | ✅ daemon, global surface | ✅ daemon, no agent | wake ✅ when dimmed; from fully off still to confirm |
| **iOS 12** (5s) | ✅ daemon + `global-capture` | ✅ SpringBoard agent | ✅ agent Home + dismiss the cover sheet |
| iOS 7/8 | unmeasured | unmeasured | unmeasured |

Plus the crypto (ChaCha first, SRP-3072, Argon2id 16 MiB/t=2), the kill-switch launchd
mechanics (both versions) and setuid-in-bundle (both versions) are measured. **What's left is
building.**

```
Phase 0  Feasibility lab ✅ (4S + 5s) ── leftovers folded into the phases below
Phase 1  libmirror core on macOS  ◄── NEXT (no device needed)
   └► Phase 2  Host engine: 2a iOS 6 (no agent) → 2b iOS 12 (+ SpringBoard agent)
         └► Phase 3  App: client + host tab + kill switch (LAN, end to end)
               └► Phase 4  Fleet: iOS 7/8 (iPhone 5, iPad mini), then 5.1.1
                     └► Phase 5  Other clients: Mac app, web client (investigation first)
                     └► Phase 5b Beyond mirroring v1 (connectors, system adapter, MirrorKit)
                           └► Phase 6  Off-LAN (VPN first, then relay)
                                 └► Phase 7  Extras
```

**Phase 0 leftovers** (each rides along with the phase that needs it): INP-8b wake from fully off
(4S) → Phase 2a · KS-2 spawn `mirrorctl` from the sandboxed app, PKG-3 local IPC → Phase 3 ·
NET-2 TLS 1.3 RPK handshake on-device → end of Phase 1 · CAP-4b/c frame-counter gate + hardware
downscale → Phase 2 · ENC-2 client decode cost → Phase 3 · INP-6 text entry, INP-8d passcode
unlock, CAP-5 secure content → Phase 2/3 · iOS 7/8 everything → Phase 4.

---

## Phase 0: feasibility lab

**Goal:** fill the per-version backend matrix (`architecture.md` §2.3) with *measured*
results, and decide go/no-go per host iOS version.

**How:** small standalone C/ObjC binaries in `lab/`, cross-compiled on SERV2
(`xcrun -sdk iphoneos clang -arch armv7 -arch arm64`), signed ad-hoc with entitlements
(`codesign -s - --entitlements x.plist`, or `ldid -S` on-device), `scp`'d to the device and run
as root over SSH. Results go to `docs/spikes/<ID>.md` (one file per spike: setup, raw output,
verdict) and a roll-up table in `docs/spikes/README.md`.

- iOS 5.1.1: binaries built with min 6.0 have `LC_MAIN`, which iOS 5 dyld can't run. Either
  reuse oldpipe's `ios5_start.S` shim or leave 5.1.1 to batch C.
- iOS 12 / 5s: arm64 slice; Amethyst rootful; SSH via the jailbreak's OpenSSH.
- Copying code from reference projects (SimulateTouch, RecordMyScreen, Veency…) requires
  a **security scan first** (org policy). GPL is accepted (D-16), so GPL/AGPL code may be
  reused, but GPL-2.0-only code can't be mixed with GPL-3/AGPL-3 code. Check each project's
  exact terms during its scan.

### Spike board

IDs are shared by all docs. "Src" points to the research doc and its spike number.
**Live status and results: [`spikes/README.md`](spikes/README.md).** As of 2026-11-24 on
the 4S: DEV-0 ✅, CAP-1 ✅, CAP-2 ✅, CAP-4/ENC-1 partial ✅, INP-8 wake ✅, KS-1 ✅, NET-1 ✅,
NET-3 ✅.

| ID | Question | Devices | Src | Decides |
|---|---|---|---|---|
| DEV-0 | Read-only recon: OS, mounts, tools, packages, frameworks | 4S ✅ 2026-11-24 · 5s ⏳ unreachable | `spikes/DEV-0-recon.md` | everything below |
| **Batch A** (highest risk, run first) | | | | |
| CAP-1 | Which capture/HID/codec symbols exist? (`dlsym` table: CARS*, IOSurface*, IOSurfaceAccelerator*, IOMFB*, VT*, MediaRemote, GS*, IOHIDEvent*) | all 5 | 01/S1 | backends to build |
| CAP-2 | Does `CARenderServerRenderDisplay` from a root daemon give **non-black** frames, and how fast? Run with and without `secure-capture`/`secure-mode` entitlements | 4S, 5 (iOS 7), mini (iOS 8), 5s | 01/S2 | D-4; IOMFB fallback needed on 7/8? |
| INP-1 | Can a root daemon with HID entitlements press **Home** via `IOHIDEventSystemClientDispatchEvent`? (with/without entitlements, root vs mobile) | 5, mini, 5s | 02/1 | tweak needed on 7–12? |
| INP-2 | Can the same daemon **tap**: icon, in-app, alert, keyboard? Sender-ID variants | 5, mini, 5s | 02/2 | same |
| NET-1 | AEAD throughput on `no-asm` OpenSSL: ChaCha20-Poly1305 vs AES-128-GCM, 16 KiB | 4S, 5, 5s | 03/S1 | cipher order; rebuild OpenSSL with asm? |
| NET-3 | SRP-6a 3072 (RFC 5054 vectors) + Argon2id tuning; time and memory | 4S, 5s | 03/S3, S4 | D-7 parameters |
| PKG-2 | IPA path: setuid helper honoured? sandboxed? can it write `/Library/LaunchDaemons` and `launchctl load`? (4S: `/private/var` not nosuid ✅ DEV-0; vpnold proves the rest on iOS 6) | **5s**, 4S | 02/10 | D-9 on iOS 12 |
| KS-1 | launchd: load from `/var/run`, unload, plist delete, reboot, `KeepAlive.PathState` | 4S, 5s | `host-kill-switch.md` §5 | D-15 mechanism |
| KS-2 | setuid `mirrorctl` spawned from the AppSync app (euid 0, can run `launchctl`); `/usr/libexec` fallback on 12 | 4S, 5s | same | D-9, D-15 |
| **Batch B** | | | | |
| INP-3 | iOS 6 input agent in backboardd: SimulateTouch-style feed vs GSEvent path | 4S | 02/3 | iOS 6 input design |
| CAP-3 | IOMFB `GetLayerDefaultSurface` + `IOSurfaceAcceleratorTransferSurface` | 4S, 5, mini | 01/S3 | 7/8 fallback |
| CAP-4 | Change detection: dirty-frame counter vs 64×64 `memcmp` cost on A5 | 4S, 5s | 01/S4 | encoder loop |
| CAP-5 | Screen off/locked/passcode, secure content (password field, video, GL game) | all | 01/S7, S8 | wake policy, UI warnings |
| CAP-6 | Rotation + iPad panel orientation | 5, mini | 01/S9 | orientation field |
| ENC-1 | Encode bench on 4S: ImageIO JPEG q0.5/0.7, zlib L1 per tile; bytes/frame for home, Safari scroll, photo | 4S | 01/S5 | D-5 |
| ENC-2 | Decode + blit bench in a Swift test app on iOS 6 | 4S | 01/S6 | client viewer design |
| NET-2 | TLS 1.3 handshake, mutual Ed25519 RPK, X25519 | 4S ↔ 5s | 03/S2 | D-7 |
| NET-4 | Bonjour matrix; `dns_sd` from a daemon with no run loop; survives lock 30 min | all | 03/S5, S11 | D-8 |
| PKG-1 | Lifecycle: `kill -9` → KeepAlive restart; respring; reboot (untethered vs Amethyst); deliberate agent crash → Safe Mode? | all | 02/9 | packaging, crash policy |
| PKG-3 | Local IPC: can the app (`/Applications` unsandboxed vs AppSync-sandboxed) reach a `root:mobile 0660` unix socket and/or 127.0.0.1? Can another sandboxed app? | 4S, 5s | new | architecture §4 local IPC |
| PKG-4 | "Being controlled" indicator: libstatusbar (installed on 4S) vs SpringBoard overlay window; consent via `CFUserNotification` from daemon | all | 02/11, 04/S11 | D-13 |
| KS-3…6 | Kill switch: OFF during a session, frozen daemon, app deleted while ON, agent inert after removal | 4S ↔ client | `host-kill-switch.md` §5 | D-15 |
| **Batch C** | | | | |
| INP-4 | iOS 5.1.1: SpringBoard agent, GSEvent struct layout dump; emulator quirks | iPhone 4 emulator | 02/4, 01/S12 | iOS 5 host scope |
| INP-5 | Buttons: home, double-home timing, power short/long, volume | all | 02/5 | button bar |
| INP-6 | Text: HID page 7 vs `insertText:` tweak vs pasteboard+paste; accents/emoji | all | 02/6, 04/S9 | text path |
| INP-7 | Edge gestures (NC/CC, iPad 4-finger), momentum fling, 60/120 Hz rate, 4-corner coordinate accuracy | 5, mini, 5s, 4S | 02/7, 8, 14 | input pacing |
| INP-8 | Keep-awake (dummy event vs `setIdleTimerDisabled`), wake, passcode unlock by taps | all | 02/12, 13 | session policy |
| ADP-1 | Activator CLI inventory + Flipswitch CLI; do both install on the 5s Procursus? | all | 04/S1, S2, S13 | D-12 bridge |
| ADP-2 | App inventory, launch/kill/frontmost from the daemon | all | 04/S3, S4 | system adapter |
| ADP-3 | Now playing / MediaRemote on 5.1/6 vs 7+ | all | 04/S5 | media remote |
| ADP-4 | Adapter v0 round trip through a sibling app's URL scheme | 4S, 5s | 04/S6 | MirrorKit design |

### 4S-only scope (decided 2026-11-24)
The user asked to validate with the **iPhone 4S (iOS 6.1.3) only for now**. The 4S is already
the reference host (D-10), so nothing on the critical path to a working iOS 6 host + client is
blocked.

| Can be settled on the 4S now | Deferred until the 5s (or iPhone 5 / iPad mini) is reachable |
|---|---|
| CAP-1 (iOS 6 column), CAP-2 on iOS 6, CAP-4, CAP-5, ENC-1, ENC-2, NET-1 (A5), NET-3, INP-3, INP-5/6/8 on 6, KS-1…6, PKG-1, PKG-3, PKG-4, ADP-1 (Flipswitch), ADP-2, ADP-3 on 6 | INP-1/INP-2 (does a plain daemon inject on 7–12?), CAP-2 on 7/8/12 (black frames?), CAP-3 (IOMFB on 7/8), PKG-2/KS-2 on iOS 12 (nosuid), arm64 build checks, NET-1 on A7 |

**Update, same day:** the user connected the **5s by USB** (iOS 12.4.8, checkra1n). From the
deferred column, CAP-2 on 12 (needs `global-capture`), PKG-2 on 12 (setuid OK), NET-1 on A7 and
KS-1 on 12 are now ✅ ([spikes/IOS12-5s.md](spikes/IOS12-5s.md)). INP-1/INP-2 wait for a
go-ahead to press/tap on the phone (Q20). Still deferred: CAP-2/3 on iOS 7/8 (no 7/8 device on
SSH).

Consequences:
- Phases 0 (iOS 6 part), 1, 2 and 3 proceed unchanged. **Phase 4 is where the 5s becomes
  necessary.**
- Clients don't need SSH: any device that can install the client IPA can be the Phase 3
  client. Until then, the Mac test viewer (Phase 2) is the client.
- **Risk:** designing around iOS 6 behaviour. Mitigation: backends are selected at runtime
  behind small interfaces (`capture_*`, `input_*`), and nothing iOS 6-specific leaks into
  `libmirror` or the protocol.

**Exit criteria for Phase 0:**
- For each host iOS version, a capture path and an input path are either **confirmed** or
  **declared unsupported**.
- Cipher, SRP and KDF parameters are fixed.
- The packaging path (deb and/or IPA installer) is chosen.
- `architecture.md` and `decisions.md` are updated, with D-* moved to accepted or revised.

---

## Phase 1: `libmirror` core on macOS (NEXT)

No device needed. C99 + vendored OpenSSL 3.4.6 (macOS build of the same version for tests).
Starts with the repo skeleton: `git init`, `LICENSE` (GPL-3.0-or-later), a project `CLAUDE.md`
from `../CLAUDE.md`, folders `core/ host/ app/ kit/ tools/` next to `lab/` and `docs/`.

1. `mframe` + `mtlv`: framing, channels, fragmentation, priority scheduler, credits.
2. `mtls`: TLS 1.3 only, RPK Ed25519 both sides, exporter binding, **ChaCha20-Poly1305 first**
   (measured 4× faster than AES-GCM on A5 and 2× on A7 with this no-asm build).
3. `mpair`: identities and fingerprints; SRP-6a 3072/SHA-512 with RFC 5054 test vectors;
   **Argon2id m=16 MiB, t=2, p=1** (0.8 s on A5); pairing window (PIN, TTL, tries);
   trusted-client store; password verifier; rate limiter; audit events.
4. `mio`: BSD sockets + GCD C-API sources (the same code runs on iOS).
5. `mtile`: 64×64 dirty-tile diff + per-tile codec choice, **JPEG by default, zlib for flat/UI
   tiles** (ENC-1: zlib took 394 ms and 910 KB on a photo-like 4S frame, but was competitive on
   iOS 12 UI). ImageIO on both macOS and iOS.
6. A macOS CLI pair (`mirror-host-sim`, `mirror-client-sim`) that runs all three pairing modes
   against a synthetic framebuffer.
7. **Fuzzing** of all pre-auth parsing with libFuzzer + ASan (03/S10): 1 h with no crash.

**Exit:** the three pairing modes pass between two macOS processes, tamper/replay/MITM tests
fail closed, and the fuzz run is clean. Then **NET-2**: the same core cross-compiled with
`lab/run.sh` runs one real TLS 1.3 RPK handshake between the 4S and the 5s.

---

## Phase 2: host engine, 2a on iOS 6 (4S), then 2b on iOS 12 (5s)

**2a, iOS 6 (no agent at all):**
- `mirrord`: CARS capture into a **global** IOSurface → tiles → `libmirror` session; input by
  **IOHID dispatch from the daemon itself** (measured: Home, taps, swipes, in-app);
  `SBSUndimScreen` wake (and settle INP-8b: wake from fully off); keep-awake during a session;
  CFUserNotification consent; indicator (libstatusbar is on the 4S); audit log. Host settings
  come from a config file for now.
- **`mirrorctl` + kill switch first**, before any network listener exists. Implement the
  `on|off|status|uninstall` verbs, payload hash check, plist self-check, and `/var/run` vs
  persistent job (`host-kill-switch.md`). A CLI test proves OFF leaves no process, job, port
  or advertisement.
- launchd plist template + entitlements (`host/layout/`), installed by `mirrorctl on`.
- **Mac test viewer** (`tools/`, built on the macOS `libmirror`): it pairs like a real client,
  shows the stream and sends clicks as taps. That lets the host be iterated before the iOS
  client exists.

**2a exit:** from the Mac viewer, pair with a PIN, see the 4S screen at **≥ 10 fps** for typical
UI, open and use an app by tapping, press Home/Lock, and reconnect as a trusted client without
a PIN. Run 10 min with no daemon crash. **`mirrorctl off` during a session passes KS-3/KS-4.**

**2b, iOS 12 (same daemon, plus):**
- `mirrord` signed with `com.apple.QuartzCore.global-capture`; **private** capture surface;
  arm64; runs only from the bundle (D-18).
- **`MirrorInput` SpringBoard agent**, the production version of `lab/agent`: C, no hooks,
  fail-closed, token-protected local channel to `mirrord`, removed by the kill switch. It does
  taps/drags (touchscreen sender read from the registry), Home, and the `WAKE_AND_SHOW_HOME` intent
  (agent Home → dismiss the cover sheet), plus text insertion (INP-6) later.
- launchd 2 specifics (`bootout`), re-jailbreak messaging (checkra1n is semi-tethered).

**2b exit:** same as 2a on the 5s, including wake + unlock from a dark lock screen in one
host-side intent.

---

## Phase 3: the app, client mode + host tab (LAN end-to-end)

> **Status 2026-11-24 (evening): done on the 4S (iOS 6) and the 5s (iOS 12)**
> ([spikes/P3-app-host.md](spikes/P3-app-host.md), [spikes/P3-text.md](spikes/P3-text.md)).
> Kill switch (incl. hung daemon, app deleted, app updated), client both directions, remote
> typing (Unicode), zoom, stats line, auto-reconnect, password login, trusted list, revoke
> (ends the live session), audit log, all exercised through the app UI on both phones.
> **2026-11-25:** passcode unlock (INP-8d) and typing across apps (INP-6b) done on both phones
> ([spikes/P3-passcode-typing.md](spikes/P3-passcode-typing.md)). **2026-11-26:** saved hosts
> fall back to their last IPv4 (D-31).
> Open: iPhone 5 / iPad mini as clients (Phase 4, no SSH); a throttled-link backpressure test
> (no link shaper on the phones); touch latency on an idle 4S radio (warm pings: ~88 ms median).

- New Xcode project from the sibling template (`rousseaddict.mirror`), `IOS6_TARGET` /
  `IOS8_TARGET`, `libmirror` + OpenSSL linked via the bridging header. Follows every iOS 6
  rule in `00-context.md` §4.
- **Client:** Bonjour browser + saved hosts + manual IP; the PIN pairing screen; login (host
  ID + password, "remember"); viewer (CALayer, pinch/pan, rotation); touch mapping; button bar;
  keyboard → `TEXT`; connection stats overlay.
- **Host tab + Settings kill switch:** the master Host toggle (default OFF) with the
  "OFF ✓ verified" line, "Set up host engine" (one-time root password), Force stop, and
  "Keep host on after restart". Talks to `mirrord` over local IPC (per PKG-3): pairing window
  with PIN, trusted clients, password set/generate, capability toggles, audit log, daemon health
  (running/backends chosen). Security-weakening actions are locked during a remote session.
- `build.sh [full|client|all] [ios6|ios8|all]` builds **two IPA flavours** from one project:
  `mirror_iosN.ipa` (client + dormant host payload) and `mirror-client_iosN.ipa`
  (`-D MIRROR_CLIENT_ONLY`). Add them to `cydia/apps.conf` when ready. A `.deb` is optional
  and later.

**Exit:** the 4S and the 5s control each other over Wi-Fi in both directions; the iPhone 5
(iOS 7) and iPad mini (iOS 8) work as clients. All three pairing modes, revoke, reconnect
after a Wi-Fi drop (03/S8) and backpressure on a throttled link (03/S7) pass. Touch p95
≤ 80 ms while video streams (03/S6). The kill switch's "OFF ✓ verified" line is green after
every OFF.

---

## Phase 4: fleet expansion

iOS 12 moved into Phase 2b. What remains, in order:
1. **iPhone 5 / iOS 7** and **iPad mini / iOS 8**. These need SSH access (they've only been used
   as IPA targets so far). Re-run the lab kit (`capprobe`, `capbench`, `hidtest`, agent) to learn:
   does CARS need an entitlement or a global surface there; does daemon input work (like 6) or
   need the agent (like 12); iPad landscape panel orientation.
2. **iPhone 4 / iOS 5.1.1** (emulator): GSEvent era. The app needs oldpipe's iOS 5 shims
   (rebuilt stdlib, `AppQueue`), so this goes last and is optional.

**Exit:** `architecture.md` §2.3 is all ✅ or explicitly ❌ with the reason, and the client is
verified on all five devices.

---

## Phase 5: other clients, a Mac app and a web client (investigation)

> **Rev. 2026-11-26 (user):** Phase 5 starts with an investigation: can the client be ported to a
> native Mac app, or run in a browser? The connectors moved to Phase 5b, unchanged (D-32).
> Research: [research/07](research/07-mac-and-web-client.md) (code read, nothing built yet).

- **Mac app: easy.** The core already runs on macOS (`mirror-cli`, unit tests). New: an AppKit
  hosts window + viewer (≈1,000 lines of Swift), a static universal OpenSSL. Core and host
  unchanged. Size S–M.
- **Web client: possible, not easy.** Browsers can't open TCP or run our TLS (mutual certificates,
  exporter-bound SRP). Path: the core + OpenSSL in WebAssembly, our TLS bytes in a WebSocket on
  port 5959, the page served by `mirrord`. Needs an I/O-free core mode, HTTP/WebSocket in
  `mirrord`, Emscripten (security scan). Trade-off: the page's code arrives over plain HTTP. Size L.
- Proposed order: Mac app first (spike: universal OpenSSL + core on SERV2, viewer window against
  both phones); the web client after it, only if wanted (Q31, Q32).
- **2026-11-26: Mac app first (user). Spike done** ([spikes/P5-mac-spike.md](spikes/P5-mac-spike.md)):
  `mac/` + `scripts/build-mac.sh`, built on this Mac with the CLT, core unchanged. Pairing, viewing,
  click/drag/wheel, typing and paste verified against `mirror-cli`'s host; the 4S viewed. Built
  Intel-only for macOS 11+ (Homebrew's static OpenSSL); universal needs OpenSSL from source (scan
  first). Next: hand test on both phones, Bonjour, universal OpenSSL, oldest macOS (Q31).
- **2026-11-26: the connect window is "not intuitive" (user).** Plan C1–C8 + mockup in
  [research/08](research/08-mac-connect-window.md): one list (My phones + Nearby via Bonjour), one
  default button that follows the selection, pairing in a sheet. **Built the same day as the mockup**
  (Q33, D-34; tests in spikes/P5-mac-spike.md round 2). Next: try it on both phones.

---

## Phase 5b: beyond mirroring v1 (was Phase 5; after the client investigation)

> **Rev. 2026-11-24 (user):** start with connectors to the native apps, not the user's own apps.
> Research: [research/05](research/05-native-connectors.md) (no reusable connector exists for
> iOS 6; iOS 12 tools are separate servers with weak auth or no licence → build our own inside
> `mirrord` + agent), [research/06](research/06-call-forwarding.md) (Messenger/WhatsApp/Viber
> calls can't be forwarded on this fleet: the apps need iOS 15+; realistic = cellular call
> control without audio). Proposed order, pending Q27–Q29:
> 1. Messages read + contacts (`sms.db`, `AddressBook.sqlitedb`, read-only, iOS 6 + 12). S.
> 2. Messages send (IMCore via the agent on 12; a spike decides iOS 6). M.
> 3. Phone control: incoming-call card, answer/decline/end, dial, call log (only if a host has a SIM). S–M.
> 4. Notification mirror (BBServer hook) for Messenger, Onegram, Mail… M; needs Q27.
> 5. Zero-code checks: Continuity 5s → iPad mini; Messenger 111 / Onegram login + call test on the 4S.
> The older list below (system adapter, Activator, MirrorKit) stays valid for later.

Build order from research/04 §9:
1. **System adapter:** app list with icons, launch/kill, open URL, frontmost app; device
   dashboard (battery, storage, Wi-Fi, iOS); full-res screenshot on demand.
2. **Activator / Flipswitch bridge:** home, switcher, lock, respring, media keys, toggles
   (Wi-Fi/airplane with an **auto-revert guard** so we can't cut our own link).
3. **MirrorKit v0:** drive sibling apps through their existing `appname://` verbs from a native
   remote on the client.
4. **Alerts to host** and clipboard sync (opt-in).
5. **Media remote** (MediaRemote 7+, SpringBoard path on 5/6).
6. **MirrorKit v1** in one sibling app first (podcold or jellyold): state push, lists, d-pad,
   search. That gives a TV-style remote for the media apps.

Client side: remote templates (media, d-pad, list, search, generic form) chosen by `role`.

---

## Phase 6: internet

- **Zero-code interim:** put both devices on the same VPN (vpnold already gives iOS 6 a
  modern OpenVPN client) and use manual IP.
  - What the code allows today (read 2026-11-25): the host listens on TCP 5959 on **every IPv4
    interface**, a VPN tunnel included, and doesn't filter by source address (the peer IP is only
    logged). The client resolves **IPv4 only**. So an IPv4 VPN in which the two phones can reach each
    other works with "Connect by address" (PIN or host password each time).
  - Bonjour and `.local` names don't cross a VPN. Saved hosts also keep the last IPv4 they were
    reached at and try it when the name fails (D-31, ~5 s extra), so a host last reached at its
    home-LAN IP is found again through a VPN that routes the home LAN.
  - Easiest first check: a VPN server on the home router, the client phone off-site, the host
    on home Wi-Fi with no VPN of its own; connect to the host's LAN IP.
  - Never port-forward 5959 to the internet: pairing from outside was postponed (Q5).
- **Relay:** a tiny self-hosted rendezvous + relay. Hosts register `host_id → key` and both
  ends dial out; the relay splices TCP and only ever sees TLS ciphertext. Check host-ID
  hijack resistance (03/S9). Password logins from outside the LAN were **postponed** by the
  user (Q5, 2026-11-24); decide then.
- Later option: P2P through stoatold's WebRTC build (ICE/STUN/TURN), only if the relay's
  bandwidth becomes the bottleneck.

---

## Phase 7: extras (pick by need)
H.264 mode for iOS 8+↔8+ (01/S10) · CopyRect for scrolling · file browser/transfer
(read-only first) · remote shell (paired + host-enabled only) · QR pairing (ZBar on 5/6,
AVCaptureMetadataOutput on 7+, after a security scan) · multi-viewer (1 controller + N
viewers) · generic UI-tree tweak (04/S7) · RFB-compat module for desktop viewers ·
non-jailbreak view-only host on iOS 12 via ReplayKit.

---

## Risk register

| Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|
| CARS returns black on iOS 7/8 | medium | host on 7/8 needs a fallback | try the `global-capture` entitlement (fixed it on 12) and a global surface (needed on 6); then IOMFB + accelerator |
| ~~HID dispatch from a daemon is refused on 7–12~~ | **measured**: OK on 6, refused on 12 | — | SpringBoard agent, proven on 12 (INP-2b) |
| A SpringBoard agent crash resprings the phone | low–medium | bad UX, possible Safe Mode | tiny C agent, no hooks, fail-closed; crash counter disables it after N crashes; only installed while the host is ON |
| A remote controller taps a dangerous system alert (e.g. "Install Now" for an iOS update, which removes the jailbreak) | low | lose the jailbreak | client warns or asks to confirm on known system alerts (Phase 3+) |
| iOS 6 global capture surface readable by other processes | low | screen contents leak locally | allocate per session, free at session end; iOS 6 has no private alternative (measured) |
| A5 too slow for usable fps | medium | laggy host on 4S/mini | ½-scale via IOSurfaceAccelerator, idle throttling, JPEG for photo tiles, cap at 10 fps |
| `no-asm` OpenSSL too slow for the stream | low–medium | CPU contention with capture | ChaCha first; rebuild OpenSSL with asm if NET-1 fails |
| iOS 12 jailbreak is semi-untethered | certain | host offline after a reboot until re-jailbreak | UI messaging; nothing to do technically |
| setuid/IPA installer broken on iOS 12 | **low** (setuid honoured in the bundle, measured; the sandboxed-app spawn, KS-2, is still to test) | the one-IPA host fails on the 5s | `/usr/libexec/mirror/` copy; `.deb` as last resort (D-9) |
| Kill switch reports OFF while something still runs | low | user trust, security | the app verifies independently (process, job, port, Bonjour); the plist self-check in the daemon; root "Force stop" path (D-15) |
| Security bug gives a stranger full device control | low if D-7/D-13 are followed | severe | PAKE, pinned keys, fuzzing, host-opened pairing window, default-off risky capabilities, audit log |
| License incompatibility between reused projects | low–medium | can't ship a combined binary | mirror = GPL-3.0-or-later (D-16, Q19); avoid GPL-2.0-only code; record each reused project's license in its scan note |

---

## Immediate next steps (rev. 4, 2026-11-24 evening)
1. ✅ Phases 0–3 on the 4S and 5s (spikes/README.md).
2. **Phase 4: host part skipped** (user, 2026-11-24, Q26). iOS 7/8 *hosts* stay untested (the
   code has fallbacks, spikes/P3-text.md §6); the user tests the *client* IPA on the iPhone 5 /
   iPad mini later.
3. **Phase 5 is now the Mac/web client investigation** (user, 2026-11-26, D-32; research/07 done:
   Mac app easy, web client possible but large). Mac app first: **spike done** (spikes/P5-mac-spike.md). The connectors below are
   Phase 5b.
   **Phase 5b starts with existing connectors to the native apps** (Phone, Messages, contacts,
   notifications, calls incl. VoIP apps like Messenger), not with the user's own apps
   (user, 2026-11-24). Research: research/05-native-connectors.md (connectors; build order
   Messages read → Messages send → Phone control → notification mirror → Continuity spike) and
   research/06 (call audio / VoIP). Q8 is parked.
   **Dropped by the user (2026-11-24):** host "being controlled" indicator, trust-policy prompt
   (Q7), auto-off timer, and the OpenSSL check (Q15). Note: org policy still requires a security
   scan of third-party code before it ships, so Q15 comes back before any distribution.
4. Small leftovers: a link-shaper backpressure test. **Done 2026-11-25:** INP-8d (passcode unlock:
   keypad + taps, after fixing a SpringBoard crash) and INP-6b (typing in Safari, web pages,
   Settings, Spotlight on both phones), spikes/P3-passcode-typing.md, D-30. New from it: saved
   hosts by `.local` name fail while the host's radio dozes; iOS 6 web pages that submit on an
   Enter key event. **Done 2026-11-26:** saved hosts fall back to their last IPv4 (D-31; also
   helps over a VPN), installed on both phones. Still open: a dozing host that answers no ARP.
