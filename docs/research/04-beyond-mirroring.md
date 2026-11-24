# Beyond mirroring — semantic remote control — research

Date: 2026-11-24 · Track 04 of the `mirror` research (siblings cover pixel capture, touch injection, networking/pairing).

**Tag legend:** **[confirmed: source]** = read in a primary or near-primary source (link inline) · **[inferred]** = follows from known API behaviour, class-dumps or other projects, but not verified for this fleet · **[unknown]** = could not be established. The iPhone Dev Wiki now lives at `theapplewiki.com/wiki/Dev:*` (`iphonedevwiki.net` redirects to an unrelated domain), and it returned HTTP 403 to automated fetches, so wiki facts below come from search-engine extracts and are marked that way.

## TL;DR

- **The best value is in Activator + Flipswitch + uikittools.** One root daemon that shells out to `activator send <listener>`, `switch on|off|toggle <id>`, `uiopen`, `uialert`, `uishoot` and `killall` covers about 60% of a "remote" (home, lock, app switcher, screenshot, respring, media keys, Wi-Fi/BT/rotation toggles, open app or URL, alert on host) on **iOS 5.1 to 12**. The daemon itself needs very little private-API code. Activator got iOS 12 support in 1.9.13 betas and Flipswitch got an iOS 12 update **[confirmed: idownloadblog]**.
- **App adapters for the user's own apps should be the flagship.** The sibling apps already accept `appname://search|tap|press|snapshot`. A small embedded "MirrorKit" (localhost TCP + length-prefixed JSON + a capability manifest) turns the client into a TV-style remote for the Jellyfin, IPTV, YouTube and podcast apps. On an A5 that costs about 1 KB/s instead of a video stream, and it needs **no root and no tweak** (the daemon relays).
- **A generic UI-tree remote is feasible but large.** An injected UIKit tweak can walk `UIApplication.windows` and the accessibility properties, then activate elements in-process on all versions. The system-wide private `AXElement`/`AXUIElement` route works on modern iOS (rpc-project and ios-mcp use it) but is **[unknown]** on 5.1–7. XCTest/WebDriverAgent only applies to the 5s on iOS 12 and is too heavy.
- **Media control needs no app cooperation.** Use the MediaRemote C API (`MRMediaRemoteGetNowPlayingInfo`, `MRMediaRemoteSendCommand`) on iOS 7+, and the SpringBoard `SBMediaController` (tweak) or Activator's iPod listeners on 5.1/6 **[inferred]**.
- **Text entry into the host's focused field is the most valuable thing pixels can't do well.** Do it from an in-app tweak (`UIKeyboardImpl` insertText) or as a "paste" (write the pasteboard, then send paste). ZXTouch and ios-mcp both ship this **[confirmed]**.
- **The data features are cheap and useful:** clipboard sync, full-res screenshot on demand, a file browser (root FS + app containers + DCIM), battery/storage/network info, and alerts to the host (`CFUserNotification` from the daemon works without SpringBoard hooks).
- **Risks:**
  - A remote root shell, file write or IPA install over the network is a full device takeover if pairing is weak.
  - Toggling Wi-Fi or airplane mode can cut the very link you are controlling with, so those toggles need an auto-revert guard.
  - Camera, mic, location and notification reading are sensitive. They need an on-host consent prompt and a visible indicator.
- **The biggest unknowns:**
  - MediaRemote availability on 5.1/6.
  - AXRuntime on 5.1–7.
  - Exact Activator listener IDs and CLI subcommands beyond `send`. Only `send` is confirmed; the rest should be listed on-device with Activator's own tooling during a spike.
  - Whether Activator and Flipswitch install cleanly on the 5s's Procursus (odysseyra1n-style) bootstrap.

---

## 1. Feature catalogue

Legend: ✅ works / expected to work · ⚠️ works with caveats or different API · ❌ not available · ? unknown. Privilege: **none** = plain app code (the host app or the sibling app) · **root** = root daemon/CLI · **SB** = SpringBoard MobileSubstrate tweak · **in-app** = tweak injected into the target app. Effort: S ≤ 1 day, M ≤ 1 week, L > 1 week.

