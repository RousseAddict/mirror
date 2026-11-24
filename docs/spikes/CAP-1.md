# CAP-1 — Symbol inventory (iPhone 4S, iOS 6.1.3)

> Date: 2026-11-24 · Probe: [`lab/capprobe.c`](../../lab/capprobe.c) (read-only: `dlopen` +
> `dlsym`, nothing called) · Raw: [`raw/out-capprobe-4s.txt`](raw/out-capprobe-4s.txt)
> · Run as root over SSH · **Result: 61/69 symbols found**

## Capture
| Symbol | iOS 6.1.3 | Image | Notes |
|---|---|---|---|
| `CARenderServerRenderDisplay` | ✅ | QuartzCore | primary capture call (CAP-2 proves it works) |
| `CARenderServerGetDirtyFrameCount` | ❌ | — | the cheap change check TrollVNC uses doesn't exist on 6 |
| `CARenderServerGetFrameCounter` | ✅ | QuartzCore | **candidate replacement** for change detection; signature to probe |
| `CARenderServerGetServerPort`, `CARenderServerRenderLayer` | ✅ | QuartzCore | |
| `CARenderServerCaptureDisplay`, `…RenderDisplayExcludeList` | ❌ | — | exclude-list (hide our own indicator from the stream) isn't available on 6 |
| `IOSurfaceCreate/Lookup/GetID/Lock/GetBaseAddress/GetBytesPerRow/GetSeed/AlignProperty` | ✅ | IOSurface (private) | |
| **`IOSurfaceAcceleratorCreate/TransferSurface/GetRunLoopSource`** | ✅ | **IOSurface** | not a separate framework on 6 (DEV-0); the functions live inside IOSurface.framework → hardware downscale is possible |
| `IOMobileFramebufferGetMainDisplay/Open/GetLayerDefaultSurface/GetDisplaySize/SwapSetLayer/SwapBegin` | ✅ | IOMobileFramebuffer | fallback path and display-size source |
| `UIGetScreenImage`, `_UICreateScreenUIImage` | ✅ | UIKit | in-process only; not needed |

## Codecs
| Symbol | iOS 6.1.3 | Notes |
|---|---|---|
| `VTCompressionSessionCreate/EncodeFrame`, `VTDecompressionSessionCreate` | ✅ (VideoToolbox, private on 6) | hardware H.264 *might* be reachable on iOS 6. Research said "private, risky"; it's at least linkable |
| `CVPixelBufferCreateWithIOSurface` | ✅ CoreVideo | zero-copy surface → encoder |
| `AVSampleBufferDisplayLayer` (class) | ✅ | exists on 6 (public only from iOS 8) |
| `CGImageDestinationCreateWithData` (ImageIO), `compress2` (libz) | ✅ | baseline tile codecs |

## Input
| Symbol | iOS 6.1.3 | Notes |
|---|---|---|
| `GSSendEvent`, `GSSendSystemEvent`, `GSCopyPurpleNamedPort`, `GSGetPurpleSystemEventPort/ApplicationPort`, `GSEventCreateKeyEvent` | ✅ GraphicsServices | the iOS 5/6 path |
| `IOHIDEventSystemClientCreate/DispatchEvent`, `IOHIDEventCreateDigitizerEvent/FingerEvent/KeyboardEvent`, `IOHIDEventAppendEvent`, `IOHIDEventSetSenderID`, `IOHIDEventSystemCreate/Open` | ✅ IOKit | **the iOS 7+ HID path already exists on 6**, so HID-direct from a daemon is testable on the 4S (INP-1 variant) |
| `BKSHIDEventSendToProcess/FocusedProcess/GetBaseAttributes/SetDigitizerInfo` | ❌ | BackBoardServices HID helpers are 7+ |
| `CAWindowServer`, `CAWindowServerDisplay` (classes) | ✅ | used by the GSEvent "clientPortAtPosition:" path |
| `UIKeyboardImpl` (class) | ✅ | text insertion path |

## System / media / accessibility
| Symbol | iOS 6.1.3 | Notes |
|---|---|---|
| `SBSLaunchApplicationWithIdentifier`, `SBSCopyFrontmostApplicationDisplayIdentifier`, `SBSCopyApplicationDisplayIdentifiers`, `SBSCopyLocalizedApplicationNameForDisplayIdentifier`, `SBFrontmostApplicationDisplayIdentifier` | ✅ SpringBoardServices | app launcher / frontmost app (entitlement checks still to test, ADP-2) |
| `SBSUndimScreen` | ✅ (found by `wake`) | **wakes the display from a root CLI** (see CAP-2) |
| `MobileInstallationLookup/Browse` | ✅ | app inventory |
| `LSApplicationWorkspace`, `LSApplicationProxy` (classes) | ✅ | exist on 6 already |
| `CFUserNotificationCreate/DisplayAlert` | ✅ | consent prompts from the daemon |
| **`MRMediaRemoteSendCommand/GetNowPlayingInfo/RegisterForNowPlayingNotifications/GetNowPlayingApplicationIsPlaying`** | ✅ MediaRemote | **resolves research/04's unknown: MediaRemote works on iOS 6** (at least it's present) |
| `AXUIElementCreateSystemWide`, `AXUIElementCopyElementAtPosition` | ✅ AXRuntime | system-wide accessibility looks possible on 6 (04/S8 worth running) |
| `AXElement` (class), `_AXUIElementCreateApplicationWithPresenterPid` | ❌ | later-iOS API |
| `AVCaptureMetadataOutput` (class) | ✅ | exists on 6 (public from 7); QR scanning might work without ZBar |
