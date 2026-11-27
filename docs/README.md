# mirror — docs index

Remote control between two legacy iOS devices, iOS 5.1.1 to 12.5.8. One app with two modes:
**Host** (the device being controlled; runs the server) and **Client** (controls a host).

Everything we investigate, decide and plan goes in this folder, so the reasoning survives
between sessions. Rule of thumb: research goes in `research/`, conclusions go in the
top-level docs, and every decision gets a line in `decisions.md`.

## Files

| File | What it holds | Status |
|---|---|---|
| [00-context.md](00-context.md) | Device fleet, what sibling projects already give us (build pipeline, OpenSSL, root helper, `shot6`, vncold plan, WebRTC) | done |
| [research/01-screen-capture.md](research/01-screen-capture.md) | Full-device screen capture + frame encoding, per iOS version | done (web research; unverified on device) |
| [research/02-input-and-host-runtime.md](research/02-input-and-host-runtime.md) | Touch/button/text injection, and where the host's privileged code runs (daemon vs tweak) | done (web research; unverified on device) |
| [research/03-network-pairing-security.md](research/03-network-pairing-security.md) | Transport, discovery, the three pairing modes, wire protocol, threat model | done |
| [research/04-beyond-mirroring.md](research/04-beyond-mirroring.md) | Remote features that don't need pixels: app launch, media keys, clipboard, "connect to an app directly" | done (web research; unverified on device) |
| [research/05-native-connectors.md](research/05-native-connectors.md) | Phase 5b: existing connectors to Messages, Phone, contacts, notifications; Continuity; Bluetooth profiles; ranked build order | done (web research + P5-recon; spikes P5-S1…S6 open) |
| [research/06-call-forwarding.md](research/06-call-forwarding.md) | Phase 5b: forwarding calls (Messenger & co., cellular) to the client; app support reality check, call control, Continuity, audio-relay feasibility | research done 2026-11-24 |
| [research/07-mac-and-web-client.md](research/07-mac-and-web-client.md) | Phase 5 (investigation): porting the client to a native Mac app (easy, core unchanged) or a browser (WebAssembly + WebSocket pipe, page served by the host) | research done 2026-11-26 (code read, nothing built) |
| [../README.md](../README.md) | **Project README**: what Mirror does, iPhone screens (iOS 6 + 12), install, use, security, what's tested, how it works, build | 2026-11-26 |
| [screenshots/README.md](screenshots/README.md) | How the README's iPhone pictures were taken (no tap on the glass, no session for host screens), privacy notes, findings | 2026-11-26 |
| [../mac/README.md](../mac/README.md) | **Mac client user guide**: install, pairing, controls, the phones window, troubleshooting, security, limits, with screenshots (`scripts/mac-screenshots.sh`) | 2026-11-26 |
| [research/08-mac-connect-window.md](research/08-mac-connect-window.md) | Phase 5: making the Mac connect window intuitive (one list with Nearby, one default button, pairing sheet); plan C1–C8 + a clickable mockup | **implemented** 2026-11-26 (Q33, D-34) |
| [architecture.md](architecture.md) | Proposed architecture: components, processes, per-version backends, protocol, security, packaging | proposal |
| [plan.md](plan.md) | Phased plan: measured status table, Phases 1–7, risks, next steps | rev. 2: Phase 0 done, Phase 1 next |
| [host-kill-switch.md](host-kill-switch.md) | The Host master toggle: what "off" guarantees, the permanent flag-gated job + `mirrorctl`, verification, UI, spikes KS-1…8 | **implemented**, verified on iOS 6 + 12 |
| [decisions.md](decisions.md) | Decision log (what, why, date, status) | D-1, D-2, D-8, D-9, D-10, D-14, D-15, D-16 accepted; rest proposed |
| [open-questions.md](open-questions.md) | Questions for you and technical unknowns mapped to spikes; answered ones at the bottom | Q26 new (Phase 4 SSH) |
| [spikes/README.md](spikes/README.md) | **All spike results**, newest first. Phase 3 app on both phones: [P3-app-host.md](spikes/P3-app-host.md), round 2 (typing, viewer, reconnect, KS-4/5): [P3-text.md](spikes/P3-text.md), UI icons + full screen: [P3-ui-icons.md](spikes/P3-ui-icons.md), passcode unlock + typing across apps: [P3-passcode-typing.md](spikes/P3-passcode-typing.md). Phase 0: 4S: DEV-0, CAP-1, CAP-2 (+CAP-4/ENC-1/INP-8 partial), KS-1, NET-1/NET-3. 5s over USB: [IOS12-5s.md](spikes/IOS12-5s.md). Raw outputs in `spikes/raw/`, evidence images in `spikes/img/` | Batch A done on both, except input (Q20) |
| `../lab/` | Probe sources + `run.sh` (build on SERV2 → run on the device over SSH). Credentials in git-ignored `lab/.env` | in use |

## Where things stand (2026-11-24, rev. 2)
- **The host needs a jailbreak (accepted); the client doesn't.** The host engine is a root
  daemon shipped **inside the same IPA** as the app. It stays dormant until the **Host toggle**
  (the kill switch) is turned on, and turning it off provably stops and unregisters it.
  There are two IPA flavours: full (client + host) and client-only.
- v1 is home Wi-Fi only; VPN comes later. GPL is OK.
- The 4S (iOS 6.1.3) recon confirms setuid works inside the app bundle, and Flipswitch,
  libstatusbar, RocketBootstrap and Substrate Safe Mode are installed. Activator isn't.
- **Measured on real hardware:**
  - Full-screen capture works from a root process on iOS 6 (no entitlement) and on iOS 12
    (needs `com.apple.QuartzCore.global-capture`).
  - The kill-switch launchd mechanics work on both.
  - ChaCha20 is the cipher, and the pairing crypto is cheap (< 0.1 s on A5).
  - **Input on iOS 6 works from the plain root daemon:** Home, taps, swipes and in-app taps, with
    no tweak and no entitlement. So the iOS 6 host needs no code inside iOS processes at all.
  - **iOS 12 ignores daemon-dispatched input, but the same events sent from a tiny SpringBoard
    agent work:** Home wakes the screen and a swipe opens the Today view. See
    [spikes/INP-1-2.md](spikes/INP-1-2.md) and
    [spikes/INP-2b-ios12-agent.md](spikes/INP-2b-ios12-agent.md).
  - On iOS 12 the agent also **unlocks a no-passcode lock screen** (by dismissing the cover sheet)
    and taps icons, in-app controls and system alerts. Full input works on both lab phones.
  - With a passcode (5s, 2026-11-25) "Unlock" shows the keypad (a Home press; dismissing the cover
    sheet there crashes SpringBoard) and keypad taps unlock. Remote typing works in UIKit fields,
    web pages and Spotlight on both phones ([spikes/P3-passcode-typing.md](spikes/P3-passcode-typing.md), D-30).
  - **Open:** iOS 7/8 behaviour.
- **The biggest unknowns are on iOS 7–12:** do screen capture and touch injection work from a
  plain daemon, or do we need code injected into backboardd/SpringBoard? Phase 0 probes answer
  this on real devices before any app code is written.
- Pairing covers all three requested modes: one-time PIN, trusted client, and
  host-ID + password (generated or typed on the host).

## Conventions
- Claims in research docs are tagged **[confirmed: source]**, **[inferred]** or **[unknown]**.
- iOS versions are always written per column: 5.1 / 6 / 7 / 8 / 9-10 / 12.
- No third-party code is cloned or built until it has had a security scan (org policy).
  Each research doc lists the projects that would need one.
