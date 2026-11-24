# Input injection & host runtime — research

_Date: 2026-11-24 · Scope: injecting input system-wide on the HOST, and how the host's privileged part should run. Screen capture, networking/pairing and non-mirroring features are covered in other docs._

Tags used: **[confirmed: source]** (read in the primary source), **[secondary]** (forum/Q&A/third-party write-up), **[inferred]** (our reasoning, not verified), **[unknown]**.
No third-party code was cloned, downloaded, built or run. Every project below needs a **security scan before any use** (org policy).

## TL;DR

- **Two input generations.** iOS 5.1.1 uses **GraphicsServices GSEvents**: `GSSendEvent` to a per-app Mach port, and `GSSendSystemEvent` for hardware buttons. iOS 6 can use either GSEvents or **IOHIDEvents fed into backboardd**. iOS 7 to 12 use **IOHIDEvent digitizer and keyboard events** dispatched with `IOHIDEventSystemClientDispatchEvent`. Veency switches paths at `kCFCoreFoundationVersionNumber >= 800` (iOS 7). **[confirmed: Veency source]**
- **Where the injector runs matters more than uid.** All the working open-source tools run the injector **inside the process that owns the HID/window server**: SpringBoard on iOS ≤5, **backboardd on iOS 6 to 8** (Veency, SimulateTouch) and SpringBoard on iOS 11 to 14 (ZXTouch). Alternatively they use a **standalone daemon signed with private HID entitlements** (TrollVNC, iOS 14+, which runs as `mobile`, not root). Root on its own is probably not enough on iOS 7 and later. **[inferred]**
- **Hardware buttons are easy on every version.** iOS 5 and 6 use GSEvent types `kGSEventMenuButtonDown/Up` (1000/1001) and `kGSEventLockButtonDown/Up` (1010/1011). iOS 7 to 12 use HID consumer page `0x0C` with usages Menu `0x40`, Power `0x30`, VolumeIncrement `0xE9` and VolumeDecrement `0xEA`. Double-click home is two presses sent close together.
- **Text has a portable fallback.** A tiny tweak loaded into UIKit apps calls `UIKeyboardImpl insertText:` / `deleteBackward`; ZXTouch does this on iOS 11 to 14 over a distributed notification. HID keyboard usage page 7 works on 7+ (Veency, TrollVNC), but software-keyboard behaviour while it runs is unverified. Clipboard plus paste is the third option.
- **Recommended host model:** a **root LaunchDaemon** owns the network session, capture and policy. It talks to a **minimal C/ObjC input agent** inside the HID owner process (SpringBoard on 5.1.1, backboardd on 6 to 12) and an optional SpringBoard helper (indicator, consent alert, wake). Spike 1 may show the daemon alone can dispatch HID with `ldid`-embedded entitlements on 7 to 12; if so, drop the agent there. Ship the host as a **.deb**. Use the IPA's setuid helper only as an installer/bootstrapper. A backgrounded UIKit app is **not** a viable host.
- **iOS 12 / Amethyst is rootful.** Its installer works on `/`: `/.installed_amethyst`, `/etc/apt/sources.list.d/procursus.sources`, `/Library/dpkg`, `/usr/lib/base_hook.dylib`; there is no `/var/jb`. It is **semi-untethered**, so after a reboot nothing of ours runs until the user re-jailbreaks. **[confirmed: Amethyst source and cfw.guide]**
- **Top risks.**
  - Whether the HID dispatch entitlement is enforced, and how, on 7, 8 and 12 (decides whether we need a tweak at all).
  - Crash blast radius of code inside backboardd/SpringBoard.
  - setuid helpers in app bundles may be dead on iOS 12, because `/private/var` is mounted `nosuid`.

---

## 1. Capability matrix

Legend: ✅ known to work (source) · ⚠️ should work but unverified, or has caveats · ❌ not possible · ? unknown

| Technique | iOS 5.1.1 | iOS 6.x | iOS 7.x | iOS 8.x | iOS 9–10 | iOS 12.x |
|---|---|---|---|---|---|---|
| **Touch / drag** | ✅ GSEvent `kGSEventHand` sent with `GSSendEvent(rec, port)`; port from `CAWindowServerDisplay clientPortAtPosition:` (in SpringBoard). Veency "old" path. | ✅ Hook backboardd `IOHIDEventSystemOpen` and feed IOHID digitizer events to the original callback (SimulateTouch). GSEvent path also present (Veency). | ✅ `IOHIDEventSystemClientDispatchEvent` from a backboardd tweak (SimulateTouch, Veency) | ⚠️ same API; no primary source read for 8 specifically | ⚠️ same API [inferred] | ✅ SpringBoard tweak + `IOHIDEventSystemClientDispatchEvent` (ZXTouch, iOS 11–14) |
| **Multitouch / pinch** | ⚠️ `GSHandInfo.pathInfosCount` + `GSPathInfo[]` array exists in headers; untested | ✅ SimulateTouch (path index 1–14) | ✅ SimulateTouch: one hand event + N finger child events | ⚠️ [inferred] | ⚠️ [inferred] | ✅ ZXTouch `touch_with_list`, finger index 1–19 |
| **Home (single)** | ✅ `GSSendSystemEvent` with `kGSEventMenuButtonDown/Up` (Activator) | ✅ same GSEvent; or HID consumer Menu | ✅ HID consumer `0x0C/0x40` (SimulateTouch, Veency) | ✅ same [inferred from 7 and 14+] | ✅ same [inferred] | ✅ same [inferred]; TrollVNC confirms on 14+ |
| **Home (double → switcher)** | ⚠️ two presses; or SpringBoard `SBUIController _toggleSwitcher` (Activator) | ⚠️ same | ⚠️ two HID presses within ~300 ms [inferred] | ⚠️ | ⚠️ | ⚠️ |
| **Lock / power** | ✅ `kGSEventLockButtonDown/Up` 1010/1011 (Activator `sleepButton`) | ✅ same | ✅ HID consumer Power `0x30` (SimulateTouch, Veency) | ✅ [inferred] | ✅ [inferred] | ✅ [inferred]; TrollVNC confirms on 14+ |
| **Volume up/down** | ⚠️ `kGSEventVolumeUpButtonDown` = 1006 in headers; down/up pair values [unknown] | ⚠️ same | ⚠️ HID consumer `0xE9`/`0xEA` [inferred] | ⚠️ | ⚠️ | ⚠️ (TrollVNC confirms on 14+) |
| **Text** | ⚠️ `GSEventCreateKeyEvent` + `GSSendEvent` to app port (Veency `VNCKeyboard`); ✅ tweak `UIKeyboardImpl insertText:` [inferred] | same as 5.1.1 | ✅ HID keyboard page 7 (Veency `VNCKeyboardNew`); ✅ tweak `insertText:` [inferred] | ⚠️ both [inferred] | ⚠️ both [inferred] | ✅ tweak `insertText:` (ZXTouch); ⚠️ HID page 7 |
| **Wake display** | ⚠️ inject Menu/Lock press [inferred] | ⚠️ same | ⚠️ inject Menu/Power; or SpringBoard `SBBacklightController turnOnScreenFullyWithBacklightSource:` [secondary] | ⚠️ | ⚠️ | ⚠️ |
| **Prevent auto-lock** | ⚠️ periodic dummy HID/GS events, or `SBAutoLockTime` pref [inferred] | ⚠️ | ⚠️ periodic dummy events (TrollVNC `KeepAliveSec` on 14+) | ⚠️ | ⚠️ | ⚠️ |
| **Unlock (passcode)** | ⚠️ inject slide + keypad taps [inferred] | ⚠️ | ⚠️ swipe + keypad taps; `SBLockScreenManager unlockUIFromSource:withOptions:` exists 7+ (theos headers) | ⚠️ | ⚠️ Touch ID cannot be injected | ⚠️ same as 9–10 |
| **"Being controlled" indicator** | ✅ libstatusbar item (Veency depends on it for firmware ≥ 4) or SpringBoard overlay `UIWindow` | ✅ same; from backboardd Veency talks to SpringBoard via SpringBoardAccess | ⚠️ libstatusbar version support [unknown]; overlay window [inferred] | ⚠️ | ⚠️ | ⚠️ overlay window [inferred]; libstatusbar on 12 [unknown] |

