# CAP-2 (+ CAP-4, ENC-1, INP-8 wake) — Screen capture on the iPhone 4S, iOS 6.1.3

> Date: 2026-11-24 · Probes: [`lab/capbench.c`](../../lab/capbench.c),
> [`lab/wake.c`](../../lab/wake.c) · Raw: [`raw/out-capbench-4s-1.txt`](raw/out-capbench-4s-1.txt)
> (screen off), [`raw/out-capbench-4s-2.txt`](raw/out-capbench-4s-2.txt) (screen on)
> · Standalone root CLI over SSH, no entitlements, nothing injected.

## Verdict
✅ **`CARenderServerRenderDisplay(0, "LCD", ownSurface, 0, 0)` from a plain root process
returns the real, correctly coloured, upright screen on iOS 6.1.3.** D-4 is confirmed for iOS 6.

![4S lock screen captured by capbench](img/cap2-4s-lockscreen.jpg)

## Findings
| # | Finding | Evidence |
|---|---|---|
| 1 | **Screen off ⇒ all-black frames** (0.0% non-black) and fast "renders" (6.6 ms). There's no error, just black. | run 1 |
| 2 | **`SBSUndimScreen()` called from a root CLI wakes the display** (to the lock screen), with no input injection and no entitlement. The capture right after is 91.6% non-black. That's our "wake on session start" (INP-8, iOS 6). ⚠️ Later the same day it couldn't be confirmed on a screen that had been off longer; the screen may only have been dimmed here. Re-test as INP-8b (see INP-1-2.md). | `wake` + run 2 |
| 3 | **Capture timings (640×960 BGRA, 2.46 MB):** render 10–11 ms, lock+copy 6–7 ms, 64×64 tile diff 9 ms → **~26 ms per frame, ~38 fps ceiling** on one thread. Our process used **15% of one core at 10 fps** (render work happens in backboardd, not counted). | run 2 |
| 4 | **Idle lock screen = 1–4 dirty tiles of 150 per frame** (clock and "slide to unlock" shimmer). Dirty-tile streaming of a static screen costs almost nothing on the wire. | run 2 |
| 5 | **A half-size surface crops; it doesn't scale.** CARS renders the top-left 320×480 of the display at 1:1. Downscaling needs `IOSurfaceAcceleratorTransferSurface` (present on 6, CAP-1) or the CPU. | `frame-half.png`, below |
| 6 | **JPEG wins on photo-like content:** full-frame JPEG q0.5 = 120 KB in 42 ms, q0.7 = 193 KB in 49 ms. zlib L1 = 910 KB in 394 ms (per-tile 971 KB, 443 ms). The textured wallpaper defeats zlib. | run 2 |
| 7 | The tile diff is a full `memcmp` (9 ms) even when nothing changed. Gating it with `CARenderServerGetFrameCounter` (CAP-1: present on 6) could skip both render and diff on idle frames. Signature still to be probed. | CAP-1 |

![CARS into a 320×480 surface: top-left crop, not a scaled image](img/cap2-4s-half-surface.jpg)

## Consequences for the design
- **Capture backend on iOS 6:** CARS from the daemon. There's no need for IOMFB or swap hooks.
- **Wake policy:** call `SBSUndimScreen()` when a session starts, and whenever frames come back
  all-black (the cheap non-black sampler already in `capbench`). Send `SCREEN_INFO{display:
  off}` instead of streaming black.
- **Encoder (D-5 refined):**
  - Send JPEG for photo-like dirty tiles and zlib only for "flat" UI tiles. A cheap
    colour-variance heuristic picks between them.
  - Full-frame keyframes use JPEG (≈ 40 ms on A5, ≈ 120 KB).
  - zlib must never be used blindly on full frames: 394 ms and 900 KB here.
- **Downscale** (for a smaller client or a thin link) via IOSurfaceAccelerator. Next probe: does
  `TransferSurface` scale on iOS 6?
- **Self-capture:** no `RenderDisplayExcludeList` on 6, so the host's "being controlled"
  indicator will be visible in the stream. That's acceptable, and even honest.

## Still open (follow-ups)
- `CARenderServerGetFrameCounter` signature/behaviour → skip idle frames (CAP-4b).
- `IOSurfaceAcceleratorTransferSurface` scaling + cost on A5 (CAP-4c).
- Capture inside an app (not just the lock screen), on video playback and on a GL game
  (CAP-5 secure-content items).
- ENC-2: client-side decode cost (needs a client test app).
