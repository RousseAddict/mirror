import UIKit

/// Control tab: nearby hosts (Bonjour), saved hosts (pinned keys), connect by address.
final class HostsVC: UITableViewController, NetServiceBrowserDelegate, NetServiceDelegate {
    private struct Nearby { let service: NetService; var addr: String; var port: Int32; var id: String }
    private let browser = NetServiceBrowser()
    private var nearby: [Nearby] = []
    private var saved: [ClientCore.SavedHost] = []
    private var progress: Alert?
    private var ownHostID = ""   // this device's own host, hidden from Nearby

    init() { super.init(style: .grouped) }
    // iOS 6's -[UITableViewController initWithStyle:] calls -initWithNibName:bundle: on self; without
    // this override the Swift runtime traps ("unimplemented initializer"): SIGTRAP at launch (4S).
    override init(nibName: String?, bundle: Bundle?) { super.init(nibName: nibName, bundle: bundle) }
    required init?(coder: NSCoder) { fatalError() }

    override func viewDidLoad() {
        super.viewDidLoad()
        title = "Control"
        browser.delegate = self
    }

    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        mb_crumb("HostsVC appear")
        saved = ClientCore.shared.savedHosts()
        mb_crumb("client core ok")
        #if !MIRROR_CLIENT_ONLY
        HostEngine.shared.status { st in
            self.ownHostID = st.running ? st.hostID : ""
            self.nearby.removeAll { !self.ownHostID.isEmpty && $0.id == self.ownHostID }
            self.tableView.reloadData()
        }
        #endif
        nearby.removeAll()
        dupes.removeAll()
        browser.stop()
        browser.searchForServices(ofType: "_mirror._tcp.", inDomain: "local.")
        tableView.reloadData()
    }

    override func viewWillDisappear(_ animated: Bool) {
        super.viewWillDisappear(animated)
        browser.stop()
    }

    // MARK: Bonjour
    // The same service is reported once per interface (seen on iOS 6 and 12): show it once,
    // keep the extra copies so a removal on one interface doesn't hide a host still present.
    private var dupes: [NetService] = []

    func netServiceBrowser(_ b: NetServiceBrowser, didFind s: NetService, moreComing: Bool) {
        if nearby.contains(where: { $0.service.name == s.name }) {
            dupes.append(s)
        } else {
            s.delegate = self
            nearby.append(Nearby(service: s, addr: "", port: 0, id: ""))
            s.resolve(withTimeout: 5)
        }
        if !moreComing { tableView.reloadData() }
    }

    func netServiceBrowser(_ b: NetServiceBrowser, didRemove s: NetService, moreComing: Bool) {
        dupes.removeAll { $0 === s }
        if nearby.contains(where: { $0.service === s }) {
            nearby.removeAll { $0.service === s }
            if let i = dupes.firstIndex(where: { $0.name == s.name }) {
                let d = dupes.remove(at: i)
                d.delegate = self
                nearby.append(Nearby(service: d, addr: "", port: 0, id: ""))
                d.resolve(withTimeout: 5)
            }
        }
        if !moreComing { tableView.reloadData() }
    }

    func netServiceDidResolveAddress(_ s: NetService) {
        guard let i = nearby.firstIndex(where: { $0.service === s }) else { return }
        nearby[i].addr = s.hostName ?? ""
        nearby[i].port = Int32(s.port)
        if let txt = s.txtRecordData() {
            let d = NetService.dictionary(fromTXTRecord: txt)
            if let idData = d["id"], let id = String(data: idData, encoding: .utf8) { nearby[i].id = id }
        }
        if !ownHostID.isEmpty && nearby[i].id == ownHostID { nearby.remove(at: i) }
        tableView.reloadData()
    }

    // MARK: table
    override func numberOfSections(in tableView: UITableView) -> Int { return 3 }

    override func tableView(_ tv: UITableView, titleForHeaderInSection s: Int) -> String? {
        return ["Nearby", "Saved hosts", ""][s]
    }

    override func tableView(_ tv: UITableView, titleForFooterInSection s: Int) -> String? {
        if s == 0 && nearby.isEmpty { return "Hosts on this Wi-Fi with their Host toggle on appear here." }
        if s == 1 && !saved.isEmpty { return "Saved hosts reconnect without a PIN. Swipe to forget." }
        return nil
    }

    override func tableView(_ tv: UITableView, numberOfRowsInSection s: Int) -> Int {
        return s == 0 ? nearby.count : s == 1 ? saved.count : 1
    }

    override func tableView(_ tv: UITableView, cellForRowAt ip: IndexPath) -> UITableViewCell {
        let row = (ip as NSIndexPath).row, sec = (ip as NSIndexPath).section
        let cell = tv.dequeueReusableCell(withIdentifier: "c") ?? UITableViewCell(style: .subtitle, reuseIdentifier: "c")
        cell.textLabel?.backgroundColor = .clear
        cell.detailTextLabel?.backgroundColor = .clear
        cell.accessoryType = .disclosureIndicator
        if sec == 0 {
            let n = nearby[row]
            let known = saved.contains { $0.id == n.id }
            cell.imageView?.image = Icon.tile("row-nearby", Icon.sky)
            cell.textLabel?.text = n.service.name
            cell.detailTextLabel?.text = n.addr.isEmpty ? "resolving…" : (known ? "saved · " : "new · ") + "ID " + n.id
        } else if sec == 1 {
            let h = saved[row]
            cell.imageView?.image = Icon.tile("row-saved", Icon.amber)
            cell.textLabel?.text = h.name
            cell.detailTextLabel?.text = "\(h.addr) · ID \(h.id) · key \(ClientCore.shortFP(h.fp))"
        } else {
            cell.imageView?.image = Icon.tile("row-address", Icon.slate)
            cell.textLabel?.text = "Connect by address…"
            cell.detailTextLabel?.text = "IP or name, then PIN or host password"
        }
        return cell
    }

    override func tableView(_ tv: UITableView, canEditRowAt ip: IndexPath) -> Bool { return (ip as NSIndexPath).section == 1 }

    override func tableView(_ tv: UITableView, commit style: UITableViewCell.EditingStyle, forRowAt ip: IndexPath) {
        guard style == .delete, (ip as NSIndexPath).section == 1 else { return }
        ClientCore.shared.forget(saved[(ip as NSIndexPath).row].id)
        saved = ClientCore.shared.savedHosts()
        tv.reloadData()
    }

    override func tableView(_ tv: UITableView, didSelectRowAt ip: IndexPath) {
        tv.deselectRow(at: ip, animated: true)
        let row = (ip as NSIndexPath).row
        switch (ip as NSIndexPath).section {
        case 0:
            let n = nearby[row]
            guard !n.addr.isEmpty else { return }
            if let s = saved.first(where: { $0.id == n.id }) {
                connectTrusted(addr: n.addr, port: n.port, host: s)
            } else {
                askMethod(addr: n.addr, port: n.port, hostID: n.id)
            }
        case 1:
            let h = saved[row]
            // prefer the address Bonjour sees now, fall back to the last one used
            let live = nearby.first { $0.id == h.id && !$0.addr.isEmpty }
            connectTrusted(addr: live?.addr ?? h.addr, port: live?.port ?? h.port, host: h)
        default:
            Alert.show("Connect by address", "IP address or host name of the device to control.", buttons: ["Next"],
                       input: .plain, placeholder: "192.168.0.40") { i, text in
                guard i == 1, !text.isEmpty else { return }
                self.askMethod(addr: text, port: Int32(M_PORT), hostID: "")
            }
        }
    }

    // MARK: connect flows
    private func askMethod(addr: String, port: Int32, hostID: String) {
        Alert.show("Pair with \(hostID.isEmpty ? addr : "host " + hostID)",
                   "Use the 6-digit PIN shown on the host (Pair new device), or the host's password.",
                   buttons: ["PIN", "Host password"]) { i, _ in
            if i == 1 {
                Alert.show("PIN", "The PIN on the host's screen (valid 2 minutes, 3 tries).", buttons: ["Pair"],
                           input: .number, placeholder: "123456") { j, pin in
                    if j == 1 { self.connect(addr: addr, port: port, method: Int32(M_AUTH_PIN), secret: pin, remember: true, expect: nil) }
                }
            } else if i == 2 {
                Alert.show("Host password", "The password set on the host (This device → Password).",
                           buttons: ["Connect once", "Connect & remember"], input: .secure) { j, pw in
                    if j >= 1 { self.connect(addr: addr, port: port, method: Int32(M_AUTH_PASSWORD), secret: pw, remember: j == 2, expect: nil) }
                }
            }
        }
    }

    private func connectTrusted(addr: String, port: Int32, host: ClientCore.SavedHost) {
        connect(addr: addr, port: port, method: Int32(M_AUTH_TRUSTED), secret: nil, remember: false, expect: host.fp) { code in
            if code == Int32(M_E_UNKNOWN) {
                Alert.show("Not trusted anymore", "The host doesn't know this device (revoked?). Pair again?",
                           buttons: ["Pair"]) { i, _ in
                    if i == 1 { self.askMethod(addr: addr, port: port, hostID: host.id) }
                }
                return true
            }
            return false
        }
    }

    /// `onError` may handle a specific error code itself (returns true) instead of the generic alert.
    private func connect(addr: String, port: Int32, method: Int32, secret: String?, remember: Bool, expect: String?,
                         onError: ((Int32) -> Bool)? = nil) {
        progress = Alert.progress("Connecting…")
        let s = Session()
        s.connect(addr: addr, port: port, method: method, secret: secret, remember: remember, expectFP: expect) { err, code in
            self.progress?.close()
            self.progress = nil
            if let err = err {
                if onError?(code) == true { return }
                let extra = code == Int32(M_E_HOSTKEY) ?
                    "\n\nThe host's key is not the one saved for it. Someone may be impersonating it, or it was reinstalled. Forget it and pair again only if you know why." : ""
                Alert.show("Couldn't connect", err + extra, cancel: "OK")
                return
            }
            self.saved = ClientCore.shared.savedHosts()
            self.tableView.reloadData()
            self.navigationController?.pushViewController(ViewerVC(session: s), animated: true)
        }
    }
}
