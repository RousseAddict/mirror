# 07: the client on a Mac and in a browser

> Date: 2026-11-26 · Status: **research only** (code read, nothing built or measured).
> Question from the user: "could we easily port the client part on a native mac client or even
> a web view?" This investigation is now Phase 5 (D-32); the connectors moved to Phase 5b.

## Short answer
- **Native Mac app: yes, and it's the easy one.**
  - The client core already runs on macOS: `mirror-cli` pairs, connects, decodes frames and
    sends input from this Mac today, and the core's unit tests run here.
  - The work is a new window UI in AppKit (≈1,000 lines of Swift) plus a static OpenSSL
    for macOS. **The core and the host don't change.**
- **Web client: possible, but not easy.**
  - A browser page can't open a TCP socket, and browser TLS can't do our handshake (mutual
    certificates, SRP bound to the TLS session).
  - What works: compile the client core and OpenSSL to WebAssembly and carry its TLS bytes
    inside a WebSocket. The host phone serves the page itself.
  - Cost: HTTP + WebSocket in `mirrord`, an I/O-free mode in the core, and a new toolchain
    (Emscripten).
  - One security trade-off the apps don't have: the page's code reaches the browser over
    plain HTTP.
- **Recommendation:** build the Mac app first. Do the web client only if "any computer,
  nothing to install" is worth that cost and that trade-off (Q31, Q32).

## 1. What the client is today (read from the code)

| Layer | Files (lines) | Depends on | Reusable on a Mac | In a browser |
|---|---|---|---|---|
| Client core (C) | `core/src/client.c` 447, `conn.c` 321, `crypto.c` 326, `tile.c` 219, `buf.c` 100 | POSIX sockets, pthreads, OpenSSL 3, zlib, Apple ImageIO (JPEG) | as is (already built and tested on macOS) | needs an I/O-free mode, no threads, JPEG decoded by the browser (§3) |
| CLI client | `tools/mirror-cli.c` 277 | the core | already a working macOS client | — |
| Glue | `app/mirror/appbridge.c` (frame part), `Session.swift` 145 | CoreGraphics; `import UIKit` only for `CGImage` | as is | rewritten in JS |
| UI | `HostsVC.swift` 219 (Bonjour, saved hosts, pairing prompts), `ViewerVC.swift` 513 (screen, gestures, keyboard, buttons), `Alert.swift` (UIAlertView) | UIKit, iOS 6 rules | rewritten in AppKit | rewritten in HTML/JS |
| Host tab | `HostVC.swift`, `HostEngine.swift` | — | not needed (client only) | not needed |

Protocol facts that decide the ports (`protocol.md`, D-7, D-20):
- **Transport:** TCP 5959, then TLS 1.3 with **mutual certificates**. Each side has a
  self-signed Ed25519 certificate, pinned by the SHA-256 of its key.
- **Pairing:** SRP-6a (3072-bit) bound to the TLS exporter. Passwords go through Argon2id.
- **Frames:** tiles, each RAW, zlib or JPEG.
- **Input:** one touch point (down/move/up), buttons, UTF-8 text.
- **The single touch point suits a mouse.** No client can pinch, a Mac or a browser included.

## 2. Native Mac app

### What carries over
- **The core, unchanged:** same OpenSSL, zlib and ImageIO. ImageIO is the same framework on
  macOS.
- **`Session.swift` and the frame delivery,** with `import AppKit` in place of UIKit.
- **Identity and saved hosts** live in `~/Library/Application Support/mirror/`, the same files
  the iOS app keeps (key, certificate, `hosts.txt`). The D-31 IP fallback comes with them.
- **Bonjour:** `NetServiceBrowser` exists on macOS.

### What's new
- **Hosts window:**
  - a list of found and saved hosts;
  - connect by address;
  - PIN and password prompts (`NSAlert` with a field).
- **Viewer window:** a layer showing the frame, kept at the phone's aspect ratio and
  resizable. Probably one window per host, so several phones at once.
  - **Mouse:** a click is a tap, a drag is a swipe.
  - **Scroll wheel and trackpad:** become a synthesized drag (down, moves, up after a short
    pause). Momentum scrolling needs tuning.
  - **Keyboard:** typing goes straight to the phone as TEXT (backspace, return and tab are
    already in the protocol). ⌘V pastes the Mac clipboard as text.
  - **Accents, IME and emoji** go through `NSTextInputClient`.
  - **Shortcuts like the iOS Simulator:** ⌘⇧H Home, ⌘L Lock.
  - **Toolbar:** Home, Lock, Unlock, stats.
  - **Size:** ≈800–1,200 lines of Swift, mostly a port of `HostsVC`/`ViewerVC` logic without the
    iOS 6 workarounds.