---

## 2. Q1 — System-wide touch injection

### 2.1 iOS 5.1.1 (and 6.x legacy path): GraphicsServices GSEvents

**Event model.** On iOS ≤ 5, SpringBoard hosts the window server (`CAWindowServer`) and the HID system. It converts hardware touches into GSEvents and sends each one to the Mach port of the app that owns the touched window.

**Structs.** These come from the reverse-engineered header (KennyTM, BSD licence, iPhoneOS 3/4 era). **[confirmed: github.com/kennytm/iphone-private-frameworks/blob/master/GraphicsServices/GSEvent.h]**

```c
// GSEvent.h (KennyTM, BSD) — offsets are for iOS 3/4; layout changed later (see below)
typedef struct GSEventRecord {
    GSEventType type;          // 0x8   kGSEventHand = 3001
    GSEventSubType subtype;    // 0xC
    CGPoint location;          // 0x10
    CGPoint windowLocation;    // 0x18
    int windowContextId;       // 0x20
    uint64_t timestamp;        // 0x24  mach_absolute_time()
    GSWindowRef window;        // 0x2C
    GSEventFlags flags;        // 0x30
    unsigned senderPID;        // 0x34
    CFIndex infoSize;          // 0x38  sizeof(trailing payload)
} GSEventRecord;

typedef struct GSHandInfo {
    GSHandInfoType type;       // TouchDown=0, Dragged=1, Moved=4, Up=5, Cancel=8 (per header)
    short deltaX, deltaY;
    float _0x44, _0x48, width, _0x50, height, _0x58;
    unsigned char _0x5C;
    unsigned char pathInfosCount;
    GSPathInfo pathInfos[0];
} GSHandInfo;

typedef struct GSPathInfo {
    unsigned char pathIndex, pathIdentity, pathProximity;
    CGFloat pathPressure, pathMajorRadius;
    CGPoint pathLocation;
    GSWindowRef pathWindow;
} GSPathInfo;

void GSSendEvent(const GSEventRecord *record, mach_port_t port);
void GSSendSystemEvent(const GSEventRecord *record);      // -> PurpleSystemEventPort (SpringBoard)
mach_port_name_t GSGetPurpleSystemEventPort(void);
mach_port_name_t GSCopyPurpleNamedPort(const char *service_name);
```

**Layout drift.** The GSEvent layout changed between firmware generations.
- Veency carries a `FixRecord()` shim. It detects a "level" by probing symbols: `GSEventGetWindowContextId` → 1, `GSKeyboardCreate` → 2, `GSLibraryCopyGenerationInfoValueForKey` → 3. **[confirmed: Veency Tweak.mm via github.com/nunsie/veency2]**
- A Stack Overflow commenter reported that the down/up `GSHandInfoType` values on their firmware differed from the header. **[secondary: SO q16160589, via search snippet]**
- ⇒ The iOS 5.1.1 layout must be validated on the device (Spike 4).

**How Veency fills a touch (old path).** **[confirmed: Veency Tweak.mm]**
- The payload is `GSEventRecord` + `GSEventRecordInfo` + one `GSPathInfo`.
- `type = GSEventTypeMouse` (the hand event).
- `timestamp = GSCurrentEventTimestamp()`.
- `size = sizeof(data)`.
- Hand-info type: `Down`, `Dragged` or `Up`.
- `handInfo.x34 = 1`, `x38 = down ? 1 : 0`.
- `path.x00 = 1` (index), `x01 = 2` (identity), `x02 = down ? 3 : 0` (proximity/touch).
- `path.position = location`.

**Port selection, which is the key to "system-wide" delivery.** **[confirmed: Veency Tweak.mm]**
- Veency asks the window server which client owns the point: `[[CAWindowServer serverIfRunning] displays][0] clientPortAtPosition:location]`.
- It falls back to the purple system event port (`GSGetPurpleSystemEventPort` / `GSCopyPurpleSystemEventPort`).
- This only works **inside the window-server process**: SpringBoard on ≤5, backboardd on 6+.

**External-process alternative.** Common Q&A code obtains the frontmost app's port with `SBSCopyFrontmostApplicationDisplayIdentifier()` + `GSCopyPurpleNamedPort(displayId)` and calls `GSSendEvent` from another process. **[secondary: SO q15701155, q16160589 via search snippets]**
- This misses SpringBoard-owned UI: home screen, lock screen, alerts and the status bar. Those need `GSGetPurpleSystemEventPort()` instead, so the sender has to know who owns each point. **[inferred]**

**Coordinates.** GSEvent locations are in **points**, in portrait screen space. Veency divides incoming VNC pixel coordinates by the scale ratio, after un-rotating landscape frames. **[confirmed: Veency Tweak.mm]**

**iOS 6.x specifically.**
- backboardd took over HID and app-launch duties from SpringBoard in iOS 6. **[confirmed: Safe Mode source notes, via search snippet of git.saurik.com/safemode-ios.git]**
- SimulateTouch on iOS 6 hooks `IOHIDEventSystemOpen` inside backboardd. It keeps the system's event callback and feeds synthetic IOHID digitizer events into it, so backboardd routes them exactly like real touches. It detects "iOS 7" by `objc_getClass("BKHIDSystemInterface")`. **[confirmed: SimulateTouch.mm, SimulateTouch.plist → `com.apple.backboardd`]**
- A 2014 Q&A claims that from 6.1, `IOHIDEventSystemCreate` checks the caller's bundle id against `com.apple.springboard` and "silently fails" otherwise. **[secondary: SO q26916379 — author hedges "if I understand correctly"]**

