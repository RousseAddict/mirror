import UIKit

#if !MIRROR_CLIENT_ONLY
/// "This device" tab: the Host master toggle (kill switch) and host management.
final class HostVC: UITableViewController {
    private var st = HostEngine.Status()
    private var verified = ""             // "OFF ✓ verified 14:32" or an error
    private var trusted: [(short: String, hex: String, name: String)] = []
    private var busy = false
    private let onSwitch = UISwitch()
    private let persistSwitch = UISwitch()
    private var timer: Timer?
    // iOS 12: assigning UISwitch.isOn from code sends .valueChanged when the switch is outside a
    // window (a cell accessory inside cellForRow), even re-entrantly from the action itself. That
    // turned the host OFF right after every ON (measured on the 5s, docs/spikes/P3-app-host.md).
    // Every code-driven change goes through setSwitch(); the actions ignore what it triggers.
    private var applying = false
    // One persistent cell per switch row. Moving a shared UISwitch into a fresh cell on every
    // reload left it detached on iOS 12 (invisible, though the old copy still took taps).
    private lazy var hostCell = HostVC.switchCell("Allow remote control", nil, onSwitch, Icon.tile("row-hostswitch", Icon.green))
    private lazy var persistCell = HostVC.switchCell("Keep on after restart", "Off: a reboot turns the host off", persistSwitch,
                                                     Icon.tile("row-persist", Icon.green))

    private static func switchCell(_ title: String, _ detail: String?, _ sw: UISwitch, _ icon: UIImage?) -> UITableViewCell {
        let c = UITableViewCell(style: .subtitle, reuseIdentifier: nil)
        c.imageView?.image = icon
        c.textLabel?.backgroundColor = .clear
        c.detailTextLabel?.backgroundColor = .clear
        c.textLabel?.text = title
        c.detailTextLabel?.text = detail
        // iOS 6: bold 20 pt + its 79 pt switch + the icon leave ~150 pt; shrink rather than cut
        for l in [c.textLabel, c.detailTextLabel] {
            l?.adjustsFontSizeToFitWidth = true
            l?.minimumScaleFactor = 0.7
        }
        c.accessoryView = sw
        c.selectionStyle = .none
        return c
    }
    private static let persistKey = "mirror.keepOnAfterRestart"
    private static let notVerified = "NOT verified OFF"

    init() { super.init(style: .grouped) }
    // iOS 6's -[UITableViewController initWithStyle:] calls -initWithNibName:bundle: on self; without
    // this override the Swift runtime traps ("unimplemented initializer"): SIGTRAP at launch (4S).
    override init(nibName: String?, bundle: Bundle?) { super.init(nibName: nibName, bundle: bundle) }
    required init?(coder: NSCoder) { fatalError() }

