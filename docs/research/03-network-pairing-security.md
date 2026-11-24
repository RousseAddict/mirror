# Networking, pairing & security — research

_Date: 2026-11-24 · Track: transport, discovery, pairing/authentication, wire protocol · Scope: mirror HOST ⇄ CLIENT on iOS 5.1.1 → 12.5.8 (armv7 A5/A6, arm64 A7)_

Tags: **[confirmed: source]** = read in a primary or vendor source · **[inferred]** = my reasoning from confirmed facts · **[unknown]** = not verified, needs a spike or more reading.

## TL;DR

- **Transport:** TLS 1.3 (the embedded OpenSSL 3.4.6) over one TCP connection. Each install gets its own **Ed25519 identity key**, used as an RFC 7250 raw public key (or a minimal self-signed cert). Use only TLS_CHACHA20_POLY1305_SHA256 and TLS_AES_128_GCM_SHA256, with ChaCha preferred on armv7. Disable 0-RTT. There is **never a plaintext fallback.** RustDesk's TCP path silently falls back to unencrypted when key verification fails. Mirror must not copy that.
- **Pairing = PAKE inside the TLS tunnel, bound to it.** The PAKE proof covers the TLS exporter value and both key fingerprints, so a LAN man-in-the-middle cannot relay it. Chrome Remote Desktop does the same: SPAKE2, then an HMAC over the TLS exporter. Recommended PAKE: **SRP-6a** (RFC 5054 3072-bit group, SHA-512, the HomeKit parameters). OpenSSL 3.x still ships it as deprecated low-level functions, even in 3.6. Plan B: SPAKE2+ (RFC 9383) over P-256, using OpenSSL's non-deprecated `EC_POINT_*` calls.
- **The three modes share one engine:**
  1. **One-time PIN.** The host user opens a pairing window, and the host shows a 6-digit PIN plus a QR code. It expires after 2 minutes or 3 failed tries.
  2. **Trusted client.** Both keys are pinned after the first success. Reconnects use mutual TLS only, with no secret on the wire.
  3. **Host password.** The host stores only an SRP verifier, with Argon2id applied first. The client enters host ID + password and can optionally "remember this device", which turns it into mode 2.
- **Protocol:** use a **custom framed binary protocol**, not RFB. RFB's built-in auth is weak: VNC auth is DES with an 8-byte key. RFB has a single pointer, so no multi-touch. Its pull-based encodings fit desktops, not phones. libvncserver is GPL-2.0+ and has a long memory-safety CVE history (10 of the 37 CVEs in Kaspersky's 2019 study). An optional "VNC compatibility" mode can come later.
- **Wire format:** 8-byte header (channel, type, flags, u32 length). Channels: control, video, input, clipboard, files. Input goes ahead of video, and video frames are split into 16 KiB fragments so a big frame cannot block input. **Credit-based video backpressure:** at most 2 unacknowledged frames, then drop to the newest frame and never queue.
- **Discovery:** Bonjour `_mirror._tcp` with a small TXT record (no secrets), plus manual IP entry and QR codes. iOS 7+ scans QR with `AVCaptureMetadataOutput`; iOS 5/6 needs ZBar (LGPL-2.1) or can skip QR and type the PIN. Before iOS 14 there is no local-network permission prompt.
- **Internet (later):** a minimal self-hosted **rendezvous + relay**, like RustDesk's hbbs/hbbr but simpler. The host keeps an outbound connection to it, and the relay splices TCP streams. The relay only carries end-to-end TLS, so it is never trusted for identity. TCP hole punching is an optional later optimisation. Historical success rates were about 64% for TCP and 82% for UDP. A user-owned VPN is the zero-code option.
- **Must be impossible:** pairing without host-side action, offline PIN/password cracking from sniffed traffic, unlimited online guessing, downgrade or plaintext fallback, a relay or rendezvous server impersonating a host, and silent persistent access. Trusted clients must be visible and revocable, every connection must be notified and logged, and a session indicator must always be shown.

---

## 1. How others do it