### 2.2 iOS 7 – 12: IOHIDEvent digitizer events

**API surface.** Signatures are reconstructed from Veency/KIF declarations and IOHIDFamily headers; verify against the target firmware. **[confirmed: argument lists in Veency Tweak.mm; enum values inferred from IOHIDFamily `IOHIDEventTypes.h`]**

```c
typedef struct __IOHIDEvent *IOHIDEventRef;
typedef struct __IOHIDEventSystemClient *IOHIDEventSystemClientRef;
typedef double IOHIDFloat;   // float on 32-bit armv7 (verify per arch)

IOHIDEventRef IOHIDEventCreateDigitizerEvent(CFAllocatorRef, uint64_t timeStamp,
    IOHIDDigitizerTransducerType type /* Hand = 3 */, uint32_t index, uint32_t identity,
    uint32_t eventMask, uint32_t buttonMask, IOHIDFloat x, IOHIDFloat y, IOHIDFloat z,
    IOHIDFloat tipPressure, IOHIDFloat barrelPressure, Boolean range, Boolean touch,
    IOOptionBits options);
IOHIDEventRef IOHIDEventCreateDigitizerFingerEvent(CFAllocatorRef, uint64_t timeStamp,
    uint32_t index, uint32_t identity, uint32_t eventMask, IOHIDFloat x, IOHIDFloat y,
    IOHIDFloat z, IOHIDFloat tipPressure, IOHIDFloat twist, Boolean range, Boolean touch,
    IOOptionBits options);
// SimulateTouch/KIF use ...FingerEventWithQuality(... + majorRadius, minorRadius, quality, density, irregularity ...)
void   IOHIDEventAppendEvent(IOHIDEventRef parent, IOHIDEventRef child /*, IOOptionBits on newer iOS */);
void   IOHIDEventSetIntegerValue(IOHIDEventRef, uint32_t field, CFIndex value);
void   IOHIDEventSetSenderID(IOHIDEventRef, uint64_t senderID);
uint64_t IOHIDEventGetSenderID(IOHIDEventRef);
IOHIDEventRef IOHIDEventCreateKeyboardEvent(CFAllocatorRef, uint64_t timeStamp,
    uint32_t usagePage, uint32_t usage, Boolean down, IOOptionBits flags);

IOHIDEventSystemClientRef IOHIDEventSystemClientCreate(CFAllocatorRef);
void IOHIDEventSystemClientDispatchEvent(IOHIDEventSystemClientRef, IOHIDEventRef);
void IOHIDEventSystemClientRegisterEventCallback(IOHIDEventSystemClientRef,
    void (*cb)(void *target, void *refcon, IOHIDServiceRef, IOHIDEventRef), void *target, void *refcon);

// Event mask bits (IOHIDEventTypes.h) [inferred values]
// Range=0x01 Touch=0x02 Position=0x04 Identity=0x20 Attribute=0x40 Cancel=0x80
```

**Frame structure.** Each frame is **one parent "hand" digitizer event plus one child finger event per active finger**.
- Down/stationary fingers set `Range|Touch|Identity`; moves set `Position`. Fields `kIOHIDEventFieldDigitizerRange/Touch` are set per finger. **[confirmed: SimulateTouch.mm]**
- Veency uses hand index `1<<22`, finger index 3, identity 2. **[confirmed: Veency Tweak.mm]**
- Newer generators also set `kIOHIDEventFieldIsBuiltIn` and `kIOHIDEventFieldDigitizerIsDisplayIntegrated = 1` on parent and children. **[confirmed: TrollVNC STHIDEventGenerator.mm (iOS 14+)]** Whether iOS 7–12 need these is **[unknown]**; set them anyway, since it is harmless if the field exists.

**Dispatch.**

```c
static void SendHID(IOHIDEventRef e) {
    static IOHIDEventSystemClientRef c; if (!c) c = IOHIDEventSystemClientCreate(kCFAllocatorDefault);
    IOHIDEventSetSenderID(e, kSenderID);            // see sender-ID gotcha
    IOHIDEventSystemClientDispatchEvent(c, e);
    CFRelease(e);
}
```

This is the same shape in Veency (`VNCSendHIDEvent`), SimulateTouch (`SendHIDEvent`), ZXTouch (`postIOHIDEvent`) and TrollVNC (on a serial user-interactive queue). **[confirmed: all four sources]**

**The sender-ID gotcha.** Injected events carry a 64-bit sender ID, and the projects disagree on which value to use:

| Project | iOS | Sender ID |
|---|---|---|
| Veency | 7+ | `0xDEFACEDBEEFFECE5` |
| SimulateTouch | 7 | touches `0x000000010000027F`, buttons `0xDEFACEDBEEFFECE5` |
| ZXTouch | 11–14 | the **real touchscreen's** sender ID, captured by `IOHIDEventSystemClientRegisterEventCallback` → `IOHIDEventGetSenderID()` on the first real digitizer event and cached per boot; it **refuses to dispatch while the ID is 0** ("sender id is 0!"), i.e. the user must touch the screen once after boot/respring |
| TrollVNC | 14–26 | `0x8000000817319371`; a code comment says `…372` works on 14.8–26 |
| vphone-cli | 18 | `0x8000000817319372` |

Sources: **[confirmed: respective sources; vphone-cli via secondary write-up]**
- ⇒ On some versions, gesture recognition or routing evidently depends on the sender looking like the built-in digitizer. Spike 2 tests 0, `DEFACED…`, and a captured real ID. **[inferred]**

**Routing.** backboardd decides which process receives touches via `CAWindowServerDisplay -contextIdAtPosition:`. **[secondary: Apple Wiki Dev:Backboardd, search snippet]**
- SimulateTouch on iOS 7 also calls `contextIdAtPosition:` and `taskPortOfContextId:` so it can reset touch state when the target app changes mid-gesture. **[confirmed: SimulateTouch.mm]**
- `BKSHIDEventSendToProcess` / `BKSHIDEventSendToFocusedProcess`: no source found for their signatures or behaviour. **[unknown]** Not needed if dispatching through the event system.
- `BKSHIDEventSetDigitizerInfo(event, contextId, …)` + `UIApplication _enqueueHIDEvent:` is an **in-process only** path (single app). **[confirmed: Lessica-derived EventGenerator gist]**

**Coordinates.**
- IOHID digitizer x/y are **normalized 0..1 in the panel's native portrait orientation**.
- SimulateTouch divides by the portrait LCD width/height (min/max of the size) times a scale factor. It does **not** handle rotation. **[confirmed]**
- Veency multiplies by the scale (points→pixels) and then divides by framebuffer width/height. **[confirmed]**
- ⇒ The client must send coordinates in host portrait-panel space; the host converts once. Rotation of the *capture* must be undone on the client side or the host side. **[inferred]**

### 2.3 Entitlements: is root enough?

