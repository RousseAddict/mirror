# mirror wire protocol, v1

> Date: 2026-11-24 · Status: **implemented in `core/`** (the source of truth is `core/include/mirror/proto.h`).
> Design background: `research/03` §7. Simplifications vs that draft are marked *(v1)*.

## Transport
- TCP, host port **5959**. LAN: Bonjour `_mirror._tcp` (TXT: `v=1`, `id=<host id>`, `n=<name>`).
- **TLS 1.3 only**, group X25519, suites `TLS_CHACHA20_POLY1305_SHA256` then `TLS_AES_128_GCM_SHA256`
  (ChaCha measured 2–4× faster on our devices), no 0-RTT, no session resumption *(v1)*.
- Each install has an **Ed25519 identity** presented as a **self-signed X.509 cert** *(v1, D-20;
  replaces RFC 7250 raw public keys)*. Both sides present one (mutual TLS); the TLS layer accepts any
  key. Identity = **fingerprint `fp` = SHA-256 of the SubjectPublicKeyInfo DER** (32 bytes); short
  display form = first 8 hex digits as `XXXX-XXXX`.
- Channel binding: `E = SSL_export_keying_material("EXPORTER-mirror-auth-v1", no context, 32)`.

## Framing (inside TLS)
```
| chan u8 | type u8 | flags u8 | rsv u8 | len u32 BE | payload[len] |
```
- Pre-auth: only channel 0, `len ≤ 4096`, 60 s deadline; anything unexpected → close.
- Post-auth: `len ≤ 1 MiB` (a video frame is sent as one message in v1).
- Control payloads are **TLV**: `tag u8, len u16 BE, value`. Unknown tags are ignored.

## Channel 0: control
| Type | Name | Direction | TLV / payload |
|---|---|---|---|
| 0x01 | HELLO | both | `1` proto u8 =1 · `2` name · `3` model · `4` os · `5` want u8 (client: 1 trusted, 2 pin, 3 password) · `6` host id (host) · `7` methods u8 bitmask (host: 1 trusted, 2 pin window open, 4 password set) |
| 0x02 | AUTH_START | C→H | `1` method u8 (2 pin, 3 password) |
| 0x03 | CHALLENGE | H→C | `1` salt (16) · `2` B · `3` kdf u8 (0 = PIN hash, 1 = Argon2id) · `4` m KiB u32 · `5` t u32 |
| 0x04 | PROOF | C→H | `1` A · `2` M1 (32) · `3` remember u8 |
| 0x05 | PROOF_OK | H→C | `1` M2 (32) |
| 0x06 | GRANTED | H→C | `1` role u8 (1 view, 2 control) · `2` trusted u8 · `3` width u16 · `4` height u16 · `5` host id |
| 0x07 | ERROR | both | `1` code u16 · `2` retry_after s u32 · `3` text |
| 0x08 / 0x09 | PING / PONG | both | `1` ts ms u64 |
| 0x0A | BYE | both | `1` reason |
| 0x0B | FRAME_ACK | C→H | `1` frame id u32 |
| 0x0C | KEYFRAME_REQ | C→H | — |

Error codes: 1 auth failed, 2 no method, 3 window closed, 4 rate limited, 5 unknown client,
6 host key changed (client-side), 7 denied, 8 protocol.

## Authentication
- **Trusted (mode 2):** client sends `want=1`. The host checks `fp_c` against its trusted list →
  GRANTED. The client checks `fp_h` against its saved host **before** sending anything else (a
  mismatch is a hard fail).
