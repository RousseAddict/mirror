import AppKit

/// The phones window (docs/research/08-mac-connect-window.md, C1–C8).
/// - One list: "My phones" (saved hosts) and "Nearby" (Bonjour, not paired yet), merged by host ID.
/// - One default button that follows the selection (Connect, Pair…, Show Window, Try Again);
///   Return and double-click do the same.
/// - Pairing and "+ by address" happen in a sheet (PhoneSheet).
/// - Status sits on the row and in one line under the list; errors come with their fix.
final class ConnectWindowController: NSWindowController, NSTableViewDataSource, NSTableViewDelegate, NSMenuDelegate {
    var onConnected: ((Session) -> Void)?
    var canConnect: () -> Bool = { true }
    /// Host ID of the phone whose viewer is open (C8: one phone at a time), and how to show it.
    var openHostID: String? { didSet { refresh() } }
    var showViewer: (() -> Void)?

    struct Phone {
        let key: String          // "s:<host id>" saved, "n:<host id>" nearby
        let name: String
        let addr: String         // where to connect: the live Bonjour address if seen, else the saved one
        let port: Int32
        let shown: String        // the address shown on the row
        let online: Bool         // seen on Bonjour right now
        let saved: ClientCore.SavedHost?
        let hostID: String
    }
    private enum Row { case header(String, searching: Bool), phone(Phone), note(String) }

    private var saved: [ClientCore.SavedHost] = []
    private let nearby = NearbyBrowser()
    private var rows: [Row] = []
    private var selectedKey: String?
    private var connectingKey: String?
    private var errorKey: String?
    private var errorDetail = ""
    private var adjusting = false
    private var built = false
    private var alert: NSAlert?

    private let table = NSTableView()
    private let scroll = NSScrollView()
    private let emptyView = NSStackView()
    private let plusMinus = NSSegmentedControl()
    private let lineSpinner = NSProgressIndicator()
    private let lineIcon = NSImageView()
    private let line = NSTextField(wrappingLabelWithString: "")
    private let primary = NSButton(title: "Connect", target: nil, action: nil)
    private(set) var sheet: PhoneSheet?

