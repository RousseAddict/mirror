# NET-2 — Phase 1 exit: libmirror on both phones + a real session 5s → 4S

> Date: 2026-11-24 · Code: `core/` (libmirror), `tools/mirror-cli.c`, `core/tests/test_core.c`,
> `core/tests/fuzz.c` · Build: `./build.sh native core` (SERV2 → fat armv7+arm64, armv7 min 6.0)
> · Raw: `raw/out-test_core-{4s,5s}.txt`, `raw/out-net2-5s-to-4s.txt`

## Unit + loopback suite (`test_core`)
| Platform | Result |
|---|---|
| macOS (Homebrew OpenSSL 3.6.3) | ✅ all pass (also under ASan + UBSan) |
| **iPhone 4S, iOS 6.1.3, armv7** (vendored OpenSSL 3.4.6 no-asm) | ✅ all pass |
| **iPhone 5s, iOS 12.4.8, arm64** | ✅ all pass |

Covered: TLV parsing (incl. truncation), SRP agreement / wrong PIN / A = 0, Argon2id, tile codec
(flat → lossless zlib, busy → JPEG, single-pixel change = one 64×64 tile), and loopback sessions:
unknown client refused, closed window refused, wrong PIN refused, PIN pairing → trusted, frames +
touches delivered, host pinned on the client, trusted reconnect, window closes after one pairing,
wrong password refused then **rate-limited**, **changed host key refused**, revoke.

## Real session over Wi-Fi: 5s (client, iOS 12) → 4S (host, iOS 6, synthetic screen)
| Step | Result |
|---|---|
| PIN pairing: TCP + TLS 1.3 (X25519, ChaCha20, Ed25519 certs) + SRP-3072 with the **A5 as host** | ✅ **1.1 s** to GRANTED |
| First keyframe (640×960, 15 rects) | ✅ at 1.3 s; then dirty tiles at ~10 fps |
| Trusted reconnect (pinned keys, no secret) | ✅ **35 ms** to GRANTED, keyframe at 151 ms |
| Decoded picture on the 5s | ✅ correct (bars + moving block, right colours) |

## Fuzzing
`core/tests/fuzz.c` (ASan + UBSan; Apple's CLT clang ships no libFuzzer, so it's a self-contained
mutation loop): TLV parser, frame decoder (random + mutated valid frames), and **pre-auth host
sessions over real TLS** (mutated HELLO / AUTH_START / PROOF / random types and channels).
1-hour run: see the result line in `spikes/README.md`.

## Design notes from building it
- Self-signed Ed25519 X.509 instead of RFC 7250 raw public keys (D-20). The pinned identity is
  still the SPKI hash, so security is equivalent.
- One owner thread per connection does all OpenSSL I/O. Other threads only queue messages (input
  first, then control, then video) and wake it through a pipe.
- The tile row is the unit of rectangle merging. A 64-row band that straddles flat and busy
  content goes JPEG (the flat part is then lossy by ±1). That's expected, not a bug.
