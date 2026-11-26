import AppKit

/// Shows the host screen and turns mouse, trackpad and keyboard into host input.
///
/// - Click = tap, drag = swipe (the protocol has one touch point, like a mouse).
/// - Scroll wheel / two-finger scroll = a touch drag from the pointer. Trackpad scrolls end with
///   their own "ended" phase; a wheel has none, so the finger lifts after 150 ms without events.
///   Momentum events are ignored: the phone decelerates by itself from the last moves.
/// - Typing goes through the Cocoa text system (NSTextInputClient), so dead keys, accents, IME
///   and emoji arrive as finished text. Delete, Return, Tab become \b, \n, \t. ⌘V pastes.
final class ScreenView: NSView, NSTextInputClient {
    weak var session: Session?          // nil = view only
    var hostW = 640, hostH = 960
    var pasteboard = NSPasteboard.general
    private let image = CALayer()
    private var dragging = false
    private var wheelActive = false
    private var wheelPos = NSPoint.zero
    private var wheelTimer: Timer?
    private var marked = NSMutableAttributedString()

    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        layer?.backgroundColor = NSColor.black.cgColor
        image.contentsGravity = .resizeAspect
        image.magnificationFilter = .linear
        image.minificationFilter = .trilinear
        image.actions = ["contents": NSNull(), "bounds": NSNull(), "position": NSNull()]
        layer?.addSublayer(image)
    }
    required init?(coder: NSCoder) { fatalError() }

    override var isFlipped: Bool { return true }
    override var acceptsFirstResponder: Bool { return true }
    override var wantsUpdateLayer: Bool { return true }
    override func updateLayer() {}

    override func layout() {
        super.layout()
        image.frame = bounds
    }

    func show(_ img: CGImage) { image.contents = img }

    /// Where the host image is drawn (aspect fit, centred), in this view's coordinates (y down).
    var imageRect: CGRect {
        let b = bounds
        guard hostW > 0, hostH > 0, b.width > 0, b.height > 0 else { return b }
        let s = min(b.width / CGFloat(hostW), b.height / CGFloat(hostH))
        let w = CGFloat(hostW) * s, h = CGFloat(hostH) * s
        return CGRect(x: (b.width - w) / 2, y: (b.height - h) / 2, width: w, height: h)
    }

    private func norm(_ p: NSPoint) -> (Double, Double) {
        let r = imageRect
        let x = Double((p.x - r.minX) / r.width), y = Double((p.y - r.minY) / r.height)
        return (min(max(x, 0), 1), min(max(y, 0), 1))
    }
    private func inside(_ p: NSPoint) -> Bool { return imageRect.contains(p) }

    /// Events built from a CGEvent (self-test) carry screen coordinates and no window.
    private func point(_ e: NSEvent) -> NSPoint {
        if e.window == nil, let w = window { return convert(w.convertPoint(fromScreen: e.locationInWindow), from: nil) }
        return convert(e.locationInWindow, from: nil)
    }

    // MARK: mouse

    override func mouseDown(with e: NSEvent) {
        window?.makeFirstResponder(self)
        guard let s = session else { return }
        let p = point(e)
        guard inside(p) else { return }
        endWheel()
        dragging = true
        let (x, y) = norm(p)
        s.touch(Int32(M_PHASE_DOWN), x, y)
    }

    override func mouseDragged(with e: NSEvent) {
        guard dragging, let s = session else { return }
        let (x, y) = norm(point(e))
        s.touch(Int32(M_PHASE_MOVE), x, y)
    }

    override func mouseUp(with e: NSEvent) {
        guard dragging else { return }
        dragging = false
        let (x, y) = norm(point(e))
        session?.touch(Int32(M_PHASE_UP), x, y)
    }

    override func scrollWheel(with e: NSEvent) {
        guard let s = session, !dragging else { return }
        if !e.momentumPhase.isEmpty { return }
        let k: CGFloat = e.hasPreciseScrollingDeltas ? 1 : 12      // a wheel "line" ≈ 12 pt
        let dx = e.scrollingDeltaX * k, dy = e.scrollingDeltaY * k
        let ending = e.phase.contains(.ended) || e.phase.contains(.cancelled)
        if !wheelActive {
            let p = point(e)
            guard !ending, inside(p), dx != 0 || dy != 0 || e.phase.contains(.began) else { return }
            wheelActive = true
            wheelPos = p
            let (x, y) = norm(p)
            s.touch(Int32(M_PHASE_DOWN), x, y)
        }
        if dx != 0 || dy != 0 {
            // y grows downward here; a positive deltaY means "content moves down" in either
            // scrolling direction setting, which is a finger moving down on the phone.
            wheelPos.x += dx
            wheelPos.y += dy
            let (x, y) = norm(wheelPos)
            s.touch(Int32(M_PHASE_MOVE), x, y)
        }
        if ending { endWheel(); return }
        if e.phase.isEmpty {
            wheelTimer?.invalidate()
            wheelTimer = Timer.scheduledTimer(withTimeInterval: 0.15, repeats: false) { [weak self] _ in self?.endWheel() }
        }
    }

    private func endWheel() {
        wheelTimer?.invalidate()
        wheelTimer = nil
        guard wheelActive else { return }
        wheelActive = false
        let (x, y) = norm(wheelPos)
        session?.touch(Int32(M_PHASE_UP), x, y)
    }

    // MARK: keyboard

    override func keyDown(with e: NSEvent) {
        guard session != nil else { super.keyDown(with: e); return }
        interpretKeyEvents([e])
    }

    override func doCommand(by sel: Selector) {
        switch sel {
        case #selector(deleteBackward(_:)): session?.text("\u{8}")
        case #selector(insertNewline(_:)): session?.text("\n")
        case #selector(insertTab(_:)): session?.text("\t")
        default: break   // arrows, Escape…: no protocol message for them (yet)
        }
    }

    @objc func paste(_ sender: Any?) {
        guard let s = pasteboard.string(forType: .string), !s.isEmpty else { return }
        session?.text(s)
    }

    func insertText(_ string: Any, replacementRange: NSRange) {
        let s = (string as? NSAttributedString)?.string ?? (string as? String) ?? ""
        marked = NSMutableAttributedString()
        if !s.isEmpty { session?.text(s) }
    }

    // An in-progress composition (dead key, IME) stays local until it's committed.
    func setMarkedText(_ string: Any, selectedRange: NSRange, replacementRange: NSRange) {
        if let a = string as? NSAttributedString { marked = NSMutableAttributedString(attributedString: a) }
        else if let s = string as? String { marked = NSMutableAttributedString(string: s) }
    }
    func unmarkText() { marked = NSMutableAttributedString() }
    func selectedRange() -> NSRange { return NSRange(location: marked.length, length: 0) }
    func markedRange() -> NSRange {
        return marked.length > 0 ? NSRange(location: 0, length: marked.length) : NSRange(location: NSNotFound, length: 0)
    }
    func hasMarkedText() -> Bool { return marked.length > 0 }
    func attributedSubstring(forProposedRange range: NSRange, actualRange: NSRangePointer?) -> NSAttributedString? { return nil }
    func validAttributesForMarkedText() -> [NSAttributedString.Key] { return [] }
    func characterIndex(for point: NSPoint) -> Int { return NSNotFound }
    /// Where the IME candidate window goes: the bottom centre of the screen image.
    func firstRect(forCharacterRange range: NSRange, actualRange: NSRangePointer?) -> NSRect {
        guard let w = window else { return .zero }
        let r = imageRect
        let local = NSRect(x: r.midX, y: r.maxY - 24, width: 1, height: 20)
        return w.convertToScreen(convert(local, to: nil))
    }
}

