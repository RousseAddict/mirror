import AppKit
import Carbon

/// `Mirror --selftest script.txt`: drives the real windows from a script, one command per line,
/// and logs to stderr. Mouse and keyboard events are built as NSEvents and handed to the screen
/// view's own handlers, so the mapping code under test is the one a user's input runs through.
/// The app doesn't take the focus.
///
///     pair <addr[:port]> <pin>        new host with a PIN (waits for the first frame)
///     password <addr[:port]> <pw>     new host with the host password
///     trusted <addr>                  saved host (waits for the first frame)
///     wait <ms>
///     waitframe [secs]                a viewer is drawing (after a pairing driven with `ui`)
///     tap <x> <y>                     0..1 of the host screen
///     drag <x1> <y1> <x2> <y2>        12 moves, 16 ms apart
///     wheel <dy> <n>                  n pixel scroll events (no phase, like a mouse wheel)
///     type <text>                     key events; \b delete, \n return, \t tab
///     paste <text>                    through a private pasteboard
///     button home|lock|unlock|volup|voldown|refresh
///     snap <file.png>                 the viewer window as drawn
///     snapconnect <file.png>          the phones window (and its sheet) as drawn
///     shot connect|viewer <file.png>  the same with the window shadow (README screenshots)
///     activate                        bring the app forward (key windows draw their accent colour)
///     connectwin                      bring the phones window back (as File → Connect…, no focus)
///     ui <cmd> [arg]                  phones window: add [addr] | next | code <digits> | password [pw] |
///                                     usecode | remember on|off | cancel | select <name> | primary | forget |
///                                     alert <index>
///     dump                            log the phones window's rows, line, button, sheet/alert
///     expect <text>                   fail unless the dump contains <text>
///     waitfor <secs> <text>           wait until the dump contains <text> (Bonjour is asynchronous)
///     close | quit
final class SelfTest {
    private let lines: [String]
    private unowned let app: AppDelegate

    init?(path: String, app: AppDelegate) {
        guard let s = try? String(contentsOfFile: path, encoding: .utf8) else { return nil }
        lines = s.components(separatedBy: "\n")
        self.app = app
    }

    func log(_ s: String) {
        FileHandle.standardError.write(("selftest: " + s + "\n").data(using: .utf8)!)
    }

    func run() { after(0.3) { self.step(0) } }

    private func after(_ s: Double, _ f: @escaping () -> Void) { DispatchQueue.main.asyncAfter(deadline: .now() + s, execute: f) }

    private func fail(_ s: String) {
        log("FAIL " + s)
        app.viewer?.window?.close()
        after(0.5) { exit(1) }
    }

    private var screen: ScreenView? { return app.viewer?.screen }

