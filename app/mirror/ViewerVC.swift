import UIKit

/// Shows the host screen and turns touches into host input.
final class ScreenView: UIView {
    var session: Session?
    var hostW = 640, hostH = 960
    private var tracking: UITouch?

    /// Where the host image is drawn (aspect fit, centred).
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

    private func norm(_ t: UITouch) -> (Double, Double) {
        let p = t.location(in: self), r = imageRect
        return (Double((p.x - r.minX) / r.width), Double((p.y - r.minY) / r.height))
    }

    // One finger in v1: the first touch drives, others are ignored.
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard tracking == nil, let t = touches.first else { return }
        let (x, y) = norm(t)
        guard x >= 0, x <= 1, y >= 0, y <= 1 else { return }  // outside the picture
        tracking = t
        session?.touch(Int32(M_PHASE_DOWN), x, y)
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let t = tracking, touches.contains(t) else { return }
        let (x, y) = norm(t)
        session?.touch(Int32(M_PHASE_MOVE), x, y)
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let t = tracking, touches.contains(t) else { return }
        let (x, y) = norm(t)
        session?.touch(Int32(M_PHASE_UP), x, y)
        tracking = nil
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        touchesEnded(touches, with: event)
    }
}

final class ViewerVC: UIViewController, SessionDelegate {
    private let session: Session
    private let screen = ScreenView()
    private let toolbar = UIToolbar()
    private let status = UILabel()
    private var frames = 0
    private var closed = false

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
        let b = view.bounds
        let tbH: CGFloat = 44
        toolbar.frame = CGRect(x: 0, y: b.height - tbH, width: b.width, height: tbH)
        toolbar.autoresizingMask = [.flexibleWidth, .flexibleTopMargin]
        toolbar.barStyle = .black
        let flex = UIBarButtonItem(barButtonSystemItem: .flexibleSpace, target: nil, action: nil)
        func item(_ t: String, _ s: Selector) -> UIBarButtonItem { return UIBarButtonItem(title: t, style: .plain, target: self, action: s) }
        toolbar.items = [item("Home", #selector(homeTapped)), flex, item("Lock", #selector(lockTapped)), flex,
                         item("Vol−", #selector(volDownTapped)), flex, item("Vol+", #selector(volUpTapped)), flex,
                         item("Unlock", #selector(unlockTapped))]
        view.addSubview(toolbar)
        screen.frame = CGRect(x: 0, y: 0, width: b.width, height: b.height - tbH)
        screen.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        screen.backgroundColor = .black
        screen.isMultipleTouchEnabled = false
        screen.hostW = session.width
        screen.hostH = session.height
        screen.session = session.role == Int(M_ROLE_CONTROL) ? session : nil
        view.addSubview(screen)
        status.frame = CGRect(x: 0, y: screen.frame.height / 2 - 20, width: b.width, height: 40)
        status.backgroundColor = .clear
        status.textColor = .lightGray
        status.textAlignment = .center
        status.text = "Waiting for the first frame…"
        view.addSubview(status)
        session.delegate = self
        session.start()
    }

    func session(_ s: Session, frame: CGImage) {
        frames += 1
        if frames == 1 { status.removeFromSuperview() }
        screen.show(frame)
    }

    func sessionClosed(_ s: Session, reason: String) {
        guard !closed else { return }
        closed = true
        if reason != "disconnected" {
            Alert.show("Session ended", reason, cancel: "OK") { _, _ in self.navigationController?.popViewController(animated: true) }
        }
    }

    @objc private func closeTapped() {
        closed = true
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
        if !closed && navigationController?.viewControllers.contains(self) == false {
            closed = true
            session.disconnect()
        }
    }
}
