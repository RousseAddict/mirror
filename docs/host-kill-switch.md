# Host kill switch: design

> Date: 2026-11-24 · Status: **implemented and measured on iOS 6 (4S) and iOS 12 (5s)**
> ([spikes/P3-app-host.md](spikes/P3-app-host.md)) · Decisions: D-15 (requirement), D-21
> (mechanism), D-22 (iOS 12 entitlements)
>
> **Requirement (user):** "a setting that disables the server and acts as a kill switch in the
> app, so that we can easily make sure the service running in the background is disabled when
> the toggle is off."

---

## 1. What "off" must mean

When the **Host** toggle is off, *all* of these hold, and the app **shows that it checked them**:

| # | Guarantee | How it's checked |
|---|---|---|
| G1 | No `mirrord` process exists | `mirrorctl status` → `running=0` (process scan by path; API port as fallback inside the iOS 6 sandbox) |
| G2 | Nothing will start it: **both PathState flags are absent**, so launchd keeps the (permanent) job idle | `mirrorctl status` → `flag=none` |
| G3 | It doesn't come back after a reboot | the session flag lives in `/var/run` (cleared at boot); the persist flag only exists with "Keep on after restart" |
| G4 | Nothing listens | `mirrorctl off` checks ports 5959/5960; **the app re-checks them itself** (`mb_port_open`) |
| G5 | Not discoverable | `mirrord` unregisters Bonjour on its way out |
| G6 | No injected code acts | The agent (SpringBoard input role on iOS ≥ 7, text role in every UIKit app) is passive: it only connects **out** to `mirrord`'s loopback ports, which exist only while `mirrord` runs; it never listens |

The app line: **"Host OFF ✓ verified 17:55"** with "No process · flag down · port closed".
If a check fails it says "⚠️ NOT verified OFF: use Force stop".

---

## 2. Mechanism (as built)

### 2.1 Pieces
- `mirrord`: the host daemon (C/ObjC). In the bundle, and as a **hash-verified copy in
  `/usr/local/libexec/mirror/mirrord`**, which is what launchd runs (outside any container
  sandbox).
- **`mirrorctl`**: setuid-root C helper with fixed verbs: `install`, `on [--persist]`, `off`,
  `status`, `api <cmd>`, `token`, `uninstall`, `agent-install|agent-remove`, `respring`. It
  ignores the environment. `mirrord`'s SHA-256 is compiled into it.
- **One permanent launchd job** `/Library/LaunchDaemons/rousseaddict.mirror.mirrord.plist`:
  `RunAtLoad true`, `KeepAlive.PathState` = { `/var/run/mirror/enabled`: true,
  `/var/root/Library/MirrorHost/persist`: true }, `ThrottleInterval 3`, `DISABLE_TWEAKS=1`.
- iOS 12 only: `MirrorInput.dylib` (SpringBoard agent, D-19).

### 2.2 Why a permanent, flag-gated job
Executables in an app container are sandboxed **by path** at exec on iOS 6 and 12, even when
root starts them over SSH. From there `launchctl list/load` don't see launchd's jobs
(spikes/P3-app-host.md §1). So the app can't load or unload jobs per toggle. Instead, the job is
loaded **once**, and ON/OFF only raise or lower files that the helper *can* write:

| | Loads the job | Result of "Set up host engine" |
|---|---|---|
| iOS 6 | at the next boot (launchd reads `/Library/LaunchDaemons`), or SSH/postinst `launchctl load` | "Set up · restart once" → after one restart, "set up ✓" |
| iOS 12 | `mirrorctl install` itself: the helper and app carry `com.apple.private.security.no-sandbox` (D-22) | "set up ✓" immediately |

**Boot marker:** at every load `mirrord` runs once (RunAtLoad). It writes `job.boot` =
`kern.boottime`, then exits before opening anything if no flag is up (or if the app bundle is
gone, lowering the flags). `mirrorctl` treats the job as `active` if `launchctl list` sees it
**or** the marker matches this boot. So even the sandboxed iOS 6 helper knows whether the
toggle will work.

### 2.3 `mirrorctl install` ("Set up host engine", once per app install)
`chown/chmod` by `su` over a pty (root password), then: verify and copy `mirrord` →
`/usr/local/libexec/mirror/` (unlink first: never overwrite a signed Mach-O in place), record
the bundle path, write the plist. If the plist is unchanged and the job is active, stop there.
Otherwise load it, retrying ×4.