    override func viewDidLoad() {
        super.viewDidLoad()
        title = "This device"
        onSwitch.addTarget(self, action: #selector(toggleHost), for: .valueChanged)
        persistSwitch.addTarget(self, action: #selector(togglePersist), for: .valueChanged)
        setSwitch(persistSwitch, UserDefaults.standard.bool(forKey: HostVC.persistKey))
    }

    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        refresh()
        let t = Timer(timeInterval: 3, target: self, selector: #selector(refresh), userInfo: nil, repeats: true)
        RunLoop.main.add(t, forMode: .common)
        timer = t
    }

    override func viewWillDisappear(_ animated: Bool) {
        super.viewWillDisappear(animated)
        timer?.invalidate()
        timer = nil
    }

    @objc private func refresh() {
        guard !busy else { return }
        HostEngine.shared.status { s in
            self.st = s
            if !s.running && self.verified.isEmpty { self.verified = "Host OFF" }
            if s.running {
                HostEngine.shared.api("trusted") { ok, out in
                    self.trusted = ok ? HostVC.parseTrusted(out) : []
                    self.tableView.reloadData()
                }
            } else {
                self.trusted = []
                self.tableView.reloadData()
            }
        }
    }

    private static func parseTrusted(_ out: String) -> [(short: String, hex: String, name: String)] {
        var r: [(short: String, hex: String, name: String)] = []
        for line in out.components(separatedBy: "\n").dropFirst() {
            let p = line.components(separatedBy: " ")
            guard p.count >= 4 else { continue }
            r.append((short: p[0], hex: p[1], name: p[3...].joined(separator: " ")))
        }
        return r
    }

    /// "2026-11-24T19:10:09 session start 8B45-05E8 ip=… name=iPhone (2) model=… os=… via=password role=2"
    /// → "11-24 19:10 ▶ iPhone (2) · password · 192.168.0.59"
    static func auditLine(_ l: String) -> String {
        guard l.count > 20 else { return l }
        let when = String(l.dropFirst(5).prefix(11)).replacingOccurrences(of: "T", with: " ")
        var rest = String(l.dropFirst(20))
        func field(_ k: String) -> String? {
            guard let r = rest.range(of: k + "=") else { return nil }
            let tail = rest[r.upperBound...]
            let end = ["ip=", "name=", "model=", "os=", "via=", "role="].compactMap { tail.range(of: " " + $0)?.lowerBound }.min() ?? tail.endIndex
            return String(tail[..<end])
        }
        if rest.hasPrefix("session start") {
            rest = "▶ \(field("name") ?? "?") · \(field("via") ?? "?") · \(field("ip") ?? "")"
        } else if rest.hasPrefix("session end") {
            rest = "■ \(field("name") ?? "?") left"
        }
        return when + " " + rest
    }

    private static func now() -> String {
        let f = DateFormatter()
        f.dateFormat = "HH:mm"
        return f.string(from: Date())
    }

    // MARK: actions
    private func setSwitch(_ sw: UISwitch, _ on: Bool) {
        guard sw.isOn != on else { return }
        applying = true
        sw.isOn = on
        applying = false
    }

    @objc private func toggleHost() {
        guard !applying else { return }
        mb_crumb("toggleHost isOn=\(onSwitch.isOn) running=\(st.running)")
        if onSwitch.isOn {
            setSwitch(onSwitch, false)  // only flips once confirmed and verified
            guard st.setUp else { setUp(); return }
            Alert.show("Allow this device to be controlled?",
                       "Paired devices will be able to see this screen and control it until you turn this off.",
                       buttons: ["Turn on"]) { i, _ in
                guard i == 1 else { return }
                self.busy = true
                HostEngine.shared.turnOn(persist: self.persistSwitch.isOn) { ok, out in
                    self.busy = false
                    self.verified = ""
                    if !ok { Alert.show("Couldn't start the host", out, cancel: "OK") }
                    self.refresh()
                }
            }
        } else {
            busy = true
            HostEngine.shared.turnOff { ok, out in   // never asks anything: one tap, always
                self.busy = false
                self.verified = ok ? "Host OFF ✓ verified \(HostVC.now())" : HostVC.notVerified + ": use Force stop"
                if !ok { Alert.show("Host may still be running", out, cancel: "OK") }
                self.refresh()
            }
        }
    }

    @objc private func togglePersist() {
        guard !applying else { return }
        UserDefaults.standard.set(persistSwitch.isOn, forKey: HostVC.persistKey)
        if st.running {
            Alert.show("Applies next time", "Turn the host off and on again to change how it survives a restart.", cancel: "OK")
        }
    }

    private func setUp() {
        let more = HostEngine.shared.isIOS6 ? "\n\nIt also installs a small agent into apps for remote typing." :
            "\n\nIt also installs a small agent into SpringBoard (touches) and apps (remote typing); respring afterwards."
        Alert.show("Set up host engine",
                   "Enter the device's root password (stock: alpine). Needed once after each install." + more,
                   buttons: ["Set up"], input: .secure) { i, pw in
            guard i == 1, !pw.isEmpty else { return }
            let p = Alert.progress("Setting up…")
            HostEngine.shared.setUp(password: pw) { ok, out in
                p.close()
                if ok && out.contains("restart the device") {
                    Alert.show("Restart once", "Setup is done. Restart this device once to activate the host engine (only needed the first time).", cancel: "OK")
                } else if ok {
                    Alert.show("Respring needed", HostEngine.shared.isIOS6 ?
                               "Apps pick up the typing agent when they next start; a respring also covers SpringBoard." :
                               "The agent loads into SpringBoard on the next respring.",
                               cancel: "Later", buttons: ["Respring now"]) { j, _ in
                        if j == 1 { HostEngine.shared.ctlVerb("respring") { _, _ in } }
                    }
                } else if !ok {
                    Alert.show("Setup failed", out, cancel: "OK")
                }
                self.refresh()
            }
        }
    }

    private func pairNew() {
        HostEngine.shared.api("pair-open") { ok, out in
            guard ok, let pin = out.components(separatedBy: "pin=").last?.prefix(6) else {
                Alert.show("Couldn't open pairing", out, cancel: "OK")
                return
            }
            Alert.show("PIN  \(pin)",
                       "On the other device: Control → this device (or its address) → PIN.\n\nHost ID \(self.st.hostID) · key \(self.st.fp)\nValid 2 minutes, 3 tries.",
                       cancel: "Done") { _, _ in HostEngine.shared.api("pair-close") { _, _ in } }
        }
    }

    private func passwordMenu() {
        Alert.show("Host password", st.hasPassword ? "A password is set. Clients use it with the host ID \(st.hostID)." :
                       "Lets a device connect with host ID + password (no PIN).",
                   buttons: ["Generate", "Type one", "Remove"]) { i, _ in
            switch i {
            case 1:
                HostEngine.shared.api("password-gen") { ok, out in
                    let pw = out.components(separatedBy: "password=").last?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
                    Alert.show(ok ? "Password" : "Error", ok ? "\(pw)\n\nHost ID \(self.st.hostID)\nShown once: note it now." : out, cancel: "OK")
                    self.refresh()
                }
            case 2:
                Alert.show("Type a password", "At least 6 characters.", buttons: ["Save"], input: .secure) { j, pw in
                    guard j == 1 else { return }
                    HostEngine.shared.api("password-set", pw) { ok, out in
                        if !ok { Alert.show("Not saved", out, cancel: "OK") }
                        self.refresh()
                    }
                }
            case 3:
                HostEngine.shared.api("password-clear") { _, _ in self.refresh() }
            default: break
            }
        }
    }

    private func forceStop() {
        Alert.show("Force stop", "Stops and unregisters the host with the root password, without using the helper.",
                   buttons: ["Force stop"], input: .secure) { i, pw in
            guard i == 1 else { return }
            HostEngine.shared.forceStop(password: pw) { _, _ in
                HostEngine.shared.turnOff { ok, _ in
                    self.verified = ok ? "Host OFF ✓ verified \(HostVC.now())" : HostVC.notVerified
                    self.refresh()
                }
            }
        }
    }

    // MARK: table
    // 0 host · 1 setup · 2 pairing · 3 trusted · 4 advanced
    override func numberOfSections(in tableView: UITableView) -> Int { return 5 }

    override func tableView(_ tv: UITableView, titleForHeaderInSection s: Int) -> String? {
        return ["Host", "Setup", "Pairing", "Trusted devices", "Advanced"][s]
    }

    override func tableView(_ tv: UITableView, titleForFooterInSection s: Int) -> String? {
        switch s {
        case 0: return st.sessions > 0 ? "A remote session is active: pairing and password changes are locked. Turning the host off always works." :
            "Off by default. Off stops the background service and checks that it is gone (no process, no port)."
        case 1: return st.setUp ? nil : "Run once after installing (root password)."
        default: return nil
        }
    }

    override func tableView(_ tv: UITableView, numberOfRowsInSection s: Int) -> Int {
        switch s {
        case 0: return 3
        case 1: return 2   // engine + agent (typing on every iOS, touches too on iOS 7+)
        case 2: return st.running ? 2 : 0
        case 3: return st.running ? max(trusted.count, 1) : 0
        default: return 3
        }
    }

    override func tableView(_ tv: UITableView, cellForRowAt ip: IndexPath) -> UITableViewCell {
        let row = (ip as NSIndexPath).row, sec = (ip as NSIndexPath).section
        let cell = UITableViewCell(style: .subtitle, reuseIdentifier: nil)
        cell.textLabel?.backgroundColor = .clear
        cell.detailTextLabel?.backgroundColor = .clear
        cell.selectionStyle = .blue
        switch (sec, row) {
        case (0, 0):
            setSwitch(onSwitch, st.running)
            return hostCell
        case (0, 1):
            let agentDown = st.running && !HostEngine.shared.isIOS6 && !st.agentConnected
            cell.imageView?.image = st.running ? (agentDown ? Icon.tile("row-warn", Icon.red) : Icon.tile("row-on", Icon.green)) :
                verified.hasPrefix(HostVC.notVerified) ? Icon.tile("row-warn", Icon.red) : Icon.tile("row-off", Icon.grey)
            if st.running {
                cell.textLabel?.text = st.sessions > 0 ? "ON · \(st.sessions) session(s)" : "ON · waiting"
                cell.detailTextLabel?.text = "ID \(st.hostID) · key \(st.fp)" + (HostEngine.shared.isIOS6 ? "" : (st.agentConnected ? " · input agent ✓" : " · input agent not connected"))
            } else {
                cell.textLabel?.text = verified.isEmpty ? "Host OFF" : verified
                cell.detailTextLabel?.text = st.setUp ? "No process · flag down · port closed" : "Host engine not set up"
            }
            cell.selectionStyle = .none
        case (0, 2):
            return persistCell
        case (1, 0):
            cell.imageView?.image = Icon.tile("row-setup", Icon.grey)
            cell.textLabel?.text = !st.setUp ? "Set up host engine…" : st.jobActive ? "Host engine set up ✓" : "Set up · restart once"
            cell.detailTextLabel?.text = !st.setUp ? "Needs the root password once" :
                st.jobActive ? "Redo after reinstalling" : "The background job activates after one restart"
        case (1, 1):
            cell.imageView?.image = Icon.tile("row-agent", Icon.grey)
            cell.textLabel?.text = st.agentInstalled ? "Agent installed ✓" : "Agent not installed"
            cell.detailTextLabel?.text = HostEngine.shared.isIOS6 ? "Remote typing; apps load it when they start" :
                "Touches + remote typing; respring to load"
        case (2, 0):
            cell.imageView?.image = Icon.tile("row-pair", Icon.purple)
            cell.textLabel?.text = "Pair new device…"
            cell.detailTextLabel?.text = "Shows a 6-digit PIN for 2 minutes"
        case (2, 1):
            cell.imageView?.image = Icon.tile("row-password", Icon.purple)
            cell.textLabel?.text = "Password…"
            cell.detailTextLabel?.text = st.hasPassword ? "Set: host ID \(st.hostID) + password" : "Not set"
        case (3, _):
            if trusted.isEmpty {
                cell.textLabel?.text = "None yet"
                cell.selectionStyle = .none
            } else {
                cell.imageView?.image = Icon.tile("row-trusted", Icon.blue)
                cell.textLabel?.text = trusted[row].name
                cell.detailTextLabel?.text = "key \(trusted[row].short) · tap to revoke"
            }
        case (4, 0):
            cell.imageView?.image = Icon.tile("row-audit", Icon.grey)
            cell.textLabel?.text = "Audit log"
        case (4, 1):
            cell.imageView?.image = Icon.tile("row-force", Icon.red)
            cell.textLabel?.text = "Force stop (root password)"
            cell.textLabel?.textColor = .red
        default:
            cell.imageView?.image = Icon.tile("row-remove", Icon.red)
            cell.textLabel?.text = "Remove host engine"
            cell.textLabel?.textColor = .red
            cell.detailTextLabel?.text = "Off, then remove the job, the daemon and the agent"
        }
        return cell
    }

    override func tableView(_ tv: UITableView, didSelectRowAt ip: IndexPath) {
        tv.deselectRow(at: ip, animated: true)
        let row = (ip as NSIndexPath).row
        switch ((ip as NSIndexPath).section, row) {
        case (1, 0): setUp()
        case (1, 1):
            HostEngine.shared.ctlVerb(st.agentInstalled ? "agent-remove" : "agent-install") { _, out in
                Alert.show("Input agent", out + "\n\nRespring to apply.", cancel: "Later", buttons: ["Respring now"]) { i, _ in
                    if i == 1 { HostEngine.shared.ctlVerb("respring") { _, _ in } }
                }
                self.refresh()
            }
        case (2, 0): pairNew()
        case (2, 1): passwordMenu()
        case (3, _):
            guard row < trusted.count else { return }
            let t = trusted[row]
            Alert.show("Revoke \(t.name)?", "It will need a PIN or the password to connect again.", buttons: ["Revoke"]) { i, _ in
                if i == 1 { HostEngine.shared.api("revoke", t.hex) { _, _ in self.refresh() } }
            }
        case (4, 0):
            HostEngine.shared.api("audit") { _, out in
                let lines = out.components(separatedBy: "\n").dropFirst().suffix(15).reversed().map(HostVC.auditLine)
                Alert.show("Audit log (newest first)", lines.isEmpty ? "(host off or empty)" : lines.joined(separator: "\n"), cancel: "OK")
            }
        case (4, 1): forceStop()
        case (4, 2):
            Alert.show("Remove host engine?",
                       "Turns the host off, then removes the background job, the daemon copy and the SpringBoard agent." +
                       (HostEngine.shared.isIOS6 ? "" : " SpringBoard restarts (respring)."), buttons: ["Remove"]) { i, _ in
                guard i == 1 else { return }
                HostEngine.shared.turnOff { _, _ in
                    HostEngine.shared.ctlVerb("uninstall") { _, out in
                        if !HostEngine.shared.isIOS6 { HostEngine.shared.ctlVerb("respring") { _, _ in } }
                        else { Alert.show("Host engine removed", out, cancel: "OK") }
                        self.refresh()
                    }
                }
            }
        default: break
        }
    }
}
#endif