/// One host's screen in a window that keeps the phone's aspect ratio. Toolbar + Device menu for
/// the buttons, stats in the subtitle, automatic reconnect to a saved host after a dropped link.
final class ViewerWindowController: NSWindowController, NSWindowDelegate, NSToolbarDelegate, NSToolbarItemValidation, SessionDelegate {
    private(set) var session: Session
    let screen = ScreenView(frame: .zero)
    var onClose: (() -> Void)?
    var log: ((String) -> Void)?
    private(set) var frames = 0
    private var framesAtTick = 0
    private var bytesAtTick: UInt64 = 0
    private var statsTimer: Timer?
    private var closed = false
    private var reconnecting = false
    private let status = NSTextField(labelWithString: "")

    private static let tools: [(id: String, label: String, symbol: String, action: Selector)] = [
        ("home", "Home (⌘⇧H)", "house", #selector(home(_:))),
        ("lock", "Sleep/Wake (⌘L)", "lock", #selector(lock(_:))),
        ("unlock", "Unlock (⌘U)", "lock.open", #selector(unlock(_:))),
        ("voldown", "Volume down (⌘↓)", "speaker.wave.1", #selector(volDown(_:))),
        ("volup", "Volume up (⌘↑)", "speaker.wave.3", #selector(volUp(_:)))]

    init(session: Session) {
        self.session = session
        let hw = max(session.width, 1), hh = max(session.height, 1)
        let size = ViewerWindowController.initialSize(w: hw, h: hh)
        let w = NSWindow(contentRect: NSRect(origin: .zero, size: size),
                         styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        super.init(window: w)
        w.title = session.hostName.isEmpty ? "Host" : session.hostName
        w.isReleasedWhenClosed = false
        w.delegate = self
        w.toolbarStyle = .expanded
        let tb = NSToolbar(identifier: "viewer")
        tb.delegate = self
        tb.displayMode = .iconOnly
        tb.allowsUserCustomization = false
        w.toolbar = tb
        screen.frame = NSRect(origin: .zero, size: size)
        screen.hostW = hw
        screen.hostH = hh
        w.contentView = screen
        w.contentAspectRatio = NSSize(width: hw, height: hh)
        w.contentMinSize = NSSize(width: 200, height: 200 * CGFloat(hh) / CGFloat(hw))
        w.center()
        w.makeFirstResponder(screen)

        status.textColor = .white
        status.backgroundColor = NSColor(white: 0, alpha: 0.6)
        status.drawsBackground = true
        status.alignment = .center
        status.translatesAutoresizingMaskIntoConstraints = false
        screen.addSubview(status)
        NSLayoutConstraint.activate([
            status.centerXAnchor.constraint(equalTo: screen.centerXAnchor),
            status.centerYAnchor.constraint(equalTo: screen.centerYAnchor)])
        setStatus("Waiting for the screen…")

        attach(session)
        statsTimer = Timer.scheduledTimer(timeInterval: 1, target: self, selector: #selector(tick), userInfo: nil, repeats: true)
    }
    required init?(coder: NSCoder) { fatalError() }

    /// About 1 host pixel per screen pixel on a Retina display, within the visible screen.
    private static func initialSize(w: Int, h: Int) -> NSSize {
        let scr = NSScreen.main
        let vis = scr?.visibleFrame.size ?? NSSize(width: 1280, height: 800)
        let scale = scr?.backingScaleFactor ?? 2
        let maxH = vis.height - 90, maxW = vis.width - 40
        var hh = CGFloat(h) / scale
        hh = min(max(hh, min(480, maxH)), maxH)
        var ww = hh * CGFloat(w) / CGFloat(h)
        if ww > maxW { ww = maxW; hh = ww * CGFloat(h) / CGFloat(w) }
        return NSSize(width: ww.rounded(), height: hh.rounded())
    }

    private func attach(_ s: Session) {
        session = s
        screen.session = s.role == Int(M_ROLE_CONTROL) ? s : nil
        s.delegate = self
        s.start()
        log?("connected: \(s.hostName) \(s.width)x\(s.height) role=\(s.role)")
    }

    private func setStatus(_ s: String?) {
        status.stringValue = s.map { "  \($0)  " } ?? ""
        status.isHidden = s == nil
    }

    // MARK: session

    func session(_ s: Session, frame: CGImage) {
        guard s === session else { return }
        frames += 1
        if frames == 1 { log?("first frame \(frame.width)x\(frame.height)") }
        if !reconnecting && !status.isHidden { setStatus(nil) }
        screen.show(frame)
    }

    func sessionClosed(_ s: Session, reason: String) {
        guard s === session, !closed else { return }
        log?("session closed: \(reason)")
        // Same rule as the iOS viewer: a dropped link reconnects to a saved host by itself; a host
        // that ended the session or refused us doesn't.
        if reason == "connection lost" || reason == "host stopped responding", let host = savedHost() {
            reconnect(host, started: Date(), attempt: 1)
            return
        }
        end("Session ended", reason)
    }

    private func end(_ title: String, _ text: String) {
        closed = true
        screen.session = nil
        guard let w = window else { return }
        let a = NSAlert()
        a.messageText = title
        a.informativeText = text
        a.beginSheetModal(for: w) { _ in w.close() }
    }

    private func savedHost() -> ClientCore.SavedHost? {
        return ClientCore.shared.savedHosts().first { $0.id == session.hostID }
    }

    private func reconnect(_ host: ClientCore.SavedHost, started: Date, attempt: Int) {
        guard !closed else { return }
        reconnecting = true
        screen.session = nil
        setStatus("Connection lost. Reconnecting… (\(attempt))")
        let old = session
        let s = Session()
        s.connect(addr: old.addr, port: old.port, method: Int32(M_AUTH_TRUSTED), secret: nil, remember: false,
                  expectFP: host.fp) { [weak self] err, code in
            guard let self = self else { return }
            guard !self.closed else { if err == nil { s.disconnect() }; return }
            if err == nil {
                self.log?("reconnected after \(attempt) attempt(s)")
                self.reconnecting = false
                self.setStatus(nil)
                self.attach(s)
                return
            }
            if code == Int32(M_E_HOSTKEY) || code == Int32(M_E_UNKNOWN) || Date().timeIntervalSince(started) > 45 {
                self.end("Session ended", "Couldn't reconnect: " + (err ?? "unknown error"))
                return
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + 2) { self.reconnect(host, started: started, attempt: attempt + 1) }
        }
    }

    @objc private func tick() {
        var rtt: Int32 = -1
        var rx: UInt64 = 0
        session.stats(&rtt, &rx)
        let fps = frames - framesAtTick
        let kbs = rx >= bytesAtTick ? (rx - bytesAtTick) / 1024 : 0
        framesAtTick = frames
        bytesAtTick = rx
        window?.subtitle = reconnecting ? "reconnecting…" :
            "\(fps) fps · \(kbs) KB/s · " + (rtt >= 0 ? "\(rtt) ms" : "– ms") + (screen.session == nil ? " · view only" : "")
    }

    func windowWillClose(_ n: Notification) {
        statsTimer?.invalidate()
        statsTimer = nil
        if !closed { closed = true; session.disconnect() }
        screen.session = nil
        onClose?()
        onClose = nil
    }

    // MARK: buttons (toolbar + Device menu)

    @objc func home(_ sender: Any?) { screen.session?.button(Int32(M_BTN_HOME)) }
    @objc func lock(_ sender: Any?) { screen.session?.button(Int32(M_BTN_LOCK)) }
    @objc func unlock(_ sender: Any?) { screen.session?.intent(Int32(M_INTENT_WAKE_HOME)) }
    @objc func volUp(_ sender: Any?) { screen.session?.button(Int32(M_BTN_VOLUP)) }
    @objc func volDown(_ sender: Any?) { screen.session?.button(Int32(M_BTN_VOLDOWN)) }
    @objc func refreshScreen(_ sender: Any?) { session.keyframe() }

    func validateToolbarItem(_ item: NSToolbarItem) -> Bool { return screen.session != nil }

    func toolbarDefaultItemIdentifiers(_ t: NSToolbar) -> [NSToolbarItem.Identifier] {
        return ViewerWindowController.tools.map { NSToolbarItem.Identifier($0.id) }
    }
    func toolbarAllowedItemIdentifiers(_ t: NSToolbar) -> [NSToolbarItem.Identifier] { return toolbarDefaultItemIdentifiers(t) }

    func toolbar(_ t: NSToolbar, itemForItemIdentifier id: NSToolbarItem.Identifier,
                 willBeInsertedIntoToolbar flag: Bool) -> NSToolbarItem? {
        guard let d = ViewerWindowController.tools.first(where: { $0.id == id.rawValue }) else { return nil }
        let it = NSToolbarItem(itemIdentifier: id)
        it.label = d.label
        it.toolTip = d.label
        it.image = NSImage(systemSymbolName: d.symbol, accessibilityDescription: d.label)
        it.isBordered = true
        it.target = self
        it.action = d.action
        return it
    }

    // MARK: self-test

    /// The window as drawn on screen (own window: no screen-recording permission needed).
    func snap(_ path: String) -> Bool {
        guard let w = window,
              let img = CGWindowListCreateImage(.null, .optionIncludingWindow, CGWindowID(w.windowNumber),
                                                [.boundsIgnoreFraming, .bestResolution]),
              let dst = CGImageDestinationCreateWithURL(URL(fileURLWithPath: path) as CFURL, "public.png" as CFString, 1, nil)
        else { return false }
        CGImageDestinationAddImage(dst, img, nil)
        return CGImageDestinationFinalize(dst)
    }
}
