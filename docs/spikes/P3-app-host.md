# Phase 3: the app on both phones (kill switch, client, host)

> Date: 2026-11-24 · Devices: iPhone 4S iOS 6.1.3 (Wi-Fi), iPhone 5s iOS 12.4.8 checkra1n (USB)
> · Builds: `./build.sh native host` + `./build.sh app full|client` on SERV2.
> Screenshots: `lab/out/` (`g*`, `h*`, `i*`, `k*`, `m*`, `n*`, `p*`, `q*`, `r*`, `s*`, `t*`).

## Verdict

| Check | 4S / iOS 6 | 5s / iOS 12 |
|---|---|---|
| App launches (full + client-only IPA) | ✅ | ✅ (installed with `lab/ipainst`, AppSync) |
| "Set up host engine" result | ✅ job activates after **one restart** (measured: real reboot) | ✅ **immediate** (entitlement, see §2) |
| Host ON from the app toggle | ✅ | ✅ |
| Host OFF from the app toggle, verified | ✅ `process=0 flag=0 port=0 api=0` in 0.3 s | ✅ same, including from inside a live session |
| Job survives OFF, idle (`- 0` in `launchctl list`) | ✅ | ✅ |
| After a reboot: job loaded, flag down, nothing listening | ✅ (4S rebooted once) | not tested (semi-tethered; reboot would drop the jailbreak) |
| Client: Bonjour discovery → PIN pairing → live view → touch + Home → saved host → trusted reconnect | ✅ 4S app → 5s host | ✅ 5s app → 4S host |
| Audit log on the host records each session (`via=pin`, `via=trusted`) | ✅ | ✅ |
| 1 h ASan/UBSan fuzz of `libmirror` (`build/fuzz 3600`) | 2875 rounds, no crash (macOS) | — |

Device actions: **1 reboot of the 4S** (p0sixspwn untether, came back in ~50 s) and **1 respring
of the 5s** (to load the updated agent, §5). No update alert was touched.

## 1. The app container sandbox is applied by path, on both iOS 6 and iOS 12

The first design loaded the launchd job from `mirrorctl` at "Set up" time. From the app it
silently failed, and **it also failed when root ran the bundle's `mirrorctl` over SSH**:
`launchctl list <label>` → rc 1 although the job was loaded. Copying the *same binary* to
`/usr/local/mirror-test/` and running it from there → `ok installed and active`.

So the kernel puts any executable launched from an app container (`/var/mobile/Applications/…`
on 6, `/var/containers/Bundle/…` on 12) in the container sandbox at exec, whoever launches
it. Consequences:
- From the bundle, `mirrorctl` can write root files (setuid works) but **can't see or load
  launchd jobs**. That's why the kill switch became a **permanent job gated by PathState flags**
  (D-21) that only needs to be loaded once.
- `mirrord` runs from a hash-verified copy in `/usr/local/libexec/mirror/` (outside any container).

### Boot marker (how the sandboxed side knows the job is loaded)
`RunAtLoad` is now `true`. At every load/boot launchd starts `mirrord` once. Before it opens
anything, `mirrord` writes `DATA/job.boot` = `kern.boottime` and exits if no flag is up. It
also exits, lowering the flags, if the recorded app bundle is gone. `mirrorctl`'s
`job_active()` = `launchctl list` works **or** the marker equals the current boot time.
`status` prints `job=active|installed|none`. The app shows "Host engine set up ✓" or "Set up ·
restart once".

Measured on the 4S after a real reboot: `- 0 rousseaddict.mirror.mirrord`, `job.boot` =
`kern.boottime` (1795559061), log `job loaded (boot …), host flag down: idle`, no listener;
the bundle `mirrorctl` reports `job=active`; the app's toggle turns the host on with the same
identity.

`mirrorctl install` also retries `launchctl load` (×4, 1 s apart) and skips it when the plist is
unchanged and the job is active.

## 2. iOS 12: `no-sandbox` entitlement for the helper and the app

On the 5s the app couldn't run its own `mirrorctl` at all ("Host engine not set up" while the
host was running). The container sandbox blocks `posix_spawn` and hides launchd.

Re-signing (`ldid -S`, copy then rename, never in place) with
`com.apple.private.security.no-sandbox` (+ `no-container` for the helper):
- bundle `mirrorctl` sees the job (`job=active` with the marker moved away) and finds the
  daemon's real pid;
- `mirrorctl install` from the bundle loads the job directly (**no restart on iOS 12**);
- the app can spawn `mirrorctl` and the Host tab works.