- **PIN (mode 1) / password (mode 3): SRP-6a**, RFC 5054 **3072-bit** group, OpenSSL's
  `SRP_Calc_*` primitives (SHA-1 for `u`, as RFC 5054). `x` is ours:
  - PIN: `x = SHA-256(salt ‖ "mirror-pin" ‖ PIN)`; the verifier is made fresh when the pairing
    window opens (120 s, **3 tries**).
  - password: `x = Argon2id(password, salt, m=16 MiB, t=2, p=1)` (32 bytes); only `salt, v, m, t`
    are stored on the host.
  - `S` from SRP → `K = SHA-256(S)`.
  - `M1 = HMAC-SHA256(K, "mirror-M1" ‖ E ‖ A ‖ B ‖ fp_c ‖ fp_h)`,
    `M2 = HMAC-SHA256(K, "mirror-M2" ‖ E ‖ M1 ‖ fp_h ‖ fp_c)`.
    Bound to this TLS session (`E`) and both identities, so a MITM relaying the SRP messages
    fails.
  - Host rejects `A mod N == 0`; client rejects `B mod N == 0`. Comparisons are constant-time.
  - Success: the client pins `fp_h` (saved host). The host adds `fp_c` to trusted if the method was
    PIN, or password + `remember=1`.
- Rate limit *(v1)*: 3 tries per pairing window; password failures back off 2^n s per source IP
  (capped at 1 h); every attempt goes to the audit log.

## Channel 1: video (H→C)
`0x01 FRAME`: `frame_id u32 · width u16 · height u16 · n u16 · n × {x u16, y u16, w u16, h u16, codec u8, len u32, data}`.
Codecs: 1 RAW BGRA, 2 ZLIB(BGRA), 3 JPEG. Coordinates in host panel pixels, portrait.
Liveness: the client sends PING every 2 s, and every **250 ms for 10 s after any input** (keeps
both Wi-Fi radios out of power-save; idle-link RTT on the 4S was ~250 ms median, up to 1.8 s).
The client drops a host silent for 8 s ("host stopped responding"), the host a client silent for
10 s. The app reconnects by itself to a saved host after such a drop (not after BYE or a refusal).
Revoking a client also ends its live session.
Flow control: the host keeps **≤ 2 un-ACKed frames**; newer screen state replaces older pending
tiles (no queueing). A keyframe (all tiles) is sent at session start and on `KEYFRAME_REQ`.

## Channel 2: input (C→H), control role only
| Type | Name | Payload |
|---|---|---|
| 0x01 | TOUCH | phase u8 (0 down, 1 move, 2 up) · x u16 · y u16 (0..65535 of the portrait panel) |
| 0x02 | BUTTON | code u8 (1 home, 2 lock, 3 vol+, 4 vol−) |
| 0x03 | TEXT | UTF-8, 1..512 bytes, typed into the host's frontmost app. Control chars: 0x08 delete backward, 0x0A return, 0x09 tab. Senders never split a UTF-8 sequence across messages |
| 0x04 | INTENT | code u8 (1 wake, 2 wake + show home) |

## Local control API (app ⇄ mirrord), host only
TCP **127.0.0.1:5960**, one line per request: `<token> <command> [args]` → one line reply.
The token is random per daemon start, root-readable only, and handed to the app by `mirrorctl token`.
Commands: `status`, `pair-open` (→ PIN), `pair-close`, `trusted` (list), `revoke <fp>`,
`password-set <pw>`, `password-gen` (→ password), `password-clear`, `audit`, `shutdown`.

## Agent links (host only, loopback)
- **127.0.0.1:5961, SpringBoard input agent (iOS ≥ 7).** The agent connects out with
  `hello <token>` (token file readable by mobile only). Commands, one per line: `t phase x y`,
  `b usage`, `w` (wake if off), `u` (unlock), `f` (→ `F <frontmost pid>`, 0 = home screen).
- **127.0.0.1:959, text agents (every UIKit app, iOS 6 and 12).** Root-only port (< 1024), which
  authenticates mirrord to the agent. The agent says `hello-text <pid>[ sb]`; mirrord checks with
  `proc_pidfdinfo` that the pid owns that socket. Typed text goes only to the frontmost app's
  agent as `x <hex utf-8>`. Agents connect when kicked (app activation, or the Darwin
  notification `rousseaddict.mirror.textagent` posted when mirrord starts) and never listen.