| Entitlement | Where seen | Status |
|---|---|---|
| `com.apple.private.hid.client.event-dispatch` | Apple's IOHIDEventSystemMonitor entitlements (IOHIDFamily-700, -1446); TrollVNC | name **[confirmed]**; which iOS first enforces it **[unknown]** |
| `com.apple.private.hid.client.event-monitor` | Apple header: required for monitor/passive clients (needed for ZXTouch-style sender-ID capture) | **[confirmed: IOHIDFamily HIDEventSystemClient.h snippet]** |
| `com.apple.private.hid.client.service-protected`, `…event-filter`, `com.apple.private.hid.manager.client` | TrollVNC | **[confirmed present]**, purpose for injection **[unknown]** |
| `com.apple.backboard.client` | TrollVNC | **[confirmed present]** |
| `platform-application`, `com.apple.private.skip-library-validation`, `com.apple.private.security.no-container` | ZXTouch helper binary | **[confirmed]** |

- **Root alone is very likely insufficient on iOS 7+.** TrollVNC's daemon runs as **`mobile`** (launchd `UserName=mobile`) and relies on entitlements. ZXTouch and SimulateTouch avoid the question by running inside SpringBoard/backboardd, which already hold the entitlements. **[inferred]**
- On jailbroken devices, `ldid -S ents.xml` can embed these entitlements; the jailbreak's AMFI/trust-cache patches accept them. Amethyst ships a trust-cache module. **[inferred]**

---

## 3. Q2 — Hardware buttons