    private func step(_ i: Int) {
        guard i < lines.count else { log("done"); quit(); return }
        let line = lines[i].trimmingCharacters(in: .whitespaces)
        let next = { (delay: Double) in self.after(delay) { self.step(i + 1) } }
        if line.isEmpty || line.hasPrefix("#") { next(0); return }
        let p = line.components(separatedBy: " ")
        let rest = p.count > 1 ? p[1...].joined(separator: " ") : ""
        log("> " + line)
        switch p[0] {
        case "pair", "password":
            guard p.count >= 3 else { fail("usage"); return }
            app.connect?.testPair(addr: p[1], secret: p[2], password: p[0] == "password")
            waitFrame(15) { next(0) }
        case "trusted":
            guard p.count >= 2, app.connect?.testConnectSaved(addr: p[1]) == true else { fail("no saved host \(rest)"); return }
            waitFrame(15) { next(0) }
        case "wait":
            next((Double(rest) ?? 0) / 1000)
        case "waitframe":   // a viewer is up and drawing (after a pairing driven with ui)
            waitFrame(Double(rest) ?? 15) { next(0) }
        case "tap":
            guard let s = screen, p.count >= 3, let pt = windowPoint(p[1], p[2]) else { fail("no viewer"); return }
            mouse(.leftMouseDown, pt, s)
            after(0.05) { self.mouse(.leftMouseUp, pt, s); next(0.3) }
        case "drag":
            guard let s = screen, p.count >= 5, let a = windowPoint(p[1], p[2]), let b = windowPoint(p[3], p[4]) else { fail("no viewer"); return }
            mouse(.leftMouseDown, a, s)
            func move(_ k: Int) {
                let t = CGFloat(k) / 12
                let q = NSPoint(x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t)
                if k <= 12 { mouse(.leftMouseDragged, q, s); after(0.016) { move(k + 1) } }
                else { mouse(.leftMouseUp, b, s); next(0.3) }
            }
            after(0.016) { move(1) }
        case "wheel":
            guard let s = screen, p.count >= 3, let dy = Int32(p[1]), let n = Int(p[2]), let c = windowPoint("0.5", "0.5") else { fail("no viewer"); return }
            func send(_ k: Int) {
                guard k < n else { next(0.4); return }
                wheel(dy, at: c, s)
                after(0.016) { send(k + 1) }
            }
            send(0)
        case "type":
            guard let s = screen else { fail("no viewer"); return }
            for e in keyEvents(SelfTest.unescape(rest), s) { s.keyDown(with: e) }
            next(0.3)
        case "paste":
            guard let s = screen else { fail("no viewer"); return }
            let pb = NSPasteboard(name: NSPasteboard.Name("mirror-selftest"))
            pb.clearContents()
            pb.setString(SelfTest.unescape(rest), forType: .string)
            s.pasteboard = pb
            s.paste(nil)
            s.pasteboard = .general
            pb.releaseGlobally()
            next(0.3)
        case "button":
            guard let v = app.viewer else { fail("no viewer"); return }
            switch rest {
            case "home": v.home(nil)
            case "lock": v.lock(nil)
            case "unlock": v.unlock(nil)
            case "volup": v.volUp(nil)
            case "voldown": v.volDown(nil)
            case "refresh": v.refreshScreen(nil)
            default: fail("button \(rest)"); return
            }
            next(0.3)
        case "snap":
            guard let v = app.viewer else { fail("no viewer"); return }
            log(v.snap(rest) ? "snap \(rest) (\(v.frames) frames so far)" : "snap failed")
            next(0)
        case "snapconnect":
            guard let c = app.connect else { fail("no phones window"); return }
            log(c.snap(rest) ? "snapconnect \(rest)" : "snapconnect failed")
            next(0)
        case "shot":
            guard p.count >= 3 else { fail("usage"); return }
            let ok: Bool
            if p[1] == "viewer", let w = app.viewer?.window { ok = snapWindows([w], to: p[2], shadow: true) }
            else if p[1] == "connect", let c = app.connect { ok = c.snap(p[2], shadow: true) }
            else { fail("shot \(p[1]): no such window"); return }
            log(ok ? "shot \(p[2])" : "shot failed")
            next(0)
        case "activate":
            NSApp.activate(ignoringOtherApps: true)
            if let w = app.viewer?.window, w.isVisible { w.makeKeyAndOrderFront(nil) }
            else { app.connect?.window?.makeKeyAndOrderFront(nil) }
            next(0.5)
        case "connectwin":
            app.connect?.reload()
            app.connect?.window?.orderFront(nil)
            next(0.3)
        case "ui":
            guard p.count >= 2, let c = app.connect else { fail("usage"); return }
            let arg = p.count > 2 ? p[2...].joined(separator: " ") : ""
            guard c.testUI(p[1], arg) else { fail("ui \(rest): not possible now\n" + c.describe()); return }
            next(0.4)
        case "windows":   // what could keep the app from quitting
            var out = ["modal: \(NSApp.modalWindow.map { "\($0)" } ?? "none")"]
            for w in NSApp.windows {
                out.append("\(type(of: w)) \"\(w.title)\" visible=\(w.isVisible) sheet=\(w.isSheet) attached=\(w.attachedSheet != nil) secure=\(IsSecureEventInputEnabled())")
            }
            log("\n" + out.joined(separator: "\n"))
            next(0)
        case "dump":
            log("\n" + (app.connect?.describe() ?? "(no phones window)"))
            next(0)
        case "expect":
            let d = app.connect?.describe() ?? ""
            guard d.contains(rest) else { fail("expected \"\(rest)\" in:\n" + d); return }
            log("ok: \(rest)")
            next(0)
        case "waitfor":
            guard p.count >= 3, let secs = Double(p[1]) else { fail("usage"); return }
            let text = p[2...].joined(separator: " ")
            let deadline = Date().addingTimeInterval(secs)
            func poll() {
                let d = app.connect?.describe() ?? ""
                if d.contains(text) { log("ok: \(text)"); next(0); return }
                if Date() > deadline { fail("timed out waiting for \"\(text)\" in:\n" + d); return }
                after(0.2, poll)
            }
            poll()
        case "close":
            app.viewer?.window?.close()
            next(0.5)
        case "quit":
            log("done")
            quit()
        default:
            fail("unknown command \(p[0])")
        }
    }

