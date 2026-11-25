import UIKit

/// Shows the host screen and turns touches into host input.
///
/// One finger drives the host. Its first 120 ms are held back so a second finger can turn the
/// gesture into a local pinch/pan (zoom) instead of a tap on the host. Taps shorter than that
/// are sent as down+up on release, so they aren't delayed.
final class ScreenView: UIView {
    var session: Session?
    var hostW = 640, hostH = 960

    private var tracking: UITouch?        // DOWN sent
    private var pending: UITouch?         // first finger, not sent yet
    private var pendingStart = CGPoint.zero
    private var pendingTimer: Timer?

    /// Where the host image is drawn (aspect fit, centred), in this view's own coordinates.
    var imageRect: CGRect {
        let b = bounds
        guard hostW > 0, hostH > 0, b.width > 0, b.height > 0 else { return b }
        let s = min(b.width / CGFloat(hostW), b.height / CGFloat(hostH))
        let w = CGFloat(hostW) * s, h = CGFloat(hostH) * s
        return CGRect(x: (b.width - w) / 2, y: (b.height - h) / 2, width: w, height: h)
    }

    func show(_ img: CGImage) {
        layer.contents = img
        layer.contentsGravity = CALayerContentsGravity.resizeAspect
    }

    // location(in: self) ignores our zoom transform, so the mapping stays right when zoomed
    private func norm(_ p: CGPoint) -> (Double, Double) {
        let r = imageRect
        return (Double((p.x - r.minX) / r.width), Double((p.y - r.minY) / r.height))
    }
    private func inside(_ p: CGPoint) -> Bool { let (x, y) = norm(p); return x >= 0 && x <= 1 && y >= 0 && y <= 1 }

    private func flushPending(to t: UITouch?) {
        pendingTimer?.invalidate()
        pendingTimer = nil
        guard let p = pending else { return }
        pending = nil
        tracking = p
        let (x, y) = norm(pendingStart)
        session?.touch(Int32(M_PHASE_DOWN), x, y)
        if let t = t {
            let (mx, my) = norm(t.location(in: self))
            session?.touch(Int32(M_PHASE_MOVE), mx, my)
        }
    }

    @objc private func pendingFired() { flushPending(to: pending) }

    private func dropPending() {
        pendingTimer?.invalidate()
        pendingTimer = nil
        pending = nil
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        let all = event?.allTouches?.count ?? touches.count
        if all > 1 {   // a second finger: local gesture, unless the host already has the first
            if pending != nil { dropPending() }
            return
        }
        guard tracking == nil, pending == nil, let t = touches.first else { return }
        let p = t.location(in: self)
        guard inside(p) else { return }
        pending = t
        pendingStart = p
        let tm = Timer(timeInterval: 0.12, target: self, selector: #selector(pendingFired), userInfo: nil, repeats: false)
        RunLoop.main.add(tm, forMode: .common)
        pendingTimer = tm
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let p = pending, touches.contains(p) {
            let q = p.location(in: self)
            if hypot(q.x - pendingStart.x, q.y - pendingStart.y) > 8 { flushPending(to: p) }
            return
        }
        guard let t = tracking, touches.contains(t) else { return }
        let (x, y) = norm(t.location(in: self))
        session?.touch(Int32(M_PHASE_MOVE), x, y)
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let p = pending, touches.contains(p) { flushPending(to: nil) }   // quick tap: down now, up below
        guard let t = tracking, touches.contains(t) else { return }
        let (x, y) = norm(t.location(in: self))
        session?.touch(Int32(M_PHASE_UP), x, y)
        tracking = nil
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let p = pending, touches.contains(p) { dropPending(); return }   // became a pinch: nothing sent
        touchesEnded(touches, with: event)
    }
}

final class ViewerVC: UIViewController, SessionDelegate, UITextFieldDelegate {
    private var session: Session
    private let screen = ScreenView()
    private let clip = UIView()                 // holds the (zoomable) screen, clips it
    private let toolbar = UIToolbar()
    private let status = UILabel()
    private let stats = UILabel()
    private let typer = UITextField()           // invisible; its keyboard is the remote keyboard
    private static let sentinel = "\u{200B}"   // keeps backspace reporting even on "empty"
    private var frames = 0, framesAtTick = 0
    private var bytesAtTick: UInt64 = 0
    private var statsTimer: Timer?
    private var closed = false
    private var reconnecting = false
    private var zoom: CGFloat = 1, panX: CGFloat = 0, panY: CGFloat = 0
    private var pinchBase: CGFloat = 1
    private var panBase = CGPoint.zero
    private var kbTop: CGFloat = 0              // 0 = keyboard hidden