**iOS 5/6: GSEvents via `GSSendSystemEvent`** (goes to SpringBoard's PurpleSystemEventPort). **[confirmed: GSEvent.h values; Activator `LASimpleListener.x` uses exactly this for home and sleep]**

```c
GSEventRecord r = {0};
r.type = kGSEventMenuButtonDown;  /* 1000 */ r.timestamp = GSCurrentEventTimestamp(); GSSendSystemEvent(&r);
r.type = kGSEventMenuButtonUp;    /* 1001 */ r.timestamp = GSCurrentEventTimestamp(); GSSendSystemEvent(&r);
// Lock: kGSEventLockButtonDown/Up = 1010/1011 · VolumeUpButtonDown = 1006 · RingerOff/On = 1012/1013
// Headset: 1018/1019 · Volume-down/up-release values: [unknown] (likely 1007–1009; verify)
```

**iOS 7–12: HID keyboard events on the Consumer page.** **[confirmed: SimulateTouch (Menu/Power), Veency (Menu/Power + Telephony Flash for headset), TrollVNC 14+ (Menu, Power, ACLock/ACUnlock, VolumeIncrement/Decrement)]**

```c
#define kHIDPage_Consumer 0x0C
// Menu (Home) 0x40 · Power (Lock) 0x30 · VolumeIncrement 0xE9 · VolumeDecrement 0xEA · Mute 0xE2
static void Press(uint32_t usage, useconds_t holdUs) {
    SendHID(IOHIDEventCreateKeyboardEvent(kCFAllocatorDefault, mach_absolute_time(), kHIDPage_Consumer, usage, true, 0));
    usleep(holdUs);   // ~50–100 ms short press; >1.5 s long press (Siri / power-off slider)
    SendHID(IOHIDEventCreateKeyboardEvent(kCFAllocatorDefault, mach_absolute_time(), kHIDPage_Consumer, usage, false, 0));
}
```

- **Double-click home (switcher):** two `Press(0x40, 60ms)` calls about 150 ms apart. Timing is **[inferred]**; Spike 5. Before iOS 7 the switcher can also be toggled with `[[SBUIController sharedInstance] _toggleSwitcher]`. **[confirmed: Activator]**
- **Ringer switch:** iOS 5/6 have `kGSEventRingerOff/On`. On 7+ there is no consumer-page equivalent found. **[unknown]** Low priority.
- **SpringBoard-side alternatives** (need code in SpringBoard; fragile across versions):
  - `[SBUIController clickedMenuButton]` (Activator fallback, ≤ iOS 6). **[confirmed]**
  - `[SpringBoard powerDown] / reboot / relaunchSpringBoard`. **[confirmed: Activator]**
  - `[SBScreenShotter saveScreenshot:YES]`. **[confirmed: Activator]**
  - `[SBBulletinListController showListViewAnimated:]` for Notification Center. **[confirmed: Activator]**
  - Volume via `SBMediaController` or `AVSystemController`. **[inferred]**
- **Activator CLI:** `activator send libactivator.system.sleepbutton`, `…homebutton`, etc. This is useful for a quick manual test on devices that already have Activator. **[secondary: ActivatorScripting guide]**

---

## 4. Q3 — Text / keyboard input

| Method | Versions | Notes |
|---|---|---|
| **GSEvent key events**: `GSEventCreateKeyEvent(type, loc, chars, unmodChars, modifiers, usagePage, …)` + `GSSendEvent` to the frontmost app port | 5, 6 | Veency `VNCKeyboard` does this. Only chars ≤ `0xfff`. **[confirmed: Veency]** |
| **HID keyboard, usage page 7** (`kHIDPage_KeyboardOrKeypad`), shift wrapped around shifted chars | 7–12 (and 14+ per TrollVNC) | Veency `VNCKeyboardNew` maps X keysyms to page-7 usages; TrollVNC does the same. **[confirmed]** Two open questions: does iOS then treat a hardware keyboard as attached and hide the soft keyboard? **[unknown]** Non-ASCII text needs a layout mapping and is impractical. **[inferred]** |
| **Tweak in UIKit apps:** `[UIKeyboardImpl activeInstance]` / `insertText:`, `deleteBackward`, `moveCursorByAmount:`, `showKeyboard` / `hideKeyboard` | all (UIKeyboardImpl exists since iOS 2) [inferred]; ✅ 11–14 | ZXTouch's SpringBoard tweak posts `NSDistributedNotificationCenter` "…keyboardcontrol"; a `%hook UIKeyboardImpl` in every app inserts the text. **[confirmed: ZXTouch UIKeyboard.xm]** Full Unicode/emoji, and IME-independent. Needs a tweak in **all UIKit processes** (filter `com.apple.UIKit`). |
| **Clipboard + paste** | all | Set `UIPasteboard` (from SpringBoard/daemon), then paste via the tweak (`insertText:[pb string]`, as ZXTouch `PASTE_FROM_CLIPBOARD`) or via injected long-press → "Paste". TrollVNC syncs the clipboard both ways. **[confirmed]** |

**Recommendation.**
- Use HID page 7 for special keys (Return, Backspace, arrows, Tab) on 7+, and GS key events on 5/6.
- Send printable text as `insertText:` through a tiny UIKit-wide tweak, with clipboard+paste as fallback.
- **[inferred]** Keep that tweak trivial: it is loaded into every app.

---

## 5. Q4 — Prior art

See the **Prior-art table** in §9. Key take-aways:

- **Veency (saurik, AGPLv3).** It is the only project that covers 5 → 7+ in one codebase.
  - The tweak filter is `Bundles = ("com.apple.IOMobileFramebuffer")`, so it loads into whichever process links IOMobileFramebuffer: SpringBoard on ≤5, **backboardd on 6+**. **[confirmed filter; process inferred]**
  - `control` depends on `ch.ringwald.springboardaccess` for firmware ≥ 6, used to reach SpringBoard (alerts, status bar) from backboardd. It depends on `libstatusbar` for firmware ≥ 4. **[confirmed]**
  - It shows a CFUserNotification/SBAlertItem accept/reject prompt for unauthenticated clients. **[confirmed]**
  - **AGPL** means we cannot copy code into a non-AGPL product. Use it as reference only.
- **SimulateTouch + `stouch` (iolate, MIT, iOS 6–7).**
  - Architecture: a backboardd tweak exposing a RocketBootstrap `CFMessagePort` `kr.iolate.simulatetouch`, with the CLI `stouch` as client.
  - Message ID 1 = `{type, index, x, y}`: types 0–2 are move/down/up, 3/4 are button up/down.
  - **[confirmed]** The MIT licence makes it the most reusable reference (after a security scan).
- **IOS13-SimulateTouch / ZXTouch (GPL-3.0, iOS 11–14; rootless fork 15–18).**
  - A SpringBoard tweak with TCP server on **port 6000**, multitouch, text via `UIKeyboardImpl`, real-digitizer sender-ID capture.
  - It shows that **SpringBoard** is a valid injection host on 11–14. **[confirmed]** No iOS 12-specific caveat was found.
- **TrollVNC (GPLv2, iOS 14+).** A standalone LaunchDaemon (`KeepAlive`, `UserName=mobile`, `DISABLE_TWEAKS=1`) with a large private-entitlement set. Input goes through `STHIDEventGenerator` (16 ms move steps, 50 ms tap). **[confirmed]** It is the best model for the "no tweak" daemon design if the iOS 12 entitlement spike passes.
- **KIF / PTFakeTouch / Lessica EventGenerator:** in-process only (they attach an IOHIDEvent to a UIEvent inside one app). They are not system-wide. They are useful only as references for the struct and field layout. **[confirmed]**
- **AutoTouch:** closed source and paid. It claims support for all jailbreakable versions; its release notes mention iOS 12 on unc0ver. **[secondary]** It cannot be audited and is not reusable.
- **Activator (libactivator):** a SpringBoard tweak with GS button events and SpringBoard method calls (§3). **[confirmed]** Licence not checked. **[unknown]**

---

## 6. Q5 — Host runtime model

### 6.1 Facts that drive the choice

- **Who owns input/display.** SpringBoard on iOS ≤ 5. **backboardd** on iOS 6+: it was split out of SpringBoard and owns HID, the window server and app launching. **[confirmed: Safe Mode source notes; SimulateTouch/Veency both target backboardd]**
- **Safe Mode.** Substrate Safe Mode catches **SpringBoard** crashes. On iOS 6 it also signals backboardd, and on iOS 7+ it restarts via `killall backboardd`. **[secondary: safemode-ios source snippets]** A crash inside backboardd on 6+ kills the UI session (SpringBoard and all apps restart). Whether Safe Mode then engages is **[unknown]**.
- **UIKit background limits** for the app-only option:
  - `beginBackgroundTask` gives ~600 s on iOS ≤ 6 and ~180 s on iOS 7+. **[secondary]**
  - The legacy **VoIP** mode (`voip` background mode + `setKeepAliveTimeout:` ≥ 600 s + VoIP-flagged socket) was deprecated in iOS 9. It is **disabled on iOS 10+ for apps linked against the iOS 10+ SDK**. **[confirmed: Apple QA1938]**
  - Our app is linked with Xcode 13's iOS 15 SDK, so **on the iOS 12 host the VoIP keep-alive will not work**. On iOS 6–9 it would, but VoIP only resumes the app on socket activity or keep-alive and does not keep it running. **[inferred]**
- **setuid inside an app bundle on iOS 12.**
  - Stock iOS mounts `/private/var` `nosuid,nodev`. **[secondary: Black Hat EU-18 slides]** AppSync/Filza IPAs live under `/private/var/containers/Bundle/...`.
  - The Apple Wiki says setuid "will not work straight away" on jailbreakd-based jailbreaks (Electra/Chimera) without platformize + setuid-patch calls. **[secondary]**
  - ⇒ The sibling app's setuid pattern is **unverified on iOS 12/Amethyst** (Spike 10).
  - Old jailbreaks patched fstab so `/var` was suid-capable, which matches the sibling app working on old devices. **[inferred]**
  - Processes spawned by a sandboxed app inherit its sandbox, even with euid 0. **[inferred]**
- **Amethyst (iOS 12) is rootful.**
  - Install markers live on the system volume: `/.installed_amethyst`, `/etc/apt/sources.list.d/procursus.sources`, `/Library/dpkg`, `/usr/bin/apt-get`, `/usr/lib/base_hook.dylib`. There are no `/var/jb` strings in the installer. **[confirmed: amethyst `jailbreak/install.c`, `basebins/base_hook/src/loader.c`]**
  - The repo has `remount.c`, ships Procursus bootstraps (`bootstrap-1500/1600.tar.lzfse`) plus Sileo/Zebra, and checks for `org.coolstar.libhooker` during migration. **[confirmed]**
  - So tweaks go to `/Library/MobileSubstrate/DynamicLibraries`, which libhooker/TweakInject honours on rootful installs. **[inferred]**
  - Daemons go to `/Library/LaunchDaemons`. **[inferred]**
  - It is **semi-untethered**: "you won't remain jailbroken if your device reboots". Re-jailbreak through the app, or via Safari/TotallyNotSpyware on A10 or earlier with iOS 12.0–12.5.8. **[confirmed: ios.cfw.guide]**
  - Its injector skips binaries with `DISABLE_TWEAKS` set and has a path block list. **[confirmed: base_hook loader.c]**

### 6.2 Comparison

| | (a) Root LaunchDaemon | (b) Tweak in SpringBoard / backboardd | (c) UIKit app in background | (d) setuid helper spawned by app |
|---|---|---|---|---|
| **Inject touches** | 5/6: GSEvent to app ports only, without SpringBoard UI (needs a window-server-side helper) ⚠️ · 7–12: ✅ **if** the HID dispatch entitlement works from a daemon (TrollVNC proves it on 14+; **spike** for 7/8/12) | ✅ all versions: in the HID owner (SB ≤5, backboardd 6+), or SpringBoard on 11+ (ZXTouch) | ❌ sandboxed; suspended in background; no entitlement path | Same as (a), but sandbox inheritance may block it ❓ |
| **Buttons** | 5/6: `GSSendSystemEvent` from root ⚠️ [inferred]; 7+: HID, same entitlement question | ✅ | ❌ | as (a) |
| **Capture screen** (other doc) | ✅ IOSurface/IOMobileFramebuffer with entitlements [inferred] | ✅ (Veency hooks `IOMobileFramebufferSwapSetLayer` in-process) | ⚠️ only when foreground | as (a) |
| **Survives app kill** | ✅ independent of the app | ✅ | ❌ | ⚠️ only if it daemonizes (double-fork) |
| **Survives respring** | ✅ | ↻ reloaded with the host process (state lost, socket must restart) | ❌ | ⚠️ |
| **Survives reboot** | ✅ on untethered jailbreaks (5.1.1, 6.1.x, 7.x, 8.x [inferred]); on Amethyst only after re-jailbreak | same | ❌ | ❌ (needs the user to open the app) |
| **Crash impact** | Only the daemon; launchd `KeepAlive` restarts it | SpringBoard crash → respring, repeated → Safe Mode. **backboardd crash → whole UI restarts** | App only | Helper only |
| **Install via IPA** | ⚠️ the app's root helper must copy the plist to `/Library/LaunchDaemons` (root:wheel 0644) and `launchctl load` it | ⚠️ the root helper must copy dylib+plist into `/Library/MobileSubstrate/DynamicLibraries` and respring | ✅ | ✅ (existing pattern) |
| **Install via .deb** | ✅ standard (postinst `launchctl load`, prerm `unload`) | ✅ standard; depends on `mobilesubstrate` | n/a | n/a |
| **Uninstall** | .deb: clean. IPA: an orphaned daemon remains unless the app unloads it first | .deb: clean. IPA: orphaned dylib in every SpringBoard/backboardd launch | clean | clean |
| **Language** | C/ObjC preferred; Swift possible but must carry its runtime | **C/ObjC only.** Do not load Swift runtime dylibs into backboardd/SpringBoard on iOS 6–12 [inferred] | Swift | C |
| **iOS 12 path** | `/Library/LaunchDaemons` (rootful) | `/Library/MobileSubstrate/DynamicLibraries` (rootful) | — | `nosuid` risk on `/var` |

### 6.3 Recommendation

**Split the host into three pieces.**

1. **`mirrord`: root LaunchDaemon** (C/ObjC, `KeepAlive`, `RunAtLoad`, `ThrottleInterval` ≈ 5–10 s, `DISABLE_TWEAKS=1` in its environment as TrollVNC does).
   - Owns the network listener, pairing/auth, the session state machine, capture (per doc 01) and the auto-lock/idle policy. It restores any changed prefs on start.
   - On **iOS 7–12 it attempts HID dispatch itself**, signed via `ldid -S` with:
     - `com.apple.private.hid.client.event-dispatch`
     - `com.apple.private.hid.client.service-protected`
     - `com.apple.private.hid.client.event-monitor` (for sender-ID capture)
     - `com.apple.backboard.client`
     - `platform-application`
   - If Spike 1 passes on 7, 8 and 12, **no tweak is needed for input on 7+**.
2. **`MirrorInput.dylib`: minimal input agent** (C/ObjC, fewer than ~300 lines, no Swift, no hooks besides what is needed). It is only used where (1) cannot inject:
   - **iOS 5.1.1:** filter `com.apple.springboard`. Uses `CAWindowServer clientPortAtPosition:` + `GSSendEvent` for touches and `GSSendSystemEvent` for buttons.
   - **iOS 6:** filter `com.apple.backboardd`. Either the SimulateTouch technique (feed IOHID events to the saved `IOHIDEventSystemOpen` callback) or Veency's GS path.
   - **Fallback on 7–12** if Spike 1 fails: backboardd (or SpringBoard on 12, à la ZXTouch) + `IOHIDEventSystemClientDispatchEvent`.
   - It talks to `mirrord` over a localhost Unix socket or a CFMessagePort; RocketBootstrap is needed for Mach ports across the sandbox on 7+.
   - It must fail **closed**: if `mirrord` is absent, do nothing.
3. **`MirrorSB.dylib`: optional SpringBoard helper.** Provides the "being controlled" indicator (overlay window or libstatusbar), the consent alert, wake/unlock helpers, and `UIKeyboardImpl insertText:` forwarding. Text needs a sibling filter on `com.apple.UIKit`. All of this is optional polish.

**Packaging.**
- Ship the host as a **.deb** (Cydia/Sileo/Zebra) containing `mirrord`, the LaunchDaemon plist, the dylibs and the app.
- The IPA-only path is possible: reuse the "fix permissions" root helper as an **installer** that copies files to `/Library/...` and runs `launchctl load`. Its uninstall story is poor and it hits the `nosuid` risk on iOS 12, so treat it as secondary.
- On **Amethyst/iOS 12** use rootful paths. The daemon only starts after the user re-jailbreaks following a reboot; document this in the UI.

**Rejected options.**
- **(c) App-as-host:** suspended in the background, sandboxed, and VoIP is dead on the iOS 12 host for an iOS-15-SDK binary.
- **(d) setuid helper as the runtime:** no launchd supervision or reboot survival, and an uncertain sandbox and `nosuid` situation.

---

## 7. Q6 — Screen state control

**Waking the display.**
- Injecting a Home (Menu) or Power press wakes the screen on all versions. **[inferred]** Power toggles, so check the screen state first.
- iOS 7+ in SpringBoard: `[[SBBacklightController sharedInstance] turnOnScreenFullyWithBacklightSource:0]` works **only inside SpringBoard**. **[secondary: SO q21706050 snippet; Ultrasound Headers.h]**
- A touch on a dark screen does not wake the device. **[inferred]**

**Preventing auto-lock during a session.**
- **Periodic harmless HID events.** TrollVNC's `KeepAliveSec` "sends dummy key events to prevent sleep while clients are connected". **[confirmed: TrollVNC README, iOS 14+]** This is cross-version and needs no SpringBoard code. Pick a no-op usage, which needs a spike.
- **In SpringBoard:** `SBBacklightController setIdleTimerDisabled:forReason:` (theos headers; version range **[unknown]**), or `preventIdleSleep` (Ultrasound headers), or SpringBoard `clearIdleTimer` / `resetIdleTimerAndUndim:`. **[secondary]**
- **Changing the `SBAutoLockTime` pref** (`com.apple.springboard.plist`) is possible but risky: a crash leaves auto-lock off. `mirrord` must restore it on start. **[inferred]**

**Unlocking a passcode-locked device remotely.**
- Inject the same gestures a human would: a slide-to-unlock drag on 5/6, a swipe on 7–9, and Home on 10+, then **taps on the keypad**. These are ordinary SpringBoard touches routed by backboardd, so they should work. **[inferred, Spike 13]**
- Touch ID can't be injected. **[inferred]**
- `SBLockScreenManager unlockUIFromSource:withOptions:` (iOS 7+) dismisses the lock UI but is not a passcode bypass. **[inferred from header]**
- Security: the passcode then travels over the network, so the session transport must be encrypted and the UI should warn. **[inferred]**

**"Being controlled" indicator.**
- **Accept prompt:** Veency pattern, an `SBAlertItem` subclass or `CFUserNotificationCreate` fallback naming the client host. **[confirmed]** CFUserNotification can be shown by a root daemon with no tweak. **[inferred]**
- **Persistent:**
  - libstatusbar `LSStatusBarItem initWithIdentifier:alignment:` (Veency uses it on firmware ≥ 4). Availability on 9–12 is **[unknown]**.
  - Robust option: a SpringBoard tweak adds a small borderless `UIWindow` at a high `windowLevel` (red dot or border). It will appear in the captured frames, which is arguably desirable. **[inferred]**

---

## 8. Q7 — Latency & gesture fidelity

**Rates used in practice.**
- TrollVNC moves every **16 ms** (~60 Hz), lifts taps after **50 ms**, uses **150 ms** between multi-taps and **2 s** for long-press. **[confirmed]** The Lessica EventGenerator uses the same constants. **[confirmed]**
- Neither publishes a maximum rate. Expect 60–120 Hz to be fine; measure backboardd CPU at 120 Hz. **[inferred]**

**Momentum scrolling.** UIScrollView derives velocity from the timestamps of the last few moves. Send moves at a steady ~60 Hz with real `mach_absolute_time()` timestamps, and send "up" immediately after the last move with no pause. Otherwise flings die. **[inferred]**

**Edge gestures** (Notification Center pull-down, Control Center swipe-up, iPad 4-finger multitasking).
- These are recognized by SpringBoard from the same digitizer stream, so properly-formed hand/finger events starting at the bezel should trigger them. **[inferred]**
- TrollVNC's `IsDisplayIntegrated`/`IsBuiltIn` flags and ZXTouch's real-sender-ID capture hint that system gestures may check event provenance. Spike 7.

**Network side.** Coalesce move events on the client to ≤ 60 Hz but **never drop down/up**. Timestamp on the host at dispatch time, not with client timestamps. **[inferred]**

---

## 9. Prior-art table

| Project | License | iOS versions | Technique | Link | Needs security scan before use |
|---|---|---|---|---|---|
| Veency (saurik) | AGPL-3.0 | ~2–9 official (deps cover <3, ≥3, ≥4, ≥6, ≥7) | MobileSubstrate tweak filtered on IOMobileFramebuffer (SB ≤5, backboardd 6+). GSEvent ≤6, IOHID ≥7 (CF ≥ 800). libstatusbar indicator, accept alert | git.saurik.com/veency.git · mirror github.com/nunsie/veency2 (iOS 11 port) | yes |
| SimulateTouch + `stouch` (iolate) | MIT | 6–7 | backboardd tweak; IOHID digitizer (multi-touch, swipe) + Menu/Power; RocketBootstrap CFMessagePort `kr.iolate.simulatetouch`; CLI client | github.com/iolate/SimulateTouch (mirror gitee.com/kasumar/SimulateTouch) | yes |
| IOS13-SimulateTouch / ZXTouch | GPL-3.0 | 11–14 | SpringBoard tweak; `IOHIDEventSystemClientDispatchEvent` with real-digitizer sender ID; TCP :6000; `UIKeyboardImpl insertText:` via app tweak; Python client | github.com/xuan32546/IOS13-SimulateTouch | yes |
| zxtouchrootless | GPL-3.0 | 15–18 (rootless/roothide) | Same as ZXTouch | github.com/itzzace/zxtouchrootless | yes |
| TrollVNC | GPL-2.0 | 14+ (`firmware (>= 14.0)`) | Standalone LaunchDaemon (user `mobile`) + private HID/backboard entitlements; `STHIDEventGenerator`; clipboard sync; keep-alive dummy keys | github.com/OwnGoalStudio/TrollVNC | yes |
| Activator (libactivator) | [unknown] | 3–~12 | SpringBoard tweak; `GSSendSystemEvent` Menu/Lock; SpringBoard method calls; `activator send` CLI | github.com/rpetrich/libactivator | yes |
| iceNuts/TouchTest | GPL (Veency-derived) | 5 | Virtual click/drag demo | github.com/iceNuts/TouchTest | yes |
| KIF IOHIDEvent additions | Apache-2.0 [inferred] | in-app only | IOHIDEvent attached to UIEvent in-process | github.com/kif-framework/KIF | yes |
| PTFakeTouch | not stated (archived Dec 2025) | in-app only | "Additions are from KIF" | github.com/xuanxt/PTFakeTouch | yes |
| Lessica EventGenerator gist (Swift) | none stated | in-app only | `_enqueueHIDEvent:` + `BKSHIDEventSetDigitizerInfo` | gist.github.com/Lessica/5971f3cae4722dcbbe4f2c5837a3e362 | yes |
| AutoTouch | proprietary | "all jailbreakable" (vendor); iOS 12 per release notes | Closed source, record/playback, Lua | docs.autotouch.net | n/a (cannot audit) |
| KennyTM private-framework headers | BSD | iOS 3–4 era | GSEvent.h structs/enums | github.com/kennytm/iphone-private-frameworks | yes (headers only, low risk) |
| WebKit HIDEventGenerator | BSD/LGPL (WebKit) | iOS 9+ test runner | IOHID digitizer generation reference | webkit.googlesource.com/WebKit (Tools/WebKitTestRunner/ios/HIDEventGenerator.mm) | yes |

---

## 10. Spikes to run on-device

| # | Device(s) | Experiment | Observe | Pass / fail |
|---|---|---|---|---|
| 1 | 5 (iOS 7), mini (8), 5s (12) | Root CLI `hidtest`, `ldid -S` with the §6.3 entitlements, sends consumer Menu down/up via `IOHIDEventSystemClientDispatchEvent`. Repeat **without** entitlements and as `mobile` vs root | Home screen appears? | Pass: home press works from a plain daemon → no tweak needed for input on that version. Fail → backboardd/SB agent |
| 2 | same | Same CLI sends a hand+finger tap on a SpringBoard icon, inside an app, on a UIAlertView and on the keyboard. Sender ID variants: 0, `0xDEFACEDBEEFFECE5`, captured real ID | Which variants register; are gestures (tap vs scroll) recognized? | Pass: tap lands in all four targets with at least one sender variant |
| 3 | 4S (6.1.3) | backboardd agent: (A) SimulateTouch-style callback feed; (B) GSEvent `clientPortAtPosition:` path | Taps on SB, app, alert, keyboard, lock slider | Pass: either path reaches all targets |
| 4 | iPhone 4 / 5.1.1 (emulator) | SpringBoard agent: `GSSendEvent` to `clientPortAtPosition:`. Also an external daemon `GSSendEvent` to `GSCopyPurpleNamedPort(frontmost)`. Dump a real GSEvent (hook `GSSendEvent`) to learn the 5.1.1 struct layout | Struct layout matches header? Taps land? Emulator HID quirks? | Pass: tap + drag inside app and on home screen |
| 5 | all | Buttons: Home, double Home (gaps 80/150/250 ms), Power short and long, Vol ±, GS 1006/1008 on 5/6 | Switcher opens; sleep/wake; volume HUD | Pass: each action triggers the expected UI |
| 6 | all | Text: (A) HID page-7 "Hello", (B) `insertText:` via UIKit tweak, (C) pasteboard + paste. Fields: Notes, Safari URL bar, passcode field | Text appears; soft keyboard stays/hides; emoji/accents | Pass: B works everywhere; record A's caveats |
| 7 | 5 (7), mini (8), 5s (12) | Edge gestures: NC pull-down, CC swipe-up, iPad 4-finger swipe; momentum fling in Settings | Gesture triggers; fling continues after lift | Pass: all trigger with the chosen sender/flags |
| 8 | 4S, 5s | Rate test: 1,000 moves at 60/120/240 Hz | backboardd CPU; dropped/laggy events; end-to-end latency (client→tap) | Pass: 120 Hz sustained with no visible lag |
| 9 | all | Lifecycle: `kill -9 mirrord` (KeepAlive restart time), respring, reboot (untethered vs Amethyst), deliberate crash in the agent (null deref behind a debug flag) | Recovery time; Safe Mode behaviour for SB vs backboardd crash | Pass: daemon back < 10 s; agent crash does not brick the device |
| 10 | 5s (12, Amethyst), 4S (6) | IPA via AppSync: helper `chown root:wheel; chmod 4755`, run from app; print `geteuid()`, `sandbox_check`, and try writing `/Library/LaunchDaemons` + `launchctl load` | Is setuid honoured on `/var`? Is the helper sandboxed? | Pass: euid 0 and unsandboxed. Fail → .deb-only host on that version |
| 11 | all | Indicator: libstatusbar availability; SB overlay `UIWindow` at a high level; CFUserNotification consent from the daemon | Visible over apps, lock screen and alerts? | Pass: at least one method on every version |
| 12 | all | Auto-lock: dummy HID event every 30 s vs `setIdleTimerDisabled:forReason:` | Screen stays on for 10 min; restored after session | Pass |
| 13 | 4S, 5, 5s | Passcode lock: wake → slide/swipe → keypad taps | Device unlocks | Pass |
| 14 | all (incl. iPad landscape) | Coordinate mapping: tap the 4 corners + centre in portrait/landscape apps; Retina vs non-Retina | Hit error ≤ 2 pt | Pass |

---

## 11. Sources

**Primary: source code read**
- Veency `Tweak.mm`, `control`, `Veency.plist` (AGPL), via mirror: https://github.com/nunsie/veency2 (original https://git.saurik.com/veency.git, which returned 503 during research)
- SimulateTouch README, `SimulateTouch.mm`, `SimulateTouch.plist`, LICENSE (MIT): https://github.com/iolate/SimulateTouch
- IOS13-SimulateTouch / ZXTouch README, `appdelegate/UIKeyboard.xm`, `layout/entitlements.plist`, `pccontrol/pccontrol.plist`: https://github.com/xuan32546/IOS13-SimulateTouch
- zxtouchrootless README, `pccontrol/Touch.xm`, `pccontrol/UIKeyboard.xm`: https://github.com/itzzace/zxtouchrootless
- TrollVNC README, `src/STHIDEventGenerator.mm`, `app/TrollVNC/TrollVNC/TrollVNC.entitlements`, `layout/Library/LaunchDaemons/com.82flex.trollvnc.plist`, `layout/DEBIAN/control`, `Makefile`: https://github.com/OwnGoalStudio/TrollVNC
- libactivator `LASimpleListener.x`: https://github.com/rpetrich/libactivator
- KennyTM GSEvent.h: https://github.com/kennytm/iphone-private-frameworks/blob/master/GraphicsServices/GSEvent.h
- theos/headers `SpringBoard/SBLockScreenManager.h`, `SBBacklightController.h`: https://github.com/theos/headers
- Amethyst README, `jailbreak/install.c`, `basebins/base_hook/src/loader.c`, repo tree: https://github.com/staturnzz/amethyst
- Lessica-derived EventGenerator gist: https://gist.github.com/Bios597407/c144a73d75b1c770c3361b249d21dc1a
- PTFakeTouch README: https://github.com/xuanxt/PTFakeTouch (redirected from Ret70/PTFakeTouch)

**Apple**
- QA1938 "iOS 10 and the Legacy VoIP Architecture": https://developer.apple.com/library/archive/qa/qa1938/_index.html
- `setKeepAliveTimeout(_:handler:)`: https://developer.apple.com/documentation/uikit/uiapplication/setkeepalivetimeout(_:handler:)
- IOHIDFamily IOHIDEventSystemMonitor entitlements: https://opensource.apple.com/source/IOHIDFamily/IOHIDFamily-700/tools/IOHIDEventSystemMonitor-Entitlements.plist.auto.html and the …-1446.61.2 version
- IOHIDFamily `HIDEventSystemClient.h` (client types / entitlements): https://opensource.apple.com/source/IOHIDFamily/IOHIDFamily-1633.81.2/HID/HIDEventSystemClient.h.auto.html

**Secondary**
- Installing Amethyst: https://ios.cfw.guide/installing-amethyst/ · AppleDB: https://appledb.dev/jailbreak/Amethyst.html
- SO "GSSendEvent inject touch event" q16160589, "send a global touch event on iOS 6" q15701155, "inject system wide touch events on iOS7" q19471572, "iOS7/8 send touch events on non-jailbroken" q26916379, "how to unlock iOS screen programmatically" q21706050. Read via search snippets/kiwix mirrors; stackoverflow.com itself was not fetchable.
- Substrate Safe Mode source notes: https://git.saurik.com/safemode-ios.git (search snippets)
- Apple Wiki Dev:Backboardd and Dev:Running_as_root (search snippets; the site returned 403 to direct fetch)
- Black Hat EU-18 APFS on iOS slides (`/private/var` nosuid): https://i.blackhat.com/eu-18/Thu-Dec-6/eu-18-Bai-The-Last-Line-Of-Defense-Understanding-And-Attacking-Apple-File-System-On-IOS.pdf
- vphone-cli HID write-up: https://instagit.com/Lakr233/vphone-cli/vphone-cli-hid-injection-guest-daemon/
- ActivatorScripting guide (`activator send`): https://uithub.com/FishPhd/ActivatorScripting
- Background task 600 s → 180 s: O'Reilly iOS 6/7 Programming Cookbook ch. "Completing a Long-Running Task in the Background"; Apple forums thread 85066
- Ultrasound `Headers.h` (SBBacklightController): https://www.github.com/aydenp/Ultrasound/blob/master/Headers.h

**Not reachable during research (gaps)**
- iphonedevwiki.net (redirects off-site; its successor theapplewiki.com returns 403)
- git.saurik.com (503)
- web.archive.org and stackoverflow.com (blocked for the fetcher)
- developer.limneos.net (bot check)
- These would have helped with exact per-version SpringBoard selectors, GSEvent 5.x layouts, and the Veency iOS 7 commit history.
