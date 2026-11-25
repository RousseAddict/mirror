# Phase 3 UI: iconography and the full-screen viewer (D-29)

> Date: 2026-11-25 · Devices: iPhone 4S iOS 6.1.3 (Wi-Fi), iPhone 5s iOS 12.4.8 (USB)
> · Device actions: 4 app reinstalls (4S: 3, 5s: 2), no respring, no reboot. The 5s app was
> paired to its own host to test the viewer (`mirrorctl api pair-open`), then that pairing was
> revoked and the 127.0.0.1 saved host removed. Screenshots in the session scratchpad only.

## What was built
- **Icons:** Phosphor Icons 2.1.1 (MIT). The user picked on a page with 2–4 candidates per spot
  and kept every recommendation (weight Regular, list rows as coloured tiles, full screen with a
  floating button). `app/icons/icons.txt` maps each use (`tb-home`, `row-pair`, …) to a Phosphor
  name, weight and size; `scripts/build-icons.sh` renders 1× and 2× PNG alpha masks into
  `app/mirror/icons/` (committed; SERV2 only bundles them). `gen-xcodeproj.py` now picks up
  `icons/*.png` and the MIT notice (`Phosphor-LICENSE.txt`, shipped in the bundle).
- **Where:** viewer toolbar (Home, Sleep/Wake, V−, V+, Unlock, Type, Full screen), title-bar
  close, both tabs (filled variant when selected on iOS 7+), every list row of both tabs
  (white glyph on a 29 pt coloured square), status row (green ON, grey OFF, red problem; it
  replaces the ⚠️ emoji), a wifi-slash icon over "Reconnecting…".
- **Full screen:** hides the status bar (`UIViewControllerBasedStatusBarAppearance = NO` +
  `setStatusBarHidden`, same code on 6 and 12), the title bar and the toolbar. A see-through
  floating button (drag to any corner) toggles a strip with the controls, the stats and
  "leave full screen"; the strip hides after 4 s. Leaving the viewer in full screen (session
  ended, revoked) restores the bars.

## Verdict

| Check | 4S / iOS 6 | 5s / iOS 12 |
|---|---|---|
| Toolbar icons | ✅ white, embossed (iOS 6 masks them) | ✅ white (tint set on iOS 7+ only) |
| Close button (title bar) | ❌ black → ✅ white | ✅ blue (template) |
| Tab icons | ❌ solid black → ✅ grey / blue glow | ✅ outline / filled when selected |
| List row tiles | ✅ | ✅ |
| Switch-row labels | ❌ cut ("Allow remote…") → ✅ shrink to fit | ✅ |
| Full screen on / off | ✅ no gap where the status bar was | ✅ |
| Floating button → strip → leave | ✅ | ✅ (after the fix below) |
| Session ends while in full screen | (same code) | ✅ alert, then the list has its bars back |

## Findings
1. **iOS 6 `UITabBarItem` answers `respondsToSelector:` for `setSelectedImage:`** (a private
   method; the public property is iOS 7+). Setting it switched both images to "finished" mode:
   drawn as they are, so solid black. Gate iOS 7+ bar features on
   `kCFCoreFoundationVersionNumber >= 800` (`Icon.modernBars`), not on `responds(to:)`.
2. **iOS 6 navigation-bar buttons draw their image as it is** (toolbars and tab bars mask it).
   `Icon.nav()` hands them a white copy; iOS 7+ still treats it as a template.
3. **The strip's last button sat exactly under the floating button**, so a double tap on the
   button left full screen. Now the button stays visible and toggles the strip (its glyph turns
   into ×), and the strip opens above it when it is in a bottom corner.
4. iOS 6 grouped cells: bold 20 pt text + a 79 pt switch + the 29 pt icon leave about 150 pt.
   Switch rows now use `adjustsFontSizeToFitWidth` (min scale 0.7); the master switch is now
   labelled "Allow remote control".
5. Updating the 4S while its host is ON always ended OFF here: `ipainstaller` removes the old
   bundle before setup runs, so the old daemon lowers the flags (D-28's documented "no setup in
   time" case). `mirrorctl on` brought it back. The 5s handed over twice.
6. `mirror-cli -frames 3` can wait forever on a static screen: use `-frames 1` for screenshots.