| Feature | API / mechanism | 5.1 | 6 | 7 | 8 | 12 | Privilege | Effort | Notes |
|---|---|---|---|---|---|---|---|---|---|
| List installed apps (id, name, version) | ≤7: `/var/mobile/Library/Caches/com.apple.mobile.installation.plist` or `MobileInstallationLookup`; 8+: `LSApplicationWorkspace allInstalledApplications`; fallback: scan bundle dirs | ✅ | ✅ | ✅ | ⚠️ | ✅ | root | S–M | Different code paths for ≤7 and ≥8 (container layout change). `allApplications` broke for **sandboxed** apps in iOS 11 [confirmed: AppLister] but uikittools-ng uses `allInstalledApplications` as root on iOS 11+ [confirmed: uiopen.m] |
| App icons | Read `CFBundleIconFiles` PNGs from the `.app`; iOS 12: icons may be only in `Assets.car`, so use LS/UIKit private icon API from the daemon | ✅ | ✅ | ✅ | ⚠️ | ⚠️ | root | M | Cache on the client; send once |
| Frontmost app | SB tweak: `[(SpringBoard*)UIApp _accessibilityFrontMostApplication]`; ≤7: `SBSCopyFrontmostApplicationDisplayIdentifier` | ✅ | ✅ | ✅ | ⚠️ | ⚠️ | SB (or root ≤7) | S | Push changes to the client as an event |
| Launch app by bundle id | ≤7: `SBSLaunchApplicationWithIdentifier`; 8+: `LSApplicationWorkspace openApplicationWithBundleID:`; CLI `uiopen -b` (11+) | ✅ | ✅ | ✅ | ✅ | ✅ | root + entitlement | S | Needs `com.apple.springboard.launchapplications` for SBS [confirmed: SO mirror] |
| Kill app | `killall -9 <CFBundleExecutable>` | ✅ | ✅ | ✅ | ✅ | ✅ | root | S | Map bundle id → executable from the app list |
| Open URL / URL scheme | `uiopen <url>` (old uikittools all versions; -ng uses `openSensitiveURL:withOptions:` + unlock option) | ✅ | ✅ | ✅ | ✅ | ✅ | root | S | Basis for app adapters v0 |
| Respring / userspace reboot / reboot | `killall -9 SpringBoard`, `sbreload`, `ldrestart`, `reboot`; or Activator listeners | ✅ | ✅ | ✅ | ✅ | ✅ | root | S | `ldrestart` is in both uikittools trees [confirmed] |
| Home / lock / switcher / Spotlight / screenshot | `activator send <listener>` | ✅ | ✅ | ✅ | ✅ | ⚠️ | Activator installed | S | iOS 12 = 1.9.13 beta [confirmed]; the 5s bootstrap is untested |
| Dismiss lock screen | `activator send libactivator.lockscreen.dismiss` | ✅ | ✅ | ✅ | ✅ | ⚠️ | Activator | S | [confirmed: HA thread]. Passcode devices still need the code; don't remote-enter passcodes |
| Lock state | Darwin notify `com.apple.springboard.lockstate` (`notify_get_state`, 0 = unlocked); `SBGetScreenLockStatus(port, &locked, &passcode)` | ✅ | ✅ | ✅ | ✅ | ✅ | none/root | S | [confirmed: Apple forums, rpc-project] |
| Now playing + transport | MediaRemote `MRMediaRemoteGetNowPlayingInfo` / `MRMediaRemoteSendCommand` (7+); SB `SBMediaController` (all) | ? | ? | ✅ | ✅ | ✅ | root (MR) / SB | M | Artwork comes as `kMRMediaRemoteNowPlayingInfoArtworkData` [confirmed: gist] |
| System volume | `[[AVSystemController sharedAVSystemController] setVolumeTo:forCategory:]`; Activator volume listeners; hidden `MPVolumeView` in the host app | ✅ | ✅ | ✅ | ✅ | ✅ | root/SB | S | [confirmed: SO] for the selector; per-version framework location [inferred] |
| Brightness | `UIScreen.brightness` (iOS 5+, foreground only); ≤6 `GSEventSetBacklightLevel`; 7+ BackBoardServices; SB `SBBrightnessController` | ✅ | ✅ | ✅ | ✅ | ✅ | none (fg) / SB | S | [confirmed: Apple docs/forums, SO] |
| Wi-Fi / BT / airplane / rotation lock / DND / flashlight / ringer | Flipswitch CLI `switch list|get|on|off|toggle <id>` | ? | ✅ | ✅ | ✅ | ✅ | Flipswitch installed | S | [confirmed: tool.m]. **Guard toggles that kill the link** |
| Battery / storage / model / network | `UIDevice` battery, `statfs`, `getifaddrs`, MobileGestalt (`mgask`) | ✅ | ✅ | ✅ | ✅ | ✅ | none/root | S | ZXTouch and ios-mcp expose the same [confirmed] |
| Clipboard sync | `UIPasteboard generalPasteboard` from a mobile-user helper; poll `changeCount` | ✅ | ✅ | ✅ | ✅ | ✅ | root/none | S–M | `uishoot -c` proves a CLI can write the pasteboard on 11+ [confirmed]; ≤10 [inferred] |
| Full-res screenshot on demand | `_UICreateScreenUIImage()` (uishoot), `UIGetScreenImage` (older), Activator screenshot listener | ⚠️ | ⚠️ | ✅ | ✅ | ✅ | root | S | Shared with the capture track; send PNG/JPEG once instead of streaming |
| Alert on host (+ reply) | `CFUserNotificationCreate` + `ReceiveResponse` (uialert) | ✅ | ✅ | ✅ | ✅ | ✅ | root | S | Supports text fields → "type a reply on the host" [confirmed: uialert.m] |
| Banner notification on host | ≤9: SB tweak `SBBulletinBannerController`/`BBBulletinRequest`; 10+: `uinotify` (UNUserNotificationCenter `initWithBundleIdentifier:`) | ⚠️ | ⚠️ | ⚠️ | ⚠️ | ✅ | SB / root | M | [confirmed: uinotify.m, Apple Wiki extract] |
| Read host notifications | SB tweak hooking `BBServer` publish path | ⚠️ | ⚠️ | ⚠️ | ⚠️ | ⚠️ | SB | M–L | **Sensitive** — opt-in on host. Prior art: Pusher |
| File browser / transfer | Daemon `opendir`/`stat`/`read`; containers: ≤7 `/var/mobile/Applications`, 8+ `/var/mobile/Containers/{Bundle,Data}/Application` | ✅ | ✅ | ✅ | ✅ | ✅ | root | M | Write access = high risk |
| Camera Roll fetch | `ALAssetsLibrary` (4.0–9), `PHPhotoLibrary` (8+), or read `/var/mobile/Media/DCIM` | ✅ | ✅ | ✅ | ✅ | ✅ | none (prompt) / root | M | Photos privacy prompt from iOS 6 for apps [inferred] |
| Remote shell | `forkpty` in daemon, VT100 render on client (cf. NewTerm/MobileTerminal) | ✅ | ✅ | ✅ | ✅ | ✅ | root | M | Highest-risk feature; off by default |
| Log streaming | ≤9: `/var/run/lockdown/syslog.sock` (socat); 10+: `oslog` / `os_log` | ✅ | ✅ | ✅ | ✅ | ⚠️ | root | S–M | [confirmed: iPhone Wiki, gist] |
| Install IPA remotely | AppSync Unified + `ipainstaller` (4+) / `appinst` (Procursus) | ✅ | ✅ | ✅ | ✅ | ✅ | root + AppSync | M | Great for the user's app family |
| Text into focused field | In-app tweak `UIKeyboardImpl` `insertText:`; or pasteboard + paste; or HID keyboard events | ✅ | ✅ | ✅ | ✅ | ✅ | in-app / root | M | ZXTouch `insert_text`, ios-mcp HID typing [confirmed] |
| UI tree (generic, per app) | In-app tweak walking UIView/UIAccessibility; act via `accessibilityActivate`/`sendActionsForControlEvents:` | ✅ | ✅ | ✅ | ✅ | ✅ | in-app | L | Works for any UIKit app incl. Apple's |
| UI tree (system-wide) | Private `AXElement`/`AXUIElement` (AXRuntime) | ? | ? | ? | ⚠️ | ✅ | root | L | rpc-project/ios-mcp do it on modern iOS [confirmed] |
| UI tree via XCTest | WebDriverAgent `/source` | ❌ | ❌ | ❌ | ❌ | ⚠️ | DDI + XCTest runner | L | 5s only; too heavy for A7 [inferred] |
| Sibling-app adapters | MirrorKit embedded lib + URL scheme | ✅ | ✅ | ✅ | ✅ | ✅ | none | M | Recommended flagship |
| Remote camera | `AVCaptureSession` in the foreground host app | ✅ | ✅ | ✅ | ✅ | ✅ | none (prompt on 7+ in some regions/8+ everywhere) | M | Background capture is interrupted [inferred]; show indicator |
| Remote mic / audio | AudioQueue/AudioUnit in host app with `audio` bg mode | ✅ | ✅ | ✅ | ✅ | ✅ | none (prompt 7+) | M | iOS 7+ shows the red recording bar in background [inferred] |
| Location | `CLLocationManager` in host app | ✅ | ✅ | ✅ | ✅ | ✅ | none (prompt) | S | Daemon use needs locationd authorization [inferred]; strong consent required |

---

## 2. Question 1 — App management

### 2.1 Listing installed apps

