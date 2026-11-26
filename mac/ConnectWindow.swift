import AppKit

/// Saved hosts (trusted reconnect) + a "new host" form: address and the PIN shown on the phone,
/// or the host password.
final class ConnectWindowController: NSWindowController, NSTableViewDataSource, NSTableViewDelegate {
    var onConnected: ((Session) -> Void)?
    var canConnect: () -> Bool = { true }

    private(set) var hosts: [ClientCore.SavedHost] = []
    private let table = NSTableView()
    private let addr = NSTextField()
    private let secret = NSSecureTextField()
    private let mode = NSSegmentedControl(labels: ["PIN", "Password"], trackingMode: .selectOne, target: nil, action: nil)
    private let remember = NSButton(checkboxWithTitle: "Remember this Mac (password only)", target: nil, action: nil)
    private let status = NSTextField(wrappingLabelWithString: "")
    private let pairButton = NSButton(title: "Pair and Connect", target: nil, action: nil)
    private let connectButton = NSButton(title: "Connect", target: nil, action: nil)
    private let forgetButton = NSButton(title: "Forget…", target: nil, action: nil)
    private var busy = false

    convenience init() {
        let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 500, height: 440),
                         styleMask: [.titled, .closable, .miniaturizable], backing: .buffered, defer: false)
        w.title = "Mirror"
        w.isReleasedWhenClosed = false
        self.init(window: w)
        build()
        w.center()
        reload()
    }

    private func build() {
        guard let content = window?.contentView else { return }
        let savedTitle = NSTextField(labelWithString: "Saved hosts")
        savedTitle.font = .boldSystemFont(ofSize: NSFont.systemFontSize)

        for (id, title, width) in [("name", "Name", 170.0), ("addr", "Address", 190.0), ("key", "Key", 90.0)] {
            let c = NSTableColumn(identifier: NSUserInterfaceItemIdentifier(id))
            c.title = title
            c.width = CGFloat(width)
            table.addTableColumn(c)
        }
        table.dataSource = self
        table.delegate = self
        table.target = self
        table.doubleAction = #selector(connectSaved(_:))
        table.usesAlternatingRowBackgroundColors = true
        let scroll = NSScrollView()
        scroll.documentView = table
        scroll.hasVerticalScroller = true
        scroll.borderType = .bezelBorder
        scroll.heightAnchor.constraint(equalToConstant: 130).isActive = true

        connectButton.target = self
        connectButton.action = #selector(connectSaved(_:))
        forgetButton.target = self
        forgetButton.action = #selector(forget(_:))
        let savedButtons = NSStackView(views: [connectButton, forgetButton])

        let sep = NSBox()
        sep.boxType = .separator

        let newTitle = NSTextField(labelWithString: "New host")
        newTitle.font = .boldSystemFont(ofSize: NSFont.systemFontSize)
        let help = NSTextField(wrappingLabelWithString:
            "On the phone, open Mirror → Host and show a pairing PIN. Or use the host password set there.")
        help.textColor = .secondaryLabelColor

        addr.placeholderString = "192.168.0.40 or iPhone.local"
        secret.placeholderString = "6-digit PIN"
        mode.selectedSegment = 0
        mode.target = self
        mode.action = #selector(modeChanged(_:))
        remember.isEnabled = false
        let grid = NSGridView(views: [
            [NSTextField(labelWithString: "Address:"), addr],
            [NSTextField(labelWithString: "Sign in with:"), mode],
            [NSTextField(labelWithString: "PIN or password:"), secret],
            [NSGridCell.emptyContentView, remember]])
        grid.column(at: 0).xPlacement = .trailing
        grid.rowAlignment = .firstBaseline
        addr.widthAnchor.constraint(equalToConstant: 260).isActive = true
        secret.widthAnchor.constraint(equalToConstant: 260).isActive = true

        pairButton.target = self
        pairButton.action = #selector(pair(_:))
        pairButton.keyEquivalent = "\r"
        status.textColor = .secondaryLabelColor
        status.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let bottom = NSStackView(views: [status, pairButton])
        bottom.alignment = .top

        let stack = NSStackView(views: [savedTitle, scroll, savedButtons, sep, newTitle, help, grid, bottom])
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 8
        stack.edgeInsets = NSEdgeInsets(top: 16, left: 20, bottom: 16, right: 20)
        stack.translatesAutoresizingMaskIntoConstraints = false
        content.addSubview(stack)
        for v in [scroll, sep, help, bottom] { v.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -40).isActive = true }
        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: content.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            stack.topAnchor.constraint(equalTo: content.topAnchor),
            stack.bottomAnchor.constraint(lessThanOrEqualTo: content.bottomAnchor)])
    }

    func reload() {
        hosts = ClientCore.shared.savedHosts()
        table.reloadData()
        updateButtons()
    }

    private func updateButtons() {
        let sel = table.selectedRow >= 0
        connectButton.isEnabled = sel && !busy
        forgetButton.isEnabled = sel && !busy
        pairButton.isEnabled = !busy
    }

    private func say(_ s: String, error: Bool) {
        status.stringValue = s
        status.textColor = error ? .systemRed : .secondaryLabelColor
    }

    // MARK: table

    func numberOfRows(in t: NSTableView) -> Int { return hosts.count }

    func tableView(_ t: NSTableView, viewFor col: NSTableColumn?, row: Int) -> NSView? {
        let h = hosts[row]
        let text: String
        switch col?.identifier.rawValue {
        case "name": text = h.name
        case "addr":
            let port = h.port == Int32(M_PORT) ? "" : ":\(h.port)"
            text = h.addr + port + (h.ip.isEmpty || h.ip == h.addr ? "" : "  (\(h.ip))")
        default: text = ClientCore.shortFP(h.fp)
        }
        let id = NSUserInterfaceItemIdentifier("cell")
        let f = (t.makeView(withIdentifier: id, owner: nil) as? NSTextField) ?? {
            let x = NSTextField(labelWithString: "")
            x.identifier = id
            x.lineBreakMode = .byTruncatingTail
            return x
        }()
        f.stringValue = text
        return f
    }

    func tableViewSelectionDidChange(_ n: Notification) { updateButtons() }

    // MARK: actions

    @objc private func modeChanged(_ sender: Any?) {
        let pw = mode.selectedSegment == 1
        secret.placeholderString = pw ? "Host password" : "6-digit PIN"
        remember.isEnabled = pw
    }

    @objc func connectSaved(_ sender: Any?) {
        let r = table.clickedRow >= 0 ? table.clickedRow : table.selectedRow
        guard r >= 0, r < hosts.count else { return }
        let h = hosts[r]
        start(addr: h.addr, port: h.port, method: Int32(M_AUTH_TRUSTED), secret: nil, remember: false, fp: h.fp, label: h.name)
    }

    @objc func pair(_ sender: Any?) {
        let (a, p) = ConnectWindowController.parse(addr.stringValue)
        guard !a.isEmpty else { say("Type the host's address.", error: true); return }
        let pw = mode.selectedSegment == 1
        let sec = secret.stringValue
        guard !sec.isEmpty else { say(pw ? "Type the host password." : "Type the PIN shown on the phone.", error: true); return }
        start(addr: a, port: p, method: Int32(pw ? M_AUTH_PASSWORD : M_AUTH_PIN), secret: sec,
              remember: pw ? remember.state == .on : true, fp: nil, label: a)
    }

    @objc private func forget(_ sender: Any?) {
        let r = table.selectedRow
        guard r >= 0, r < hosts.count, let w = window else { return }
        let h = hosts[r]
        let a = NSAlert()
        a.messageText = "Forget “\(h.name)”?"
        a.informativeText = "This Mac will need a new PIN or the host password to connect again."
        a.addButton(withTitle: "Forget")
        a.addButton(withTitle: "Cancel")
        a.beginSheetModal(for: w) { r in
            if r == .alertFirstButtonReturn { ClientCore.shared.forget(h.id); self.reload() }
        }
    }

    /// "host" or "host:port" (IPv4 or a name; the client is IPv4 only)
    static func parse(_ s: String) -> (String, Int32) {
        let t = s.trimmingCharacters(in: .whitespacesAndNewlines)
        let parts = t.components(separatedBy: ":")
        if parts.count == 2, let p = Int32(parts[1]), p > 0, p < 65536 { return (parts[0], p) }
        return (t, Int32(M_PORT))
    }

    private func start(addr: String, port: Int32, method: Int32, secret: String?, remember: Bool, fp: String?, label: String) {
        guard !busy else { return }
        guard canConnect() else { say("Close the open viewer first (one host at a time for now).", error: true); return }
        busy = true
        updateButtons()
        say("Connecting to \(label)…", error: false)
        let s = Session()
        s.connect(addr: addr, port: port, method: method, secret: secret, remember: remember, expectFP: fp) { [weak self] err, _ in
            guard let self = self else { return }
            self.busy = false
            self.reload()
            if let err = err { self.say("Couldn't connect: \(err)", error: true); return }
            self.say("", error: false)
            self.secret.stringValue = ""
            self.onConnected?(s)
        }
    }

    // MARK: self-test hooks

    func testPair(addr a: String, secret s: String, password: Bool) {
        addr.stringValue = a
        mode.selectedSegment = password ? 1 : 0
        modeChanged(nil)
        secret.stringValue = s
        pair(nil)
    }

    func testConnectSaved(addr a: String) -> Bool {
        guard let r = hosts.firstIndex(where: { $0.addr == a || $0.ip == a }) else { return false }
        table.selectRowIndexes(IndexSet(integer: r), byExtendingSelection: false)
        connectSaved(nil)
        return true
    }

    var statusText: String { return status.stringValue }
}
