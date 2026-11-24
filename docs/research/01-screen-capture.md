# Screen capture & encoding — research

_Date: 2026-11-24 · Track: full-device screen capture + frame encoding on the HOST · Scope: iOS 5.1.1 → 12.5.8, jailbroken, root available_

## TL;DR

- **One capture call covers the whole fleet (probably):** `CARenderServerRenderDisplay(0, CFSTR("LCD"), ownSurface, 0, 0)` into a linear BGRA `IOSurface` you allocate yourself. It is confirmed on iOS 5/6 (RecordMyScreen, even **unsandboxed-not-required**, i.e. from an App Store-style app), iOS 12 (CardboardOS SpringBoard tweak) and iOS 14–17 (TrollVNC, DiCoy root daemon). iOS 7–10 **from a root process** is not documented anywhere I could reach. Treat it as the main thing to test on-device.
- **`IOMobileFramebufferGetLayerDefaultSurface` is the fallback on iOS 7–8 only.** It worked on 7.x/8.x and **fails on iOS 9+** with `-536870201` (`0xE00002C7` = `kIOReturnUnsupported`). The framebuffer surface is tiled/compressed, so it has to be copied through the private `IOSurfaceAccelerator` (`IOSurfaceAcceleratorTransferSurface`).
- **Veency/screendump approach (works on every version, but heavier):** a MobileSubstrate hook on `IOMobileFramebufferSwapSetLayer` inside **backboardd** (iOS 6+) or SpringBoard (iOS 5). It gets every composited buffer as it is swapped and copies it with `IOSurfaceAccelerator`. This also gives a free "frame changed" signal.
- **Change detection:** TrollVNC uses `CARenderServerGetDirtyFrameCount` (iOS 14+ confirmed; **unknown** whether it exists on 5–12). Otherwise use tile hashing/`memcmp` on 32–64 px tiles. One BGRA frame is **2.4 MB (640×960), 2.9 MB (640×1136), 3.1 MB (1024×768)**, so a full compare at 15 fps is about 35–47 MB/s of reads. That is affordable on A5, but don't copy more than once.
- **Encoding recommendation:** **custom tile protocol** (dirty tiles → system **zlib** for UI/text, **ImageIO JPEG** for photo-like tiles). It is public API on iOS 5–12 on both sides, has no third-party code, and is cheap for an iOS 6 client to decode. Treat **H.264 as an optional iOS 8+ ↔ iOS 8+ mode** (public VideoToolbox). Before iOS 8, hardware H.264 encode is only reachable through the AVAssetWriter-to-file trick (~0.5 s latency), and an iOS 6 client has **no public H.264 stream decoder**.
- **Secure content:** modern tools need `com.apple.QuartzCore.secure-capture` (TrollVNC) or `com.apple.QuartzCore.secure-mode` (Floatbar) to see secure layers. DRM video stays black. On a jailbreak, an ldid-signed root daemon can carry these entitlements (inferred).
- **Biggest unknowns:** CARS behaviour from root on iOS 7–10, behaviour with the screen off/locked, and what the iPhone 4 / iOS 5.1.1 **emulator** exposes (it may have no real `IOSurfaceAccelerator` or IOMFB).

---

## 1. Capability matrix

Legend: ✅ works (sourced) · ⚠️ works with caveats / inferred · ❌ not available or broken · ? unknown. "Root" = unsandboxed root LaunchDaemon or setuid helper, ldid-signed.

| Technique | iOS 5.1 | iOS 6 | iOS 7 | iOS 8 | iOS 9–10 | iOS 12 |
|---|---|---|---|---|---|---|
| `CARenderServerRenderDisplay` into own IOSurface (root daemon) | ⚠️ RecordMyScreen claims iOS 5+; render server lives in SpringBoard on 5 | ✅ RecordMyScreen (sandboxed app), local `shot6.c` | ⚠️ reported black **from sandboxed apps**; root untested | ⚠️ same as 7 | ? no source either way | ✅ CardboardOS (SpringBoard tweak); TrollVNC/DiCoy on 14–17 |
| `IOMobileFramebufferGetLayerDefaultSurface` + accelerator copy | ? | ⚠️ surface is tiled, needs accelerator | ✅ SO reports | ✅ SO reports | ❌ returns `0xE00002C7` on iOS 9 | ❌ (inferred from 9) |
| Hook `IOMobileFramebufferSwapSetLayer` (Substrate, in backboardd; SpringBoard on 5) + `IOSurfaceAcceleratorTransferSurface` | ⚠️ Veency era; process = SpringBoard | ⚠️ Veency (inferred) | ⚠️ Veency 2014 iOS 7 updates | ⚠️ inferred | ⚠️ inferred | ⚠️ screendump confirmed on iOS 11 |
| `IOSurfaceAccelerator` (copy / detile / scale) | ? | ⚠️ Veency used it c. 2012–14 | ✅ | ✅ | ⚠️ inferred | ✅ WebKit iOS 12 stubs, screendump, TrollVNC |
| `CARenderServerGetDirtyFrameCount` (cheap change check) | ? | ? | ? | ? | ? | ? (✅ on 14+ per TrollVNC) |
| `CARenderServerCaptureDisplay` | ? | ? | ? | ? | ? | ? (no public reference found) |
| `UIGetScreenImage` (in-process) | ⚠️ in-process only | ⚠️ in-process only | ⚠️ black reports; absent from arm64 SDK | ? | ❌ (inferred) | ❌ (inferred) |
| `_UICreateScreenUIImage` (in-process) | ? | ⚠️ | ⚠️ black from apps; fine inside SpringBoard (inferred) | ? | ? | ⚠️ inferred (SpringBoard) |
| ReplayKit broadcast upload extension | ❌ | ❌ | ❌ | ❌ | ❌ (iOS 10 = in-app broadcast only) | ✅ user-started, 50 MB cap |
| HW H.264 encode via AVAssetWriter → file → NAL parse | ✅ | ✅ | ✅ (needs POC handling on A7) | ✅ | ✅ | ✅ |
| VideoToolbox `VTCompressionSession` (HW H.264, streaming) | ⚠️ private | ⚠️ private | ⚠️ private | ✅ public | ✅ | ✅ |
| H.264 **decode** on client (`VTDecompressionSession` / `AVSampleBufferDisplayLayer`) | ⚠️ private (XBMC did it) | ⚠️ private | ⚠️ private | ✅ public | ✅ | ✅ |
| ImageIO JPEG encode/decode, zlib | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ |

---

## 2. Q1 — Capture APIs per version, entitlements, root

### 2.1 `CARenderServerRenderDisplay` (CoreAnimation render server)

- **Signature used in the wild:** `void CARenderServerRenderDisplay(kern_return_t a, CFStringRef b, IOSurfaceRef surface, int x, int y);`, called as `CARenderServerRenderDisplay(0, CFSTR("LCD"), _surface, 0, 0)` between `IOSurfaceLock`/`IOSurfaceUnlock`. **[confirmed: RecordMyScreen `CSScreenRecorder.m`, https://raw.githubusercontent.com/coolstar/RecordMyScreen/master/RecordMyScreen/CSScreenRecorder.m]**
- It asks the render server (SpringBoard on iOS 5, backboardd on iOS 6+) to **re-composite** the display into the caller's surface. That is why the output is linear and in the caller's chosen format, matching the `shot6.c` comment that the real framebuffer is tiled. **[inferred]** Backboardd being the render server since iOS 6 is **[confirmed: https://theiphonewiki.com/wiki/Backboardd, Apple dev forums https://developer.apple.com/forums/thread/741156]**.
- **iOS 5–6:** RecordMyScreen shipped as a *non-jailbreak* recorder ("iOS 5 or higher (iOS 6 recommended)", A5 recommended) using only this call. So on ≤6 the call needs **no entitlement at all**, and root is more than enough. **[confirmed: README https://github.com/coolstar/RecordMyScreen]**
- **iOS 7–8:** A 2015 Chinese write-up reports the `"LCD"` call returning **black images on iOS 7 and 8** from a sandboxed app. Third-party apps moved to IOMFB on 7/8. **[confirmed (secondary, search-result summary; page now offline): http://blog.lessfun.com/blog/2015/12/25/ios-record-screen-in-background/]**. Whether a **root, unsandboxed** daemon gets real pixels on 7/8 is **[unknown]**. The black result is probably a server-side client-permission check, which an entitlement or running inside backboardd would bypass **[inferred]**.
- **iOS 12 and later:** CardboardOS uses `CARenderServerRenderDisplay("LCD", …)` from a **SpringBoard** tweak on iOS 12 to capture "the whole composited display (SpringBoard and whatever app is in front)". Its README says passwords, DRM video and some banking apps come out black. **[confirmed: https://github.com/sasobhabha/CardboardOS]** DiCoy calls it from a **root launchd daemon** (iOS 15–17) at 30/60 fps. **[confirmed: https://github.com/mantiscute/DiCoy]** TrollVNC calls it from a CADisplayLink on iOS 14+. **[confirmed: https://raw.githubusercontent.com/OwnGoalStudio/TrollVNC/main/src/ScreenCapturer.mm]**
- **Entitlements seen in modern tools:**
  - TrollVNC's entitlement plist includes `com.apple.QuartzCore.secure-capture` (plus `platform-application`, `com.apple.private.hid.client.event-monitor`, IOKit user-client entries). **[confirmed: https://raw.githubusercontent.com/OwnGoalStudio/TrollVNC/main/app/TrollVNC/TrollVNC/TrollVNC.entitlements]**
  - Floatbar (TrollStore, iOS 15–16) lists `com.apple.QuartzCore.secure-mode`, the mach-lookup exception `com.apple.CARenderServer`, the IOKit user client `IOSurfaceRootUserClient`, and `platform-application`. It says this "reads the composited display below the UIKit secure-layer filter", while "hardware DRM … stays blocked by the GPU". **[confirmed: https://github.com/1992Ade/Floatbar]**
  - A 2015 SO commenter *guessed* `com.apple.QuartzCore.global-capture` for iOS 9. **[unverified]**
  - `com.apple.QuartzCore.displayable-context` and `com.apple.private.allow-explicit-graphics-priority` are **not** referenced by any capture tool I found. **[unknown]**
  - **On a jailbreak:** a root LaunchDaemon is unsandboxed, so the mach-lookup and IOKit sandbox exceptions don't apply. AMFI is patched, so an `ldid -S`-signed binary can carry `secure-capture`/`secure-mode`. Expect root + those two entitlements to be enough on iOS 12. **[inferred]**

### 2.2 IOMobileFramebuffer (IOMFB)

- **API surface:** `IOMobileFramebufferGetMainDisplay`, `IOMobileFramebufferOpen(service, mach_task_self(), 0, &conn)`, `IOMobileFramebufferGetLayerDefaultSurface(conn, 0, &surface)`, `SwapBegin/SwapSetLayer/SwapEnd/SwapWait`, `GetDisplaySize`, plus gamma/colour functions. **[confirmed: headers https://gist.github.com/nevyn/9486278, https://gist.github.com/anthonya1999/e0bffcac15b6b208126d, https://git.saurik.com/iphone-api.git/blob/refs/heads/master:/IOMobileFramebuffer/IOMobileFramebuffer.h]** Service names probed: `AppleH1CLCD`, `AppleM2CLCD`, `AppleCLCD`. **[confirmed: SO 32136308 via mirror]**
- **iOS 7–8:** `GetLayerDefaultSurface` worked. **iOS 9 beta onward:** it returns `-536870201`. The answer concludes "no longer possible, as of iOS 9, to use IOMFB to capture the screen". **[confirmed: SO 32136308 / answer 32512999 (via kiwix mirror; stackoverflow.com not fetchable)]** A commenter says IOMFB is "completely locked down" on iOS 9. **[secondary]**
- **The default surface is the scan-out buffer.** It is tiled/compressed on newer SoCs, so reading it raw gives garbage. Copy it with `IOSurfaceAcceleratorTransferSurface` into a linear BGRA surface (pattern used by screendump and Veency). **[inferred from code + shot6.c comment]**
- **Tearing:** one SO report says "the screen surface … is changing even before the transfer of contents is complete" with the default-surface approach. **[confirmed (secondary search summary)]** Hooking `SwapSetLayer` avoids this because you copy the buffer at swap time.
- **Games come out black (iOS 7):** IOMFB layer-0 capture worked "in the homescreen and most apps but returned a black screen in games". Fullscreen GL content is probably scanned out on another layer or composited differently. **[confirmed (secondary): SO 21656959; cause inferred]**
- **Entitlements:** before iOS 9 none were needed from an app. From iOS 9, `IOMobileFramebufferUserClient` access was restricted. Root alone does not help, but in-process hooking in backboardd (which owns the connection) does. **[inferred]**

### 2.3 Swap hook in backboardd (Veency / screendump pattern)

- screendump (an iOS 11 rewrite that says "99% of the code is from Saurik's repo") uses `%hookf` on `IOMobileFramebufferSwapSetLayer`. On each swap it does `IOSurfaceAcceleratorTransferSurface(accelerator, buffer, static_buffer, …)` into a surface created with `kIOSurfaceMemoryRegion = "PurpleEDRAM"`, `kIOSurfaceIsGlobal = YES`, `'BGRA'`, `bytesPerRow = width*bpp`. It then calls `rfbMarkRectAsModified(0,0,w,h)` (whole screen) every frame. Its Substrate filter is `com.apple.backboardd`. Without an accelerator (no `opengles-2` capability) it points the VNC framebuffer at the locked swap buffer directly. That fallback is racy. **[confirmed: https://raw.githubusercontent.com/cosmosgenius/screendump/master/Tweak.xm, …/screendump.plist; Reddit https://axebps-redlib.hf.space/r/jailbreakdevelopers/comments/blt9y7/release_vnc_ios_11]**
- **Veency:** VNC server built on libvncserver, run as a tweak. Its commit history includes "Refix SurfaceAcceleratorTransferSurface prototype" and "Correct locking and Surface{Unl,L}ock prototypes" (2014). The iOS 7 work in Jan/Jul 2014 required firmware ≥ 7.0. **[confirmed: commit titles via search, https://git.saurik.com/veency.git/commitdiff/c752c91c778f0edf7303bbbae7af238bccd17c8d]** I could **not** read Tweak.mm because git.saurik.com returned 503 during this session. The iOS 5 vs 7 capture split (CoreSurface/IOMFB in SpringBoard → swap hook in backboardd) is **[inferred]** from screendump's "99% Veency" claim.
- **Pros:** zero extra composite, a frame-tick signal for free, works on 9+ where IOMFB queries fail. **Cons:** runs code inside backboardd. A crash there resprings or reboots the device, and the frame then has to reach our daemon through a global IOSurface ID (`IOSurfaceLookup`) or shared memory. **[inferred]**

### 2.4 UIKit private snapshot functions

- `UIGetScreenImage()` was tolerated by Apple in 2009–2010 and later rejected. It is absent from the iOS 7 arm64 SDK but still in 32-bit UIKit. iOS 7 reports say `UICreateScreenImage`, `UIGetScreenImage` and `_UICreateScreenUIImage` all return black/empty from apps. **[confirmed (secondary): SO 21640875, Engadget https://www.engadget.com/2010/07/21/devsugar-rip-uigetscreenimage/, Apple QA1817 https://developer.apple.com/library/ios/qa/qa1817/_index.html]**
- These are in-process UIKit calls. They need a UIKit process (SpringBoard) and are slow (CGImage + UIImage allocations). Use them only as a last-resort screenshot path, not for streaming. **[inferred]**

### 2.5 Others

- `CARenderServerCaptureDisplay`: no public reference found. **[unknown]** Probe with `dlsym`.
- `CARenderServerRenderLayerWithTransform`: WebKit's iOS snapshot SPI for single layers. It isn't useful for full-display capture. **[confirmed: https://bugs.webkit.org/show_bug.cgi?id=149069]**
- `FigScreenCaptureController` (MediaToolbox, iOS 9) was mentioned in an SO thread as a new capture class. **[unverified]**
- Floatbar mentions `newPixelBufferByRenderingDisplay` (zero-copy IOSurface) for video on iOS 15+. **[confirmed README; not applicable to old iOS: unknown]**
- **ReplayKit** (only non-jailbreak option): broadcast upload extension, iOS 11+ system-wide, started by the user from Control Center, jetsam cap about **50 MB** (problematic on large iPads). It is relevant only to the iPhone 5s/iOS 12, and not useful for a headless host. **[confirmed: https://developer.apple.com/documentation/replaykit/rpbroadcastsamplehandler, https://developer.apple.com/forums/thread/651367]**

---

## 3. Q2 — How existing tools did it

| Tool | Process | Capture | Change detection | Encode/transport |
|---|---|---|---|---|
| **Veency** (iOS 2–7+) | Substrate tweak (SpringBoard; backboardd on 6+ **[inferred]**) | IOMFB swap + `IOSurfaceAcceleratorTransferSurface` **[inferred via screendump]** | swap callback | libvncserver (Raw/Hextile/ZRLE/Tight per viewer) |
| **RecordMyScreen** (iOS 5–6) | normal app (non-jailbreak) | `CARenderServerRenderDisplay(0,"LCD",…)` into a `0x42475241` ('BGRA') surface, `bytesPerRow = 4*w`; iPad swaps w/h | none; busy-wait timer at **24 fps** | memcpy → `AVAssetWriter` H.264 Main 4.1, **5 Mbps**, keyframe every 24, optional half-size, `expectsMediaDataInRealTime` **[confirmed: CSScreenRecorder.m]** |
| **Display Recorder** (Petrich, iOS 3–9.0.2) | closed source | **[unknown]**. Early builds wrote AVI, later the Camera Roll **[confirmed: news coverage https://9to5mac.com/guides/display-recorder/, https://wccftech.com/display-recorder-users-record-iphone-screen-ios-9-902/amp/]** | ? | ? |
| **screendump** (iOS 11) | tweak in **backboardd** | hook `IOMobileFramebufferSwapSetLayer` + accelerator into a PurpleEDRAM global BGRA surface | every swap; whole screen marked dirty | libvncserver |
| **TrollVNC** (iOS 14+) | TrollStore/jailbreak daemon | CADisplayLink → `CARenderServerGetDirtyFrameCount` (skip if unchanged) → `CARenderServerRenderDisplay(0,"LCD",src)` → `IOSurfaceAcceleratorTransferSurface` → `CVPixelBufferCreateWithIOSurface` (zero copy) | dirty-frame counter. A former 32 px tile-hash detector was **removed** (false positives); it now marks the whole output as modified | libvncserver 0.9.15 + libjpeg-turbo. iPhone 15 Pro: changed capture **13–17 ms**; Tight 69 updates/s on a mostly static screen; full-colour ZRLE only ~3 updates/s **[confirmed: PERFORMANCE.md https://github.com/OwnGoalStudio/TrollVNC/blob/main/PERFORMANCE.md]** |
| **CardboardOS** (iOS 12) | SpringBoard tweak | CARS into a triple-buffered IOSurface pool; overlay hidden from capture via `CALayer.disableUpdateMask = 0x12` | — | Metal (not streamed) |
| **DiCoy** (iOS 15–17) | root launchd daemon | CARS, IOSurface pool, 30/60 fps, drops to 10 Hz when idle; only a 4-byte IOSurface ID crosses processes | — | none (zero copy into AVFoundation) |

---

## 4. Q3 — Change detection, cost, IOSurfaceAccelerator

### 4.1 Frame sizes (BGRA, 4 B/px) **[computed]**

| Device | Panel (native portrait) | Bytes/frame | 10 fps | 30 fps |
|---|---|---|---|---|
| iPhone 4 / 4S | 640×960 | 2.46 MB | 24.6 MB/s | 73.7 MB/s |
| iPhone 5 / 5s | 640×1136 | 2.91 MB | 29.1 MB/s | 87.2 MB/s |
| iPad mini 1 | 768×1024 (@1x) | 3.15 MB | 31.5 MB/s | 94.4 MB/s |

Each pass (render, compare, copy) touches the whole frame. On A5 (LPDDR2, about 1–2 GB/s practical memcpy) budget **≤3 full passes per frame** at 15 fps **[inferred]**. TrollVNC measured a changed capture (CARS + transfer) at 13–17 ms on an A17 at 3 MP. A5-class timings are **[unknown]**. Measure with spike S2.

### 4.2 Change-detection options (best first)

1. **`CARenderServerGetDirtyFrameCount`**: a single IPC call. It skips the render entirely when nothing changed. Confirmed on 14+ only; probe on 5–12. **[confirmed 14+ / unknown older]**
2. **Swap tick** from an `IOMobileFramebufferSwapSetLayer` hook in backboardd: tells you *that* a frame was presented, not *where*. **[confirmed screendump]**
3. **Tile compare** against the previous frame (64×64 or 32×32 tiles; `memcmp`, or a 32-bit hash per tile row with a full compare only on hash hit). This is the source of **dirty rectangles** for any old-iOS path. Note TrollVNC dropped its sparse-hash variant because of false positives, so use exact compare or full-tile hashing. **[confirmed: PERFORMANCE.md]** The status-bar clock and spinners will keep a few tiles dirty all the time, so rate-limit them. **[inferred]**
4. No public damage-region API exists on any version. **[inferred]**

### 4.3 IOSurfaceAccelerator

- Private framework with `IOSurfaceAcceleratorCreate(allocator, options, &accel)`, `IOSurfaceAcceleratorTransferSurface(accel, src, dst, options, NULL)` and `IOSurfaceAcceleratorGetRunLoopSource`. It does hardware blit, detiling, scaling and colour conversion (2D scaler block). **[confirmed: usage in screendump/TrollVNC; stub framework in WebKit for iOS 12/13 https://webkit.googlesource.com/WebKit/+/246a932bc3d8d389a5826db666e02a3330ed90e1/WebKitLibraries/WebKitPrivateFrameworkStubs/iOS/12/IOSurfaceAccelerator.framework]** Scaling and colour conversion are **[inferred]** from a dst surface of different size/format. TrollVNC still "renders at native resolution", then scales.
- **Availability:** confirmed for iOS 7–8 (SO), 11 (screendump), 12 (WebKit stubs), 14+ (TrollVNC). Veency used it around 2012–14 (iOS 5/6), **[inferred]**. Exact first iOS version **[unknown]**. `dlsym`-probe it (spike S1).
- **Use for mirror:** downscale (e.g. ½ for a non-Retina client, or for bandwidth) and do a BGRA→420 conversion for H.264 on the GPU-side block instead of the CPU. **[inferred]**

---

## 5. Q4 — Encoding and client-side decode

### 5.1 Options

| Option | Host encode cost | Client decode (iOS 6) | Latency | Notes |
|---|---|---|---|---|
| **Raw BGRA** | 0 | 0 | 1 frame | 2.4–3.1 MB/frame. Fine over USB or loopback, not over Wi-Fi. |
| **zlib per dirty tile** (system `libz`, level 1) | low | inflate, cheap | low | Lossless, excellent for UI/text. Same idea as VNC ZRLE/Tight-basic. ZRLE full-colour was the slowest encoding in TrollVNC (~3 updates/s on an A17 for full-frame changes), so prefer *tile-level zlib on changed tiles only*. **[confirmed PERFORMANCE.md]** |
| **JPEG per dirty tile / frame** (ImageIO `CGImageDestination`) | moderate, software **[inferred]** | `CGImageSource`, cheap | low | Public on iOS 4+. Whether ImageIO uses the `AppleJPEGDriver` hardware block for *encode* is **[unknown]**. The kext exists and `AppleJPEGDriverUserClient` is sandbox-restricted **[confirmed: https://theapplewiki.com/wiki/Filesystem:/System/Library/Extensions, https://bugs.webkit.org/show_bug.cgi?id=221458]**. Tight-JPEG gave TrollVNC its best rates. |
| **H.264 via AVAssetWriter → file → parse `mdat`** (iOS 5–7) | HW, low CPU | **no public decoder** before iOS 8 | ~500 ms to read back, under 1 s end-to-end | GDCL RTSP sample: SPS/PPS from a dummy writer's `moov`, length-prefixed NALUs, writer rotation. iOS 7/A7 added SEI NALUs and **B-frame reordering** (POC parsing needed). **[confirmed: https://gdcl.co.uk/2013/02/20/iOS-Video-Encoding.html, https://gdcl.co.uk/2014/01/21/Video-Encoding-iOS7.html]** |
| **H.264 via VideoToolbox** (iOS 8+) | HW | `VTDecompressionSession` / `AVSampleBufferDisplayLayer`, iOS 8+ | low (~1–3 frames) | Public API from iOS 8. **[confirmed: https://coaxion.net/blog/2014/09/, WWDC14 513 https://developer.apple.com/videos/play/wwdc2014/513/]** |
| **Private VideoToolbox** on iOS 4–7 | HW | HW | low | XBMC on jailbroken iOS 4/5 used private VideoToolBox for **HW decode**. It was described as covering "decoding, encoding and scaling". **[confirmed (secondary): https://forum.kodi.tv/showthread.php?tid=104706 search summary, FFmpeg-devel 2011]** Symbol/ABI per version **[unknown]**. High risk. |
| **SW H.264 decode** (OpenH264/FFmpeg) on client | — | CPU-heavy on A5 **[inferred]** | low | Adds third-party code (needs scan). Not recommended. |

### 5.2 Recommendation for an iOS 5–12 fleet

- **Baseline (all pairs):** dirty tiles (64×64) → per-tile choice of **zlib (lossless)** or **JPEG q≈0.6** (photo-like tiles, picked by a cheap colour-count heuristic). Framed over TCP with a tiny header `{x,y,w,h,codec,len}`. Everything is public API on both ends (`libz` and ImageIO on iOS 5+), with **zero third-party code**.
- Optional **"video mode"** when both ends are ≥ iOS 8: VideoToolbox H.264 baseline/main, no B-frames, `RealTime=true`. Feed it `CVPixelBufferCreateWithIOSurface` from the capture surface (zero copy, as TrollVNC does).
- Don't build the AVAssetWriter trick. Its only benefit is on iOS 5–7 hosts, and the iOS 5–7 clients can't decode it anyway.
- **RFB compatibility (optional):** emitting a minimal RFB 3.8 subset (Raw + Tight-JPEG or ZRLE) would let stock VNC viewers attach for debugging. Writing it ourselves avoids libvncserver (GPLv2, needs a scan).

---

## 6. Q5 — Screen off/lock, rotation, Retina, iPad

- **Screen off:** the render server stops compositing when the display is off. Swap hooks stop firing. CARS probably returns a stale or black frame. **[inferred]** TrollVNC ships a `-A sec` option that sends keep-alive key events "to prevent sleep while clients are connected", which shows sleep is a real problem. **[confirmed: README https://github.com/OwnGoalStudio/TrollVNC]** screendump has no screen-off handling and simply gets no frames. **[confirmed]** Plan: wake the display on client connect (input-track concern), hold a power assertion, and send a "host display off" status instead of black frames.
- **Lock screen:** the lock screen is just SpringBoard UI, so it is captured normally **[inferred]**. Passcode-entry fields may be secure layers on newer iOS (see §7).
- **Rotation:** the framebuffer and CARS output are in **native panel orientation** (portrait) regardless of UI rotation **[inferred]**. TrollVNC tracks interface orientation and rotates the outgoing frame (`gOrientationFixQuad`, swapping w/h) **[confirmed: ScreenCapturer.mm, once00 fork README]**. For mirror, send frames unrotated plus an orientation field, and let the client rotate on the GPU (CALayer transform). Input coordinates then stay in panel space.
- **Retina vs non-Retina:** capture at native pixels (`[UIScreen mainScreen].bounds × scale`, or `IOMobileFramebufferGetDisplaySize`). Downscale ½ via IOSurfaceAccelerator when the client is non-Retina or bandwidth is tight. **[inferred]**
- **iPad mini 1 (1024×768 @1x):** RecordMyScreen swaps w/h on iPad, using landscape dims **[confirmed]**, so iPad panel orientation differs. Read the surface/display size at runtime instead of assuming portrait **[inferred]**.

---

## 7. Q6 — Pitfalls

- **Tiled/compressed scan-out buffers:** don't read the IOMFB default surface or a swapped buffer directly. Transfer it with IOSurfaceAccelerator or render with CARS into your own linear surface. **[confirmed: shot6.c comment; screendump code path]**
- **Pixel format and stride:** use `0x42475241` ('BGRA', little-endian ARGB in memory; RecordMyScreen's comment mislabels it 'ARGB'). Always use `IOSurfaceGetBytesPerRow` (TrollVNC aligns it with `IOSurfaceAlignProperty`), never `4*w`. **[confirmed: RecordMyScreen, TrollVNC]**
- **Lock discipline:** `IOSurfaceLock(…, kIOSurfaceLockReadOnly)` while reading, and don't keep pointers after unlock. screendump's fallback path has exactly this race. **[confirmed]**
- **Secure/protected content:** on iOS 12+ without `secure-capture`/`secure-mode`, password fields, DRM video and some banking apps render black **[confirmed: CardboardOS, Floatbar]**. HW-DRM video is black even with entitlements on A11+ **[confirmed: Floatbar]**. On iOS 5–8, behaviour for `MPMoviePlayer` (overlay plane) video and OpenGL games is **[unknown]**. iOS 7 IOMFB capture was black in games **[confirmed secondary]**.
- **Self-capture:** the HOST UI and any "being watched" indicator will appear in the stream. CardboardOS hides its overlay with `disableUpdateMask = 0x12` (iOS 12) **[confirmed]**; availability on older iOS is **[unknown]**.
- **Thermal/battery:** continuous CARS at 30 fps adds a full extra GPU composite per frame. Expect noticeable heat on A5 **[inferred]**. Mitigations: gate by dirty counter or swap tick, cap at 10–15 fps, drop to 1–2 fps when idle (DiCoy idles at 10 Hz **[confirmed]**), and keep a single CPU pass.
- **Memory (512 MB A5):** keep at most 3 full-frame surfaces (capture, previous, staging). Each is ~3 MB, which is fine; the jetsam risk is in the daemon's encode buffers, not the frames. **[inferred]**
- **Emulator (iPhone 4 / 5.1.1):** an emulated device may lack IOSurfaceAccelerator hardware, IOMFB swap semantics, or the GPU-backed render server. Don't treat it as representative. **[inferred]**
- **Crash blast radius:** a bug in a backboardd hook kills input and display for the whole device. Prefer the out-of-process CARS daemon and keep the hook as a fallback. **[inferred]**

---

## 8. Prior-art table

| Project | License | iOS versions | Technique | Link | Needs security scan before use |
|---|---|---|---|---|---|
| Veency | GPL/AGPLv3 (header says "GNU Affero General Public License, Version 3") | 2–7+ | libvncserver tweak; IOMFB swap + IOSurfaceAccelerator | https://git.saurik.com/veency.git (unreachable during research) | yes |
| RecordMyScreen | MIT + 2 clauses (no commercial use of source) | 5–6 (non-JB) | CARS → AVAssetWriter H.264 | https://github.com/coolstar/RecordMyScreen | yes |
| Display Recorder | closed source | 3–9.0.2 | unknown | https://9to5mac.com/guides/display-recorder/ | n/a (binary only) |
| screendump | not stated | 11 | backboardd hook on `IOMobileFramebufferSwapSetLayer` + accelerator + libvncserver | https://github.com/cosmosgenius/screendump | yes |
| TrollVNC | GPLv2 | 14+ | CADisplayLink + dirty count + CARS + accelerator + libvncserver/libjpeg-turbo | https://github.com/OwnGoalStudio/TrollVNC | yes |
| CardboardOS | not checked | 12 | SpringBoard tweak, CARS IOSurface pool | https://github.com/sasobhabha/CardboardOS | yes |
| DiCoy | not checked | 15–17 | root daemon CARS, IOSurface-ID IPC | https://github.com/mantiscute/DiCoy | yes |
| Floatbar | not checked | 15–16 (TrollStore) | CARS + entitlements list | https://github.com/1992Ade/Floatbar | yes |
| GDCL encoder demo | "attribution licence" (MIT per mirrors) | 5–7+ | AVAssetWriter→file→NALU RTSP | https://gdcl.co.uk/2013/02/20/iOS-Video-Encoding.html | yes |
| saurik iphone-api headers | per repo | 2–? | IOMFB prototypes | https://git.saurik.com/iphone-api.git | yes (if copied) |
| IOMFB header gists | none stated | 7–9.3 | prototypes only | https://gist.github.com/anthonya1999/e0bffcac15b6b208126d | yes (if copied) |
| libvncserver | GPLv2 | any | RFB server library | https://github.com/LibVNC/libvncserver | yes |
| libjpeg-turbo / OpenH264 / FFmpeg | BSD-style / BSD / LGPL | any | codecs | — | yes |

---

## 9. Recommendation for mirror

**Architecture:** a small root **C/ObjC LaunchDaemon `mirrord`** (armv7 + arm64, ldid-signed with `com.apple.QuartzCore.secure-capture` and `com.apple.QuartzCore.secure-mode` for iOS 12). It owns capture, change detection and encoding, and talks to the Swift UI app over a local socket. No code lives inside SpringBoard or backboardd in the primary path.

**Pipeline (per frame):**
1. Tick: a 15 fps timer (adaptive 2–30 fps). Use `CARenderServerGetDirtyFrameCount` if `dlsym` finds it, and skip the frame if it hasn't changed.
2. `CARenderServerRenderDisplay(0, CFSTR("LCD"), cur, 0, 0)` into a linear BGRA surface (`shot6.c` pattern). Optionally scale with `IOSurfaceAcceleratorTransferSurface` into a ½-size surface.
3. Compare 64×64 tiles against `prev` (exact `memcmp`; one pass). Swap cur/prev.
4. Encode dirty tiles: zlib(level 1) or JPEG(q≈0.6), and coalesce adjacent tiles into rectangles. Send panel-orientation pixels plus an orientation byte.
5. Optional iOS 8+↔8+ H.264 mode via VideoToolbox from the same surface.

**Per-version fallback:**

| iOS | Primary | Fallback 1 | Fallback 2 |
|---|---|---|---|
| 5.1.1 | CARS from root daemon | in-SpringBoard tweak calling CARS (render server lives there) | `UIGetScreenImage` in SpringBoard (screenshot quality, slow) |
| 6.x | CARS from root daemon (proven by shot6) | IOMFB default surface + accelerator transfer | swap hook in backboardd |
| 7.x / 8.x | CARS from root daemon (**verify not black**) | IOMFB `GetLayerDefaultSurface` + accelerator (confirmed 7/8) | CARS from inside backboardd/SpringBoard tweak |
| 9–10 | CARS from root daemon | backboardd `SwapSetLayer` hook (screendump pattern), frames shared via global IOSurface ID | — |
| 12.x | CARS from root daemon + secure-capture entitlement | CARS in SpringBoard tweak (CardboardOS-proven) or backboardd hook | ReplayKit broadcast extension (user-started, 50 MB) |

---

## 10. Spikes to run on-device

| # | Binary / setup | Measure | Pass criterion |
|---|---|---|---|
| S1 | `capprobe` (C, armv7+arm64, run as root via SSH): `dlopen` QuartzCore, IOSurface, IOSurfaceAccelerator, IOMobileFramebuffer, UIKit, VideoToolbox, MediaToolbox, then `dlsym` `CARenderServerRenderDisplay`, `CARenderServerCaptureDisplay`, `CARenderServerGetDirtyFrameCount`, `IOSurfaceAcceleratorCreate/TransferSurface`, `IOMobileFramebufferGetMainDisplay/GetLayerDefaultSurface/GetDisplaySize`, `UIGetScreenImage`, `_UICreateScreenUIImage`, `VTCompressionSessionCreate`, `VTDecompressionSessionCreate` | presence table per device (all 5) | table filled for every device |
| S2 | `capbench` = `shot6.c` in a loop of 300 frames, unsigned vs `ldid -S` with `secure-capture` + `secure-mode` | ms/frame for CARS, lock and read; % non-black pixels; process CPU | non-black on every OS; ≥15 fps at native res on A5 using ≤35% of one core |
| S3 | `capbench --iomfb` (iOS 6–8): `GetLayerDefaultSurface` + `TransferSurface` into linear BGRA | ms/frame, tearing visible, return codes | works on 7/8; documents 6 |
| S4 | `capbench --dirty`: dirty-frame counter (if present) vs 64×64 `memcmp` | ms per compare on A5; dirty-tile count for an idle home screen vs scrolling | compare ≤5 ms; idle ≤4 dirty tiles/s (clock only) |
| S5 | `encbench`: ImageIO JPEG (q 0.5/0.7) full frame and tile batches; zlib L1 on tiles; on a 4S | ms and bytes per frame for home screen, Safari scroll, photo | full-frame JPEG ≤40 ms; typical UI delta ≤60 KB |
| S6 | `decbench` in a Swift test app on iPhone 4S / iOS 6: decode JPEG and zlib tiles, blit into a CALayer | ms/frame | ≤25 ms full frame; ≤5 ms typical delta |
| S7 | `capbench` during: auto-lock, power button off, lock screen, passcode entry, wake | frame content (black, stale or live) and errors | behaviour documented; no daemon crash |
| S8 | Secure-content test: password field, Videos/MPMoviePlayer playback, an OpenGL ES game, App Store DRM video (5s) | black or not, per version | documented; decide on a UI warning |
| S9 | Rotation: capture while an app is landscape on iPhone and iPad mini | surface dims and pixel orientation | confirm frames are always panel-native; orientation source identified |
| S10 | iOS 8+ only: VideoToolbox H.264 from `CVPixelBufferCreateWithIOSurface(capture)` → loopback decode on an iOS 8 client | encode+decode latency, CPU | ≤100 ms glass-to-glass on LAN |
| S11 | Endurance: 10 min at 15 fps streaming on a 4S | battery %, skin temp (by hand), dropped frames | <8% battery per 10 min; no thermal throttling |
| S12 | Repeat S1/S2 on the iOS 5.1.1 emulator | parity with real hardware | if missing, mark the emulator unsupported for HOST |

---

## 11. Sources

- RecordMyScreen README and `CSScreenRecorder.m`: https://github.com/coolstar/RecordMyScreen · https://raw.githubusercontent.com/coolstar/RecordMyScreen/master/RecordMyScreen/CSScreenRecorder.m
- TrollVNC README, PERFORMANCE.md, ScreenCapturer.mm, entitlements: https://github.com/OwnGoalStudio/TrollVNC · https://github.com/OwnGoalStudio/TrollVNC/blob/main/PERFORMANCE.md · https://raw.githubusercontent.com/OwnGoalStudio/TrollVNC/main/src/ScreenCapturer.mm · https://raw.githubusercontent.com/OwnGoalStudio/TrollVNC/main/app/TrollVNC/TrollVNC/TrollVNC.entitlements
- TrollVNC fork (orientation): https://github.amrom.workers.dev/once00/TrollVNC
- screendump: https://github.com/cosmosgenius/screendump · https://raw.githubusercontent.com/cosmosgenius/screendump/master/Tweak.xm · https://raw.githubusercontent.com/cosmosgenius/screendump/master/screendump.plist · https://axebps-redlib.hf.space/r/jailbreakdevelopers/comments/blt9y7/release_vnc_ios_11
- Veency (git.saurik.com, 503 during research): https://git.saurik.com/veency.git/commitdiff/c752c91c778f0edf7303bbbae7af238bccd17c8d · https://git.saurik.com/veency.git/blob/8af8c84442127663c41720530646b9dcddef4d9b?f=Tweak.mm
- IOMFB headers: https://gist.github.com/nevyn/9486278 · https://gist.github.com/anthonya1999/e0bffcac15b6b208126d · https://gist.github.com/tettoffensive/f59448d9f6d889a72fb3 · https://git.saurik.com/iphone-api.git/blob/refs/heads/master:/IOMobileFramebuffer/IOMobileFramebuffer.h
- IOMFB on iOS 9 (SO 32136308, answer 32512999; via mirror): https://kaweah.freedombox.rocks/kiwix/stackoverflow.com_en_all_2023-11/questions/32136308/iomobileframebuffergetlayerdefaultsurface-function-failed-on-ios-9
- IOSurface capture in games on iOS 7 (SO 21656959), iOS 9 IOSurface (SO 32356981), UIGetScreenImage on iOS 7 (SO 21640875): via kiwix mirrors (search summaries only; direct fetch blocked)
- Background-recording write-up (CN, offline): http://blog.lessfun.com/blog/2015/12/25/ios-record-screen-in-background/ · https://blog.csdn.net/zzzzzdddddxxxxx/article/details/52680632
- CARS users: https://github.com/sasobhabha/CardboardOS · https://github.com/mantiscute/DiCoy · https://github.com/1992Ade/Floatbar · https://pastebin.com/BYNUDE2z
- WebKit: https://bugs.webkit.org/show_bug.cgi?id=149069 · https://bugs.webkit.org/show_bug.cgi?id=221458 · IOSurfaceAccelerator stubs (iOS 12): https://webkit.googlesource.com/WebKit/+/246a932bc3d8d389a5826db666e02a3330ed90e1/WebKitLibraries/WebKitPrivateFrameworkStubs/iOS/12/IOSurfaceAccelerator.framework
- backboardd: https://theiphonewiki.com/wiki/Backboardd · https://developer.apple.com/forums/thread/741156
- UIGetScreenImage history: https://www.engadget.com/2010/07/21/devsugar-rip-uigetscreenimage/ · https://developer.apple.com/library/ios/qa/qa1817/_index.html
- H.264: https://gdcl.co.uk/2013/02/20/iOS-Video-Encoding.html · https://gdcl.co.uk/2014/01/21/Video-Encoding-iOS7.html · https://coaxion.net/blog/2014/09/ · https://developer.apple.com/videos/play/wwdc2014/513/ · https://forum.kodi.tv/showthread.php?tid=104706 · https://lists.mplayerhq.hu/pipermail/ffmpeg-devel/2011-March/109432.html
- AppleJPEGDriver: https://theapplewiki.com/wiki/Filesystem:/System/Library/Extensions · https://forums.macrumors.com/threads/jpeg-encode-with-iphone-hardware.895000
- ReplayKit: https://developer.apple.com/documentation/replaykit/rpbroadcastsamplehandler · https://developer.apple.com/forums/thread/651367
- Display Recorder: https://9to5mac.com/guides/display-recorder/ · https://wccftech.com/display-recorder-users-record-iphone-screen-ios-9-902/amp/

**Could not access during research:** git.saurik.com (503: Veency `Tweak.mm`), stackoverflow.com and web.archive.org (blocked; used mirrors and search summaries), theapplewiki.com Dev pages (403), blog.lessfun.com (DNS gone).
