# DEV-0 — Device reconnaissance (read-only)

> Date: 2026-11-24 · Script: [`DEV-0-recon.sh`](DEV-0-recon.sh) (read-only: `id`, `sysctl`,
> `mount`, `command -v`, `ls`, `dpkg -l`; nothing installed or written on the device).
> Run from the Mac: `sshpass -p <root pw> ssh root@<ip> 'sh -s' < DEV-0-recon.sh`
> (run it through `bash`: zsh doesn't word-split an `$OPTS` string).

## iPhone 4S — `root@192.168.0.40` — ✅ done

The first attempt found port 22 closed; a few seconds later, after a ping, it answered. The
phone's Wi-Fi sleeps when the phone is idle, so **wake it (ping, or turn the screen on) before
SSH.**

| Item | Result |
|---|---|
| Model / OS | `iPhone4,1`, iOS **6.1.3** (10B329), Darwin 13.0.0 |
| Mounts | `/` hfs (no nosuid); **`/private/var` hfs `local, journaled, noatime, protect` → no `nosuid`** |
| launchd tooling | `/bin/launchctl` (old launchd: `load`, `unload`, `list`, `bslist`, `bstree`…; no `bootout`/`kickstart`) |
| Tools present | `ldid`, `uiopen`, `uicache`, `switch` (Flipswitch CLI), `ipainstaller`, `appinst`, `dpkg`, `ps`, `killall`, `plutil`, `sbreload`, `ldrestart`, `su` |
| Tools absent | `activator`, `apt`, `sudo`, `codesign`, `jtool` |
| Packages | mobilesubstrate 0.9.6301, substrate safemode 0.9.6001, rocketbootstrap 1.0.10~beta1, libstatusbar 0.9.9.0-1, flipswitch 1.0.16, AppSync Unified 104.0, appinst 1.1.4, ldid 1.2.1, uikittools 1.1.12, openssh 6.7p1 |
| Third-party LaunchDaemons | AppSync inject, BTstack, a scheduler, `com.openssh.sshd`, rocketbootstrapd, Cydia startup |
| Substrate | `CydiaSubstrate.framework` + `/Library/MobileSubstrate/DynamicLibraries` (26 dylibs) |
| App roots | `/Applications` (system apps), `/var/mobile/Applications` (AppSync/IPA installs) |
| Frameworks | IOSurface (**private**) ✅ · IOMobileFramebuffer ✅ · **IOSurfaceAccelerator.framework ❌ (not a separate framework on 6.1.3)** · **MediaRemote ✅** · GraphicsServices ✅ · BackBoardServices ✅ · **AXRuntime ✅** · **VideoToolbox (public path, private API) ✅** |
| Processes | `SpringBoard` and `/usr/libexec/backboardd` both present (iOS 6 split confirmed) |

### What this settles or changes
- **Setuid inside the app bundle works on iOS 6** (`/private/var` isn't `nosuid`). That's
  consistent with vpnold's setuid `ovpnroot` in production. So a **single-IPA host install is
  viable on iOS 6** (PKG-2 for the 4S: mount side ✅; the sandbox side is already proven by vpnold).
- **Flipswitch CLI is already there** → the toggle bridge (ADP-1) works on the 4S without new
  packages. **Activator is not installed**, so the Activator bridge would add a dependency.
  Prefer direct GSEvent/HID button injection for Home/Lock and use Activator only if present.
- **libstatusbar 0.9.9 is installed** → the "being controlled" status-bar indicator (PKG-4) is
  a cheap first option on iOS 6.
- **RocketBootstrap is installed** → agent ⇄ daemon Mach IPC is possible on 6 if needed.
- **MediaRemote.framework exists on iOS 6** (research/04 had it as unknown on 5.1/6). Its
  function set still needs `dlsym` (CAP-1/ADP-3).
- **IOSurfaceAccelerator isn't a separate framework on 6.1.3.** The accelerator calls may live in
  another image (IOSurface/IOKit) or not exist. CAP-1 must `dlsym` across loaded images. The
  iOS 6 capture path stays CARS-first (shot6 pattern), which doesn't need it.
- **AXRuntime exists on iOS 6** → the system-wide accessibility route (04/S8) is worth probing
  on 6 too, not only 7+.
- `ldid` is on-device: entitlements can be (re)signed on the phone itself if needed.

## iPhone 5s — ✅ done over USB (later on 2026-11-24)
- Over Wi-Fi (`192.168.0.59`) there's no SSH: port 22 is closed. The user then connected it by
  **USB**: `iproxy 2222:44` reaches checkra1n's **dropbear on device port 44**.
- It's **iOS 12.4.8 with checkra1n** (not 12.5.8/Amethyst as `ios12-revival` assumed).
- Full results, and the other iOS 12 spikes run the same session:
  **[IOS12-5s.md](IOS12-5s.md)**. Highlights:
  - `/private/var` and `/` are mounted `nosuid`, but setuid still works.
  - **No exec from `/private/var/tmp`.**
  - launchd 2.
  - No Flipswitch or Activator.
  - The sibling IPAs are already installed.