    init(session: Session) {
        self.session = session
        super.init(nibName: nil, bundle: nil)
        hidesBottomBarWhenPushed = true
    }
    required init?(coder: NSCoder) { fatalError() }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .black
        // Modern UIKit (arm64 slice, SDK 15): keep the picture out from under the bars.
        // The selector doesn't exist on iOS 6, hence the runtime check.
        if responds(to: #selector(setter: UIViewController.edgesForExtendedLayout)) { edgesForExtendedLayout = [] }
        title = session.hostName.isEmpty ? "Host" : session.hostName
        navigationItem.rightBarButtonItem = UIBarButtonItem(title: "Close", style: .plain, target: self, action: #selector(closeTapped))
    }

    private var built = false
    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        guard !built else { return }
        built = true
        let flex = UIBarButtonItem(barButtonSystemItem: .flexibleSpace, target: nil, action: nil)
        func item(_ t: String, _ s: Selector) -> UIBarButtonItem { return UIBarButtonItem(title: t, style: .plain, target: self, action: s) }
        toolbar.barStyle = .black
        toolbar.items = [item("Home", #selector(homeTapped)), flex, item("Lock", #selector(lockTapped)), flex,
                         item("V−", #selector(volDownTapped)), flex, item("V+", #selector(volUpTapped)), flex,
                         item("Unlock", #selector(unlockTapped)), flex, item("Type", #selector(typeTapped))]
        view.addSubview(toolbar)

        clip.clipsToBounds = true
        clip.backgroundColor = .black
        view.addSubview(clip)
        screen.backgroundColor = .black
        screen.isMultipleTouchEnabled = true
        screen.hostW = session.width
        screen.hostH = session.height
        screen.session = session.role == Int(M_ROLE_CONTROL) ? session : nil
        clip.addSubview(screen)
        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(pinched(_:)))
        let pan = UIPanGestureRecognizer(target: self, action: #selector(panned(_:)))
        pan.minimumNumberOfTouches = 2
        pan.maximumNumberOfTouches = 2
        let reset = UITapGestureRecognizer(target: self, action: #selector(resetZoom))
        reset.numberOfTouchesRequired = 2
        reset.numberOfTapsRequired = 2
        for g in [pinch, pan, reset] as [UIGestureRecognizer] { screen.addGestureRecognizer(g) }

        typer.frame = CGRect(x: 0, y: 0, width: 1, height: 1)
        typer.alpha = 0.02
        typer.delegate = self
        typer.autocorrectionType = .no
        typer.autocapitalizationType = .none
        typer.spellCheckingType = .no
        typer.text = ViewerVC.sentinel
        view.addSubview(typer)

        stats.backgroundColor = UIColor(white: 0, alpha: 0.45)
        stats.textColor = UIColor(white: 1, alpha: 0.85)
        stats.font = UIFont.systemFont(ofSize: 10)
        stats.textAlignment = .center
        view.addSubview(stats)

        status.backgroundColor = UIColor(white: 0, alpha: 0.6)   // readable over any picture
        status.textColor = .white
        status.textAlignment = .center
        status.numberOfLines = 2
        status.text = "Waiting for the first frame…"
        view.addSubview(status)
        layout(view.bounds)

        let nc = NotificationCenter.default
        nc.addObserver(self, selector: #selector(keyboardWillShow(_:)), name: UIResponder.keyboardWillShowNotification, object: nil)
        nc.addObserver(self, selector: #selector(keyboardWillHide(_:)), name: UIResponder.keyboardWillHideNotification, object: nil)
        let t = Timer(timeInterval: 1, target: self, selector: #selector(tick), userInfo: nil, repeats: true)
        RunLoop.main.add(t, forMode: .common)
        statsTimer = t

        session.delegate = self
        session.start()
    }

    /// Frames from the view's bounds; the keyboard (when up) pushes the toolbar above it.
    private func layout(_ b: CGRect) {
        let tbH: CGFloat = 44
        let bottom = kbTop > 0 ? min(kbTop, b.height) : b.height
        toolbar.frame = CGRect(x: 0, y: bottom - tbH, width: b.width, height: tbH)
        clip.frame = CGRect(x: 0, y: 0, width: b.width, height: max(bottom - tbH, 60))
        screen.transform = CGAffineTransform.identity
        screen.frame = clip.bounds
        applyZoom()
        stats.frame = CGRect(x: 0, y: 0, width: b.width, height: 14)
        status.frame = CGRect(x: 0, y: clip.frame.height / 2 - 24, width: b.width, height: 48)
    }

    // MARK: zoom (two fingers; a two-finger double tap resets)
    private func applyZoom() {
        zoom = max(1, min(zoom, 4))
        let w = clip.bounds.width, h = clip.bounds.height
        let mx = (zoom - 1) * w / 2, my = (zoom - 1) * h / 2
        panX = max(-mx, min(panX, mx))
        panY = max(-my, min(panY, my))
        screen.transform = CGAffineTransform(a: zoom, b: 0, c: 0, d: zoom, tx: panX, ty: panY)
    }
    @objc private func pinched(_ g: UIPinchGestureRecognizer) {
        if g.state == .began { pinchBase = zoom }
        zoom = pinchBase * g.scale
        applyZoom()
    }
    @objc private func panned(_ g: UIPanGestureRecognizer) {
        if g.state == .began { panBase = CGPoint(x: panX, y: panY) }
        let t = g.translation(in: clip)
        panX = panBase.x + t.x
        panY = panBase.y + t.y
        applyZoom()
    }
    @objc private func resetZoom() { zoom = 1; panX = 0; panY = 0; applyZoom() }

    // MARK: remote keyboard
    @objc private func typeTapped() {
        if typer.isFirstResponder { typer.resignFirstResponder() } else { typer.becomeFirstResponder() }
    }

    func textField(_ tf: UITextField, shouldChangeCharactersIn range: NSRange, replacementString s: String) -> Bool {
        if s.isEmpty {
            if range.length > 0 { session.text(String(repeating: "\u{8}", count: range.length)) }
        } else {
            session.text(s)
        }
        tf.text = ViewerVC.sentinel
        return false
    }

    func textFieldShouldReturn(_ tf: UITextField) -> Bool {
        session.text("\n")
        return false
    }

    @objc private func keyboardWillShow(_ n: Notification) {
        guard let v = n.userInfo?[UIResponder.keyboardFrameEndUserInfoKey] as? NSValue else { return }
        let kb = view.convert(v.cgRectValue, from: nil)
        kbTop = kb.minY
        layout(view.bounds)
    }
    @objc private func keyboardWillHide(_ n: Notification) {
        kbTop = 0
        layout(view.bounds)
    }

    // MARK: stats line: fps · KB/s · ping
    @objc private func tick() {
        var rtt: Int32 = -1
        var rx: UInt64 = 0
        session.stats(&rtt, &rx)
        let fps = frames - framesAtTick
        let kbs = rx >= bytesAtTick ? (rx - bytesAtTick) / 1024 : 0
        framesAtTick = frames
        bytesAtTick = rx
        if reconnecting { return }
        stats.text = "\(fps) fps · \(kbs) KB/s · " + (rtt >= 0 ? "\(rtt) ms" : "– ms") +
            (zoom > 1.01 ? String(format: " · %.1f×", Double(zoom)) : "")
    }

    // MARK: session
    func session(_ s: Session, frame: CGImage) {
        guard s === session else { return }
        frames += 1
        if status.superview != nil && !reconnecting { status.removeFromSuperview() }
        screen.show(frame)
    }

    func sessionClosed(_ s: Session, reason: String) {
        guard s === session, !closed else { return }
        // A dropped link (Wi-Fi nap, roaming) reconnects by itself to a saved host. A host that
        // ended the session (turned off) or refused us doesn't.
        if reason == "connection lost" || reason == "host stopped responding", let host = savedHost() {
            mb_crumb("viewer: \(reason), reconnecting")
            reconnect(host, started: Date(), attempt: 1)
            return
        }
        closed = true
        typer.resignFirstResponder()
        Alert.show("Session ended", reason, cancel: "OK") { _, _ in self.navigationController?.popViewController(animated: true) }
    }

    private func savedHost() -> ClientCore.SavedHost? {
        return ClientCore.shared.savedHosts().first { $0.id == session.hostID }
    }

    private func reconnect(_ host: ClientCore.SavedHost, started: Date, attempt: Int) {
        guard !closed else { return }
        reconnecting = true
        stats.text = "reconnecting…"
        status.text = "Connection lost.\nReconnecting… (\(attempt))"
        if status.superview == nil { view.addSubview(status) }
        let s = Session()
        s.connect(addr: session.addr, port: session.port, method: Int32(M_AUTH_TRUSTED), secret: nil, remember: false,
                  expectFP: host.fp) { err, code in
            guard !self.closed else { if err == nil { s.disconnect() }; return }
            if err == nil {
                mb_crumb("viewer: reconnected after \(attempt) attempt(s)")
                self.reconnecting = false
                self.session = s
                self.screen.session = s.role == Int(M_ROLE_CONTROL) ? s : nil
                s.delegate = self
                s.start()
                self.status.removeFromSuperview()
                return
            }
            // wrong key or revoked: stop; otherwise retry every 2 s for 45 s
            if code == Int32(M_E_HOSTKEY) || code == Int32(M_E_UNKNOWN) || Date().timeIntervalSince(started) > 45 {
                self.closed = true
                self.typer.resignFirstResponder()
                Alert.show("Session ended", "Couldn't reconnect: " + (err ?? "unknown error"), cancel: "OK") { _, _ in
                    self.navigationController?.popViewController(animated: true)
                }
                return
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + 2) { self.reconnect(host, started: started, attempt: attempt + 1) }
        }
    }

    @objc private func closeTapped() {
        closed = true
        typer.resignFirstResponder()
        session.disconnect()
        navigationController?.popViewController(animated: true)
    }
    @objc private func homeTapped() { session.button(Int32(M_BTN_HOME)) }
    @objc private func lockTapped() { session.button(Int32(M_BTN_LOCK)) }
    @objc private func volUpTapped() { session.button(Int32(M_BTN_VOLUP)) }
    @objc private func volDownTapped() { session.button(Int32(M_BTN_VOLDOWN)) }
    @objc private func unlockTapped() { session.intent(Int32(M_INTENT_WAKE_HOME)) }

    override func viewWillDisappear(_ animated: Bool) {
        super.viewWillDisappear(animated)
        if navigationController?.viewControllers.contains(self) == false {
            statsTimer?.invalidate()
            statsTimer = nil
            NotificationCenter.default.removeObserver(self)
            if !closed {
                closed = true
                session.disconnect()
            }
        }
    }
}
