# Open questions

> Updated: 2026-11-24 (rev. 2, after the user's first answers). Part A needs **your** answers
> (each marked with the decision it affects). Part B are technical unknowns that only on-device
> spikes can settle (IDs from `plan.md`). Answered questions move to the bottom with the date.
> Question numbers are stable and never reused.

## A. For you, in priority order

| # | Question | Proposal | Affects |
|---|---|---|---|
| Q6b | **Desktop VNC viewers** (Mac Screen Sharing etc.) connecting to a host: wanted, and when? (GPL is OK, so libvncserver is allowed.) | Not in v1. Possible later module. | D-6 |
| Q7 | **Trusted clients default policy:** reconnect *unattended*, or *ask on the host every time*? | Chosen per client at pairing, default "ask". "Unattended" is for your own devices. | D-7 |
| Q8 | **Which sibling app gets the first MirrorKit adapter?** (podcold, jellyold, oldpipe, tvold) | podcold or jellyold: media remote + list browsing fit them best. | D-12, Phase 5 |
| Q9 | **Sensitive features** (host camera/mic, location, reading notifications, remote shell): in scope at all? | Out of v1. Later only as host-enabled, with an indicator. | D-13 |
| Q10 | **Name:** `mirror` or `mirrold` (to match `xxxold`)? Bundle id `rousseaddict.mirror`? | Your call; it's cheap now, costly after the Cydia listing. | packaging |
| Q11 | PIN 6 digits / 120 s / 3 tries, host ID = random 9 digits: OK? | Yes (research/03 §7). | D-7 |
| Q12 | Multiple clients at once (1 controller + N viewers) needed in v1? | No; a single client in v1. | protocol |
| Q13 | Notify the host on **every** connection, including unattended ones? Audit log retention? | Yes, notify every time; keep 500 entries. | D-13 |
| Q14 | Should opening a saved host on the client require a passcode (in case the client device is lost)? | Optional setting, off by default. | client UX |
| Q15 | Has the vendored OpenSSL 3.4.6 (podcold/vpnold) already passed the org security scan? | If not, scan it before Phase 1 relies on it. | org policy |
| Q27 | May the SpringBoard agent carry **narrow hooks** (BBServer publish for notifications, IMDaemon capabilities for sending iMessage)? That relaxes D-3's "no hooks". | Yes, narrow and fail-closed; needed for the notification mirror (the only generic route to Messenger/Onegram on the 4S). | research/05 §8 |
| Q28 | Should **message and notification content** leave the host by default, or only per host opt-in? (2FA codes, private chats) | Per host opt-in, off by default. | research/05 §8 |
| Q29 | Does either host phone have an **active SIM**? Is the goal **cellular** calls or specifically **Messenger** calls? | Decides whether call control (research/06 §2) is worth building. **Seen 2026-11-25: the 5s has no SIM** (Settings → Cellular). The 4S is still to answer. | research/06 §6 |
| Q30 | OK to update the 5s to **iOS 12.5.8** later? It keeps iMessage/FaceTime working after ~Jan 2027 but removes the jailbreak until checkra1n runs again. Until you say yes, the "never install" rule stands. | Decide before Jan 2027. | research/06 §1 |
| Q31 | **Mac app, web client, or both, and in which order?** For the Mac: which Macs / oldest macOS should it run on? | Mac app first (core unchanged, size S–M); web client later if "no install" matters. **User 2026-11-26: Mac app first, spike started** (oldest macOS still open). | research/07 §5, D-32 |
| Q32 | Web client: OK that the **page's code is served over plain HTTP** by the host (an attacker on the same Wi-Fi could swap it and catch the PIN/password)? | Only with a Host setting "Allow browser clients", off by default; LAN/VPN only. | research/07 §3 |
| Q24 | Offer a **`.deb`** too (app in `/Applications`, postinst loads the job → no restart on iOS 6, no entitlement tricks)? | Later, with the Cydia listing; IPAs stay primary (D-9). | D-9, D-21 |

## B. Technical unknowns → spikes

| Unknown | Why it matters | Spike |
|---|---|---|
| Does `CARenderServerRenderDisplay` return real pixels from a root daemon on iOS 7, 8 (and 9–10)? | Primary capture path on those versions | CAP-2 |
| ~~Do `CARenderServerGetDirtyFrameCount` and the IOSurfaceAccelerator calls exist on iOS 6?~~ **Answered (CAP-1, 4S):** `GetDirtyFrameCount` ❌, but `CARenderServerGetFrameCounter` ✅ (signature to probe); `IOSurfaceAccelerator*` ✅ inside IOSurface.framework. iOS 5 still unknown | Cheap change detection, hardware scaling | CAP-1, CAP-4b/c |
| ~~Does capture work from a root daemon on iOS 6?~~ **Answered (CAP-2):** yes, real frames; black while the screen is off; `SBSUndimScreen()` wakes it | iOS 6 capture backend | CAP-2 |
| ~~Can a root daemon dispatch HID events?~~ **Answered (INP-1-2):** iOS 6 yes, with no entitlements and no sender ID; iOS 12 **no** (every variant tried). **iOS 7/8 still unknown** | Whether we need any injected code on 7–12 | INP-1/2 on 7/8 |
| ~~iOS 6: backboardd feed vs GSEvent?~~ **Moot:** plain IOHID dispatch from the daemon works on 6, so no backboardd agent is needed. Alerts and keyboard taps are still to try | iOS 6 input design | INP-2c |
| ~~Can a minimal SpringBoard agent inject input on iOS 12?~~ **Answered (INP-2b):** yes, the Home press wakes the screen and swipes are delivered | iOS 12 input backend | INP-2b ✅ |
| ~~How do we unlock (no passcode) on iOS 12 remotely?~~ **Answered (INP-8c):** the agent dismisses the cover sheet (`-[SBCoverSheetPresentationManager setCoverSheetPresented:NO animated:YES withCompletion:nil]`) → `isUILocked` = NO, home screen shown | Session start on iOS 12 | INP-8c ✅ |
| ~~With a passcode: does cover sheet → keypad taps unlock cleanly?~~ **Answered (2026-11-25):** dismissing the cover sheet **crashes SpringBoard** on a passcode device; a Home press shows the keypad and 4 keypad taps unlock (D-30) | Session start on passcode devices | INP-8d ✅ |
| Saved hosts are kept by Bonjour name (`iPhone-2.local.`) and resolved IPv4-only: a locked, idle 5s answered neither ARP nor mDNS, so the 4S app got "cannot reach host". ~~Keep the last IPv4 and fall back to it?~~ **Done 2026-11-26 (D-31):** saved hosts keep the last IPv4 and try it when the name fails. **Still open:** a dozing host that answers no ARP is unreachable at its IP too; retry longer while its radio wakes? | Reconnecting to a sleeping host | spikes/P3-passcode-typing.md §8 |
| ~~Does `SBSUndimScreen` wake a **fully off** iOS 6 screen?~~ **Answered (P3-text):** yes, a new session wakes the 4S from Lock-button-off to the lock screen | Session start | INP-8b ✅ |
| GSEvent struct layout on 5.1.1; does the emulator behave like hardware? | iOS 5 host feasibility | INP-4, CAP-1 on emulator |
| What happens to capture with the screen off, locked or on the passcode screen; how to wake and keep awake | Session start/keep-alive design | CAP-5, INP-8 |
| Secure content (password fields, video, GL games) on each version | Black regions, UI warnings | CAP-5 |
| ~~ChaCha vs AES throughput on `no-asm` OpenSSL; SRP 3072 and Argon2id timings on A5~~ **Answered (NET-1/3, 4S):** ChaCha 29 MB/s vs AES-GCM 7 MB/s; SRP-3072 < 0.1 s; Argon2id 16 MiB/t=2 = 0.82 s | Cipher choice, pairing UX latency | NET-1, NET-3 |
| ~~setuid in app bundles on iOS 12 / sandbox inheritance~~ **Answered (P3):** setuid works, but bundle executables are sandboxed by path (iOS 6 and 12): no launchd access, and on iOS 12 no `posix_spawn` from the app. Fixed with the D-21 design (+ D-22 entitlements on iOS 12) | One-IPA host | KS-2 ✅ |
| ~~Does CARS work from a root daemon on iOS 12?~~ **Answered (5s):** yes, **only with `com.apple.QuartzCore.global-capture`** | iOS 12 capture | CAP-2 |
| launchd on iOS 6/12: load from `/var/run`, unload, `KeepAlive.PathState`. **iOS 6 answered (KS-1):** all work; plist deletion alone doesn't stop a job. iOS 12 pending | Kill-switch mechanism | KS-1 |
| Can the sandboxed app reach the daemon on 127.0.0.1 / a unix socket? Can *other* apps? | Local IPC security | PKG-3 |
| Does a backboardd crash trigger Substrate Safe Mode, or loop? (safemode 0.9.6001 is installed on the 4S) | Agent crash policy | PKG-1 |
| libstatusbar on 7–12 (0.9.9 is installed on the 4S ✅); SpringBoard overlay window visibility | "Being controlled" indicator | PKG-4 |
| MediaRemote on 6: **functions present (CAP-1)**; behaviour still to test. AXRuntime on 6: `AXUIElementCreateSystemWide` + `AXUIElementCopyElementAtPosition` present (CAP-1). 5.1 unknown | Media remote and generic UI-tree scope | ADP-3, 04/S8 |
| Activator: **not installed on the 4S**. Install it, or rely on our own button injection? Flipswitch CLI ✅ on 4S; 5s unknown | Remote action bridge | ADP-1 |
| Do edge gestures (NC/CC) and momentum scrolling work with injected events? | Client gesture fidelity | INP-7 |

## Answered

| # | Question | Answer (2026-11-24) | Recorded in |
|---|---|---|---|
| Q33 | Mac connect window: which of C1–C8 to build, which wording, auto-submit? | **All of them, as the mockup** (2026-11-26: "it's good build it like the mock up it's perfect"): the mockup's wording, no auto-submit. Implemented the same day. | research/08 §5, D-34 |
| Q26 | Phase 4: host checks on the iPhone 5 (iOS 7) / iPad mini (iOS 8)? | **Skipped** ("ok skip the host part, i'll test the client later"). iOS 7/8 hosts stay untested; the user will try the client IPA on those devices. | plan.md Phase 4 |
| Q23 | iOS 12: the full app (unsandboxed) and the client-only app keep saved hosts in different places | **Accepted** as is: "i dont see huge problem there it's expected the sandbox things". | D-22 |
| Q25 | iOS 6 first setup needs one restart before the host toggle works | **Accepted** (same answer). | D-21 |
| Q1 | Is a jailbroken host with a root background service OK? | "jailbroken is totally ok". Asked for a **kill switch** toggle that guarantees the background service is disabled when off. | D-1, D-2 accepted; D-15 |
| Q2 | Host install format? | Prefer **one bundle**, or at least a client-only IPA and a client+host IPA. | D-9 revised: full IPA + client-only IPA |
| Q3 | First devices? | Use the **4S** (`root@192.168.0.40`) and the **5s at 192.168.0.59** to validate. | D-10 accepted; DEV-0 |
| Q4 | Internet use? | Home Wi-Fi is fine for v1; check vpnold or another VPN later. | D-8 accepted |
| Q5 | Password logins over the internet? | Postponed, with Q4. | D-8 |
| Q6 | License / desktop VNC? | GPL is OK. (Desktop VNC part still open → Q6b.) | D-16 |
| Q17 | May Phase 0 spikes write to the lab devices? | "I'm ok with your default": **yes for the 4S** (temporary files in `/var/tmp`, test launchd jobs from `/var/run`, all removed afterwards). Ask again before anything that respings or injects code into a system process. | plan.md Phase 0 |
| Q18 | Kill-switch defaults? | Accepted: host **off after reboot** unless "Keep host on after restart"; auto-off "never" by default. | D-15 |
| Q19 | License wording? | Accepted: **GPL-3.0-or-later**. | D-16 |
| Q16 (scope) | Is the 5s mandatory? | No. **Validate with the 4S only for now**; the 5s comes back at Phase 4. | plan.md "4S-only scope" |
| Q22 | Run the unlock and tap tests on the 5s? | "go ahead with the unlock and tap tests on the 5s". Done with exactly 2 resprings: unlock via cover sheet ✅, taps on icon/in-app/system alert ✅ (spikes/INP-2b-ios12-agent.md, session 2). | D-19 |
| Q21 | May a minimal test dylib be loaded into SpringBoard on the 5s (INP-2b)? | "yes go ahead, the 5s is free". Done: 4 resprings (2 more than announced, to add commands), agent fully removed after. Results: spikes/INP-2b-ios12-agent.md (wake + swipe ✅). | D-19 |
| Q20 | May lab probes press Home / tap on the phones? | "yes go ahead, the 5s is free now"; the user also unlocked the 4S. Results: spikes/INP-1-2.md (iOS 6 ✅ without a tweak; iOS 12 ❌ standalone). | D-19 |
| Q16 | 5s access? | Same day, the user **connected the 5s by USB** and confirmed the jailbreak is on. It's iOS 12.4.8 with **checkra1n**; SSH via `iproxy 2222:44` (dropbear), stock root password. Read-only and compute checks ran (spikes/IOS12-5s.md). | D-17 |

_Working assumption:_ the remaining proposals in part A (Q6b–Q15) are treated as defaults
until the user says otherwise ("I'm ok with your default", 2026-11-24).
