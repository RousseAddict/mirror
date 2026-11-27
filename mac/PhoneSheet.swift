import AppKit

/// The sheet for a new phone (C3, C4): "add" (an address) → "code" (the 6-digit code the phone shows)
/// or "password" (the phone's password, remembered or not). One window; its content switches.
final class PhoneSheet: NSObject, NSTextFieldDelegate {
    enum Mode { case add, code, password }
    struct Target { var name: String?; var addr: String; var port: Int32 }
    enum Result { case cancelled, connected(Session), saved(String, Int32) }

    let window = NSPanel(contentRect: NSRect(x: 0, y: 0, width: 420, height: 200),
                         styleMask: [.titled, .docModalWindow], backing: .buffered, defer: true)
    private(set) var mode: Mode
    private(set) var target: Target?
    var canConnect: () -> Bool = { true }
    var isSaved: (String, Int32) -> Bool = { _, _ in false }
    var onFinish: ((Result) -> Void)?

    private let addrField = NSTextField()
    private let codeField = NSTextField()
    private let pwField = NSSecureTextField()
    private let remember = NSButton(checkboxWithTitle: "Remember this Mac", target: nil, action: nil)
    private let message = NSTextField(wrappingLabelWithString: "")
    private let spinner = NSProgressIndicator()
    private var okButton = NSButton()
    private var cancelButton = NSButton()
    private var busy = false

    init(mode: Mode, target: Target?) {
        self.mode = mode
        self.target = target
        super.init()
        addrField.placeholderString = "192.168.1.20 or iPhone.local"
        addrField.delegate = self
        codeField.placeholderString = "······"
        codeField.font = .monospacedDigitSystemFont(ofSize: 26, weight: .semibold)
        codeField.alignment = .center
        codeField.delegate = self
        pwField.delegate = self
        addrField.widthAnchor.constraint(equalToConstant: 290).isActive = true
        codeField.widthAnchor.constraint(equalToConstant: 220).isActive = true
        pwField.widthAnchor.constraint(equalToConstant: 260).isActive = true
        remember.state = .on
        message.font = .systemFont(ofSize: 11)
        message.textColor = .systemRed
        message.preferredMaxLayoutWidth = 380
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isDisplayedWhenStopped = false
        spinner.isHidden = true
        show(mode)
    }

    func switchTo(_ m: Mode) { if !busy { show(m) } }

    func focus() {
        let f: NSView = mode == .add ? addrField : mode == .code ? codeField : pwField
        window.makeFirstResponder(f)
    }

    private func show(_ m: Mode) {
        mode = m
        message.stringValue = ""
        message.isHidden = true
        let v: NSView
        switch m {
        case .add: v = addView()
        case .code: v = codeView()
        case .password: v = passwordView()
        }
        window.contentView = v
        window.setContentSize(v.fittingSize)
        updateOK()
        focus()
    }

    // MARK: contents

    private var who: String { return target?.name ?? target?.addr ?? "the phone" }