- **SpringBoardServices `SBSCopyApplicationDisplayIdentifiers(Boolean onlyActive, Boolean debuggable)`** returns a CFArray of display ids.
  - Used by Apple's own debugserver to enumerate apps [confirmed: [RNBServices.cpp](https://opensource.apple.com/source/lldb/lldb-159/tools/debugserver/source/RNBServices.cpp.auto.html)].
  - Cydia used it to list installed apps [confirmed: [Cydia commit](https://git.saurik.com/cydia.git/commitdiff/23d491b47683752e2a3369fb9e51c50563982c04)].
  - It is MIG routine-backed (`com.apple.springboard.services`) [confirmed via search extract: [Apple Wiki MIG subsystem](https://theapplewiki.com/wiki/Dev:SpringBoard.app/MIG_subsystem)].
  - A Stack Overflow commenter reports it **worked on iOS 6/7 but failed on iOS 8** [confirmed via search extract: [SO mirror](https://kiwix.lema.org/stackoverflow.com_en_all_2023-11/a/8278785)]. Treat it as the ≤7 path.
- **`MobileInstallationLookup(CFDictionaryRef options)`** (MobileInstallation.framework) with options `{ApplicationType: "User"|"System"|"Any", ReturnAttributes: [...]}`.
  - It is the classic ≤7 API. Qt Creator's iOS tool used `ReturnAttributes` keys [confirmed: [Qt commit](https://git.qt.io/tohunger/qt-creator/-/commit/416dca07ef28b35973abcde9ec6153b28c9923e8.diff)].
  - Behaviour on iOS 8 is **[unknown]**: installation moved to installd + LaunchServices in iOS 8 [inferred].
- **Cache plist (≤7):** `/var/mobile/Library/Caches/com.apple.mobile.installation.plist` holds `User`/`System` dictionaries with each app's Info.plist and path. It is the cheapest read for a root daemon [inferred; widely used by iOS ≤7 tools, gone in iOS 8].
- **`LSApplicationWorkspace` (MobileCoreServices, private, iOS 7+):** `+defaultWorkspace`, `-allApplications`, `-allInstalledApplications`, `-openApplicationWithBundleID:`.
  - `LSApplicationProxy` exposes `applicationIdentifier`, `localizedName`, `bundleContainerURL`, `dataContainerURL`, `bundleExecutable` [confirmed: [Pythonista forum](https://omz-software.com/forum/archive/3001_accessing-obj-c-help.html), [WebCore LaunchServicesSPI.h](https://opensource.apple.com/source/WebCore/WebCore-7610.2.11.51.8/PAL/pal/spi/cocoa/LaunchServicesSPI.h.auto.html)].
  - One gist annotates `openApplicationWithBundleID:` as `API_AVAILABLE(ios(7.0))` [confirmed-weak: search extract of community gist].
  - `allApplications` stopped working for **sandboxed** App Store apps in iOS 11 [confirmed: [AppLister](https://www.github.com/profburke/AppLister)]. A root CLI still uses `allInstalledApplications` on iOS 11+ [confirmed: [uikittools-ng uiopen.m](https://github.com/ProcursusTeam/uikittools-ng)].
- **Filesystem fallback (all versions, root):**
  - ≤7: `/var/mobile/Applications/<UUID>/<Name>.app` and `/Applications/*.app`.
  - 8+: `/var/containers/Bundle/Application/<UUID>/` and `/var/mobile/Containers/Data/Application/<UUID>/`. Each has a `.com.apple.mobile_container_manager.metadata.plist` holding `MCMMetadataIdentifier` → bundle id [inferred].
- **Icons:** read PNGs named in `CFBundleIconFiles`/`CFBundleIcons` from the bundle (works ≤8 [inferred]).
  - On iOS 12, App Store/Xcode-built apps may only have icons inside `Assets.car`. You then need a private icon API, for example UIKit's `+[UIImage _applicationIconImageForBundleIdentifier:format:scale:]` or `LSApplicationProxy`'s icon data [inferred; not verified, no primary source found].
  - Over USB, lockdown's `com.apple.springboardservices` gives `sbservices_get_icon_pngdata` [confirmed: [libimobiledevice sbservices](https://libimobiledevice.org/docs/libimobiledevice/latest/sbservices_8h.html)]. This shows SpringBoard can produce icon PNGs. The on-device SBS equivalent `SBSCopyIconImagePNGDataForDisplayIdentifier` is **[unknown]**: no primary source found.
  - The user's own apps bundle PNGs directly (per the build guide), so their icons are trivially readable.

### 2.2 Frontmost app

- `SBSCopyFrontmostApplicationDisplayIdentifier()` is used by debugserver [confirmed: RNBServices.cpp]. iOS 8+ status is **[unknown]**.
- From a SpringBoard tweak, `-[SpringBoard _accessibilityFrontMostApplication]` returns an `SBApplication` (`-bundleIdentifier` or `-displayIdentifier`) on iOS 5–12 [inferred: widely used in tweaks]. Activator's `LAActivator` also has a current-application accessor [inferred from its public headers, [libactivator headers](https://github.com/rpetrich/libactivator)].
- Recommendation: the SB tweak posts a Darwin notification and writes the bundle id when the frontmost app changes. The daemon pushes an `app.frontmost` event to the client, which then shows the right adapter or remote.

### 2.3 Launch, kill, open URL

- `int SBSLaunchApplicationWithIdentifier(CFStringRef displayIdentifier, Boolean suspended)` [confirmed via search extract: [SO mirror](https://kaweah.freedombox.rocks/kiwix/stackoverflow.com_en_all_2023-11/questions/19696759/iphone-can-t-execute-sbslaunchapplicationwithidentifier)].
  - It needs the entitlement **`com.apple.springboard.launchapplications`** (sign the daemon with `ldid -S`).
  - Pair it with `SBSApplicationLaunchingErrorString(int)` for errors.
  - rpc-project uses exactly `SBSSpringBoardServerPort`, `SBSLaunchApplicationWithIdentifier`, `SBSApplicationLaunchingErrorString`, `SBGetScreenLockStatus` and `SBSOpenSensitiveURLAndUnlock` [confirmed: [rpcclient springboard module](https://rpc-project.readthedocs.io/en/latest/_modules/rpcclient/ios/sprinboard.html)].
- **uikittools (saurik):** the tree has `uiopen.mm`, `uicache.mm`, `sbreload.c`, `ldrestart.cpp` [confirmed via search extract: [gitlab](https://gitlab.com/opensource-saurik/uikittools/tree/master)]. This is the Cydia-era toolset available on iOS 5–8 [inferred].
- **uikittools-ng (Procursus, iOS 11+, "probably 9+")** has `uiopen`, `uicache`, `uialert`, `uinotify`, `uisave`, `uishoot`, `uidisplay`, `sbreload`, `ldrestart`, `lsrebuild`, `mgask`, `sbdidlaunch`, `deviceinfo` [confirmed: [repo](https://github.com/ProcursusTeam/uikittools-ng) + man dir]. License: BSD-3-Clause, with BSD-4-Clause portions by CoolStar [confirmed].
  - `uiopen --url/-u`, `--bundleid/-b`, `--app/-a <localized name>`, `--path/-p`.
  - URL opening uses `openSensitiveURL:withOptions:` with `FBSOpenApplicationOptionKeyUnlockDevice=@YES`. Bundle launch uses `openApplicationWithBundleID:` [confirmed: uiopen.m].
- **Kill:** `killall -9 <exec>` as root on all versions [inferred].
  - Graceful alternatives: iOS 8+ `FBSSystemService` terminate, iOS 7 `BKSTerminateApplicationForReasonAndReportWithDescription` [inferred; unverified].
  - `killall` is enough for a remote and avoids per-version code.
- **Respring/reboot:** `killall -9 SpringBoard` (all), `sbreload` (both toolsets), `ldrestart` (userspace restart, keeps the jailbreak on untethered setups), `reboot`.
  - **Caution:** on semi-tethered or checkm8 jailbreaks (the 5s on iOS 12.5.8 via checkra1n/odysseyra1n), a full `reboot` drops the jailbreak, so the host daemon won't come back until it is re-jailbroken. Offer only respring/ldrestart for the 5s [inferred].

---

## 3. Question 2 — App-level semantic control ("connect to an app directly")

### 3.1 Generic: UI tree of the frontmost app

**Option A: in-app UIKit tweak (recommended generic path; all versions).** A MobileSubstrate dylib (filter `com.apple.UIKit`, or a bundle allow-list) runs inside the target app and:

1. **Walks the tree.** Walk `[UIApplication sharedApplication].windows` → subviews. For each node emit `{id, class, frame (screen coords), accessibilityLabel/Value/Hint/Traits, isAccessibilityElement, enabled, text (UILabel/UIButton titleLabel/UITextField), children}`. Also follow `accessibilityElements`/`accessibilityElementAtIndex:` for containers such as UITableView cells and web views. These are all public UIKit APIs available since iOS 3 [inferred].
2. **Acts on an element:**
   - `accessibilityActivate` (iOS 7+ public; earlier versions fall back).
   - `[UIControl sendActionsForControlEvents:UIControlEventTouchUpInside]`.
   - Table/collection selection: `selectRowAtIndexPath:` plus calling the delegate's `didSelect…`, which `tap/0` in the user's scheme already does.
   - `scrollRectToVisible:`, `setContentOffset:`, `becomeFirstResponder` plus `insertText:`.
   - Synthesizing a tap at the element centre via the touch-injection track as a last resort.
3. **Serves the result.** Talk to the daemon over 127.0.0.1 TCP (sandboxed apps may open sockets) or a Mach service via RocketBootstrap (rpetrich; iOS 12 update confirmed [idownloadblog](https://www.idownloadblog.com/?p=702378)).

Precedents: FLEX can be injected into arbitrary apps via tweaks (FLEXing, FlexToolTweak "tested on iOS 12.1.1–12.4", FLEXInjected) [confirmed: [FlexToolTweak](https://github.com/paul1893/FlexToolTweak), [FLEX](https://github.com/Flipboard/FLEX), [steipete blog](https://steipete.me/posts/2020/jailbreaking-for-ios-developers)]. ZXTouch's socket API offers `insert_text`, `show_keyboard`, `switch_to_app`, `run_shell_command`, `show_alert_box`, `get_device_info`, `get_battery_info` and OCR on iOS 11–14 [confirmed: [IOS13-SimulateTouch README](https://github.com/xuan32546/IOS13-SimulateTouch)].

Cost on the client: a JSON tree of about 5–50 KB per screen, rendered as a native UITableView of tappable labels (rows indented by depth, buttons first). It is far cheaper than H.264/JPEG streaming on an A5 [inferred].

Gotchas:
- Games and OpenGL/Metal views have no tree. Web content exposes accessibility elements only when the accessibility bundle is loaded [inferred: [WebCore AX wrapper comment](https://opensource.apple.com/source/WebCore/WebCore-7600.8.9/accessibility/ios/WebAccessibilityObjectWrapperIOS.mm.auto.html)].
- Labels are often missing in third-party apps. Fall back to class names, text and image names.
- Some app ids must be excluded from injection, for example banking apps with jailbreak detection.

**Option B: system-wide accessibility (AXRuntime private).**
- There is no public API for an app to dump even its own accessibility tree [confirmed: [Swift forums](https://forums.swift.org/t/is-it-possible-to-dump-introspect-my-own-accessibility-tree-at-runtime-swiftui/83728)].
- Private bridging such as `_AXCreateAXUIElementWithElement` exists [confirmed-weak: SO mirror extract].
- rpc-project's `rpcclient.ios.accessibility.AXElement` wraps the device's `AXElement` ObjC object (with `AXUIElement` inside). It exposes `label`, `value`, `frame`, `identifier`, `traits`, `bundle_identifier`, `pid`, `parent`, `elements`, `press()`, `long_press()`, `scroll_to_visible()`, `insert_text()`, `delete_text()` and `next(direction)`. The traversal was reverse-engineered from `XADInspectorManager` (Accessibility Inspector) [confirmed: [rpcclient.ios API](https://rpc-project.readthedocs.io/en/latest/api_reference/rpcclient.ios.html)]. GPL-3.0.
- ios-mcp (iOS 13–18) offers a "UI element tree, element lookup by coordinates, tap by text" [confirmed: [ios-mcp README](https://raw.githubusercontent.com/witchan/ios-mcp/main/README_EN.md)].
- On iOS 5.1–8 the availability of `AXElement` and its "enable app accessibility" switch (`_AXSApplicationAccessibilitySetEnabled` or similar) is **[unknown]**. It is likely partly present on 7+ because Switch Control (iOS 7) relies on it [inferred].
- Value: one implementation covers SpringBoard plus every app, including the lock screen and alerts. Spike it on the 5s and iPad mini first.

**Option C: XCTest / WebDriverAgent (iOS 9+).**
- WDA exposes `/source` (XML/JSON tree), element find and tap over HTTP [confirmed: [WDA README](https://unpkg.com/appium-webdriveragent@15.1.6/README.md)]. Prebuilt WDA can be started without `xcodebuild` [confirmed: [appium docs](https://appium.github.io/appium-xcuitest-driver/9.9/guides/run-preinstalled-wda)].
- iCTRL (iOS 16+) is a modern XCUITest-based JSON-RPC server with tree, tap, type, app launch, lock/unlock and pairing via X25519 + HMAC [confirmed: [iCTRL README](https://raw.githubusercontent.com/OpenMinis/iCTRL/HEAD/README.md)]. It is good design inspiration for pairing, not usable on this fleet.
- On the fleet, only the 5s (iOS 12) qualifies. It would need an iOS 12-era WDA build and the Developer Disk Image mounted, and the XCTest snapshotting is slow on A7 [inferred]. **Not recommended.**

**Option D: Cycript-style live introspection.**
- Cycript can evaluate ObjC in any process (iOS 5–12-era) [inferred]. Useful for development spikes (finding selectors in a third-party app) but not as a product dependency.

### 3.2 Per-app adapters for the user's own apps

See the design sketch in §8. Summary:
- **v0 needs zero changes:** the daemon translates client intents into the existing automation scheme (`uiopen 'appname://search/<q>'`, `appname://tap/0`, `appname://press/playTapped`).
- **v1:** a tiny embedded library gives a return channel (state, lists, now-playing) and a declarative control manifest, so the client renders a native remote (d-pad, transport bar, list browser, search box).

### 3.3 Apple precedents

- **Apple Remote app / DACP.**
  - Remote.app controls iTunes over DACP: HTTP with DMAP-encoded bodies on port 3689, advertised as `_dacp._tcp`/`_touch-remote._tcp` via Bonjour, with 4-digit PIN pairing [confirmed: [Wikipedia DACP](https://en.wikipedia.org/wiki/Digital_Audio_Control_Protocol), [Apple Wiki Remote.app](https://theapplewiki.com/wiki/Remote.app)].
  - AirPlay receivers send play/pause/next back to the sender via DACP (`Active-Remote` header) [confirmed: [openairplay spec](https://openairplay.github.io/airplay-spec/audio/remote_control.html)].
  - Takeaways for mirror: copy the *pattern* (Bonjour discovery, PIN pairing, a small verb set: playpause, nextitem, setproperty volume, plus now-playing artwork polling), not the protocol. Implementing a DACP *server* on the host so old Remote.app versions can control it would be cute but costly (DMAP, library browsing) **[inferred]**.
- **AssistiveTouch (iOS 5+), Switch Control (iOS 7+), Guided Access (iOS 6+)** are on-device accessibility features. They are not scriptable remotely, but they show that Apple's AX layer can enumerate and activate elements system-wide from iOS 7. That supports Option B for 7+ [inferred].
- **MPRemoteCommandCenter (iOS 7.1+) / `remoteControlReceivedWithEvent:` (iOS 4+)** are how apps receive the commands MediaRemote sends. The user's media apps should implement them so the system-level media remote (§4.1) drives them even without an adapter [inferred].

---

## 4. Question 3 — Media and system controls

### 4.1 Now playing / transport

MediaRemote.framework (private C API). Signatures as commonly declared in community headers and WebKit's SPI header [confirmed usage: [kylehowells gist](https://gist.github.com/kylehowells/36b6f7e3f584590d0943); enum/function family: [WebCore MediaRemoteSPI.h](https://opensource.apple.com/source/WebCore/WebCore-7605.3.8/PAL/pal/spi/mac/MediaRemoteSPI.h.auto.html)]:

```c
void    MRMediaRemoteGetNowPlayingInfo(dispatch_queue_t q, void (^cb)(CFDictionaryRef info));
Boolean MRMediaRemoteSendCommand(MRMediaRemoteCommand cmd, CFDictionaryRef options); // kMRPlay=0, kMRPause=1, kMRTogglePlayPause=2, kMRStop=3, kMRNextTrack=4, kMRPreviousTrack=5 [inferred numbering]
void    MRMediaRemoteRegisterForNowPlayingNotifications(dispatch_queue_t q);       // then observe kMRMediaRemoteNowPlayingInfoDidChangeNotification [inferred]
void    MRMediaRemoteGetNowPlayingApplicationPID(dispatch_queue_t q, void (^cb)(int pid)); // [inferred]
void    MRMediaRemoteSetElapsedTime(double t);                                       // seek [inferred]
```

- The info keys include `kMRMediaRemoteNowPlayingInfoTitle/Artist/Album/Duration/ElapsedTime/PlaybackRate/ArtworkData/ArtworkMIMEType/Timestamp` [confirmed: gist].
- Callbacks need an ObjC block [confirmed: [Pythonista forum note via search](https://omz-software.com/forum/archive/5282_using-a-c-function.html)].
- **Availability:** used by Control Center on iOS 7+ [inferred]. Presence on 5.1/6 is **[unknown]**.
- On 5.1/6 the fallback is a SpringBoard tweak using `SBMediaController` (`sharedInstance`, `togglePlayPause`, `changeTrack:`, `nowPlayingTitle`, `nowPlayingArtist`, `nowPlayingApplication`, `artwork`) [inferred: long-standing SpringBoard class used by lock-screen music tweaks], or Activator's media listeners.
- `MPMusicPlayerController iPodMusicPlayer` (public, renamed `systemMusicPlayer` in iOS 8) controls **only** the Music app [inferred].

### 4.2 Volume

- `[[NSClassFromString(@"AVSystemController") sharedAVSystemController] setVolumeTo:(float)v forCategory:@"Audio/Video"]` (also `"Ringtone"`), plus `getVolume:forCategory:` [confirmed for the selector: [SO mirror](https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/21157137/using-avsystemcontroller-in-iphone-app)].
- The framework moved over the years (Celestial → MediaExperience) [inferred]. Resolve it with `NSClassFromString` after `dlopen`-ing the candidates.
- Public alternative: a hidden `MPVolumeView` slider in the host app (needs the app running) [inferred]. Apple says only the user can set system volume via public API [confirmed: [AVAudioSession outputVolume doc](https://developer.apple.com/documentation/avfaudio/avaudiosession/outputvolume)].

### 4.3 Brightness

- `UIScreen.brightness` is iOS 5+ but only effective while the app is foreground [confirmed: [Apple doc](https://developer.apple.com/documentation/uikit/uiscreen/brightness), [forum](https://developer.apple.com/forums/thread/81806)].
- `GSEventSetBacklightLevel(float)` (GraphicsServices) works on ≤6 [confirmed exists: [SO mirror](https://kaweah.freedombox.rocks/kiwix/stackoverflow.com_en_all_2023-11/questions/3977346/change-to-brightness-of-screen-in-iphone)].
- On iOS 7+, BackBoardServices bridges SpringBoard↔backboardd and handles the backlight level [confirmed via search extract: [Apple Wiki BackBoardServices](https://theapplewiki.com/wiki/Dev%3ABackBoardServices.framework)]. The exact `BKSDisplayBrightnessSet` signature is **[unknown]**.
- rpc-project's `backlight` module gets/sets 0.0–1.0 on modern iOS [confirmed].
- Simplest cross-version option: the SB tweak calls SpringBoard's brightness controller [inferred].

### 4.4 Toggles: Flipswitch

- Flipswitch (Ryan Petrich + A3tweaks) is an on/off switch framework [confirmed: [repo](https://github.com/a3tweaks/Flipswitch), [iClarified](https://www.iclarified.com/30926/ryan-petrich-releases-switchicons-10-flipswitch-api)].
- It got an iOS 12 compatibility update [confirmed: [idownloadblog](https://www.idownloadblog.com/?p=702378)].
- API: `[[FSSwitchPanel sharedPanel] setState:(FSSwitchState) forSwitchIdentifier:(NSString*)]`; `stateForSwitchIdentifier:`; `switchIdentifiers` [confirmed: [FSSwitchPanel.h](https://cdn.jsdelivr.net/npm/theos@2.5.0/vendor/include/Flipswitch/FSSwitchPanel.h)].
- **CLI `switch`** (`tool.m`, loads `/usr/lib/libflipswitch.dylib`): `switch list`, `switch get <name>` → on/off/indeterminate, `switch on|off|toggle <name>`. Short names match `*.<name>` [confirmed: [tool.m](https://raw.githubusercontent.com/a3tweaks/Flipswitch/master/tool.m)]. This is a ready-made daemon backend.
- Built-in switch sources: Adblock, AirplaneMode, AutoBrightness, Autolock, Bluetooth, DarkMode, Data, DataSpeed, DoNotDisturb, Flashlight, Hotspot, Location, LowPower, NightShift, RecordScreen, Respring, Ringer, Rotation, Settings, VPN, Vibration, Wifi, WifiProxy [confirmed: Switches dir]. Availability depends on the iOS version (e.g. NightShift 9.3+, LowPower 9+).
- iOS 5.1 support is **[unknown]**. Flipswitch launched in the iOS 6 era [inferred].
- Raw private alternatives (no Flipswitch): `SBWiFiManager` (SB), MobileWiFi `WiFiManagerClient*`, `BluetoothManager.framework` `-setPowered:`, `SBOrientationLockManager` [inferred]. rpc-project's `wifi` module toggles/scans/connects on modern iOS [confirmed].
- **Link-safety rule:** if the client is connected over Wi-Fi, "Wi-Fi off", "airplane on" and "VPN on/off" must default to *timed* actions. Example: turn Wi-Fi off for N seconds, then the daemon restores it, or ask for confirmation [inferred design rule].

### 4.5 Lock state, lock/unlock

- Darwin `com.apple.springboard.lockstate`: `notify_register_dispatch` + `notify_get_state`, where 0 = unlocked [confirmed: [Apple forums](https://developer.apple.com/forums/thread/69333)].
- `SBGetScreenLockStatus(mach_port_t sbPort, BOOL *locked, BOOL *passcodeEnabled)` [confirmed: rpcclient module].
- Lock: `activator send libactivator.system.sleepbutton` or similar [inferred listener id].
- Unlock without passcode: `activator send libactivator.lockscreen.dismiss` [confirmed: [Home Assistant thread](https://community.home-assistant.io/t/ssh-commands-to-jailbroken-ipad/150272)].
- `SBSOpenSensitiveURLAndUnlock(url, unlock)` [confirmed: rpcclient].
- **Policy:** never transmit or store the host passcode. Remote unlock should only dismiss a passcode-less lock screen.

### 4.6 Battery, storage, network, device

- `UIDevice` `batteryLevel/batteryState` (with `batteryMonitoringEnabled`), `statfs("/private/var")`, `getifaddrs`/`SCNetworkReachability`, MobileGestalt `MGCopyAnswer` (`mgask` CLI) [confirmed tool exists], `sysctl` uptime, IOKit `AppleSmartBattery`/`AppleARMPMUCharger` for cycle count and temperature [inferred].
- ZXTouch exposes `get_battery_info`/`get_device_info` [confirmed]. ios-mcp exposes battery/storage/memory [confirmed].

---

## 5. Question 4 — Activator (libactivator)

- **What it is:** Ryan Petrich's centralized event→listener system [confirmed: [repo](https://github.com/rpetrich/libactivator), public headers `LAActivator.h`, `LAEvent.h`, `LAListener.h`].
  - The public GitHub repo has only a `headers` branch. The implementation is closed source and distributed as a deb from the author's repo; its license is **[unknown]**.
- **CLI:** `activator send <listener-id>` fires a listener from a shell. It is used remotely over SSH on a jailbroken iPad, e.g. `activator send libactivator.lockscreen.dismiss` [confirmed: HA thread]. Other subcommands (listing listeners, current app or mode) are **[unknown]**. Check on-device in spike S1.
- **Typical listener ids** [inferred from Activator's `libactivator.<group>.<action>` naming; verify on device]:
  - `libactivator.system.homebutton`, `libactivator.system.sleepbutton`, `libactivator.system.activate-switcher`, `libactivator.system.spotlight`, `libactivator.system.take-screenshot`, `libactivator.system.respring`, `libactivator.system.safemode`, `libactivator.system.reboot`, `libactivator.system.powerdown`.
  - `libactivator.ipod.toggle-playback`, `libactivator.ipod.next-track`, `libactivator.ipod.previous-track`.
  - Volume up/down, Notification Center / Control Center (7+), `libactivator.lockscreen.dismiss`.
  - Every installed app (listener id = its bundle id).
  - Flipswitch switches are exposed as Activator listeners too [inferred].
- **Versions:** Activator spans the iOS 3–13 era.
  - iOS 9 support in 1.9.6 [confirmed: [iClarified](https://www.iclarified.com/52057/activator-196-released-with-support-for-ios-9-3d-touch)].
  - iOS 12 support in 1.9.13 betas (beta5 adds iOS 12 volume+lock events and arm64e) [confirmed: [idownloadblog](https://www.idownloadblog.com/?p=702378)].
  - iOS 13 "preliminary" in 1.9.13~beta6 [confirmed: [idownloadblog](https://www.idownloadblog.com/?p=804551)].
  - 5.1.1, 6, 7 and 8 were supported by contemporary releases [inferred].
- **On the 5s with Procursus (iOS 12.5.8 rootful):** Activator is a rootful `iphoneos-arm` deb depending on mobilesubstrate (satisfied by Substitute, libhooker or ElleKit shims). It is commonly used on checkra1n/odysseyra1n setups [inferred], but not verified for 12.5.x specifically → **spike**.
- **Value:** one `system("activator send …")` per remote button gives home, lock, switcher, screenshot, respring, media and app launch with no SpringBoard code of our own. Make Activator a *soft* dependency: probe for `/usr/bin/activator` (path [inferred]) and fall back to our own SB tweak.

---

## 6. Question 5 — Data features

### 6.1 Clipboard sync

- `UIPasteboard generalPasteboard` `string`/`image` read/write from a helper running as `mobile`. Poll `changeCount` every 1–2 s, because `UIPasteboardChangedNotification` is only in-process [inferred].
- uikittools-ng's `uishoot -c` writes to the general pasteboard from a CLI on 11+ [confirmed: uishoot.m]. 5.1–8 is [inferred].
- There is no standard `pbcopy`/`pbpaste` port for iOS [confirmed negative: search]. Ship our own tiny helper.
- Clipboard tweaks exist for newer iOS (Copypasta 13–14, CopyVault 14–16) [confirmed: [idownloadblog](https://www.idownloadblog.com/2021/02/01/copypasta-2/)].
- ios-mcp provides clipboard read/write [confirmed].
- Privacy: sync must be opt-in per direction. The clipboard often holds passwords and 2FA codes.

### 6.2 Files

- A root daemon can browse `/`, app bundles and containers (paths in §2.1), and `/var/mobile/Media` (DCIM, iTunes, Recordings).
- Transfer in chunks over the authenticated channel with resume.
- Read-only by default; writes require an explicit host-side switch.

### 6.3 Photos / screenshots

- `ALAssetsLibrary` (iOS 4–9, deprecated 9), `PHPhotoLibrary` (8+) [inferred: Apple docs]. A root daemon can read `/var/mobile/Media/DCIM/1xxAPPLE/` directly and generate thumbnails, avoiding the framework and its permission prompt [inferred].
- `uisave` saves a file into Photos [confirmed exists]. That enables a "send photo to host's Camera Roll" feature.
- **Full-res screenshot on demand:** `UIImage *_UICreateScreenUIImage(void)` (uishoot, options `-c`, `-p`, `-d`, `-f png|jpeg|heic`, `-o`) [confirmed: [uishoot.m](https://raw.githubusercontent.com/ProcursusTeam/uikittools-ng/main/uishoot.m)]. Older iOS uses `UIGetScreenImage()`/`UICreateScreenImage` [inferred]. Activator's screenshot listener saves to the Camera Roll [inferred]. The capture track owns the detail. This feature is "one PNG on tap", not a stream.

### 6.4 Notifications

- **Alert on host (with reply)** via `CFUserNotificationCreate(…, kCFUserNotificationAlertHeaderKey/MessageKey/DefaultButtonTitleKey/AlternateButtonTitleKey/OtherButtonTitleKey/TextFieldTitlesKey)` plus `CFUserNotificationReceiveResponse`.
  - uialert implements exactly this, including secure text fields, timeout, `-j` JSON output and button index 0/1/2/3=timeout [confirmed: [uialert.m](https://raw.githubusercontent.com/ProcursusTeam/uikittools-ng/main/uialert.m)].
  - It is a daemon-side API that does not need SpringBoard hooks. It was available on old iOS [inferred], so it is a candidate for all 5 versions.
  - Use it for the **consent prompts** ("Client X wants to view the camera — Allow / Deny").
- **Banner:**
  - iOS 10+: `uinotify` uses private `-[UNUserNotificationCenter initWithBundleIdentifier:]` and then the public request API [confirmed: [uinotify.m](https://raw.githubusercontent.com/ProcursusTeam/uikittools-ng/main/uinotify.m)].
  - iOS 5–9: a SpringBoard tweak with `SBBulletinBannerController`/`BBBulletinRequest` [confirmed via search extract: [Apple Wiki SBBulletinBannerController](https://theapplewiki.com/wiki/Dev:SBBulletinBannerController); [iOS 7 pseudo-code gist](https://gist.github.com/kylehowells/8625390)].
- **Reading host notifications:** a SB tweak hooking `BBServer`'s publish method sees every bulletin. Pusher forwards notifications to external services [confirmed exists: [Pusher](https://github.com/noahsaso/Pusher)]. This is **sensitive** (messages, 2FA codes): only when the host owner enables it, with a persistent indicator.

### 6.5 Remote shell

- `forkpty("/bin/sh")` as root (or as `mobile` with an elevation step) in the daemon. Stream bytes over the channel. The client renders a VT100 subset.
- Prior art: MobileTerminal and NewTerm (on-device terminals) [inferred; licenses to verify].
- ZXTouch's `run_shell_command` and ios-mcp's `run_command` run as root with **no authentication** [confirmed]. That is precisely the anti-pattern to avoid.

### 6.6 Logs

- iOS ≤9: connect to `/var/run/lockdown/syslog.sock` (socat) [confirmed: [iPhone Wiki Syslog](https://www.theiphonewiki.com/wiki/Syslog)].
- iOS 10+: unified logging via `oslog` [confirmed: [gist](https://gist.github.com/shoeper/2bfa721d8cfd2469262b00124b79e94e)]. The same gist says the old syslog was removed later (13.x), which doesn't affect iOS 12.
- ios-mcp ships `mcp-logreader` signed with a private logging entitlement [confirmed].
- Feature: "tail logs of app X", filtered by process name. It is valuable for debugging the user's apps on legacy devices.

### 6.7 Remote IPA install (bonus, high value for this user)

- AppSync Unified patches installd to accept fakesigned/ad-hoc IPAs on iOS 5–12+ [confirmed: [AppSync README mirror](https://github.com/shatyuka/AppSync/blob/master/README.md)].
- `ipainstaller` CLI (iOS 4.0+) [confirmed: [repo](https://github.com/autopear/ipainstaller)]; `appinst` (bundled by ios-mcp) for newer iOS [confirmed].
- Feature: "push my latest build of app X from the client (or a desktop) to every host".
- Requires the strongest authentication of all features.

---

## 7. Question 6 — Sensors and peripherals

- **Camera:**
  - `AVCaptureSession` (iOS 4+) in the **foreground** host app. Stream JPEG at low fps or reuse the capture track's encoder.
  - Background capture is interrupted by the system [inferred]. Daemon capture via mediaserverd is **[unknown]**.
  - Camera-permission prompt for apps on iOS 8+ (7 in some regions) [inferred].
  - Show a full-screen "camera being viewed by <client>" banner on the host.
- **Microphone:**
  - AudioQueue/RemoteIO in the host app (`audio` background mode). This is the same stack as the planned calls work in the build guide's cheatsheet.
  - iOS 7+ prompts for mic access and shows a red status bar when recording in background [inferred].
  - Ask consent via `CFUserNotification` before every session.
- **Location:**
  - `CLLocationManager` in the host app (authorization prompt). A daemon needs locationd authorization (entitlement or clients.plist) [inferred].
  - Treat it as a "find my old device" feature, owner-only, with a host-side notice each time it is read.
- **Text into the focused field:**
  - In-app tweak: `[[UIKeyboardImpl activeInstance] insertText:]` / `deleteBackward` [inferred; ZXTouch `insert_text` with `\b` for delete confirms the capability on 11–14].
  - Generic: write the pasteboard, then trigger paste on the first responder (in-app), or send HID keyboard events (touch-injection track; ios-mcp does HID typing) [confirmed].
  - Veency (VNC, iOS 2–8 official, community iOS 11 port) supports keyboard input [confirmed: [Cydia listing](https://cydia.saurik.com/info/veency/), [idevice.ro](https://www.idevice.ro/en/2014/01/27/veency-vnc-permite-controlarea-unui-iphone-folosind-un-calculator-este-acum-compatibil-cu-ios-7/)].
  - UX: the client shows its own native keyboard and text field; on "send", the text is inserted on the host. Much nicer than tapping a mirrored keyboard.

---

## 8. Design sketch — "app adapters"

### 8.1 Layers

```
client app  ──(paired, encrypted TCP; see networking track)──►  host daemon (root)
                                                                   │
              ┌───────────────────────┬───────────────────────────┼──────────────────────┐
              ▼                       ▼                           ▼                      ▼
   built-in "system" adapter   "activator/flipswitch"     sibling-app adapters     generic UI-tree adapter
   (apps, media, volume,       (shells out to CLIs)       (MirrorKit in app, via    (in-app UIKit tweak,
    clipboard, files, alerts)                              127.0.0.1)               same protocol)
```

### 8.2 Transport between app (or tweak) and daemon

- **The daemon is the localhost server** on `127.0.0.1:<port>`. The app connects *out* when it becomes active and re-connects on `applicationDidBecomeActive`.
  - Outbound localhost TCP is allowed in the app sandbox, and the daemon outlives app suspension [inferred].
  - Use `CFStreamCreatePairWithSocketToHost` (iOS 2+, already in the build guide's toolbox). No `URLSession` needed, so it works on iOS 6.
- **Wake path:** if the target app isn't connected, the daemon launches it (`uiopen appname://mirror/attach`), then waits ≤3 s for the hello.
- **Return values for the v0 URL-scheme commands:** the app `POST`s, or writes a JSON line, to the same localhost socket.
- **Auth on localhost:** the daemon generates a per-boot token and passes it in the wake URL (`appname://mirror/attach?t=<token>`). The app echoes it in `hello`. This blocks other local apps from impersonating the adapter [inferred design].
- **Remote discovery:** the daemon advertises `_mirror._tcp` via `NSNetService` (iOS 2+) with TXT `v=1, dev=<model>, os=<ver>, caps=sys,act,fs,ui,adapters`. Per-app adapters are listed after auth, not in TXT, to avoid leaking installed apps.

### 8.3 Message shape

Length-prefixed (4-byte big-endian) UTF-8 JSON, parsed with `NSJSONSerialization` (iOS 5+). Every message has `{"t": type, "id": n}`.

```json
// app → daemon on connect
{"t":"hello","app":"rousseaddict.jellyold","ver":"1.4","token":"…",
 "caps":["remote.media","remote.dpad","list","search","snapshot"]}

// app → daemon whenever the screen changes (daemon forwards to client)
{"t":"state","screen":"player","title":"Episode 3","subtitle":"Show",
 "playing":true,"pos":812.4,"dur":2700,"artwork":"jpeg-base64-or-url",
 "controls":[
   {"id":"playTapped","kind":"button","label":"Play/Pause","role":"playpause"},
   {"id":"seek","kind":"slider","min":0,"max":2700,"value":812.4},
   {"id":"next","kind":"button","label":"Next","role":"next"}]}

{"t":"list","screen":"library","items":[
   {"id":"0","title":"Movies","sub":"312 items","thumb":"…"},
   {"id":"1","title":"Shows"}], "cursor":0}

// client → (daemon) → app
{"t":"invoke","target":"playTapped"}
{"t":"invoke","target":"seek","value":900}
{"t":"select","index":0}              // == existing appname://tap/0
{"t":"search","q":"star trek"}        // == existing appname://search/<q>
{"t":"key","k":"up|down|left|right|ok|back|menu"}   // 10-foot UI d-pad
{"t":"text","s":"hello"}              // insert into focused field
{"t":"snapshot"} → {"t":"image","fmt":"jpeg","data":"…"}
```

- `role` lets the client map controls onto **fixed remote templates**:
  - **Media remote:** big play/pause, ±10 s, next/prev, volume (system), artwork + title.
  - **D-pad remote:** up/down/left/right/OK/back. The IPTV and Jellyfin apps map these to focus movement in their own UI, which gives a TV-remote feel.
  - **List browser:** a native UITableView on the client mirroring `list.items`; tap = `select`.
  - **Search:** a native text field → `search`.
  - **Generic form:** any remaining `controls` rendered as buttons/sliders/switches.
- The generic UI-tree tweak (§3.1 A) speaks the **same protocol**. It emits `list`-like `tree` messages and accepts `invoke` by node id, so the client has a single renderer.

### 8.4 MirrorKit, the embeddable library for sibling apps

- Swift 5 source compatible with the build guide's iOS 6 constraints: no `URLSession`, CFStream sockets, `NSJSONSerialization`, no `@main`. It is small: socket + framing + a registry of `(id, label, role, handler)` closures and a `publishState()` call.
- The existing `appname://` automation handlers become the implementation: `press/<selector>` → `invoke`, `tap/<n>` → `select`, `search/<q>` → `search`, `snapshot` → `image`.
- Apps should also implement `remoteControlReceivedWithEvent:` / `MPRemoteCommandCenter` and `MPNowPlayingInfoCenter` (iOS 5+). Then the *system* media remote (§4.1) works even when MirrorKit isn't connected [inferred].

---

## 9. Ranked idea list (value × effort)

Value is for a fleet of legacy jailbroken devices used by one owner. Effort is S/M/L.

| # | Feature | Value | Effort | Needs | Sibling apps can expose richer version? |
|---|---|---|---|---|---|
| 1 | **App launcher + frontmost app + kill + open URL** | High | S–M | root (+SB for frontmost push) | — |
| 2 | **Activator action bridge** (home, lock, switcher, screenshot, respring, media keys) | High | S | Activator | — |
| 3 | **Sibling-app adapters v0** (URL-scheme verbs from a native client remote) | High | S | none | Yes, it *is* their scheme |
| 4 | **Media remote** (now playing + artwork + transport + volume) | High | M | root (MediaRemote 7+) / SB (5–6) | Yes: per-app chapters, queue, subtitles |
| 5 | **Text entry into host field** (client keyboard → host) | High | M | in-app tweak or HID | Yes: `search`, `text` verbs |
| 6 | **Flipswitch toggles with link-safety guard** | Med-High | S | Flipswitch | — |
| 7 | **Sibling-app adapters v1** (MirrorKit: state push, lists, d-pad) | Very high | M | none | Yes |
| 8 | **Clipboard sync** (opt-in) | Med-High | S–M | mobile-user helper | — |
| 9 | **Alerts / consent prompts on host** (`CFUserNotification`) | Med (and a prerequisite for 14–17) | S | root | — |
| 10 | **Device dashboard** (battery, storage, Wi-Fi, uptime, iOS ver) | Med | S | none/root | — |
| 11 | **On-demand full-res screenshot** | Med | S | root | `snapshot` verb |
| 12 | **File browser + transfer** (read-only first) | Med-High | M | root | — |
| 13 | **Log tail per app** | Med (dev) | S–M | root | — |
| 14 | **Remote IPA install** | Med-High (dev) | M | root + AppSync | — |
| 15 | **Generic UI-tree remote** (in-app tweak, any UIKit app) | High | L | in-app tweak | — |
| 16 | **Remote shell** (paired + host-enabled only) | Med (dev) | M | root | — |
| 17 | **Banner notifications to host** | Low-Med | M (5–9) / S (12) | SB / root | — |
| 18 | **Notification mirroring from host** | Med | M–L | SB tweak; sensitive | — |
| 19 | **Remote camera / mic** | Low-Med | M | host app foreground; consent | — |
| 20 | **Location** | Low | S | host app; consent | — |
| 21 | System-wide AX tree (AXElement) | High if it works on 7/8 | L | root; [unknown] on ≤7 | — |
| 22 | DACP server / Apple Remote compatibility | Low | L | — | — |
| 23 | WebDriverAgent on the 5s | Low | L | DDI + XCTest | — |

**Suggested first build order:** 1 → 2 → 3 → 9 → 4 → 6 → 5 → 7. Items 3 and 7 are where this project beats generic VNC-style tools.

---

## 10. Prior-art table

Nothing here was cloned, downloaded or run. **Every project needs a security scan before use** (org policy).

| Project | What it gives | License | iOS versions | Link | Needs security scan before use |
|---|---|---|---|---|---|
| Activator (libactivator) | Event→action bus; `activator send` CLI | Headers public; binary closed (**[unknown]** license) | ~3–13 (12 via 1.9.13 beta) | https://github.com/rpetrich/libactivator | yes |
| Flipswitch | Toggle framework + `switch` CLI | LICENSE file present, type [unknown] | ~6–12+ | https://github.com/a3tweaks/Flipswitch | yes |
| uikittools-ng | uiopen, uialert, uinotify, uishoot, uisave, sbreload, ldrestart, mgask… | BSD-3 + BSD-4 parts | 11+ ("probably 9+") | https://github.com/ProcursusTeam/uikittools-ng | yes |
| uikittools (saurik) | uiopen, uicache, sbreload, ldrestart (Cydia era) | [unknown] | Cydia era (≤10) | https://gitlab.com/opensource-saurik/uikittools | yes |
| rpc-project | Remote native-call server; SpringBoard, AXElement, backlight, wifi, screen_capture modules | GPL-3.0 | modern iOS/macOS | https://github.com/doronz88/rpc-project | yes |
| ios-mcp | HTTP control server: tap, buttons, UI tree, clipboard, files, logs, install, shell | MIT (+3rd-party) | 13–18 | https://github.com/witchan/ios-mcp | yes |
| ZXTouch / IOS13-SimulateTouch | Port-6000 socket API: touch, app switch, alert, shell, insert_text, OCR, battery | not stated | 11–14 (rootless fork 15–16) | https://github.com/xuan32546/IOS13-SimulateTouch | yes |
| iCTRL | XCUITest JSON-RPC server with secure pairing (design reference) | Apache-2.0 (≤1.31 AGPL) | 16+ | https://github.com/OpenMinis/iCTRL | yes |
| WebDriverAgent (Appium) | XCTest HTTP server, `/source` UI tree | BSD-style [inferred] | 9+ | https://github.com/appium/WebDriverAgent | yes |
| FLEX / FLEXing / FlexToolTweak | In-app view-hierarchy explorer injected by tweak | FLEX BSD-3 [inferred] | FlexToolTweak tested 12.1–12.4 | https://github.com/Flipboard/FLEX · https://github.com/paul1893/FlexToolTweak | yes |
| Veency | VNC server with keyboard/mouse | [unknown] | 2–8 official; iOS 11 community port | https://cydia.saurik.com/info/veency/ | yes |
| Pusher | Forward notifications to external services | [unknown] | modern | https://github.com/noahsaso/Pusher | yes |
| AppSync Unified | Install fakesigned IPAs | [unknown] (check upstream) | 5–12+ | https://github.com/akemin-dayo/AppSync (mirror read: https://github.com/shatyuka/AppSync) | yes |
| ipainstaller | IPA install CLI | [unknown] | 4.0+ | https://github.com/autopear/ipainstaller | yes |
| MediaRemote header gists | Now-playing key list / usage | gist | 7+ [inferred] | https://gist.github.com/kylehowells/36b6f7e3f584590d0943 | yes |
| DACP clients (dacp-client, marcmenem/remote) | Remote.app protocol reimplementation | various | n/a | https://www.npmjs.com/package/dacp-client · https://github.com/marcmenem/remote | yes |
| libimobiledevice sbservices | USB-side SpringBoard services (icons, layout) | LGPL-2.1 | all | https://libimobiledevice.org/docs/libimobiledevice/latest/sbservices_8h.html | yes |

---

## 11. Spikes (pass/fail)

| # | Spike | Devices | Pass criteria | Fail → fallback |
|---|---|---|---|---|
| S1 | **Activator CLI inventory.** Over SSH, `activator` with no args (usage), then `activator send` for home, sleep, switcher, screenshot, lockscreen.dismiss, ipod.toggle-playback | all 5 | Each action happens; latency from send to effect < 300 ms; full list of listener ids captured to a file | Own SB tweak with direct SpringBoard calls |
| S2 | **Flipswitch CLI.** `switch list`, `get/on/off wifi|bluetooth|rotation` | all 5 | Correct state readback; Wi-Fi off/on via a 10 s auto-revert script restores the link | Private per-toggle APIs in SB tweak |
| S3 | **App inventory.** Daemon emits `[{id,name,version,exec,icon.png}]` | all 5 | 100% of home-screen apps listed with name + icon; < 2 s on iPhone 4 | Filesystem scan only |
| S4 | **Launch/kill/frontmost.** Launch by bundle id, detect frontmost change, `killall` | all 5 | Launch succeeds from daemon (entitlement OK); frontmost event within 500 ms | `uiopen <scheme>://` for own apps |
| S5 | **Now playing.** Daemon (MediaRemote) or SB tweak (SBMediaController) returns title/artist/artwork; play/pause/next from client | all 5 (MediaRemote on 7/8/12; record 5.1/6 result) | Works with Music app and one sibling app (podcast) | Activator ipod listeners (no metadata) |
| S6 | **Adapter v0.** Client sends `search`, `select`, `invoke` to a sibling app via `uiopen`; app returns JSON state on 127.0.0.1 | 4S (iOS 6) + 5s | Round trip < 500 ms when app is foreground; app wakes from suspended state < 3 s | — |
| S7 | **UI-tree tweak.** Inject into a sibling app and Settings; dump tree; activate a row by id | 4 (5.1), 4S, 5s | Tree JSON < 50 KB, built < 150 ms on A5; activation works for UIButton + UITableView cell | Coordinates + touch injection |
| S8 | **AXElement probe.** `dlopen` AXRuntime; check for `AXElement` class and a system-wide/primary-app element | 5 (7), mini (8), 5s (12) | Can read label + frame of the frontmost app's elements | Option A only |
| S9 | **Text entry.** Client text → focused UITextField (in-app tweak insertText; pasteboard+paste) | all 5 | Unicode text (é, emoji on 12) inserted in Notes/Safari/sibling app | HID keyboard events (touch track) |
| S10 | **Clipboard.** Helper reads/writes general pasteboard; detects change via `changeCount` | all 5 | Bidirectional sync < 2 s, no SpringBoard hook | In-app/SB tweak |
| S11 | **CFUserNotification consent prompt from daemon** | all 5 | Alert shows over any app and on lock screen; button index returned; timeout honoured | SB tweak UIAlertView |
| S12 | **Screenshot on demand** (full-res PNG) | all 5 | Correct orientation, < 1 s on iPhone 4 | Capture track's frame grabber |
| S13 | **Activator/Flipswitch on the 5s Procursus bootstrap** | 5s | Both packages install from their repos and S1/S2 pass | Own minimal SB tweak |

---

## 12. Sources

- Apple Wiki (ex-iPhone Dev Wiki), via search extracts only (automated fetch returned 403):
  - https://theapplewiki.com/wiki/Dev:SpringBoard.app/MIG_subsystem
  - https://theapplewiki.com/wiki/UIApplication
  - https://theapplewiki.com/wiki/Dev%3ABackBoardServices.framework
  - https://theapplewiki.com/wiki/Dev:SBBulletinBannerController
  - https://theapplewiki.com/wiki/Remote.app
  - https://www.theiphonewiki.com/wiki/Syslog
- Apple open source:
  - https://opensource.apple.com/source/lldb/lldb-159/tools/debugserver/source/RNBServices.cpp.auto.html
  - https://opensource.apple.com/source/WebCore/WebCore-7610.2.11.51.8/PAL/pal/spi/cocoa/LaunchServicesSPI.h.auto.html
  - https://opensource.apple.com/source/WebCore/WebCore-7605.3.8/PAL/pal/spi/mac/MediaRemoteSPI.h.auto.html
  - https://opensource.apple.com/source/WebCore/WebCore-7600.8.9/accessibility/ios/WebAccessibilityObjectWrapperIOS.mm.auto.html
- Apple docs/forums:
  - https://developer.apple.com/documentation/uikit/uiscreen/brightness
  - https://developer.apple.com/forums/thread/81806
  - https://developer.apple.com/forums/thread/69333
  - https://developer.apple.com/documentation/avfaudio/avaudiosession/outputvolume
- Cydia: https://git.saurik.com/cydia.git/commitdiff/23d491b47683752e2a3369fb9e51c50563982c04 · https://cydia.saurik.com/info/veency/
- Stack Overflow mirrors:
  - https://kiwix.lema.org/stackoverflow.com_en_all_2023-11/a/8278785
  - https://kaweah.freedombox.rocks/kiwix/stackoverflow.com_en_all_2023-11/questions/19696759/iphone-can-t-execute-sbslaunchapplicationwithidentifier
  - https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/21157137/using-avsystemcontroller-in-iphone-app
  - https://kaweah.freedombox.rocks/kiwix/stackoverflow.com_en_all_2023-11/questions/3977346/change-to-brightness-of-screen-in-iphone
- uikittools-ng:
  - https://github.com/ProcursusTeam/uikittools-ng
  - https://raw.githubusercontent.com/ProcursusTeam/uikittools-ng/main/uiopen.m
  - https://raw.githubusercontent.com/ProcursusTeam/uikittools-ng/main/uialert.m
  - https://raw.githubusercontent.com/ProcursusTeam/uikittools-ng/main/uinotify.m
  - https://raw.githubusercontent.com/ProcursusTeam/uikittools-ng/main/uishoot.m
  - https://github.com/kpwn/uikittools-ng
  - https://gitlab.com/opensource-saurik/uikittools/tree/master
- Activator:
  - https://github.com/rpetrich/libactivator
  - https://community.home-assistant.io/t/ssh-commands-to-jailbroken-ipad/150272
  - https://www.idownloadblog.com/?p=702378
  - https://www.idownloadblog.com/?p=804551
  - https://www.iclarified.com/52057/activator-196-released-with-support-for-ios-9-3d-touch
- Flipswitch:
  - https://github.com/a3tweaks/Flipswitch
  - https://raw.githubusercontent.com/a3tweaks/Flipswitch/master/tool.m
  - https://github.com/a3tweaks/Flipswitch/tree/master/Switches
  - https://cdn.jsdelivr.net/npm/theos@2.5.0/vendor/include/Flipswitch/FSSwitchPanel.h
  - https://www.iclarified.com/30926/ryan-petrich-releases-switchicons-10-flipswitch-api
- MediaRemote: https://gist.github.com/kylehowells/36b6f7e3f584590d0943 · https://omz-software.com/forum/archive/5282_using-a-c-function.html
- LaunchServices: https://www.github.com/profburke/AppLister · https://omz-software.com/forum/archive/3001_accessing-obj-c-help.html
- rpc-project:
  - https://github.com/doronz88/rpc-project
  - https://rpc-project.readthedocs.io/en/latest/_modules/rpcclient/ios/sprinboard.html
  - https://rpc-project.readthedocs.io/en/latest/api_reference/rpcclient.ios.html
- ios-mcp: https://raw.githubusercontent.com/witchan/ios-mcp/main/README_EN.md
- ZXTouch: https://github.com/xuan32546/IOS13-SimulateTouch · https://github.com/itzzace/zxtouchrootless
- iCTRL: https://raw.githubusercontent.com/OpenMinis/iCTRL/HEAD/README.md
- WebDriverAgent: https://unpkg.com/appium-webdriveragent@15.1.6/README.md · https://appium.github.io/appium-xcuitest-driver/9.9/guides/run-preinstalled-wda
- FLEX: https://github.com/Flipboard/FLEX · https://github.com/paul1893/FlexToolTweak · https://steipete.me/posts/2020/jailbreaking-for-ios-developers
- Accessibility: https://forums.swift.org/t/is-it-possible-to-dump-introspect-my-own-accessibility-tree-at-runtime-swiftui/83728
- DACP / AirPlay remote:
  - https://en.wikipedia.org/wiki/Digital_Audio_Control_Protocol
  - https://openairplay.github.io/airplay-spec/audio/remote_control.html
  - https://www.npmjs.com/package/dacp-client
  - https://github.com/marcmenem/remote
- Notifications: https://gist.github.com/kylehowells/8625390 · https://github.com/noahsaso/Pusher · https://github.com/lechium/bulletinh4x
- Logs: https://gist.github.com/shoeper/2bfa721d8cfd2469262b00124b79e94e
- Install: https://github.com/shatyuka/AppSync/blob/master/README.md · https://github.com/autopear/ipainstaller
- Veency: https://www.idevice.ro/en/2014/01/27/veency-vnc-permite-controlarea-unui-iphone-folosind-un-calculator-este-acum-compatibil-cu-ios-7/
- Clipboard: https://www.idownloadblog.com/2021/02/01/copypasta-2/
- USB SpringBoard services: https://libimobiledevice.org/docs/libimobiledevice/latest/sbservices_8h.html
- Qt iOS tool (MobileInstallation keys): https://git.qt.io/tohunger/qt-creator/-/commit/416dca07ef28b35973abcde9ec6153b28c9923e8.diff