    /// A sheet left open blocks NSApp.terminate (macOS won't quit over a sheet): cancel it, and say so
    /// if the app still doesn't quit.
    private func quit() {
        app.connect?.sheet?.cancel(nil)
        NSApp.terminate(nil)
        after(3) { self.log("FAIL the app didn't quit"); exit(1) }
    }

    private func waitFrame(_ secs: Double, then f: @escaping () -> Void) {
        let deadline = Date().addingTimeInterval(secs)
        func poll() {
            if let v = app.viewer, v.frames > 0 { f(); return }
            if Date() > deadline { fail("no frame: " + (app.connect?.statusText ?? "")); return }
            after(0.1, poll)
        }
        poll()
    }

    /// Normalised host coordinates → window coordinates of the screen view.
    private func windowPoint(_ xs: String, _ ys: String) -> NSPoint? {
        guard let s = screen, let x = Double(xs), let y = Double(ys) else { return nil }
        let r = s.imageRect
        return s.convert(NSPoint(x: r.minX + CGFloat(x) * r.width, y: r.minY + CGFloat(y) * r.height), to: nil)
    }

    private func mouse(_ type: NSEvent.EventType, _ p: NSPoint, _ s: ScreenView) {
        guard let w = s.window, let e = NSEvent.mouseEvent(with: type, location: p, modifierFlags: [],
              timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: w.windowNumber, context: nil,
              eventNumber: 0, clickCount: 1, pressure: type == .leftMouseUp ? 0 : 1) else { return }
        switch type {
        case .leftMouseDown: s.mouseDown(with: e)
        case .leftMouseDragged: s.mouseDragged(with: e)
        default: s.mouseUp(with: e)
        }
    }

    private func wheel(_ dy: Int32, at p: NSPoint, _ s: ScreenView) {
        guard let w = s.window, let cg = CGEvent(scrollWheelEvent2Source: nil, units: .pixel, wheelCount: 1,
                                                  wheel1: dy, wheel2: 0, wheel3: 0) else { return }
        let sp = w.convertPoint(toScreen: p)
        let top = NSScreen.screens.first?.frame.height ?? 0
        cg.location = CGPoint(x: sp.x, y: top - sp.y)   // CG global coordinates: origin top-left
        if let e = NSEvent(cgEvent: cg) { s.scrollWheel(with: e) }
    }

    private func keyEvents(_ text: String, _ s: ScreenView) -> [NSEvent] {
        guard let w = s.window else { return [] }
        var out: [NSEvent] = []
        for ch in text {
            let (chars, code): (String, UInt16)
            switch ch {
            case "\u{8}": (chars, code) = ("\u{7f}", 51)   // Delete
            case "\n": (chars, code) = ("\r", 36)          // Return
            case "\t": (chars, code) = ("\t", 48)
            default: (chars, code) = (String(ch), 0)
            }
            if let e = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
                                        timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: w.windowNumber,
                                        context: nil, characters: chars, charactersIgnoringModifiers: chars,
                                        isARepeat: false, keyCode: code) { out.append(e) }
        }
        return out
    }

    static func unescape(_ s: String) -> String {
        return s.replacingOccurrences(of: "\\b", with: "\u{8}").replacingOccurrences(of: "\\n", with: "\n")
            .replacingOccurrences(of: "\\t", with: "\t")
    }
}