    private func codeView() -> NSView {
        let steps = NSTextField(wrappingLabelWithString: "")
        steps.attributedStringValue = PhoneSheet.steps(on: target?.name ?? "the phone")
        steps.preferredMaxLayoutWidth = 322
        let label = NSTextField(labelWithString: "Pairing code")
        label.font = .systemFont(ofSize: 11)
        label.textColor = .secondaryLabelColor
        let hint = small("The code works for 2 minutes. After pairing, this Mac is remembered: next time, just Connect.", width: 330)
        hint.alignment = .center
        let mid = NSStackView(views: [label, codeField, hint])
        mid.orientation = .vertical
        mid.alignment = .centerX
        mid.spacing = 6
        mid.widthAnchor.constraint(equalToConstant: 380).isActive = true
        return stack([header("Pair with \(who)", steps), mid, message,
                      buttons(link: ("Use the phone's password instead", #selector(usePassword(_:))), ok: "Pair")])
    }

    private func passwordView() -> NSView {
        let body = NSTextField(wrappingLabelWithString: "The password set on the phone in Mirror → This device → Password…")
        body.font = .systemFont(ofSize: 12)
        body.preferredMaxLayoutWidth = 322
        let remHint = NSStackView(views: [small("Next time, connect without the password. Turn off for a one-time session.",
                                                width: 240)])
        remHint.edgeInsets = NSEdgeInsets(top: 0, left: 20, bottom: 0, right: 0)   // under the checkbox's title
        let rem = NSStackView(views: [remember, remHint])
        rem.orientation = .vertical
        rem.alignment = .leading
        rem.spacing = 3
        let grid = NSGridView(views: [[NSTextField(labelWithString: "Password:"), pwField], [NSGridCell.emptyContentView, rem]])
        grid.column(at: 0).xPlacement = .trailing
        grid.rowAlignment = .firstBaseline
        grid.columnSpacing = 10
        grid.rowSpacing = 10
        grid.column(at: 0).width = 80
        return stack([header("Connect to \(who) with its password", body), grid, message,
                      buttons(link: ("Use a pairing code instead", #selector(useCode(_:))), ok: "Connect")])
    }

    private func addView() -> NSView {
        let title = NSTextField(labelWithString: "Add a phone by address")
        title.font = .boldSystemFont(ofSize: 13)
        let body = NSTextField(wrappingLabelWithString: "For a phone that isn't listed under Nearby, for example on another network.")
        body.font = .systemFont(ofSize: 12)
        body.preferredMaxLayoutWidth = 380
        let intro = NSStackView(views: [title, body])
        intro.orientation = .vertical
        intro.alignment = .leading
        intro.spacing = 6
        let grid = NSGridView(views: [[NSTextField(labelWithString: "Address:"), addrField],
                                      [NSGridCell.emptyContentView, small("Port 5959 unless you add one, as in 192.168.1.20:6000.", width: 290)]])
        grid.column(at: 0).xPlacement = .trailing
        grid.rowAlignment = .firstBaseline
        grid.columnSpacing = 10
        grid.rowSpacing = 6
        grid.column(at: 0).width = 70
        return stack([intro, grid, message, buttons(link: nil, ok: "Next")])
    }

    private func stack(_ views: [NSView]) -> NSView {
        let s = NSStackView(views: views)
        s.orientation = .vertical
        s.alignment = .leading
        s.spacing = 12
        s.edgeInsets = NSEdgeInsets(top: 20, left: 20, bottom: 20, right: 20)
        s.widthAnchor.constraint(equalToConstant: 420).isActive = true
        return s
    }

    private func header(_ title: String, _ body: NSView) -> NSView {
        let icon = NSImageView(image: NSApp.applicationIconImage)
        icon.imageScaling = .scaleProportionallyUpOrDown
        icon.widthAnchor.constraint(equalToConstant: 44).isActive = true
        icon.heightAnchor.constraint(equalToConstant: 44).isActive = true
        let t = NSTextField(wrappingLabelWithString: title)
        t.font = .boldSystemFont(ofSize: 13)
        t.preferredMaxLayoutWidth = 322
        let col = NSStackView(views: [t, body])
        col.orientation = .vertical
        col.alignment = .leading
        col.spacing = 6
        let row = NSStackView(views: [icon, col])
        row.alignment = .top
        row.spacing = 14
        return row
    }

    private func small(_ s: String, width: CGFloat) -> NSTextField {
        let f = NSTextField(wrappingLabelWithString: s)
        f.font = .systemFont(ofSize: 11)
        f.textColor = .secondaryLabelColor
        f.preferredMaxLayoutWidth = width
        return f
    }

    private func buttons(link: (String, Selector)?, ok: String) -> NSView {
        let s = NSStackView()
        s.spacing = 8
        s.alignment = .centerY
        if let l = link {
            let b = NSButton(title: l.0, target: self, action: l.1)
            b.isBordered = false
            b.attributedTitle = NSAttributedString(string: l.0, attributes: [
                .foregroundColor: NSColor.linkColor, .font: NSFont.systemFont(ofSize: 12)])
            b.setContentCompressionResistancePriority(.required, for: .horizontal)
            s.addView(b, in: .leading)
        }
        cancelButton = NSButton(title: "Cancel", target: self, action: #selector(cancel(_:)))
        cancelButton.keyEquivalent = "\u{1b}"
        okButton = NSButton(title: ok, target: self, action: #selector(confirm(_:)))
        okButton.keyEquivalent = "\r"
        for b in [cancelButton, okButton] {
            b.bezelStyle = .rounded
            b.widthAnchor.constraint(greaterThanOrEqualToConstant: 76).isActive = true
        }
        s.addView(spinner, in: .trailing)
        s.addView(cancelButton, in: .trailing)
        s.addView(okButton, in: .trailing)
        s.widthAnchor.constraint(equalToConstant: 380).isActive = true
        return s
    }

    static func steps(on name: String) -> NSAttributedString {
        let p = NSMutableParagraphStyle()
        p.tabStops = [NSTextTab(textAlignment: .left, location: 16)]
        p.headIndent = 16
        p.paragraphSpacing = 3
        let a: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: 12), .paragraphStyle: p,
                                                 .foregroundColor: NSColor.labelColor]
        var b = a
        b[.font] = NSFont.boldSystemFont(ofSize: 12)
        let s = NSMutableAttributedString(string: "1.\tOn \(name), open Mirror → This device.\n2.\tTap ", attributes: a)
        s.append(NSAttributedString(string: "Pair new device…", attributes: b))
        s.append(NSAttributedString(string: "\n3.\tType the 6-digit code it shows.", attributes: a))
        return s
    }

    // MARK: input

    func controlTextDidChange(_ n: Notification) {
        if (n.object as? NSTextField) === codeField {
            let d = PhoneSheet.digits(codeField.stringValue)
            if d != codeField.stringValue { codeField.stringValue = d }
        }
        updateOK()
    }

    private static func digits(_ s: String) -> String {
        return String(s.filter { $0.isASCII && $0.isNumber }.prefix(6))
    }

    func setAddress(_ s: String) { addrField.stringValue = s; updateOK() }
    func setCode(_ s: String) {
        codeField.stringValue = PhoneSheet.digits(s)
        codeField.currentEditor()?.selectedRange = NSRange(location: codeField.stringValue.count, length: 0)
        updateOK()
    }
    func setPassword(_ s: String) {
        pwField.stringValue = s
        pwField.currentEditor()?.selectedRange = NSRange(location: s.count, length: 0)
        updateOK()
    }
    func setRemember(_ on: Bool) { remember.state = on ? .on : .off }

    private func updateOK() {
        switch mode {
        case .add: okButton.isEnabled = !busy && !addrField.stringValue.trimmingCharacters(in: .whitespaces).isEmpty
        case .code: okButton.isEnabled = !busy && codeField.stringValue.count == 6
        case .password: okButton.isEnabled = !busy && !pwField.stringValue.isEmpty
        }
        cancelButton.isEnabled = !busy
    }

    private func setBusy(_ b: Bool) {
        busy = b
        spinner.isHidden = !b   // hidden views leave the stack: the link keeps its room
        if b { spinner.startAnimation(nil) } else { spinner.stopAnimation(nil) }
        for f in [addrField, codeField, pwField] as [NSTextField] { f.isEnabled = !b }
        remember.isEnabled = !b
        updateOK()
    }

    private func say(_ s: String) {
        message.stringValue = s
        message.isHidden = s.isEmpty
        if let v = window.contentView { window.setContentSize(v.fittingSize) }
    }

    @objc private func usePassword(_ sender: Any?) { switchTo(.password) }
    @objc private func useCode(_ sender: Any?) { switchTo(.code) }

    @objc func cancel(_ sender: Any?) {
        guard !busy else { return }
        onFinish?(.cancelled)
    }

    @objc func confirm(_ sender: Any?) {
        guard !busy else { return }
        switch mode {
        case .add:
            let (a, p) = ConnectWindowController.parse(addrField.stringValue)
            guard !a.isEmpty else { return }
            if isSaved(a, p) { onFinish?(.saved(a, p)); return }
            target = Target(name: nil, addr: a, port: p)
            show(.code)
        case .code, .password:
            guard let t = target else { return }
            let pw = mode == .password
            let secret = pw ? pwField.stringValue : codeField.stringValue
            guard pw ? !secret.isEmpty : secret.count == 6 else { return }
            guard canConnect() else { say("Close the open phone window first (one phone at a time for now)."); return }
            say("")
            setBusy(true)
            let s = Session()
            s.connect(addr: t.addr, port: t.port, method: Int32(pw ? M_AUTH_PASSWORD : M_AUTH_PIN), secret: secret,
                      remember: pw ? remember.state == .on : true, expectFP: nil) { [weak self] err, code in
                guard let self = self else { if err == nil { s.disconnect() }; return }
                self.setBusy(false)
                if let err = err { self.say(PhoneSheet.explain(code, err, password: pw)); return }
                self.onFinish?(.connected(s))
            }
        }
    }

    static func explain(_ code: Int32, _ err: String, password: Bool) -> String {
        switch code {
        case Int32(M_E_AUTH):
            return password ? "Wrong password. Check it on the phone and try again."
                            : "Wrong code. Check the code on the phone and try again."
        case Int32(M_E_WINDOW): return "The phone isn't showing a code right now. Tap Pair new device… on it, then type the new code."
        case Int32(M_E_NOMETHOD): return "This phone has no password set. Use a pairing code instead."
        case Int32(M_E_RATE):   // the phone doubles its wait after each wrong password; libmirror passes it on
            if let r = err.range(of: "retry in [0-9]+ s", options: .regularExpression),
               let n = Int(err[r].filter { $0.isNumber }) {
                let wait = n >= 90 ? "\((n + 59) / 60) minutes" : n == 1 ? "1 second" : "\(n) seconds"
                return "Too many tries. Try again in \(wait)."
            }
            return "Too many tries. Wait a moment, then try again."
        case Int32(M_E_PROTO): return "Couldn't reach the phone: \(err)."
        default: return "The phone refused: \(err)."
        }
    }

    func describe() -> String {
        let m = mode == .add ? "add" : mode == .code ? "code" : "password"
        var s = "\(m) \(who) ok=\(okButton.title)\(okButton.isEnabled ? "" : "(disabled)")"
        if busy { s += " busy" }
        if !message.isHidden { s += " message: \(message.stringValue)" }
        return s
    }
}