### Build and ship
- **Build on SERV2** (Xcode 13.2.1, macOS 11), as a universal app (Intel + Apple Silicon).
  - This Mac (Intel, macOS 11.7, Command Line Tools only) can also build with
    `swiftc` + `clang` and hand-assemble the `.app`.
- **OpenSSL:** a static macOS build (x86_64 + arm64) of the same 3.4.6 the iOS side uses.
  - Homebrew's copy is dynamic and only for this machine.
  - The pending security scan (Q15) covers it.
- **Oldest macOS:** Xcode 13 still accepts old deployment targets. Swift bundles its runtime for
  macOS before 10.14.4, and the AppKit/ImageIO calls we need are old.
  - So older Intel Macs look reachable. To check: the exact floor, and a run on a real old Mac.
- **Install:** ad-hoc signed and not notarized. The first launch goes through right-click → Open
  (on recent macOS, System Settings → Open Anyway).
  - Notarizing needs a paid Apple Developer account. It isn't needed for personal use.

### Alternatives looked at
- **Mac Catalyst** (the UIKit app on a Mac):
  - needs macOS 10.15+ and iOS 13 APIs;
  - `UIAlertView` doesn't exist under Catalyst, and the iOS 6 paths would need `#if` branches
    throughout.
  - It saves the viewer rewrite but fights the iOS 6 code. Not recommended.
- **Running the iPhone app on an Apple Silicon Mac:** needs a real Apple signature, and this
  Mac is Intel. No.
- **A Mac app whose UI is a web view (`WKWebView`):** the native side would still do the
  networking, so it's the Mac app with a different UI toolkit. No gain.
- **Desktop VNC viewers (Q6b):** a different protocol with weak authentication. Still no.

## 3. Web client

### Why a browser can't simply connect
- **No raw TCP:** a page only gets HTTP, WebSocket, WebRTC or WebTransport.
- **Browser TLS can't run our handshake:**
  - page code can't present our client certificate;
  - it can't read the TLS exporter that SRP is bound to;
  - the host's self-signed certificate shows a warning page.
- **A page served from the phone over plain HTTP** (`http://192.168.0.40:…`) isn't a "secure
  context":
  - there's no WebCrypto (`crypto.subtle`);
  - there's no `SharedArrayBuffer`, so no threads in WebAssembly.
- **An https page hosted on the internet** can't open `ws://` to a LAN address (mixed content
  is blocked). `wss://` would need a certificate the browser trusts.

### The design that works: same protocol, WebSocket pipe, page served by the host
```
browser:  page (JS: canvas, mouse/touch, keyboard)
            └─ libmirror client in WebAssembly (OpenSSL TLS 1.3, SRP, Argon2id, zlib)
                 │  our TLS records, carried in WebSocket binary frames
host:     mirrord, port 5959: first bytes "GET " → HTTP: serve the page, or upgrade to
                                                   WebSocket → unwrap → the same session code
                              first byte 0x16  → TLS, as today
```
- **On the wire, nothing changes:** the WebSocket only carries our TLS ciphertext. Pairing,
  pinned keys, the trusted list, revoke and the kill switch all stay the same.
- **One port:** both kinds of client use 5959 (told apart by the first byte), so a VPN or
  firewall needs nothing new.

### Work list
- **Host (`mirrord`, C), ≈300–500 lines:**
  - a minimal HTTP server: GET of a few static files from the app bundle (`index.html`, `.js`,
    `.wasm`), nothing else;
  - the WebSocket upgrade (RFC 6455 needs SHA-1 and base64; OpenSSL has both);
  - a pump between WebSocket frames and the existing TLS session (a socket pair, or a custom
    OpenSSL BIO);
  - a Host setting "Allow browser clients", **off by default** (see the trade-offs below).
  - The IPA grows by the `.wasm` file (guess 1–2 MB; to measure).