Now in the build: `host/layout/mirrorctl.entitlements` (no-container + no-sandbox) and
`host/layout/app.entitlements` (no-sandbox, **full flavour only**). checkra1n honours them; iOS 6
ignores them (verified: bundle `mirrorctl` still can't list jobs → the marker path is used).

Side effect: on iOS 12 a `no-sandbox` app has `HOME=/var/mobile` (no data container), so
the full flavour's client state lives in `/var/mobile/Library/MirrorClient` and the breadcrumbs
in `/var/mobile/Documents/mirror-launch.log`. The client-only flavour keeps its container, so
the two flavours don't share saved hosts on iOS 12 (Q23).

## 3. iOS 12 UISwitch fires `.valueChanged` on programmatic `isOn` → host turned itself OFF

Symptom: on the 5s, opening "This device" while the host was ON ended the remote session. The
5s host log showed `shutting down` with no self-check reason, and the flag had been removed
0.1 s before. App breadcrumbs (timestamps + call stack):

```
17:47:50.120 toggleHost isOn=true  running=true tracking=false inWindow=false
  … UIKitCore … ← HostVC.tableView(_:cellForRowAt:)          ← `onSwitch.isOn = st.running`
17:47:50.126 toggleHost isOn=false running=true …
  … UIKitCore … ← HostVC.toggleHost                          ← its own `onSwitch.isOn = false`
17:47:51.441 ctl off rc=0 ok off verified …
```

On iOS 12, assigning `UISwitch.isOn` while the switch is outside a window sends
`.valueChanged`, **re-entrantly from inside the action too**. iOS 6 doesn't. The first spurious
event took the ON branch (which resets the switch), and that reset fired the OFF branch. So on
iOS 12 every ON was followed by an OFF as soon as the tab refreshed. Fix: all code-driven
changes go through `setSwitch()`, which sets an `applying` flag that the actions ignore. Verified
afterwards: one real tap = exactly one `toggleHost`; the host stays ON across refreshes.

## 4. `vtool … 6.0 6.0` on the fat app binary put iOS 12 in legacy-UI mode

Symptom: on iOS 12 the switches were invisible (though tappable), and the bars were black. A
debug crumb showed the switch was in the window and visible, but **79×27** (the iOS 6 size).
`otool -l`: both slices had `LC_VERSION_MIN_IPHONEOS version 6.0 sdk 6.0`. The second vtool
number is the **SDK** version, and UIKit keys its compatibility mode on it. An arm64 app
"linked against SDK 6" can't exist normally, so iOS 12 ran unmaintained legacy paths.

Fix (`scripts/build-app.sh`): `lipo -thin armv7` → vtool 6.0/6.0 → `lipo -replace`. arm64 keeps
`min 7.0 / sdk 15.2`, so 64-bit devices get modern UIKit (native 51×31 switches, iOS 12
bars, untruncated labels). armv7 devices on iOS 7–10 keep the iOS 6 look, as the sibling apps
do. `ViewerVC` sets `edgesForExtendedLayout = []` behind a `responds(to:)` check, so the
picture isn't under the bars.

## 5. Session start pressed Home on iOS 12 (threw the user out of their app)

`mirrord` sends `in_wake()` at every session start. On iOS 12 that's the agent's `w`, which was
an unconditional Home press: an unlocked device always jumped to the home screen. One of my
lab taps then opened Notes. I pressed Home straight away and didn't read it.
Agent fix: `w` presses Home only if `SBBacklightController.screenIsOn` ≠ 1; `u` (the viewer's
Unlock) wakes only if off and dismisses the cover sheet only if `SBLockScreenManager.isUILocked`
≠ 0. Both are read on SpringBoard's main queue, with -1 when the class is missing. Measured
after one respring: screen off + session → lock screen; `u` → home screen without an extra Home;
app in front + session → the app stays in front.

## 6. Other findings
- **Bonjour reports the same service twice** at times (both phones), so the app now shows one
  row per name and keeps the duplicates to promote one if the shown copy is removed.
- **`lab/ipainst`** (≈40 lines, ours): `LSApplicationWorkspace installApplication:withOptions:`
  with `com.apple.private.mobileinstall.allowedSPI`. It works with AppSync Unified on the 5s.
  **installd deletes the source `.ipa`** after installing.
- `uiopen <bundle-id>` launches the app on the 5s. (Early on, the app was then pushed to the
  background by the session-start Home press of §5.)
- **`lab/agentdrv`**: listens on the agent port with its own token, so the SpringBoard agent
  can tap the 5s while the host is OFF (used to press the app's own toggle). It refuses to run
  while `mirrord` holds the port.
- `mirror-cli` on the 5s pairs with its own host over 127.0.0.1. `pair-open` is refused while
  another session is active (`err locked: a remote session is active`), as designed.
- The kill switch from inside a live session works on iOS 12: the client tapped OFF on the
  host's screen, the session ended, and OFF was verified.

## Left on the devices
- **4S:** full app (latest), job loaded and idle, host OFF, agent none (iOS 6). Lab dir
  `/var/tmp/mirror-lab` (cleared at reboot).
- **5s:** full app (latest), job loaded and idle, host OFF, `MirrorInput` agent (new version)
  in SpringBoard. It's inert while no `mirrord` token exists. Lab dir `/usr/local/mirror-lab`.
- To remove the host side completely: "This device → Uninstall host engine" (or `mirrorctl
  uninstall` + `launchctl unload` over SSH), then delete the app.