| Product | ID model | One-time secret | Permanent secret | Trusted-device model | Crypto | Relay model | Source |
|---|---|---|---|---|---|---|---|
| **TeamViewer** | Numeric ID generated from hardware/software characteristics; servers validate it | Random password. Regenerated per session, per restart or on request, depending on settings | "Personal password". Only an **SRP-6 verifier** is stored locally | Account-level "Trusted Devices" (email approval for a new device), Easy Access (account-assigned, no password), AllowList/BlockList | Legacy: RSA-4096 key exchange + AES-256. From v15.73: **mutually authenticated TLS 1.3** with PFS and AES-256-GCM | TeamViewer routers. About 70% of connections go direct after the handshake. Vendor says relays cannot decrypt | [teamviewer security statement](https://www.teamviewer.com/en/global/support/knowledge-base/teamviewer-remote/security/security-statement/) |
| **AnyDesk** | 9-10 digit address or alias | None: the attended mode is an **accept prompt** on the host | Unattended-access password stored as salted hash tokens. Optional TOTP 2FA after it | Login tokens ("remember"); changing the password invalidates all tokens | TLS 1.2 with AEAD; RSA-2048 key exchange | AnyDesk network | [anydesk security tips](https://support.anydesk.com/docs/security-tips.md), [anydesk.com/security](https://anydesk.com/security) |
| **Chrome Remote Desktop** | Google account + host ID | Remote-support **access code** (works once) | **PIN** for your own machines | **Pairing registry**: client_id + shared_secret, so the PIN is not asked again on that device. If the secret is rejected it falls back to the PIN | **SPAKE2 over Curve25519** (BoringSSL) keyed with the PIN or paired secret. Then TLS with self-signed certs, and an **HMAC-SHA256 over the TLS exporter value** binds the SPAKE2 key to the channel | Google signaling + WebRTC ICE/TURN | [spake2_authenticator.h](https://chromium.googlesource.com/chromium/src.git/+/main/remoting/protocol/spake2_authenticator.h), [pairing_authenticator_base.h](https://chromium.googlesource.com/chromium/src/+/913eaefa55beab765aa1d99da170db474d8c63ca/remoting/protocol/pairing_authenticator_base.h), [auth_util.cc](https://sources.debian.org/src/chromium/145.0.7632.159-1/remoting/protocol/auth_util.cc), [Google help](https://support.google.com/chrome/answer/1649523) |
| **RustDesk** (OSS) | Numeric ID registered at **hbbs** (ID/rendezvous server) | Temporary password, rotated after it lets a peer in. Also rotated after 10 consecutive failures | Permanent password (plus preset passwords) | `trusted_devices` module (2FA "trust this device"). Approve modes: click, password or both | Server **Ed25519** key signs peer IDs/public keys. Per-peer Curve25519 `box` to send a symmetric key, then `secretbox` with per-direction **counter nonces**. Password check is **challenge-response, not a PAKE**: `SHA256(SHA256(pw‖salt)‖challenge)` | **hbbs** + hole punching. Falls back to the **hbbr** relay (TCP 21117). Fully self-hostable (AGPL) | [connection.rs](https://github.com/rustdesk/rustdesk/blob/master/src/server/connection.rs), [client.rs](https://github.com/rustdesk/rustdesk/blob/master/src/client.rs), [hbb_common tcp.rs](https://github.com/rustdesk/hbb_common/blob/main/src/tcp.rs), [self-host docs](https://rustdesk.com/docs/en/self-host/) |
| **Apple Screen Sharing / VNC** | Bonjour host name, or IP | none | VNC password (RFB type 2: DES challenge, password truncated to 8 bytes) **or** macOS account via Apple's undocumented type 30 (Diffie-Hellman, "ARD") / types 33-36 | "Ask to share" prompt; macOS user accounts | Type 30 DH + AES. Plain type 2 is not encrypted | none (LAN or VPN) | [rfbproto](https://github.com/rfbproto/rfbproto/blob/master/rfbproto.rst), [Apple dev forums](https://developer.apple.com/forums/thread/654421), [SANS ISC](https://isc.sans.edu/diary/33252), [GNOME bug 570284](https://bugzilla.gnome.org/show_bug.cgi?id=570284) |
| **Microsoft Quick Assist** | none: the helper signs in with a Microsoft account | Time-limited **security code** generated by the helper and typed by the sharer | none | none: the sharer picks view-only or full control and confirms; a request for control shows a prompt | [unknown] (Microsoft cloud) | Microsoft service | [Microsoft Learn](https://learn.microsoft.com/en-us/windows/client-management/client-tools/quick-assist) |
| **HomeKit (HAP)** | Accessory device ID | **8-digit setup code** (static, printed on the accessory) | Long-term **Ed25519** keys exchanged during pair-setup | Pairings table (controller ID → Ed25519 public key). Later sessions use **pair-verify**: station-to-station with X25519, signed with Ed25519 | **SRP-6a, 3072-bit, SHA-512** (username "Pair-Setup"). HKDF-SHA-512. ChaCha20-Poly1305 | Home hub / iCloud | [Apple Platform Security](https://support.apple.com/en-ca/guide/security/sec3a881ccb1/web), [hap-crypto](https://docs.rs/crate/hap-crypto/1.0.0/source/README.md), [HomeKitADK](https://d3axxy9bcycpv7.cloudfront.net/apple/HomeKitADK/src/fragments/longest_unit/longest_unit_12.c.html) |
| **Apple TV / AirPlay 2 / Companion** | Device ID via Bonjour | **On-screen PIN** (pair-setup-pin) or "transient" pairing | HAP-style Ed25519 long-term credentials | Saved credentials, then pair-verify | Same as HAP. After verify: `[u16 LE length][ChaCha20-Poly1305 ciphertext][tag]`, HKDF-SHA-512 per-direction keys ("Control-Write/Read-Encryption-Key"), 64-bit counter nonce | none | [openairplay spec](https://openairplay.github.io/airplay-spec/pairing/hkp.html), [pyatv](https://postlund.github.io/pyatv/documentation/supported_features), [UxPlay wiki](https://github.com/FDH2/UxPlay/wiki/crypto) |

### What carries over to mirror's three modes

- **Mode 1 (one-time PIN):**
  - HAP, AirPlay and CRD all use a **PAKE keyed by a short code**, so a sniffed exchange cannot be cracked offline. [confirmed: sources above]
  - RustDesk uses challenge-response instead. An observer who sees `SHA256(h1‖challenge)` can brute-force a 6-character temporary password offline if the transport is not encrypted, which it is not when the key check fails. [inferred from [connection.rs](https://github.com/rustdesk/rustdesk/blob/master/src/server/connection.rs) + [client.rs](https://github.com/rustdesk/rustdesk/blob/master/src/client.rs)]
  - Quick Assist and AnyDesk show that **a host-side accept prompt** is an acceptable fallback "secret" for attended sessions. [confirmed]
- **Mode 2 (trusted client):**
  - CRD's pairing registry (client_id + shared secret, falls back to the PIN) and HAP's pairings table (Ed25519 public keys) are the two templates.
  - **Public-key pinning (HAP style) is better than a stored shared secret (CRD style):** the host stores nothing that would let an attacker log in. [inferred]
- **Mode 3 (host password):**
  - TeamViewer stores only an **SRP verifier** [confirmed], and so does HAP.
  - AnyDesk and RustDesk add **remember tokens** that are invalidated when the password changes [confirmed: AnyDesk], plus optional 2FA.
  - Brute-force throttling on record:
    - TeamViewer: exponential delay, 24 failures take 17 hours. [confirmed: security statement]
    - RustDesk: more than 6 failures in a minute → "try 1 minute later"; more than 30 total per IP → "Too many wrong attempts"; also per IPv6 /64, /56, /48 prefix (60/80/100). [confirmed: connection.rs]
    - HAP: counts failures out of a 100-attempt budget, then refuses (`kTLVError_MaxTries`). [confirmed: HomeKitADK log string "Unsuccessful authentication attempts = %u / 100"]
- **Crypto plumbing lessons:**
  - Use **per-direction keys and counter nonces** (AirPlay, RustDesk v1).
  - RustDesk's v0 codec shares one key across both directions, and a unit test asserts both directions give identical ciphertext. That means key+nonce reuse across directions. [inferred from [hbb_common tcp.rs](https://github.com/rustdesk/hbb_common/blob/main/src/tcp.rs)] This is why mirror should use TLS's record layer instead of a hand-rolled one.

---

## 2. PAKE vs alternatives

### 2.1 Options

| Option | Fits | Offline brute force from a sniffed or MITM'd run? | Host stores | OpenSSL 3.4 support | Notes |
|---|---|---|---|---|---|
| **SRP-6a** (RFC 2945/5054), augmented | PIN **and** password | No: one online guess per run. A fake server cannot test guesses offline because it lacks the client's ephemeral `a` [inferred from the protocol math] | salt + verifier `v` (password mode) | Low-level `SRP_Calc_*`, `SRP_create_verifier` etc. are **deprecated since 3.0 with no replacement, but still shipped (still documented in 3.6.5)** [confirmed: [man page](https://manpages.debian.org/testing/libssl-doc/SRP_Calc_B.3ssl.en.html), [3.0 migration guide](https://docs.openssl.org/3.0/man7/migration_guide/)] | Used by HAP (3072/SHA-512) and TeamViewer. RFC 5054 has test vectors. Old design based on finite fields; not chosen by CFRG. If the verifier leaks it is crackable offline, so put a slow KDF in front of it |
| **SPAKE2** (RFC 9382), balanced | PIN | No | the PIN itself (or a derived value) | No native API. Can be built on non-deprecated `EC_POINT_add/mul` over P-256 [confirmed: [EC_POINT_add(3)](https://manpages.debian.org/testing/libssl-doc/EC_POINT_add.3ssl.en.html): only `EC_POINTs_mul`/`EC_POINT_make_affine` are deprecated] | Used by Chrome Remote Desktop (BoringSSL). Not selected by CFRG [confirmed: [RFC 9382](https://www.rfc-editor.org/rfc/rfc9382.html)] |
| **SPAKE2+** (RFC 9383), augmented | PIN **and** password | No | registration record (w0, L) | Same as SPAKE2: custom code on `EC_POINT_*` | Informational RFC, Independent stream, Sept 2023 [confirmed: [RFC 9383](https://www.rfc-editor.org/rfc/rfc9383.html)]. Used by Matter for commissioning [unknown: not verified in this pass] |
| **CPace**, balanced | PIN | No | the PIN itself | Needs hash-to-curve (Elligator2 for X25519); scalar multiplication could reuse `EVP_PKEY_derive` [inferred] | CFRG-recommended balanced PAKE. Draft -21, in IESG review as of 2026-04 [confirmed: [datatracker](https://datatracker.ietf.org/doc/draft-irtf-cfrg-cpace/)] |
| **OPAQUE** (RFC 9807), augmented | password | No, plus resistance to precomputation | envelope + OPRF key | No; needs OPRF over ristretto255/P-256 | CFRG-recommended augmented PAKE. RFC 9807, July 2025, Informational [confirmed: [RFC 9807](https://www.rfc-editor.org/rfc/rfc9807.html)]. Heaviest to implement |
| **TLS + TOFU + numeric comparison** (SSH / Bluetooth SSP style) | PIN-less pairing | Not applicable: no secret is typed. A MITM succeeds only if the user approves mismatching codes: 10⁻⁶ chance per attempt for 6 digits [confirmed: [arXiv 2006.16921](https://arxiv.org/pdf/2006.16921) describes SSP numeric comparison] | peer key | Easy: hash of the TLS exporter + both keys → 6 digits | Relies on users actually comparing the numbers. Good **secondary** option |
| **TLS + password sent inside the tunnel** | password | **Yes** if the server key is not already pinned: a MITM terminates TLS and receives the password | hash | easy | Only safe after the host key is pinned. Not acceptable for first contact |
| **TLS 1.3 external PSK from PIN/password** | — | **Yes**: "if a low-entropy PSK is used, then PSK-only key establishment modes are subject to passive exhaustive search attacks". psk_dhe_ke resists passive attack, but active attackers still get an offline dictionary attack. "Low-entropy keys are only secure against active attack if a PAKE is used with TLS" [confirmed: [RFC 9257](https://www.rfc-editor.org/rfc/rfc9257.html)] | PSK | yes | **Do not use** with human secrets. Fine for high-entropy tokens such as a 128-bit QR token |
| **TLS-SRP cipher suites** (RFC 5054 in TLS) | — | — | — | TLS ≤ 1.2 only, deprecated | Not usable with TLS 1.3. Run SRP **inside** TLS 1.3 instead [inferred] |

### 2.2 Short PIN: numbers

- A 6-digit PIN behind a PAKE gives one guess per protocol run. With **3 tries per PIN** and the PIN rotated on expiry or exhaustion, an attacker's chance per pairing window is about 3×10⁻⁶. [inferred]
- Without a PAKE (hash or challenge-response over a channel the attacker can see or MITM), a 6-digit PIN falls in under a second offline. [inferred]
- HAP uses 8 digits because its code is **static**. Mirror's PIN is **ephemeral**, so 6 digits is enough. [inferred]

### 2.3 Human password: numbers

- With SRP the password is not exposed by network attacks. The remaining risk is **verifier theft** from the host. On a jailbroken device, root tweaks or a lost device can read files, so a stolen verifier is crackable offline.
- Mitigation: derive `x` with **Argon2id** (OpenSSL ≥ 3.2 has `EVP_KDF "ARGON2ID"`, RFC 9106 [confirmed: [EVP_KDF-ARGON2](https://docs.openssl.org/3.2/man7/EVP_KDF-ARGON2/)]) or scrypt/PBKDF2. Tune it to about 0.5-1 s on an A5 with 16-32 MiB of memory. [inferred, spike S4]
- Generated passwords: 10 characters from a 32-symbol alphabet is about 50 bits, enough even if the verifier leaks. [inferred]

### 2.4 Rate limiting, in layers

1. **PIN:** 3 failures → the PIN is invalidated and the pairing window closes. Window lifetime 120 s. The host user must reopen it.
2. **Password:** per source IP and per client key, a 1 s floor then exponential backoff (2ⁿ s, capped at 1 h). **Global** failure counter: 20 failures in 24 h → password mode auto-disables until the host user re-enables it, with a notification. This is HAP's MaxTries idea scaled down.
3. **Pre-auth connection caps:** at most 2 unauthenticated connections per IP and 8 globally (RustDesk uses 16/64). Auth deadline 60 s.

### 2.5 PAKE recommendation

- **SRP-6a with RFC 5054's 3072-bit group and SHA-512.**
- Use HAP's formulation (username fixed per mode, `k = H(N | pad(g))`, proofs M1/M2) **plus a channel binding**:
  - include `E = TLS-Exporter("EXPORTER-mirror-auth-v1", "", 32)`, `fp(K_host)`, `fp(K_client)` and the hash of both HELLO messages in M1/M2.
  - RFC 9266 defines the same idea for TLS 1.3 as `tls-exporter`, and says a binding must not be reused by more than one auth instance per connection. [confirmed: [RFC 9266](https://www.rfc-editor.org/rfc/rfc9266.html)]
- Why SRP: ready-made OpenSSL math, HAP-proven, augmented (it also covers mode 3), and RFC test vectors.
- Hide it behind an interface with a `pake_id` in HELLO so that **SPAKE2+ over P-256** can replace it if OpenSSL is ever bumped past SRP's removal. [inferred]
- Expected cost on an A5: about 0.1-0.5 s per side for 3072-bit modular exponentiation. [inferred, spike S3]

---

## 3. Transport and protocol options

### 3.1 (a) Speak RFB/VNC

**Facts:**

- Security types:
  - 1 None
  - 2 VNC Auth: 16-byte DES challenge, "a password longer than the 64 bits required by DES is simply truncated"
  - 5/6/13 RSA-AES variants, 16 Tight, 19 VeNCrypt, 20 SASL, 30 Diffie-Hellman (Apple ARD), 113 MSLogonII, 129/130/133 RSA-AES-256
  - Apple owns 31-35

  [confirmed: [rfbproto](https://github.com/rfbproto/rfbproto/blob/master/rfbproto.rst)]
- VeNCrypt subtypes 256-267: Plain, TLSNone, TLSVnc, TLSPlain, X509None, X509Vnc, X509Plain, X509SASL, … [confirmed: rfbproto]
- **Input model:**
  - PointerEvent = 1-byte button mask + U16 x/y, so **one pointer**, 8 buttons. ExtendedMouseButtons (-316) adds a few more buttons.
  - The `gii` extension (pseudo-encoding -305) supports multiple devices with **absolute valuators**. Multi-touch could be modelled on it, but **the spec does not define multi-touch** and viewer support is rare.

  [confirmed: rfbproto; viewer support [unknown]]
- **Encodings:** Raw 0, CopyRect 1, RRE 2, Hextile 5, Zlib 6, Tight 7, TRLE 15, ZRLE 16, ZYWRLE 17, H.264 20, **Open H.264 50** (baseline profile, I-frame per context), TightPNG -260, JPEG quality -32/-512. Flow control: ContinuousUpdates -313, Fence -312. Plus ExtendedDesktopSize -308 and Extended Clipboard. [confirmed: rfbproto] Which viewers decode Open H.264: [unknown].
- **Interop reality:**
  - macOS Screen Sharing speaks types 2, 30 and 35. Only 2 is documented, so a mirror host would have to offer weak type-2 auth to be reachable from a Mac. [confirmed: [Apple dev forums](https://developer.apple.com/forums/thread/654421)]
  - Veency (saurik, 2008, libvncserver-based) reportedly works up to about iOS 10/11 with problems, and not on iOS 12. [confirmed: community reports, [r/jailbreakdevelopers](https://axebps-redlib.hf.space/r/jailbreakdevelopers/comments/blt9y7/release_vnc_ios_11), [engadget](https://www.engadget.com/2008-09-18-veency-vnc-server-for-iphone.html)]
  - TrollVNC is a newer iOS VNC server; its supported versions are [unknown].
- **libvncserver/libvncclient:**
  - License: GPL-2.0-or-later.
  - Supports Raw … ZRLE/ZYWRLE/Tight/TightPNG, VeNCrypt, AnonTLS, WebSockets, TLS via OpenSSL or GnuTLS.
  - The README covers Android and MinGW cross-compiles but **not iOS** (a Theos fork exists: [subho007/ios-vnc](https://www.github.com/subho007/ios-vnc)).

  [confirmed: [GitHub](https://github.com/LibVNC/libvncserver)]
- **libvncserver security history:**
  - Kaspersky ICS-CERT found **37 memory-corruption CVEs across 4 VNC codebases, 10 of them in LibVNC** (2019) [confirmed: [Kaspersky](https://www.kaspersky.com/blog/vnc-vulnerabilities/31462)].
  - Further CVEs: CVE-2019-15690 (cursor heap overflow) [confirmed: [OSV](https://osv.dev/vulnerability/CVE-2019-15690)], GHSL-2020-064 [confirmed: [GHSL](https://securitylab.github.com/advisories/GHSL-2020-064-libvnc-libvncclient)], CVE-2017-18922 (WebSocket overflow) [confirmed: [Debian](https://security-tracker.debian.org/tracker/CVE-2017-18922)].
  - **2026 CVEs affecting ≤ 0.9.15** (UltraZip out-of-bounds read, fixed in commit 009008e): CVE-2026-32853 / CVE-2026-50538. [confirmed: [Tenable](https://www.tenable.com/cve/CVE-2026-32853), [OSV](https://osv.dev/vulnerability/CVE-2026-50538)]
  - Release cadence and latest tag: [unknown]

### 3.2 (b) Custom framed binary protocol over TLS 1.3

- **Pros:**
  - Auth is designed for the three modes.
  - Real multi-touch, plus hardware buttons (home, lock, volume) and text input.
  - The **push model with credits** suits a phone-sized, changing screen.
  - Video codec choice is free (JPEG/zlib tiles on A5, H.264 from the hardware encoder where available — the capture track decides).
  - Small pre-auth parser, small dependency surface, no GPL.
- **Cons:**
  - No desktop-viewer interop.
  - We own the spec and the fuzzing.

### 3.3 (c) Hybrid (custom auth/tunnel carrying RFB)

- Keeps RFB's encodings but **loses the interop benefit**, because stock viewers cannot do the custom auth.
- Still lacks multi-touch.
- Brings in libvncserver's parsing attack surface. [inferred]
- Not worth it.

### 3.4 Protocol recommendation

- **(b)** is the core protocol.
- Optional **"VNC compat" module** later, only if desktop interop is a real need:
  - off by default, LAN-only, view-only by default
  - VeNCrypt X509Vnc / TLSVnc for TigerVNC-class viewers
  - type 2 only behind an explicit "allow Mac Screen Sharing (weak password)" switch
  - implemented with a **minimal own RFB server** (Raw/ZRLE/Tight-JPEG plus pointer and keys) rather than linking GPL libvncserver, or with libvncserver after a license decision and a security scan

---

## 4. Discovery and reachability

### 4.1 Bonjour (LAN)

- **Service type:** `_mirror._tcp` (service names are at most 15 characters after the underscore [confirmed: RFC 6763 §7.2 as cited in [Zephyr dns_sd.h](https://pigweed.googlesource.com/third_party/github/zephyrproject-rtos/zephyr/+/2c103a25cc4b04e02090f131b64efcc04d0610fe/include/net/dns_sd.h); primary [RFC 6763](https://www.rfc-editor.org/rfc/rfc6763)]).
- **Port:** a fixed default, for example 47800, so manual entry is easy. Avoid 5900 so mirror does not collide with VNC. [inferred]
- **TXT record:** keep it under about 200 bytes (DNS-SD suggests < 200 B, < 400 B and < 1300 B tiers [confirmed: secondary, [rclancey/dnssd DETAILS](https://github.com/rclancey/dnssd/blob/master/DETAILS)]). Keys:
  - `txtvers=1`, `proto=1`
  - `id=<host_id>` and `fp=<first 10 bytes of SHA-256(host pubkey), base32>`, so the client can label a host as "known" before connecting. This is **advisory only**; TLS/pinning is the real check.
  - `name=`, `model=iPhone4,1`, `os=6.1.3`
  - `caps=view,ctl,clip,file`, `pair=1` when a pairing window is open, `pw=1` when password mode is enabled
  - **No secrets** in TXT, because TXT is spoofable. [inferred]
- **APIs:**
  - `NSNetService`/`NSNetServiceBrowser` exist on all target iOS versions. [inferred: available since iOS 2]
  - In a **jailbreak host daemon**, prefer the C `dns_sd.h` API (`DNSServiceRegister`, `DNSServiceBrowse`, `DNSServiceResolve`) driven from a GCD read source on `DNSServiceRefSockFD()`. No run loop and no Swift Dispatch overlay needed, which matters on iOS 5. [inferred] `DNSServiceSetDispatchQueue` availability on iOS 5: [unknown].
- **Background behaviour (App Store-style app):**
  - Apple's TN2277 says that once suspended the app cannot process incoming connections although the kernel still accepts them.
  - The listening socket's resources may be reclaimed, so it stays deaf even after resume.
  - "When your app closes a listening socket, it should also stop any Bonjour registrations."
  - Reclaimed data sockets fail with errors such as `EBADF`.

  [confirmed: [TN2277](https://developer.apple.com/library/archive/technotes/tn2277/_index.html)]

  → The **HOST should run as a launchd daemon (jailbreak)**, which is not subject to app suspension, so it can always listen and advertise. A foreground-only app host is the fallback. [inferred; spike S11]
- **Local network privacy:** iOS 14 introduced the prompt and the `NSLocalNetworkUsageDescription`/`NSBonjourServices` keys. **It does not apply to iOS ≤ 12.5.8.** Add the keys anyway in case of later iOS clients. [confirmed: [WWDC20 10110](https://developer.apple.com/videos/play/wwdc2020/10110/)]
- **Wi-Fi while locked:** whether the host stays reachable on Wi-Fi with its screen locked is [unknown]. The `UIRequiresPersistentWiFi` Info.plist key may help for app-based hosts [inferred]. Spike S11.

### 4.2 Manual entry and QR

- **Manual entry:**
  - The host screen shows `IP:port`, host ID, PIN when pairing, and a short fingerprint.
  - The client accepts `host[:port]`.
  - Saved hosts remember their last LAN addresses and their Bonjour instance name. [inferred]
- **QR codes:**
  - iOS 7+ uses `AVCaptureMetadataOutput` (QR in metadata types) [inferred: API introduced in iOS 7].
  - iOS 5/6 clients have no system QR API. Options:
    - **ZBar iPhone SDK**: LGPL-2.1, iOS 4+, QR supported. With static linking, LGPL obligations apply. [confirmed: [ZBar SDK](https://zbar.sourceforge.net/iphone/index.html), [compat](https://zbar.sourceforge.net/iphone/sdkdoc/compat.html)]
    - **ZXingObjC**: Apache-2.0. Old releases require iOS 6+; 3.2.2 requires iOS 8; recent ones iOS 13. [confirmed: [README mirror](https://cdn.jsdelivr.net/npm/@flla/react-native-bluetooth-nest-printer@1.0.2/ios/ZXingObjC-3.2.2/README.md), [PR #582](https://github.com/zxingify/zxingify-objc/pull/582)]
    - Or **no QR on iOS 5/6**: type the 6-digit PIN.
  - iPad 1 has no camera. [inferred]
  - **QR payload:** `mirror://p?h=<ip,ip>&port=&id=<host_id>&fp=<full host key hash>&t=<128-bit one-time token>`.
    - Scanning gives a **pre-pinned host key** and a **high-entropy token**.
    - The same SRP path runs with the token as the "PIN"; a high-entropy secret makes it even stronger. [inferred]

### 4.3 Internet use (later goal)

**Model** (RustDesk-like, minimal):

- RustDesk: hbbs handles ID registration, NAT test and hole-punch coordination (TCP/UDP 21116, 21115). It tries hole punching first and relays via hbbr (21117) only on failure, "rarely" according to RustDesk. [confirmed: [RustDesk self-host](https://rustdesk.com/docs/en/self-host/)]
- Proposed **`mirror-relay`**: one small self-hosted service (Go or C, about 500 lines):
  1. **Host registration:** the host keeps a long-lived outbound TLS connection.
     - `REGISTER{host_id, host_pubkey, sig_Ed25519(server_nonce)}`.
     - The relay binds `host_id → pubkey` on first use, so nobody else can claim that ID. [inferred]
  2. **Client connect:** `CONNECT{host_id}` → the relay notifies the host → the host opens a fresh outbound data connection `ACCEPT{ticket}` → the relay **splices** the two TCP streams.
  3. Client and host then run **the same end-to-end TLS 1.3 + auth** as on the LAN. The relay sees only ciphertext and IDs and is **never trusted for identity**.
     - RustDesk lets hbbs vouch for peer keys and then falls back to an unencrypted session when the check fails. [confirmed: [client.rs](https://github.com/rustdesk/rustdesk/blob/master/src/client.rs)]
  4. Optional relay access token stops strangers from using the relay. [inferred]
- **Hole punching:**
  - Ford/Srisuresh/Kegel measured **≈82% UDP, ≈64% TCP** NAT hole-punch support. Newer studies report about 70-88%. [confirmed: [arXiv cs/0603074](https://www.arxiv.org/pdf/cs/0603074), [RFC 5128](https://www.rfc-editor.org/rfc/rfc5128), [arXiv 2510.27500](https://arxiv.org/pdf/2510.27500)]
  - TCP simultaneous-open is the only option without a UDP reliable transport.
  - Treat it as **phase 2**: relay first, then punching as an optimisation with relay fallback. [inferred]
- **Reverse connection:** the client listens and the host dials out, like VNC's "listening viewer". Useful when the client has a public IP, port forward or VPN. It uses the same TLS and auth with roles unchanged (the TLS server may be either side, and auth roles are tied to mirror roles, not TLS roles). [inferred]
- **User's own VPN:** zero code; the LAN path works as-is.
  - iOS has built-in IPsec/L2TP, PPTP (gone in iOS 10) and IKEv2 (iOS 8+). [inferred, not verified]
  - Bonjour does not cross most VPNs, so use manual IP or saved hosts. [inferred]

---

## 5. Session robustness

| Concern | Design | Basis |
|---|---|---|
| **Keepalive** | Control-channel `PING{t}` / `PONG{t}` every 2 s during a session (also gives RTT). Declare dead after 10 s with no inbound bytes. When idle, also set `SO_KEEPALIVE` + `TCP_KEEPALIVE` (Darwin idle option). | [inferred] |
| **Reconnect / resume** | The host gives each session a 128-bit `resume_token`, bound to the client key, kept 60 s after a drop. The client reconnects with backoff 0.5 s → 8 s, re-authenticates with mode 2 (mutual TLS; optionally a TLS 1.3 session ticket for speed), and sends `RESUME{token}`. The host restores the role **without re-prompting**, sends a keyframe and current orientation/state. | [inferred] |
| **Backpressure / frame dropping** | **Credits:** the client acknowledges each decoded frame (`FRAME_ACK{id, decode_ms}`); the host allows at most 2 frames in flight. When out of credit the encoder **skips** and later sends only the newest screen (keyframe or full dirty-rect union). Same idea as RFB's pull model / ContinuousUpdates+Fence. Also keep the socket send buffer small (64-128 KiB) and check unsent bytes before enqueuing. | [confirmed RFB precedent: rfbproto; rest inferred] |
| **Head-of-line blocking** | One TCP connection; per-channel priority queues (input > control > clipboard > video > file). Video and file messages are fragmented into ≤ 16 KiB frames so an input event waits at most one fragment (~5 ms at 3 MB/s). A second TCP connection for bulk data is optional later. | [inferred, spike S6] |
| **Adaptive quality on slow Wi-Fi** | Host tracks ACK RTT and goodput and adjusts fps, JPEG quality or bitrate, and scale (the capture track owns the codec knobs). | [inferred] |
| **Multiple clients / roles** | Each client is its own TLS session. Roles: `view` and `control`; **one controller at a time** (control token, which the host user can take back). Default limit: 1 controller + 2 viewers. Encode once and fan out with per-client credits; a slow viewer gets fewer frames and does not slow the others. | [inferred]; Quick Assist precedent for view vs control [confirmed] |
| **Accept prompt** | For PIN pairing and for any client whose policy is `ask`, show a modal on the host: client name, short fingerprint (e.g. `K7Q2-9F3D`), IP or "via relay", requested role → **Deny (default after 30 s)** / View only / Allow control. Trusted clients can be set to `unattended`. | AnyDesk / Quick Assist / RustDesk "click" approve [confirmed] |
| **"Session active" indicator** | While any session is active: status-bar indicator or persistent overlay (daemon + SpringBoard tweak, the input/capture tracks decide how), a one-tap "disconnect all", and a notification on every connect, including unattended ones. | [inferred] |
| **Audit log** | Append-only on the host: timestamp, event (pair, enroll, login ok/fail, prompt allow/deny, session start/end, role change, revoke, password change, lockout), client fingerprint/name, method, source IP or relay, duration, bytes. Viewable in host UI; optional export. RustDesk posts alarm audits on lockouts [confirmed]; Quick Assist keeps **no** logs [confirmed]. Mirror should keep them. | mixed |
| **Long sessions and key limits** | TLS 1.3 caps AES-GCM at about 2^24.5 full records per key, roughly 35 h at 3 MB/s with 16 KiB records. Call `SSL_key_update()` hourly. ChaCha20-Poly1305 has no practical limit. | [inferred from RFC 8446 §5.5; OpenSSL auto key-update behaviour [unknown]] |

---

## 6. Threat model (practical)

**Assets:** full control of the host phone (screen including passwords/OTP codes, input, files, clipboard) and the host's trusted-client list.

**Adversaries:**

1. A malicious peer on the same Wi-Fi (café, guest network)
2. A passive sniffer
3. A relay/rendezvous operator, or someone who compromised it
4. A thief holding a lost **client** device
5. Someone with brief physical access to the **host** who tries to enrol themselves silently
6. Other code with root on a jailbroken host (largely out of scope — say so in the docs)

### Must be impossible

| Threat | Safeguard |
|---|---|
| Silent pairing | PIN mode works only while a **host-user-opened pairing window** is open. The host also shows the accept prompt with the client name/fingerprint. A new trusted client produces a notification and an audit entry. |
| Offline PIN/password cracking from sniffed traffic | PAKE (SRP-6a) inside TLS; nothing derived from the secret goes over the wire in crackable form. [confirmed property: RFC 9257 on why PSK-only is not enough] |
| LAN MITM at first contact | SRP proofs bind the TLS exporter and both key fingerprints. A MITM gets **one online guess** per attempt and then the PIN is burned. |
| Online brute force | PIN: 3 tries/window. Password: per-IP and per-key exponential backoff plus a global budget, then auto-disable (§2.4). Pre-auth connection caps. |
| Downgrade | TLS 1.3 only. Protocol version and method list are inside the authenticated transcript (HELLOs hashed into M1/M2). **No plaintext fallback, ever.** Unknown or lower version → close. |
| Replay | TLS 1.3 fresh keys; **0-RTT/early data disabled**; per-session resume tokens are single-use and expire after 60 s. |
| Relay/rendezvous impersonation | End-to-end TLS with pinned keys or PAKE; the relay only maps IDs. A host-key change shows an SSH-style hard warning; the client does **not** silently re-pair. |
| Pre-auth memory-corruption bugs (cf. the VNC CVE history) | Tiny pre-auth state machine: only HELLO/PAIR/LOGIN/ERROR, max 4 KiB frames, strict length checks, fuzzed (spike S10). RPK instead of X.509 cuts certificate parsing. Video/input parsers are reachable only after auth. |
| Lost client device | Host UI lists trusted clients with last-seen; revoke = delete row (takes effect on the next connect; also kill live sessions). Optional client-side passcode/Touch ID gate on saved hosts. [inferred] |
| Verifier theft from host | Argon2id-hardened SRP verifier; generated passwords ≥ 50 bits; changing the password invalidates "remember" enrolments made via password (AnyDesk precedent [confirmed]). |
| Silent ongoing session | Always-on indicator + notification + audit log; host "disconnect all". |

**Out of scope or accepted:** a root-level compromise of the jailbroken host can read the host key and verifier. Physical access to an unlocked host can open the pairing window, which is a feature but leaves an audit entry.

---

## 7. Recommended design for mirror

### 7.1 Keys and crypto suite

- **Identity keys:**
  - Every install generates an **Ed25519** key pair at first run: `K_host` (host role) and `K_client` (client role). One install can have both.
  - `fp(K) = SHA-256(SubjectPublicKeyInfo)`; short form for display is the first 40 bits in base32, `XXXX-XXXX`.
- **TLS:**
  - TLS 1.3 only; `SSL_CTX_set_min_proto_version(TLS1_3_VERSION)`.
  - Groups: `X25519`. Signature algorithm: `ed25519`.
  - Ciphersuites: `TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256`.
  - Prefer ChaCha on armv7. OpenSSL's `SSL_OP_PRIORITIZE_CHACHA` (1.1.1+, with server preference) picks ChaCha when the client lists it first. [confirmed: [SSL_CTX_set_options](https://docs.openssl.org/master/man3/SSL_CTX_set_options)]
  - Both sides present keys as **RFC 7250 raw public keys**: OpenSSL ≥ 3.2 `SSL_CTX_set1_server_cert_type` / `SSL_CTX_set1_client_cert_type` / `SSL_get0_peer_rpk`. [confirmed: [OpenSSL 3.4 man](https://docs.openssl.org/3.4/man3/SSL_set1_server_cert_type)] Fallback: a minimal self-signed X.509 cert wrapping the Ed25519 key.
  - The verify callback **accepts any key at the TLS layer**; the application decides afterwards (pinned / PAKE).
  - Client identity is encrypted inside the TLS 1.3 handshake, so passive observers do not learn which client connects. [inferred from TLS 1.3 design]
  - No early data. Session tickets allowed (for fast reconnect, still mutually authenticated).
- **Channel binding:** `E = SSL_export_keying_material(label="EXPORTER-mirror-auth-v1", context=empty, 32 bytes)`.
- **PAKE:** SRP-6a, RFC 5054 3072-bit group, SHA-512, HAP-style `k`, `u`, M1/M2. Extension:
  - `M1 = H(H(N)^H(g) | H(I) | s | A | B | K | H(E | fp_h | fp_c | H(helloC) | H(helloH)))`
  - M2 likewise.
- **Password hardening:** `x = H(s | Argon2id(P, s, m=16-32MiB, t=2-3, p=1))`. Parameters are tuned by spike S4 and sent by the host with a minimum the client enforces.
- **Implementation stack:**
  - C/ObjC networking core: BSD sockets + GCD C API `dispatch_source` (read/write) + OpenSSL non-blocking `SSL_read`/`SSL_write` with WANT_READ/WANT_WRITE handling.
  - No Swift Dispatch overlay (it crashes on iOS 5).
  - `CFStream` only where the VoIP background flag is needed in an app-based client. That legacy VoIP path was deprecated in iOS 9 and is unusable when linking against the iOS 10+ SDK [confirmed: [QA1938](https://developer.apple.com/library/archive/qa/qa1938/_index.html)], which is irrelevant here since mirror builds a legacy target.

### 7.2 What each side stores

**Host** (daemon data dir, mode 0600, owned by the daemon user):

```
host_identity      { ed25519_sk, ed25519_pk, host_id (random 9 digits, display), display_name }
trusted_clients[]  { client_fp (PK), client_pk, name, device_model, os,
                     paired_at, paired_via (pin|qr|password), last_seen_at, last_ip,
                     max_role (view|control), prompt_policy (ask|unattended),
                     enabled, revoked_at }
password_verifier  { enabled, srp_group=3072, salt(16B), v, kdf{alg=argon2id, m, t, p},
                     created_at, allow_remember (bool), allow_via_relay (bool) }
pairing_window     { open_until, pin (6 digits) | qr_token (128-bit), tries_left=3 }  // RAM only
rate_limit         { per_ip{fails, next_allowed}, per_client_fp{…}, global{fails_24h, locked} }
audit_log[]        { ts, event, client_fp, client_name, method, src (ip|relay), role, duration, bytes, result }
settings           { port, lan_only, relay{url, token}, max_viewers, pin_ttl=120s, notify_on_connect }
```

**Client:**

```
client_identity    { ed25519_sk, ed25519_pk, display_name }
saved_hosts[]      { host_id, host_fp (pinned), host_pk, name, model,
                     addrs[] (last LAN IPs:port), bonjour_name, relay{url}, last_connected,
                     auth = trusted }      // passwords are NOT stored; "remember" = mode 2
```

### 7.3 Common start (all modes)

```
Client                                                        Host (daemon)
  |---- TCP connect (LAN addr | Bonjour-resolved | relay splice) ---->|
  |==== TLS 1.3 (X25519, ChaCha20-Poly1305; RPK: client K_c, host K_h; no 0-RTT) ====|
  |     both: E = Exporter("EXPORTER-mirror-auth-v1", 32)              |
  |---- HELLO{proto=[1], pake=[srp3072], fp_c, name, model, os,       |
  |           want = trusted | pair | login | resume}  -------------->|
  |<--- HELLO{proto=1, host_id, name, model, os, fp_h,               |
  |           methods = {trusted, pin (if window open), password (if enabled)}} --|
  |     (pre-auth: only HELLO/PAIR_*/LOGIN_*/ERROR allowed, ≤4 KiB frames, 60 s deadline)
```

### 7.4 Mode 1: one-time PIN pairing (attended)

```
Host user: "Pair new device" → window open 120 s, PIN=6 digits (+ QR with token, IPs, fp_h)
Client user: picks host from Bonjour list / scans QR / types IP, then types PIN

Client                                                        Host
  |---- PAIR_START{method=pin} --------------------------------------->|  window open? tries_left>0?
  |<--- PAIR_CHALLENGE{group=3072, salt s, B} -------------------------|  v = g^H(s|H("mirror-pin":PIN))
  |---- PAIR_PROOF{A, M1(bound to E, fp_h, fp_c, HELLOs)} ------------>|  check M1
  |                                                    wrong → ERROR{auth, tries_left}, tries_left--
  |                                                    tries_left==0 → close window, new PIN needed
  |<--- PAIR_OK{M2} ---------------------------------------------------|
  | client checks M2 → host is authentic → pin K_h (fp_h)             |
  |                                       host shows ACCEPT PROMPT:   |
  |                                       "Allow 'iPad 2 (K7Q2-9F3D)'?|
  |                                        [Deny] [View only] [Control]  ☐ Trust this device"
  |<--- SESSION_GRANTED{role, trusted=bool} | or ERROR{denied} --------|
  | host: if trusted → insert trusted_clients(fp_c, …); audit "pair"; close window
  | client: save host (host_id, fp_h, addrs)
```
With QR, the client already has `fp_h`, so it aborts before the PAKE if the TLS key differs. The token replaces the PIN in the same SRP flow.

### 7.5 Mode 2: trusted client reconnect (no secret)

```
Client                                                        Host
  |==== TLS 1.3 mutual RPK ===========================================|
  | client: peer key == saved fp_h ? else HARD FAIL ("host key changed", no fallback)
  |---- HELLO{want=trusted | resume, resume_token?} ------------------>|
  |                                host: fp_c ∈ trusted_clients, enabled, not revoked?
  |                                       no  → ERROR{unknown_client} (client may offer PIN/password UI)
  |                                       yes → policy: unattended → grant
  |                                                     ask        → accept prompt
  |<--- SESSION_GRANTED{role} ----------------------------------------|  notify + audit "login trusted"
```
The TLS handshake's CertificateVerify proves possession of both private keys, so no extra message is needed.

### 7.6 Mode 3: host password (unattended; client never seen or not trusted)

```
Host setup: host user sets a password or taps "Generate" (shown once, ~50 bits); host stores
            {salt, v = g^x, kdf params}; can toggle allow_remember / allow_via_relay.
Client user: enters host ID (LAN: matched via Bonjour TXT id / IP; internet: resolved by relay)
             + password, optional ☐ Remember this device

Client                                                        Host
  |==== TLS 1.3 (client RPK K_c; host K_h not yet pinned) ============|
  |---- HELLO{want=login, method=password} --------------------------->|  rate-limit gate (§2.4)
  |<--- LOGIN_CHALLENGE{group=3072, salt s, kdf{argon2id,m,t,p}, B} ----|
  | client: enforce kdf ≥ minimums; x = H(s|Argon2id(P,s)) (~0.5–1 s on A5)
  |---- LOGIN_PROOF{A, M1(bound to E, fp_h, fp_c, HELLOs), remember} ->|
  |<--- LOGIN_OK{M2} | ERROR{auth, retry_after} ----------------------|
  | client checks M2 → host authentic → pin fp_h                       |
  |                 host: policy unattended → grant (notify) | attended → accept prompt
  |                 if remember ∧ allow_remember → insert trusted_clients (paired_via=password)
  |<--- SESSION_GRANTED{role} ----------------------------------------|  audit "login password"
Password change on host ⇒ disable all trusted clients with paired_via=password (or ask).
```

### 7.7 Optional mode 1b: PIN-less numeric comparison

Both screens show `SAS = 6 digits of HKDF(E | fp_h | fp_c, "mirror-sas")`; the host user taps "Codes match". Same safety as Bluetooth SSP numeric comparison, but it depends on users actually comparing. Offer it as an alternative where typing on the client is awkward. [inferred]

### 7.8 Wire protocol, first draft

**Framing** (inside the TLS record stream; big-endian):

```
 0        1        2        3        4        5        6        7
+--------+--------+--------+--------+--------+--------+--------+--------+
| chan   | type   | flags  | rsv=0  |            length (u32)           |
+--------+--------+--------+--------+--------+--------+--------+--------+
| payload[length]   (≤ 4 KiB pre-auth, ≤ 64 KiB post-auth per fragment) |
flags: 0x01 MORE (fragment follows on same channel)  0x02 KEYFRAME  0x04 COMPRESSED
```

Rules:
- Fragments of one message are contiguous **within its channel**; channels may interleave.
- Unknown `type` on a known channel → ignore. Unknown channel → ignore.
- Pre-auth unknown anything → close.
- Control payloads use **TLV** (`u8 tag, u16 len, value`, HAP-TLV8-like) for forward compatibility. Hot-path payloads (input/video headers) are fixed structs.

**Channels and message types:**

| chan | name | types (first draft) |
|---|---|---|
| 0 | control | `HELLO`, `PAIR_START/CHALLENGE/PROOF/OK`, `LOGIN_CHALLENGE/PROOF/OK`, `ERROR{code, retry_after}`, `SESSION_GRANTED{role}`, `ROLE_REQUEST/ROLE_CHANGED`, `PING{t}`/`PONG{t}`, `STATS{rtt, fps, kbps, dropped}`, `CONFIG{max_fps, quality, scale, codec}`, `FRAME_ACK{frame_id, decode_ms}`, `KEYFRAME_REQUEST`, `RESUME{token}`/`RESUME_OK`, `SCREEN_INFO{w, h, scale, orientation}`, `NOTICE{text}`, `BYE{reason}` |
| 1 | video | `VIDEO_CONFIG{codec, w, h, ...}`, `VIDEO_FRAME{frame_id u32, ts_ms u32, n_rects/NALs …}` (payload format owned by the capture track) |
| 2 | input | `TOUCH{seq u32, ts_ms u32, n u8, n×{id u8, phase u8 (began/moved/stationary/ended/cancelled), x u16, y u16 (0..65535 normalised, host-native orientation), radius u8, force u8}}`, `BUTTON{code (home/lock/vol+/vol-/mute/siri), down u8}`, `KEY{hid_usage u16, mods u8, down u8}`, `TEXT{utf8}`, `SCROLL{dx, dy}` |
| 3 | clipboard | `CLIP_OFFER{types, size}`, `CLIP_REQUEST`, `CLIP_DATA{type, bytes}` |
| 4 | file | `FILE_OFFER{id, name, size, sha256}`, `FILE_ACCEPT{id, offset}`, `FILE_CHUNK{id, offset, bytes}`, `FILE_CREDIT{id, bytes}`, `FILE_DONE/CANCEL{id}` |
| 5 | audio | reserved |

**Scheduling:**
- Strict priority: input(2) > control(0) > clipboard(3) > video(1) > file(4). Video and file use 16 KiB fragments.
- Video is credit-gated: ≤ 2 un-ACKed frames, newest frame wins.
- File transfer is credit-gated by `FILE_CREDIT` (256 KiB window), so it never starves video.

---

## 8. Prior art and libraries

Use = how mirror might use the project.

| Name | License | Platform / status | Use | Link | Needs security scan before use |
|---|---|---|---|---|---|
| OpenSSL 3.4.6 (already embedded) | Apache-2.0 | armv7 + arm64 static, confirmed on iOS 6 | TLS 1.3, Ed25519/X25519, ChaCha/AES-GCM, HKDF, Argon2id (≥3.2), SRP (deprecated API), EC_POINT for SPAKE2+, RPK (≥3.2) | https://docs.openssl.org/3.4/ | yes, if the vendored build has not been scanned already |
| LibVNCServer / libvncclient | GPL-2.0-or-later | Linux/Win/Android documented; iOS via forks; 2026 CVEs on ≤ 0.9.15 | only for an optional VNC-compat module | https://github.com/LibVNC/libvncserver | yes |
| Veency | [unknown] (saurik git) | Jailbreak VNC server; reports up to ~iOS 10/11 | reference only | https://git.saurik.com/veency.git | yes |
| TrollVNC | [unknown] | Newer iOS VNC server (jailbreak/TrollStore) | reference only | https://awesome.ecosyste.ms/projects/github.com%2FOwnGoalStudio%2FTrollVNC | yes |
| RustDesk client | AGPL-3.0 [inferred] | Rust, desktop/mobile | design reference (rate limits, trusted devices, approve modes) | https://github.com/rustdesk/rustdesk | yes |
| rustdesk-server (hbbs/hbbr) | AGPL-3.0 [inferred] | Rust, self-host | relay design reference; could front iOS hosts only if protocol-compatible (not planned) | https://github.com/rustdesk/rustdesk-server | yes |
| Apple HomeKitADK | Apache-2.0 [inferred] | C, embedded | reference for SRP-6a pair-setup / pair-verify / TLV8 / attempt counters | https://github.com/apple/HomeKitADK | yes |
| hap-crypto (Rust) | [unknown] | Rust | reference for HAP pairing message flow | https://docs.rs/crate/hap-crypto/1.0.0 | yes |
| pyatv | MIT [inferred] | Python | reference for Companion/AirPlay pairing | https://github.com/postlund/pyatv | yes |
| pair_ap | [unknown] | C | AirPlay pairing client reference | https://github.com/ejurgensen/pair_ap | yes |
| Chromium remoting (`remoting/protocol`) | BSD-3-Clause | C++ | reference: SPAKE2 + pairing registry + TLS-exporter HMAC binding | https://chromium.googlesource.com/chromium/src.git/+/main/remoting/protocol/ | yes |
| ZBar iPhone SDK | LGPL-2.1 | iOS 4+ (armv7) | QR scanning on iOS 5/6 clients | https://zbar.sourceforge.net/iphone/ | yes |
| ZXingObjC (old 3.x) | Apache-2.0 | iOS 6+ (old releases) | QR scanning alternative | https://github.com/zxingify/zxingify-objc | yes |
| CocoaAsyncSocket (GCDAsyncSocket) | Public domain/BSD [inferred] | ObjC/GCD; iOS 5 compatibility of old tags [unknown] | optional socket wrapper (the plan uses raw sockets + GCD C API) | https://github.com/robbiehanson/CocoaAsyncSocket | yes |
| noise-c / Noise Protocol Framework | Public domain spec / MIT [inferred] | C | alternative to TLS (Noise_XX/IK); not recommended since OpenSSL TLS is already there | https://github.com/trevp/noise/blob/psk2/noise.md | yes |
| Monocypher | BSD-2 / CC0 [inferred] | portable C | only if not using OpenSSL for X25519/Ed25519 (not needed) | https://monocypher.org | yes |

---

## 9. Spikes (with pass/fail)

| # | Spike | Devices | Pass criteria |
|---|---|---|---|
| S1 | **AEAD throughput**: EVP ChaCha20-Poly1305 vs AES-128-GCM, 16 KiB buffers, in-app | iPhone 4S (A5), iPhone 5 (A6), iPhone 5s (A7) | Chosen cipher ≥ 30 MB/s on one A5 core (3 MB/s stream ≤ 10% of one core). Record which cipher wins per SoC. (Expectation [inferred]: ChaCha wins on armv7, AES-GCM wins on A7 with ARMv8 crypto. Only partial A9-class data found: Poly1305 NEON ≈ 2.3-2.6 cpb [confirmed: [openssl-dev 2015](https://mta.openssl.org/pipermail/openssl-dev/2015-May/001512.html)].) |
| S2 | **TLS 1.3 handshake** with Ed25519 RPK both sides, X25519 | A5 ↔ A5 on LAN | ≤ 150 ms CPU per side; connect-to-HELLO ≤ 500 ms; RPK negotiation works between two OpenSSL 3.4.6 builds |
| S3 | **SRP-6a 3072/SHA-512** via OpenSSL deprecated API | A5 | RFC 5054 App. B vectors pass (1024-bit vector + 3072 run); ≤ 500 ms per side; library built without `no-srp`/`no-deprecated` |
| S4 | **Argon2id / scrypt tuning** | iPhone 4S (512 MB RAM) | Parameters giving 0.5-1.0 s with ≤ 32 MiB; no memory warning or jetsam; same params ≤ 0.3 s on A7 |
| S5 | **Bonjour matrix** | Host iOS 5.1.1 / 6 / 9 / 12 ↔ clients iOS 5.1.1 / 7 / 12 | Discovery ≤ 3 s; TXT read OK; re-advertises after Wi-Fi toggle ≤ 5 s; daemon (dns_sd C API) works without run loop |
| S6 | **Sustained stream + input latency** | A5 host → A5 client, 2.4 GHz 802.11n | 3 MB/s for 10 min; TLS CPU ≤ 15% one core; touch round trip p95 ≤ 80 ms while video saturates; no memory growth |
| S7 | **Backpressure** | Link throttled to 500 KB/s and to 100 KB/s (Mac as router + Network Link Conditioner, or OpenWrt tc) | Video queue never > 2 frames; input p95 ≤ 150 ms; recovers to full rate within 3 s after unthrottle |
| S8 | **Reconnect/resume** | Client Wi-Fi off/on; host Wi-Fi off/on | Session resumes ≤ 3 s after link returns, no re-prompt within 60 s grace; after 60 s mode-2 re-login works |
| S9 | **Relay prototype** | VPS + host behind home NAT + client on LTE | Connect ≤ 2 s; relay sees only ciphertext (tcpdump); added RTT ≈ path RTT; host-ID hijack attempt (different key) rejected |
| S10 | **Pre-auth fuzzing** | macOS build of the protocol core with libFuzzer/ASan | 1 h, 0 crashes; all pre-auth paths covered; frames > 4 KiB rejected |
| S11 | **Host reachability while locked/backgrounded** | Daemon host and app host on iOS 5, 6, 9, 12 | Daemon: listening + Bonjour survive lock for 30 min and accept a connection. App host: document the exact failure (TN2277) |
| S12 | **QR scan** | iOS 5/6 (ZBar) and iOS 7+ (AVCaptureMetadataOutput) | 33×33 QR from another phone's screen decoded ≤ 2 s at 20-40 cm |
| S13 | **Brute-force behaviour** | Scripted client on LAN | 3 wrong PINs close the window; password backoff reaches ≥ 1 h after 10 failures; global lockout after 20/24 h; all events in audit log |

---

## 10. Open questions for you

1. **Host form factor:** can HOST be a jailbreak **launchd daemon** (always listening, Bonjour while locked), or must it also work as a plain app (foreground only)?
2. **Trusted clients:** by default "ask every time" or "connect unattended"? Should this be set per client at pairing time (the proposal)?
3. **Password mode scope:** should it be usable from never-seen devices **over the internet/relay**, or LAN only by default? Should "remember this device" through a password login need host approval?
4. **PIN format:** 6 digits (proposal) or 8 digits / alphanumeric? PIN lifetime 120 s OK?
5. **Desktop interop:** do you want desktop VNC viewers (Mac Screen Sharing, TigerVNC) to connect? This decides whether a VNC-compat module, weak type-2 auth and GPL libvncserver come into play.
6. **Mirror's license:** this affects GPL (libvncserver) and LGPL (ZBar, static linking on iOS).
7. **Internet plan:** do you have a VPS/home server for `mirror-relay`, or an existing VPN (WireGuard/IPsec) to rely on first?
8. **Multiple clients:** is "1 controller + N viewers" needed in v1, or is a single client enough?
9. **Audit log:** retention and export? Should the host user be notified on *every* connection, including unattended ones (proposal: yes)?
10. **Client-side protection:** should opening saved hosts require a passcode on the client (lost-device risk)?
11. **Host ID:** random 9 digits (proposal; the ID is a lookup handle, not a secret) or derived from the key fingerprint?

---

## 11. Sources

**Products and vendors**
- TeamViewer security statement — https://www.teamviewer.com/en/global/support/knowledge-base/teamviewer-remote/security/security-statement/
- AnyDesk security tips — https://support.anydesk.com/docs/security-tips.md · https://anydesk.com/security
- Chrome Remote Desktop help — https://support.google.com/chrome/answer/1649523
- Chromium remoting:
  - https://chromium.googlesource.com/chromium/src.git/+/main/remoting/protocol/spake2_authenticator.h
  - https://chromium.googlesource.com/chromium/src/+/913eaefa55beab765aa1d99da170db474d8c63ca/remoting/protocol/pairing_authenticator_base.h
  - https://chromium.googlesource.com/chromium/src.git/+/main/remoting/protocol/pairing_client_authenticator.cc
  - https://sources.debian.org/src/chromium/145.0.7632.159-1/remoting/protocol/auth_util.cc
  - https://chromium.googlesource.com/chromium/src.git/+/main/remoting/protocol/ssl_hmac_channel_authenticator.cc
- RustDesk:
  - https://github.com/rustdesk/rustdesk/blob/master/src/server/connection.rs
  - https://github.com/rustdesk/rustdesk/blob/master/src/client.rs
  - https://github.com/rustdesk/hbb_common/blob/main/src/tcp.rs
  - https://rustdesk.com/docs/en/self-host/
  - https://github.com/rustdesk/rustdesk-server
- Microsoft Quick Assist — https://learn.microsoft.com/en-us/windows/client-management/client-tools/quick-assist
- Apple Platform Security, HomeKit communication — https://support.apple.com/en-ca/guide/security/sec3a881ccb1/web
- HomeKitADK pair-setup fragment — https://d3axxy9bcycpv7.cloudfront.net/apple/HomeKitADK/src/fragments/longest_unit/longest_unit_12.c.html
- hap-crypto — https://docs.rs/crate/hap-crypto/1.0.0/source/README.md
- AirPlay pairing (unofficial spec) — https://openairplay.github.io/airplay-spec/pairing/hkp.html
- pyatv — https://postlund.github.io/pyatv/documentation/supported_features
- UxPlay crypto wiki — https://github.com/FDH2/UxPlay/wiki/crypto
- Apple Screen Sharing auth:
  - https://developer.apple.com/forums/thread/654421
  - https://isc.sans.edu/diary/33252
  - https://bugzilla.gnome.org/show_bug.cgi?id=570284

**RFB / VNC**
- RFB community spec — https://github.com/rfbproto/rfbproto/blob/master/rfbproto.rst
- RFC 6143 — https://www.rfc-editor.org/rfc/rfc6143
- LibVNCServer — https://github.com/LibVNC/libvncserver
- Kaspersky VNC research — https://www.kaspersky.com/blog/vnc-vulnerabilities/31462
- CVEs:
  - https://osv.dev/vulnerability/CVE-2019-15690
  - https://securitylab.github.com/advisories/GHSL-2020-064-libvnc-libvncclient
  - https://security-tracker.debian.org/tracker/CVE-2017-18922
  - https://www.tenable.com/cve/CVE-2026-32853
  - https://osv.dev/vulnerability/CVE-2026-50538
- Veency/iOS VNC:
  - https://www.engadget.com/2008-09-18-veency-vnc-server-for-iphone.html
  - https://axebps-redlib.hf.space/r/jailbreakdevelopers/comments/blt9y7/release_vnc_ios_11
  - https://www.github.com/subho007/ios-vnc

**PAKE / TLS / crypto**
- RFC 9382 SPAKE2 — https://www.rfc-editor.org/rfc/rfc9382.html
- RFC 9383 SPAKE2+ — https://www.rfc-editor.org/rfc/rfc9383.html
- RFC 9807 OPAQUE — https://www.rfc-editor.org/rfc/rfc9807.html
- CPace draft — https://datatracker.ietf.org/doc/draft-irtf-cfrg-cpace/
- CFRG PAKE selection — https://github.com/cfrg/pake-selection
- RFC 9257 external PSK guidance — https://www.rfc-editor.org/rfc/rfc9257.html
- RFC 9266 TLS 1.3 channel bindings — https://www.rfc-editor.org/rfc/rfc9266.html
- RFC 7250 raw public keys — https://www.ietf.org/rfc/rfc7250
- OpenSSL:
  - SRP deprecation — https://manpages.debian.org/testing/libssl-doc/SRP_Calc_B.3ssl.en.html · https://docs.openssl.org/3.0/man7/migration_guide/ · https://github.com/openssl/openssl/issues/14167
  - EC_POINT — https://manpages.debian.org/testing/libssl-doc/EC_POINT_add.3ssl.en.html
  - Argon2 — https://docs.openssl.org/3.2/man7/EVP_KDF-ARGON2/
  - RPK — https://docs.openssl.org/3.4/man3/SSL_set1_server_cert_type
  - PRIORITIZE_CHACHA — https://docs.openssl.org/master/man3/SSL_CTX_set_options
- Poly1305 NEON on Cortex-A9 — https://mta.openssl.org/pipermail/openssl-dev/2015-May/001512.html
- ChaCha20-Poly1305 overview — https://en.wikipedia.org/wiki/ChaCha20-Poly1305
- Bluetooth SSP numeric comparison — https://arxiv.org/pdf/2006.16921
- Noise Protocol Framework — https://github.com/trevp/noise/blob/psk2/noise.md

**Discovery, iOS, NAT**
- RFC 6763 DNS-SD — https://www.rfc-editor.org/rfc/rfc6763
- DNS-SD TXT sizes (secondary) — https://github.com/rclancey/dnssd/blob/master/DETAILS
- Apple TN2277 Networking and Multitasking — https://developer.apple.com/library/archive/technotes/tn2277/_index.html
- Apple QA1938 legacy VoIP — https://developer.apple.com/library/archive/qa/qa1938/_index.html
- iOS 14 local network privacy (WWDC20 10110) — https://developer.apple.com/videos/play/wwdc2020/10110/
- ZBar iPhone SDK — https://zbar.sourceforge.net/iphone/index.html · https://zbar.sourceforge.net/iphone/sdkdoc/compat.html
- ZXingObjC — https://github.com/zxingify/zxingify-objc/pull/582
- RFC 5128 — https://www.rfc-editor.org/rfc/rfc5128
- Ford/Srisuresh/Kegel, P2P across NATs — https://www.arxiv.org/pdf/cs/0603074
- NAT traversal measurement 2025 — https://arxiv.org/pdf/2510.27500