- **Core (C): an I/O-free mode.**
  - **Why:** today `mconn` owns a socket, blocks in `poll()`, and other threads wake it through a
    pipe. A browser has no blocking calls and, over plain HTTP, no threads.
  - **Change:** `mconn`/`mclient` get a "feed received bytes / take bytes to send / tick the
    timers" API on OpenSSL memory BIOs. The socket mode becomes a thin wrapper on top.
  - **Size:** ≈200–400 changed lines. It also makes the core easier to test.
  - **JPEG:** in the browser, JPEG tiles are decoded by the browser itself (`<img>` or
    `createImageBitmap`), because ImageIO isn't there. zlib stays in WebAssembly, which also
    covers older browsers.
  - **Storage:** identity and `hosts.txt` go in IndexedDB (Emscripten's IDBFS).
- **Toolchain:** Emscripten, plus OpenSSL 3 built for WebAssembly (no-asm, no-threads).
  - Both need the org-policy security scan before use: Emscripten is new third-party code, and
    OpenSSL is Q15.
- **Page (plain JS), ≈600–900 lines:**
  - a canvas;
  - pointer events become touches;
  - a hidden text field takes the keyboard, so accents, IME and emoji work, and sends TEXT;
  - buttons, reconnect, stats.
- **Overall:** roughly 3–5× the Mac app.

### Limits and trade-offs
1. **The page's code travels over plain HTTP. This is the big one.**
   - The apps' code is installed once. The page's code comes from the phone, unencrypted, on
     every visit.
   - Someone who can tamper with your Wi-Fi traffic could serve a modified page, capture the
     PIN or password, or drive the phone.
   - A VPN protects that leg.
   - Mitigations:
     - off by default;
     - LAN/VPN only;
     - or save the page once and open it from disk. A `file://` page can open a WebSocket if
       Emscripten's single-file build is used, but storage behaviour differs between browsers,
       and recent Chrome may ask for local-network permission. To test.
2. **The browser keeps the client identity per address** (`http://<ip>:5959`).
   - If the host's IP changes, or you switch to its `.local` name, the browser counts as a new
     client and must pair again.
   - Clearing the site's data unpairs it.
3. **No Bonjour in a browser:** you type the address, or the `.local` name where the computer
   resolves it.
4. **Which browsers:** WebAssembly needs Safari 11+ (iOS 11+) or any current Chrome, Firefox or
   Edge.
   - That covers PCs, Macs, Linux, Android and recent iPads/iPhones.
   - It leaves out the iOS 6–10 devices, which have the app.
5. **First load from the 4S:** the phone serves ~1–2 MB once per browser, then it's cached. A
   few seconds.

### Options rejected
- **https on the host with JS crypto:**
  - loses mutual-certificate pinning and the exporter binding, so a LAN man-in-the-middle could
    relay the SRP;
  - a certificate warning every time.
- **A separate plain WebSocket API** (JSON + JPEG + password): weaker, and a second auth path to
  maintain.
- **WebRTC** (stoatold's build):
  - video encoding on the A5 is too costly, and signalling still needs a page;
  - maybe later for internet use (Phase 6).
- **A small helper app on the computer bridging the browser to TCP:** if something gets
  installed anyway, it should be the Mac app.

## 4. Side by side

| | Mac app | Web client |
|---|---|---|
| Core changes | none | I/O-free mode, browser JPEG path |
| Host changes | none | HTTP + WebSocket in `mirrord`, "allow browsers" setting |
| New toolchain | static OpenSSL for macOS | Emscripten + OpenSSL in WebAssembly (both scanned first) |
| Security vs the iOS client | same | weaker against an attacker on the same network (page over HTTP) |
| Runs on | Macs (Intel + Apple Silicon, oldest version to check) | any current browser; not iOS ≤ 10 |
| Install | download, right-click → Open | nothing, type the address |
| Mouse and keyboard | full (IME, Simulator-like shortcuts) | good (IME via a hidden field; the browser keeps some shortcuts) |
| Size | S–M | L |

## 5. Proposed order (if you go ahead)
1. **Mac app.**
   - **Spike:** a universal static OpenSSL and the core on SERV2, then a viewer window with
     click, drag and typing against the 4S and the 5s.
   - Then: the hosts window, Bonjour and pairing prompts.
2. **Web client, only if wanted after that:**
   1. The core's I/O-free mode (useful anyway).
   2. A WebAssembly spike: libmirror and OpenSSL in a browser, pairing with `mirror-cli`'s
      synthetic host through a WebSocket pipe on the Mac. No phone change.
   3. Only then the HTTP/WebSocket work in `mirrord`.

Questions: **Q31** (which first, and which Macs), **Q32** (accept the plain-HTTP page for the web
client).
