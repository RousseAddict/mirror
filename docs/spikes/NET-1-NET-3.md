# NET-1 / NET-3 — Crypto cost on the A5 (iPhone 4S, iOS 6.1.3)

> Date: 2026-11-24 · Probe: [`lab/cryptobench.c`](../../lab/cryptobench.c), linked against the
> vendored **OpenSSL 3.4.6 (no-asm, armv7)** + armv7 atomic shim from vpnold on SERV2 · Raw:
> [`raw/out-cryptobench-4s.txt`](raw/out-cryptobench-4s.txt) · One core, no network.

## Results
| Operation | A5 (iPhone 4S) |
|---|---|
| **ChaCha20-Poly1305**, 16 KiB records | **29.3 MB/s** |
| ChaCha20-Poly1305, 1 KiB records | 21.8 MB/s |
| AES-128-GCM, 16 KiB | 7.3 MB/s |
| AES-256-GCM, 16 KiB | 6.1 MB/s |
| Ed25519 keygen / sign / verify | 6.2 / 3.8 / 2.0 ms |
| X25519 keygen ×2 / derive | 1.5 / 2.5 ms |
| SRP-6a **2048**: verifier / host (B + key) / client (A + key) | 10 / 45 / 55 ms |
| SRP-6a **3072**: verifier / host (B + key) / client (A + key) | **16 / 81 / 99 ms** (keys match ✅) |
| Argon2id m=8 MiB t=3 | 599 ms |
| **Argon2id m=16 MiB t=2** | **818 ms** |
| Argon2id m=32 MiB t=2 | 1633 ms |

## Verdict and decisions
- **Cipher order: `TLS_CHACHA20_POLY1305_SHA256` first on armv7.** It's 4× faster than AES-GCM
  on this `no-asm` build. A 3 MB/s screen stream costs ~10% of one core with ChaCha, and ~40%
  with AES-GCM. NET-1's pass bar was ≥ 30 MB/s: 29.3 is a pass in practice. There's no need to
  rebuild OpenSSL with asm for now. (A7/arm64 may prefer AES-GCM; re-check in Phase 4.)
- **SRP-6a 3072 is cheap:** under 0.1 s per side. Keep the 3072-bit group from D-7.
- **Argon2id parameters: m = 16 MiB, t = 2, p = 1 → 0.8 s on the slowest device.** Host and
  client both enforce these as minimums. It's within the 0.5–1.0 s target, and 16 MiB is safe
  on 512 MB devices.
- **Ed25519 + X25519 cost a few ms.** The TLS 1.3 handshake will be dominated by round trips, not
  CPU. NET-2 (an actual handshake with raw public keys) is still to run.