    convenience init() {
        let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 560, height: 432),
                         styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        w.title = "Mirror"
        w.isReleasedWhenClosed = false
        w.contentMinSize = NSSize(width: 460, height: 340)
        self.init(window: w)
        build()
        built = true
        w.center()
        nearby.onChange = { [weak self] in self?.refresh() }
        // MIRROR_NO_BONJOUR: tests that must not see the phones on the network (the empty state)
        if ProcessInfo.processInfo.environment["MIRROR_NO_BONJOUR"] == nil { nearby.start() }
        reload()
    }

    private func build() {
        guard let content = window?.contentView else { return }
        let col = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("phone"))
        col.resizingMask = .autoresizingMask
        table.addTableColumn(col)
        table.headerView = nil
        table.style = .inset
        table.columnAutoresizingStyle = .uniformColumnAutoresizingStyle
        table.dataSource = self
        table.delegate = self
        table.target = self
        table.doubleAction = #selector(doubleClicked(_:))
        let menu = NSMenu()
        menu.delegate = self
        menu.autoenablesItems = false
        table.menu = menu
        scroll.documentView = table
        scroll.hasVerticalScroller = true
        scroll.borderType = .bezelBorder
        scroll.translatesAutoresizingMaskIntoConstraints = false

        // C6: nothing saved, nothing nearby
        let art = NSImageView()
        art.image = NSImage(systemSymbolName: "laptopcomputer.and.iphone", accessibilityDescription: nil)?
            .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 40, weight: .light))
        art.contentTintColor = .secondaryLabelColor
        let title = NSTextField(labelWithString: "No phones yet")
        title.font = .systemFont(ofSize: 15, weight: .semibold)
        let text = NSTextField(wrappingLabelWithString:
            "On the iPhone, open Mirror → This device and turn Host on. Phones on this Wi-Fi show up here by themselves.")
        text.alignment = .center
        text.font = .systemFont(ofSize: 12)
        text.textColor = .secondaryLabelColor
        text.preferredMaxLayoutWidth = 340
        let add = NSButton(title: "Add by Address…", target: self, action: #selector(addByAddress(_:)))
        add.bezelStyle = .rounded
        for v in [art, title, text, add] { emptyView.addArrangedSubview(v) }
        emptyView.orientation = .vertical
        emptyView.alignment = .centerX
        emptyView.spacing = 10
        emptyView.setCustomSpacing(14, after: text)
        emptyView.translatesAutoresizingMaskIntoConstraints = false
        emptyView.isHidden = true

        plusMinus.segmentCount = 2
        plusMinus.setImage(NSImage(named: NSImage.addTemplateName), forSegment: 0)
        plusMinus.setImage(NSImage(named: NSImage.removeTemplateName), forSegment: 1)
        plusMinus.setToolTip("Add a phone by address", forSegment: 0)
        plusMinus.setToolTip("Forget the selected phone…", forSegment: 1)
        plusMinus.segmentStyle = .smallSquare
        plusMinus.trackingMode = .momentary
        plusMinus.target = self
        plusMinus.action = #selector(plusMinusClicked(_:))
        for i in 0..<2 { plusMinus.setWidth(26, forSegment: i) }

        lineSpinner.style = .spinning
        lineSpinner.controlSize = .small
        lineSpinner.isDisplayedWhenStopped = false
        lineIcon.isHidden = true
        line.font = .systemFont(ofSize: 11)
        line.textColor = .secondaryLabelColor
        line.maximumNumberOfLines = 3
        line.setContentHuggingPriority(.defaultLow, for: .horizontal)
        line.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let lineRow = NSStackView(views: [lineSpinner, lineIcon, line])
        lineRow.spacing = 6
        lineRow.alignment = .centerY

        primary.bezelStyle = .rounded
        primary.keyEquivalent = "\r"
        primary.target = self
        primary.action = #selector(primaryAction(_:))
        primary.widthAnchor.constraint(greaterThanOrEqualToConstant: 96).isActive = true
        primary.setContentHuggingPriority(.required, for: .horizontal)

        let bar = NSStackView(views: [plusMinus, lineRow, primary])
        bar.spacing = 12
        bar.alignment = .centerY
        bar.distribution = .fill   // the status line takes the slack: the button sits flush right
        plusMinus.setContentHuggingPriority(.required, for: .horizontal)
        lineRow.setHuggingPriority(NSLayoutConstraint.Priority(1), for: .horizontal)
        bar.translatesAutoresizingMaskIntoConstraints = false

        content.addSubview(scroll)
        content.addSubview(emptyView)
        content.addSubview(bar)
        NSLayoutConstraint.activate([
            scroll.topAnchor.constraint(equalTo: content.topAnchor, constant: 14),
            scroll.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 20),
            scroll.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: -20),
            bar.topAnchor.constraint(equalTo: scroll.bottomAnchor, constant: 10),
            bar.leadingAnchor.constraint(equalTo: scroll.leadingAnchor),
            bar.trailingAnchor.constraint(equalTo: scroll.trailingAnchor),
            bar.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: -16),
            bar.heightAnchor.constraint(greaterThanOrEqualToConstant: 30),
            emptyView.centerXAnchor.constraint(equalTo: scroll.centerXAnchor),
            emptyView.centerYAnchor.constraint(equalTo: scroll.centerYAnchor),
            emptyView.widthAnchor.constraint(lessThanOrEqualTo: scroll.widthAnchor, constant: -40)])
    }

    // MARK: model

    /// Re-read the saved hosts (after pairing, forgetting, a viewer closing) and redraw.
    func reload() {
        saved = ClientCore.shared.savedHosts()
        refresh()
    }

    /// Merge saved hosts with what Bonjour sees and rebuild the rows, keeping the selection.
    private func refresh() {
        guard built else { return }
        var mine: [Phone] = [], near: [Phone] = []
        let found = nearby.found
        for h in saved {
            let live = found.first { !$0.id.isEmpty && $0.id == h.id }
            mine.append(Phone(key: "s:" + h.id, name: h.name, addr: live?.connectAddr ?? h.addr, port: live?.port ?? h.port,
                              shown: live?.ipv4 ?? (h.ip.isEmpty ? h.addr : h.ip), online: live != nil, saved: h, hostID: h.id))
        }
        let ids = Set(saved.map { $0.id })
        for f in found where f.id.isEmpty || !ids.contains(f.id) {
            near.append(Phone(key: "n:" + (f.id.isEmpty ? f.name : f.id), name: f.name, addr: f.connectAddr, port: f.port,
                              shown: f.ipv4 ?? f.host, online: true, saved: nil, hostID: f.id))
        }
        // By name: the saved-hosts file moves a phone to its end at each connect, which would reshuffle the list
        let byName = { (a: Phone, b: Phone) in a.name.localizedStandardCompare(b.name) == .orderedAscending }
        mine.sort(by: byName)
        near.sort(by: byName)
        rows = []
        if !mine.isEmpty {
            rows.append(.header("My phones", searching: false))
            rows += mine.map { Row.phone($0) }
        }
        let empty = mine.isEmpty && near.isEmpty
        if !empty {
            rows.append(.header("Nearby", searching: true))
            if near.isEmpty { rows.append(.note("Phones on this Wi-Fi with Host turned on show up here.")) }
            rows += near.map { Row.phone($0) }
        }
        emptyView.isHidden = !empty
        adjusting = true
        table.reloadData()
        if let i = selectedKey.flatMap({ rowIndex($0) }) ?? firstPhoneRow() {
            table.selectRowIndexes(IndexSet(integer: i), byExtendingSelection: false)
        } else {
            table.deselectAll(nil)
        }
        adjusting = false
        selectedKey = selectedPhone?.key
        updateBar()
    }

    /// Row contents changed (connecting, error, viewer), not the list: redraw in place.
    private func redraw() {
        if !rows.isEmpty {
            table.reloadData(forRowIndexes: IndexSet(integersIn: 0..<rows.count), columnIndexes: IndexSet(integer: 0))
        }
        updateBar()
    }

    private func rowIndex(_ key: String) -> Int? {
        for (i, r) in rows.enumerated() { if case .phone(let p) = r, p.key == key { return i } }
        return nil
    }

    private func firstPhoneRow() -> Int? {
        for (i, r) in rows.enumerated() { if case .phone = r { return i } }
        return nil
    }

    private func phone(_ key: String?) -> Phone? {
        guard let k = key, let i = rowIndex(k), case .phone(let p) = rows[i] else { return nil }
        return p
    }

    private var selectedPhone: Phone? {
        let r = table.selectedRow
        guard r >= 0, r < rows.count, case .phone(let p) = rows[r] else { return nil }
        return p
    }

    private func select(_ key: String) {
        guard let i = rowIndex(key) else { return }
        table.selectRowIndexes(IndexSet(integer: i), byExtendingSelection: false)
    }

    /// A saved phone known at this address (its saved name/IP, or where Bonjour sees it now).
    private func savedPhone(addr a: String, port: Int32) -> Phone? {
        for r in rows {
            guard case .phone(let p) = r, let h = p.saved else { continue }
            if (h.addr == a || h.ip == a || p.addr == a) && (h.port == port || p.port == port) { return p }
        }
        return nil
    }

    private func status(_ p: Phone) -> (text: String, detail: String, dot: NSColor) {
        if connectingKey == p.key { return ("Connecting…", p.shown, .systemBlue) }
        if p.saved != nil, let o = openHostID, p.hostID == o { return ("Viewer open", p.shown + " · in its own window", .systemBlue) }
        if errorKey == p.key { return ("Not reachable", "Last at " + p.shown, .systemOrange) }
        if p.saved == nil { return ("Not paired", p.shown + " · found on this Wi-Fi", .tertiaryLabelColor) }
        if p.online { return ("Online", p.shown, .systemGreen) }
        return ("Not seen", "Last at " + p.shown, .tertiaryLabelColor)
    }

    /// The default button and the line under the list follow the selection (C2, C5, C8).
    private func updateBar() {
        let sel = selectedPhone
        var title = sel?.saved == nil && sel != nil ? "Pair…" : "Connect"
        var enabled = sel != nil && sheet == nil
        var text = "", icon: (String, NSColor)? = nil, spin = false
        line.toolTip = nil
        if !emptyView.isHidden {
            text = "Looking for phones on this Wi-Fi…"
            spin = true
            enabled = false
        } else if let c = connectingKey {
            text = "Connecting to \(phone(c)?.name ?? "the phone")…"
            spin = true
            enabled = false
        } else if let e = errorKey, let p = sel, p.key == e {
            title = "Try Again"
            icon = ("exclamationmark.triangle.fill", .systemOrange)
            text = "Couldn't reach \(p.name) at \(p.shown). Check that Host is on and the phone is awake on this Wi-Fi."
            line.toolTip = errorDetail
        } else if let open = openHostID {
            icon = ("info.circle", .controlAccentColor)
            let openName = saved.first { $0.id == open }?.name ?? "phone"
            if let p = sel, p.saved != nil, p.hostID == open {
                title = "Show Window"
                text = "\(p.name) is open in its own window. One phone at a time for now."
            } else {
                enabled = false
                text = "One phone at a time for now: close the \(openName) window to connect to another."
            }
        } else if let p = sel {
            text = p.saved != nil ? "Double-click a phone or press Return to connect." : "New phone: Pair… asks for the code it shows."
        }
        primary.title = title
        primary.isEnabled = enabled
        line.stringValue = text
        lineSpinner.isHidden = !spin   // hidden views leave the stack: no gap before the text
        if spin { lineSpinner.startAnimation(nil) } else { lineSpinner.stopAnimation(nil) }
        if let ic = icon {
            lineIcon.image = NSImage(systemSymbolName: ic.0, accessibilityDescription: nil)
            lineIcon.contentTintColor = ic.1
            lineIcon.isHidden = false
        } else {
            lineIcon.isHidden = true
        }
        let busy = connectingKey != nil || sheet != nil
        plusMinus.setEnabled(!busy, forSegment: 0)
        plusMinus.setEnabled(!busy && sel?.saved != nil && sel?.hostID != openHostID, forSegment: 1)
    }

    // MARK: table

    func numberOfRows(in t: NSTableView) -> Int { return rows.count }

    func tableView(_ t: NSTableView, heightOfRow row: Int) -> CGFloat {
        switch rows[row] {
        case .header: return 26
        case .phone: return 44
        case .note: return 22
        }
    }

    func tableView(_ t: NSTableView, shouldSelectRow row: Int) -> Bool {
        if case .phone = rows[row] { return sheet == nil }
        return false
    }

    func tableView(_ t: NSTableView, viewFor col: NSTableColumn?, row: Int) -> NSView? {
        switch rows[row] {
        case .header(let title, let searching):
            let v = (t.makeView(withIdentifier: HeaderCell.id, owner: nil) as? HeaderCell) ?? HeaderCell()
            v.label.stringValue = title
            v.searching = searching
            return v
        case .note(let s):
            let v = (t.makeView(withIdentifier: NoteCell.id, owner: nil) as? NoteCell) ?? NoteCell()
            v.label.stringValue = s
            return v
        case .phone(let p):
            let v = (t.makeView(withIdentifier: PhoneCell.id, owner: nil) as? PhoneCell) ?? PhoneCell()
            let st = status(p)
            v.configure(name: p.name, detail: st.detail, status: st.text, dot: st.dot)
            v.toolTip = p.saved.map { "Host ID \($0.id) · key \(ClientCore.shortFP($0.fp))" }
                ?? (p.hostID.isEmpty ? nil : "Host ID \(p.hostID)")
            return v
        }
    }

    func tableViewSelectionDidChange(_ n: Notification) {
        guard !adjusting else { return }
        let k = selectedPhone?.key
        if k != selectedKey, let e = errorKey, e != k {
            errorKey = nil   // the error line belongs to the row it happened on
            selectedKey = k
            redraw()
            return
        }
        selectedKey = k
        updateBar()
    }

    // MARK: actions

    @objc private func doubleClicked(_ sender: Any?) {
        let r = table.clickedRow
        guard r >= 0, r < rows.count, case .phone = rows[r] else { return }
        primaryAction(nil)
    }

    /// Connect (saved), Pair… (nearby), Show Window (its viewer is open), Try Again (after an error).
    @objc func primaryAction(_ sender: Any?) {
        guard sheet == nil, connectingKey == nil, alert == nil, let p = selectedPhone else { return }
        if let open = openHostID {
            if p.saved != nil && p.hostID == open { showViewer?() }
            return
        }
        if p.saved == nil {
            beginSheet(.code, PhoneSheet.Target(name: p.name, addr: p.addr, port: p.port))
            return
        }
        connectTrusted(p)
    }

    @objc private func plusMinusClicked(_ sender: Any?) {
        if plusMinus.selectedSegment == 0 { addByAddress(nil) } else { forget(nil) }
    }

    @objc func addByAddress(_ sender: Any?) {
        guard connectingKey == nil else { return }
        beginSheet(.add, nil)
    }

    private func connectTrusted(_ p: Phone) {
        guard let h = p.saved, canConnect() else { return }
        connectingKey = p.key
        errorKey = nil
        redraw()
        let s = Session()
        s.connect(addr: p.addr, port: p.port, method: Int32(M_AUTH_TRUSTED), secret: nil, remember: false,
                  expectFP: h.fp) { [weak self] err, code in
            guard let self = self else { return }
            self.connectingKey = nil
            guard let err = err else {
                self.reload()
                self.onConnected?(s)
                return
            }
            if code == Int32(M_E_PROTO) {   // network, TLS, no reply: the phone isn't reachable
                self.errorKey = p.key
                self.errorDetail = err
            }
            self.redraw()
            switch code {
            case Int32(M_E_PROTO): break
            case Int32(M_E_UNKNOWN): self.alertRevoked(p)
            case Int32(M_E_HOSTKEY):
                self.showAlert("\(p.name)'s identity has changed",
                               "Its key doesn't match the one this Mac saved. Someone may be pretending to be it, or Mirror "
                               + "was reinstalled on it. Forget it and pair again only if you know why.", buttons: ["OK"])
            default: self.showAlert("Couldn't connect to \(p.name)", err, buttons: ["OK"])
            }
        }
    }

    private func alertRevoked(_ p: Phone) {
        showAlert("\(p.name) doesn't trust this Mac anymore",
                  "This Mac was probably removed on the phone (This device → Trusted devices). Pair again with a new "
                  + "code to keep using it.", buttons: ["Pair Again…", "Cancel"]) { [weak self] i in
            if i == 0 { self?.beginSheet(.code, PhoneSheet.Target(name: p.name, addr: p.addr, port: p.port)) }
        }
    }

    @objc func forget(_ sender: Any?) {
        let p = (sender as? NSMenuItem).flatMap { phone($0.representedObject as? String) } ?? selectedPhone
        guard let ph = p, let h = ph.saved, ph.hostID != openHostID, connectingKey == nil else { return }
        showAlert("Forget “\(ph.name)”?", "This Mac will need a new pairing code or the phone's password to connect again.",
                  buttons: ["Forget", "Cancel"]) { [weak self] i in
            if i == 0 { ClientCore.shared.forget(h.id); self?.reload() }
        }
    }

    /// An alert sheet; `done` gets the index of the button pressed.
    private func showAlert(_ title: String, _ text: String, buttons: [String], done: ((Int) -> Void)? = nil) {
        guard let w = window, alert == nil, sheet == nil else { return }
        let a = NSAlert()
        a.messageText = title
        a.informativeText = text
        for b in buttons { a.addButton(withTitle: b) }
        alert = a
        a.beginSheetModal(for: w) { [weak self] r in
            self?.alert = nil
            let i = r.rawValue - NSApplication.ModalResponse.alertFirstButtonReturn.rawValue
            // after the alert is gone, so a follow-up sheet can attach
            DispatchQueue.main.async { done?(i) }
        }
    }

    private func beginSheet(_ mode: PhoneSheet.Mode, _ target: PhoneSheet.Target?) {
        guard let w = window, sheet == nil, alert == nil else { return }
        let s = PhoneSheet(mode: mode, target: target)
        s.canConnect = canConnect
        s.isSaved = { [weak self] a, port in self?.savedPhone(addr: a, port: port) != nil }
        s.onFinish = { [weak self, weak s] result in
            guard let self = self, let s = s else { return }
            w.endSheet(s.window)
            self.sheet = nil
            switch result {
            case .cancelled:
                self.updateBar()
            case .connected(let session):
                self.selectedKey = "s:" + session.hostID
                self.reload()
                self.onConnected?(session)
            case .saved(let a, let port):
                if let p = self.savedPhone(addr: a, port: port) {
                    self.select(p.key)
                    self.connectTrusted(p)
                }
            }
        }
        sheet = s
        updateBar()
        w.beginSheet(s.window, completionHandler: nil)
        s.focus()
    }

    // MARK: context menu (C7: key and host ID live here, not in the list)

    func menuNeedsUpdate(_ menu: NSMenu) {
        menu.removeAllItems()
        let r = table.clickedRow
        guard r >= 0, r < rows.count, case .phone(let p) = rows[r], sheet == nil, alert == nil else { return }
        func add(_ title: String, _ sel: Selector, enabled: Bool = true) {
            let i = NSMenuItem(title: title, action: sel, keyEquivalent: "")
            i.target = self
            i.representedObject = p.key
            i.isEnabled = enabled
            menu.addItem(i)
        }
        let idle = connectingKey == nil && openHostID == nil
        if p.saved != nil && p.hostID == openHostID {
            add("Show Window", #selector(menuPrimary(_:)))
        } else if p.saved != nil {
            add("Connect", #selector(menuPrimary(_:)), enabled: idle)
            add("Pair Again…", #selector(menuPairAgain(_:)), enabled: idle)
        } else {
            add("Pair…", #selector(menuPrimary(_:)), enabled: idle)
        }
        add("Copy Address", #selector(menuCopy(_:)))
        add(p.saved != nil ? "Show Key and ID…" : "Show ID…", #selector(menuInfo(_:)))
        if p.saved != nil {
            menu.addItem(.separator())
            add("Forget…", #selector(forget(_:)), enabled: p.hostID != openHostID && connectingKey == nil)
        }
    }

    @objc private func menuPrimary(_ sender: NSMenuItem) {
        guard let k = sender.representedObject as? String else { return }
        select(k)
        primaryAction(nil)
    }

    @objc private func menuPairAgain(_ sender: NSMenuItem) {
        guard let p = phone(sender.representedObject as? String) else { return }
        select(p.key)
        beginSheet(.code, PhoneSheet.Target(name: p.name, addr: p.addr, port: p.port))
    }

    @objc private func menuCopy(_ sender: NSMenuItem) {
        guard let p = phone(sender.representedObject as? String) else { return }
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(p.port == Int32(M_PORT) ? p.shown : "\(p.shown):\(p.port)", forType: .string)
    }

    @objc private func menuInfo(_ sender: NSMenuItem) {
        guard let p = phone(sender.representedObject as? String) else { return }
        var text = "Host ID: \(p.hostID.isEmpty ? "unknown" : p.hostID)\nAddress: \(p.shown)"
        if p.port != Int32(M_PORT) { text += ":\(p.port)" }
        if let h = p.saved {
            let up = h.fp.uppercased()
            var groups: [String] = []
            var i = up.startIndex
            while i < up.endIndex {
                let j = up.index(i, offsetBy: 4, limitedBy: up.endIndex) ?? up.endIndex
                groups.append(String(up[i..<j]))
                i = j
            }
            text += "\nKey: \(ClientCore.shortFP(h.fp))\n\n" + groups.prefix(8).joined(separator: " ") + "\n"
                + groups.dropFirst(8).joined(separator: " ")
                + "\n\nThe key identifies the phone: this Mac connects only if the phone still has it."
        }
        showAlert(p.name, text, buttons: ["OK"])
    }

    /// "host" or "host:port" (IPv4 or a name; the client is IPv4 only)
    static func parse(_ s: String) -> (String, Int32) {
        let t = s.trimmingCharacters(in: .whitespacesAndNewlines)
        let parts = t.components(separatedBy: ":")
        if parts.count == 2, let p = Int32(parts[1]), p > 0, p < 65536 { return (parts[0], p) }
        return (t, Int32(M_PORT))
    }

    // MARK: self-test hooks (SelfTest.swift)

    /// A new phone by address, as a user would: "+", the address, Next, then the code or the password.
    func testPair(addr a: String, secret s: String, password: Bool) {
        addByAddress(nil)
        guard let sh = sheet else { return }
        sh.setAddress(a)
        sh.confirm(nil)
        guard let sh2 = sheet else { return }   // a saved phone at that address connects directly
        if password { sh2.switchTo(.password); sh2.setPassword(s) } else { sh2.setCode(s) }
        sh2.confirm(nil)
    }

    func testConnectSaved(addr a: String) -> Bool {
        for r in rows {
            guard case .phone(let p) = r, let h = p.saved, h.addr == a || h.ip == a else { continue }
            select(p.key)
            primaryAction(nil)
            return true
        }
        return false
    }

    /// `ui <command> [arg]`: drive the window and its sheets step by step.
    func testUI(_ cmd: String, _ arg: String) -> Bool {
        switch cmd {
        case "add": addByAddress(nil); if !arg.isEmpty { sheet?.setAddress(arg) }
        case "next": guard let s = sheet else { return false }; s.confirm(nil)
        case "code": guard let s = sheet else { return false }; s.setCode(arg)
        case "password": guard let s = sheet else { return false }; s.switchTo(.password); if !arg.isEmpty { s.setPassword(arg) }
        case "usecode": guard let s = sheet else { return false }; s.switchTo(.code)
        case "remember": guard let s = sheet else { return false }; s.setRemember(arg != "off")
        case "cancel": guard let s = sheet else { return false }; s.cancel(nil)
        case "select":
            guard let i = rows.firstIndex(where: { r in
                if case .phone(let p) = r { return p.name == arg }
                return false
            }) else { return false }
            table.selectRowIndexes(IndexSet(integer: i), byExtendingSelection: false)
        case "primary": primaryAction(nil)
        case "forget": forget(nil)
        case "alert":   // press an alert button by its index (0 = default)
            guard let a = alert, let i = Int(arg), i < a.buttons.count else { return false }
            a.buttons[i].performClick(nil)
        default: return false
        }
        return true
    }

    /// One line per row, then the line under the list, the button, and the sheet or alert.
    func describe() -> String {
        var out: [String] = []
        for r in rows {
            switch r {
            case .header(let t, _): out.append("[\(t)]")
            case .note(let s): out.append("  (\(s))")
            case .phone(let p):
                let st = status(p)
                out.append("  \(p.key == selectedPhone?.key ? ">" : " ") \(p.name) · \(st.text) · \(st.detail)")
            }
        }
        if !emptyView.isHidden { out.append("(empty state)") }
        out.append("line: \(line.stringValue)")
        out.append("button: \(primary.title)\(primary.isEnabled ? "" : " (disabled)")")
        if let s = sheet { out.append("sheet: \(s.describe())") }
        if let a = alert { out.append("alert: \(a.messageText) [\(a.buttons.map { $0.title }.joined(separator: "|"))]") }
        return out.joined(separator: "\n")
    }

    var statusText: String { return line.stringValue + (sheet.map { " / " + $0.describe() } ?? "") }

    /// The window and its sheet as drawn (own windows: no screen-recording permission needed).
    func snap(_ path: String, shadow: Bool = false) -> Bool {
        guard let w = window else { return false }
        return snapWindows([w.attachedSheet, w].compactMap { $0 }, to: path, shadow: shadow)
    }
}

/// Front-to-back list of this app's windows → one PNG. `shadow`: with the window shadow, on a
/// transparent background (README screenshots).
func snapWindows(_ windows: [NSWindow], to path: String, shadow: Bool = false) -> Bool {
    var ids: [UnsafeRawPointer?] = windows.map { UnsafeRawPointer(bitPattern: UInt($0.windowNumber)) }
    let opts: CGWindowImageOption = shadow ? [.bestResolution] : [.boundsIgnoreFraming, .bestResolution]
    guard let arr = CFArrayCreate(nil, &ids, ids.count, nil),
          let img = CGImage(windowListFromArrayScreenBounds: .null, windowArray: arr, imageOption: opts),
          let dst = CGImageDestinationCreateWithURL(URL(fileURLWithPath: path) as CFURL, "public.png" as CFString, 1, nil)
    else { return false }
    CGImageDestinationAddImage(dst, img, nil)
    return CGImageDestinationFinalize(dst)
}
