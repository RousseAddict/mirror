# Screenshots for the main README

> Date: 2026-11-26 · Devices: iPhone 4S iOS 6.1.3 (Wi-Fi), iPhone 5s iOS 12.4.8 (USB) · The user
> allowed driving both phones for this round.
>
> **Device actions:**
> - No respring, no reboot, no install.
> - Nothing new was paired or trusted: the client-side PIN screen was cancelled before **Pair**
>   (trusted counts before and after: 4S 2, 5s 7).
> - One pairing window was opened on the 4S for its PIN screen and closed with **Done**.
> - The user turned AssistiveTouch off on both phones for the pictures, to be turned back on afterwards.
> - The temporary PNGs in the phones' lab folders were deleted.

## The pictures

| File | Phone | Screen |
|---|---|---|
| `ios12-viewer.jpg` | 5s | Viewer: the 5s's Mirror app controlling the 4S (iOS 6 home screen) |
| `ios12-fullscreen.jpg` | 5s | Same, full screen, controls strip open |
| `ios12-control.png` | 5s | Control tab: the 4S under Nearby and Saved hosts |
| `ios12-this-device.png` | 5s | This device tab, host ON · waiting |
| `ios12-pin-entry.png` | 5s | Connect by address → PIN, code typed, not sent |
| `ios6-control.png` | 4S | Control tab: the 5s under Nearby and Saved hosts |
| `ios6-this-device.png` | 4S | This device tab, host ON · waiting |
| `ios6-pairing.png` | 4S | This device, scrolled to Pairing and Trusted devices |
| `ios6-pin.png` | 4S | Pair new device… → the PIN alert |

The two viewer pictures are JPEG (quality 88): the 4S wallpaper made the PNGs 850 KB each.
The Mac pictures are separate (`mac/screenshots/`, staged by `scripts/mac-screenshots.sh`).

**Privacy:** the 4S home screen shows the names of the user's other apps (podcold, oldpipe,
jellyold, Onegram, elementold) and badge counts, no content. The 5s's own home screen and
wallpaper aren't in any picture; its trusted-device names (one includes the user's first name)
are below the fold of `ios12-this-device.png`.

## How they were taken (to retake them)

Nothing is tapped on the phones' glass. From the Mac, over SSH (`lab/.env`):
1. **Open the app without a tap:** `uiopen rousseaddict.mirror` on the 5s, `open rousseaddict.mirror`
   on the 4S (both exist on these jailbreaks).
2. **Capture without a session:** `lab/shot <file> [640 1136]`, already entitled on the 5s. With no
   remote session, the host tab shows its idle state (*ON · waiting*), not *ON · 1 session(s)*.
3. **Tap the 4S without a session:** `lab/hidtest tap X Y` / `drag …` (iOS 6 takes input from a
   root process).
4. **Tap the 5s:** `mirror-cli connect cli5 127.0.0.1 -trusted 776329991 -frames 1 -tap … -text …`
   in `/usr/local/mirror-lab` (iOS 12 needs the agent, so a session). Capture after it closes, or
   inside it with `-png w.png … -snap shot.png`.
5. Halve each capture with `sips -Z` to look at it before keeping it.

## Findings

1. **The iOS 12 pairing PIN can't be shown by remote taps, by design.** Taps on iOS 12 need a
   session (the agent), and during a session the host refuses `pair-open`
   ("locked: a remote session is active", architecture §4). The iOS 6 host can be tapped without
   a session (`hidtest`), so the host-side PIN picture is the 4S's.
2. **Remote typing reaches a `UIAlertController` text field on iOS 12** (Connect by address, PIN):
   the agent's first-responder target works there too.
3. **Stats on a still screen read *0 fps · 0 KB/s*.** The host sends only changes. Not a fault; the
   README says so.
4. **The idle 4S answers slowly:** the viewer's round trip read 460–480 ms while nothing moved
   (Wi-Fi power save, D-27), against 31–61 ms right after input.
5. **`hidtest drag` on the iOS 6 home screen didn't visibly move the page within ~2 s**, yet the
   4S was later found on its last page. The input landed, maybe late. Not investigated; a Home
   press brought it back to page 1.