### 2.4 `mirrorctl on`
Re-verify the hash and copy, create `/var/run/mirror/enabled` (plus `persist` with "Keep on
after restart"), then wait ≤ 8 s for ports 5960 and 5959. If they don't come up, lower the flags
and report "restart once" (job not active) or "see mirrord.log" (job active).

### 2.5 `mirrorctl off` (the toggle; one tap, never asks anything, never blocks)
1. Unlink both flags, so launchd stops considering the job.
2. Local API `shutdown` (connect timeout 1.5 s): BYE to clients, Bonjour goodbye, close
   listeners, delete the control and agent tokens. Wait ≤ 3 s for the ports, only if it replied.
3. SIGKILL any straggler: by process scan, or by `mirrord.pid` where the sandbox hides the
   process list (iOS 6). If it still lives, raise `/var/run/mirror/reap`: the **reaper** job
   (`rousseaddict.mirror.reaper`, `mirrord --reap`, run unsandboxed by launchd) SIGKILLs every
   mirrord and lowers the flags. Waits are time-boxed (≤ 4 s).
4. Verify and print `ok off verified process= flag= port= api=`. Port probes use a 400 ms
   connect timeout, and **no answer counts as open** (a hung daemon is not "off").
   Measured with a frozen daemon (KS-4): 4–5 s to `ok off verified` on the 4S.

The app then runs its own port check and `status` (G1, G2, G4).

### 2.6 Daemon self-protection
Every second `mirrord` checks that a flag still exists and that the app bundle's `mirrord`
still exists. Two misses → stop. If the bundle is gone: when `bundle.path` now names another
existing bundle (app updated and set up again), it exits **keeping** the flags so launchd starts
the new binary (D-28); otherwise (app deleted, or updated without setup) it lowers the flags.
The same checks run at start, before any socket opens. Measured: delete while ON → stopped 2 s
later (KS-5); update + immediate setup + ON → "handing over", still ON.

### 2.7 Force stop and removal
- **Force stop** (root password, independent of every mirror binary): `launchctl unload` +
  `remove`, delete the plist(s), `killall -9 mirrord`.
- **Remove host engine**: `off`, then `mirrorctl uninstall` (unload where allowed, delete the
  plist, daemon copy, marker and agent). The host identity, trusted list and audit log stay in
  `/var/root/Library/MirrorHost`, so a re-setup keeps pairings. On iOS 6 a job launchd still
  holds disappears at the next boot and can't start meanwhile (no daemon).

---

## 3. UI

- **"This device" tab → "Allow control of this device"**: the master toggle, **default OFF**
  (no Settings bundle in v1). Code-driven updates of the switch go through `setSwitch()`,
  because iOS 12 fires `.valueChanged` on programmatic `isOn` (KS-8).
- **Turning ON** needs a local tap and confirmation ("Paired devices will be able to see and
  control this iPhone"). It can't be turned on remotely: while it's off there's no daemon to
  talk to.
- **Turning OFF** is immediate. There's no password or confirmation, it ends any session, and
  it works even if `mirrord` is frozen (`mirrorctl` SIGKILLs it). A remote controller can also
  tap it through the session (measured on iOS 12): the host stops and the session ends.
- **Below the toggle:** the state line ("ON · waiting / N session(s)" with host ID, key and
  agent state, or the OFF verification line of §1). Setup row: "Host engine set up ✓", or
  "Set up · restart once" while the job isn't active yet (iOS 6 first setup).
- **Options:**
  - "Keep host on after restart" (default off).
  - Later: "Turn host off automatically after … (never / 15 min idle / 1 h / end of session)".
- **During a remote session** the host app **locks security-weakening actions**: opening a
  pairing window, adding trusted clients, changing the password, turning on risky capabilities.
  A remote controller can see the host's screen, so they could otherwise open a pairing window
  and read the PIN off the stream to enrol another device. **OFF stays available.**
- **Later:** a **Flipswitch toggle** "Mirror Host" (Flipswitch is already installed on the 4S)
  for Notification/Control Center, so the host can be killed without opening the app.

---

## 4. States

```
            ┌─────────────────┐  "Set up host engine" (root pw, once per install)
            │ NOT SET UP      │ ─────────────────────────────────────────┐
            │ (client-only or │                                           ▼
            │  fresh install) │                                  ┌──────────────┐
            └─────────────────┘        toggle ON (local only)    │     OFF      │◄─┐
                                   ┌─────────────────────────────│  verified ✓  │  │
                                   ▼                             └──────────────┘  │
                          ┌─────────────────┐   toggle OFF / auto-off / app update │
                          │  ON (listening) │──────────────────────────────────────┤
                          └───────┬─────────┘                                      │
                       client authenticated                                         │
                                  ▼                                                 │
                          ┌─────────────────┐   toggle OFF (ends session)          │
                          │  ON (session)   │──────────────────────────────────────┘
                          └─────────────────┘
```
The client-only IPA has no host payload and stays in NOT SET UP forever. Its UI hides the
Host tab.

---

## 5. Spikes

| ID | Device(s) | Experiment | Result |
|---|---|---|---|
| KS-1 | 4S, 5s | launchd basics: `/var/run` jobs, `unload`, plist delete, `KeepAlive.PathState` | ✅ both ([spikes/KS-1.md](spikes/KS-1.md), [spikes/IOS12-5s.md](spikes/IOS12-5s.md)); plist delete alone doesn't stop a job |
| KS-2 | 4S, 5s | setuid `mirrorctl` spawned from the app | ✅ iOS 6: euid 0, writes root files, **but can't see/load launchd jobs** (container sandbox by path) → D-21. ✅ iOS 12 with the `no-sandbox` entitlement (D-22): spawn, launchd, all OK |
| KS-3 | 4S ↔ 5s | Toggle OFF during a live session | ✅ both directions: session ends, OFF verified; on iOS 12 even when the OFF tap comes *through* the session |
| KS-4 | 4S | `kill -STOP mirrord`, then OFF | ❌→✅ first run **hung** (blocking connects); now 4–5 s via pid-file kill or the reaper job ([spikes/P3-text.md](spikes/P3-text.md) §5) |
| KS-5 | 4S | Delete the app while ON | ✅ stopped 2 s later, flags lowered, not restarted |
| KS-9 | 5s | Update the app while ON, then setup + ON within 2 s | ❌→✅ old daemon lowered the new flag; fixed by the hand-over (D-28) |
| KS-6 | 5s | Agent loaded, `mirrord` stopped | ✅ by design and observed: token deleted → the agent idles |
| KS-7 | 4S | **Reboot after setup** | ✅ job auto-loaded, `mirrord` ran once (marker), flag down, nothing listening; toggle ON works |
| KS-8 | 5s | **Programmatic UISwitch updates** | ❌→✅ iOS 12 fired `.valueChanged` (host turned itself off); fixed with `setSwitch()` |
