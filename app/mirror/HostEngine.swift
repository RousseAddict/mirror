import UIKit

#if !MIRROR_CLIENT_ONLY
/// Drives the host payload in the app bundle through the setuid helper `mirrorctl`
/// (docs/host-kill-switch.md). Every call is blocking C, so it runs on a static serial queue.
final class HostEngine {
    static let shared = HostEngine()
    static let queue = DispatchQueue(label: "mirror.host")

    let bundle = Bundle.main.bundlePath
    var ctl: String { return bundle + "/mirrorctl" }
    var isIOS6: Bool { return kCFCoreFoundationVersionNumber < 800 }

    struct Status {
        var setUp = false          // mirrorctl answered as root
        var running = false
        var listening = false
        var agentInstalled = false
        var jobActive = false      // launchd job loaded this boot (else: restart once after setup)
        var sessions = 0
        var agentConnected = false
        var hostID = "", fp = "", pairWindow = 0, hasPassword = false, trusted = 0
        var raw = ""
    }

    private func run(_ a1: String?, _ a2: String? = nil, _ a3: String? = nil) -> (Int32, String) {
        var out = [CChar](repeating: 0, count: 8192)
        let rc = mb_run(ctl, a1, a2, a3, &out, Int32(out.count))
        let text = String(cString: out)
        if a1 != "status" && a1 != "api" || rc != 0 {   // breadcrumbs: every state change + failures
            mb_crumb("ctl \(a1 ?? "") \(a2 ?? "") rc=\(rc) " + (text.components(separatedBy: "\n").first ?? ""))
        }
        return (rc, text)
    }

    func status(_ done: @escaping (Status) -> Void) {
        HostEngine.queue.async {
            let (rc, out) = self.run("status")
            var s = Status()
            s.raw = out
            s.setUp = rc == 0 && !out.hasPrefix("err")
            var kv: [String: String] = [:]
            for tok in out.components(separatedBy: CharacterSet.whitespacesAndNewlines) {
                let p = tok.components(separatedBy: "=")
                if p.count == 2 { kv[p[0]] = p[1] }
            }
            s.running = (Int(kv["running"] ?? "0") ?? 0) > 0
            s.listening = kv["listening"] == "1"
            s.agentInstalled = kv["agent_installed"] == "1"
            s.jobActive = kv["job"] == "active"
            s.sessions = Int(kv["sessions"] ?? "0") ?? 0
            s.agentConnected = kv["agent"] == "1"
            s.hostID = kv["id"] ?? ""
            s.fp = kv["fp"] ?? ""
            s.pairWindow = Int(kv["pair_window_s"] ?? "0") ?? 0
            s.hasPassword = kv["password"] == "1"
            s.trusted = Int(kv["trusted"] ?? "0") ?? 0
            DispatchQueue.main.async { done(s) }
        }
    }

    /// One-time root setup (repeat after every reinstall: installing resets owners and modes).
    func setUp(password: String, _ done: @escaping (Bool, String) -> Void) {
        let b = bundle
        // setuid helper + permanent PathState-gated launchd job (see mirrorctl.c). Loading that job
        // needs an unsandboxed context, so from the app it activates after one restart.
        var cmd = "chown root:wheel '\(b)/mirrorctl' '\(b)/mirrord' && chmod 4755 '\(b)/mirrorctl' && chmod 755 '\(b)/mirrord' && '\(b)/mirrorctl' install"
        cmd += " && '\(b)/mirrorctl' agent-install"   // typing on every iOS; input too on iOS 12
        HostEngine.queue.async {
            var out = [CChar](repeating: 0, count: 4096)
            let rc = mb_run_as_root(password, cmd, &out, Int32(out.count))
            let text = String(cString: out)
            DispatchQueue.main.async { done(rc == 0, rc == 0 ? text : "su exit \(rc)\n" + text) }
        }
    }

    func turnOn(persist: Bool, _ done: @escaping (Bool, String) -> Void) {
        HostEngine.queue.async {
            let (rc, out) = persist ? self.run("on", "--persist") : self.run("on")
            DispatchQueue.main.async { done(rc == 0, out) }
        }
    }

    /// OFF + independent verification by the app itself (G1–G4).
    func turnOff(_ done: @escaping (Bool, String) -> Void) {
        HostEngine.queue.async {
            let (rc, out) = self.run("off")
            let portsClosed = mb_port_open(Int32(M_PORT)) == 0 && mb_port_open(Int32(M_LOCAL_PORT)) == 0
            let (_, st) = self.run("status")
            let noProcess = st.contains("running=0") && st.contains("flag=none")
            let ok = rc == 0 && portsClosed && noProcess
            DispatchQueue.main.async { done(ok, out + (ok ? "" : "\nverification failed: ports closed=\(portsClosed) no process/flag=\(noProcess)")) }
        }
    }

    func api(_ cmd: String, _ arg: String? = nil, _ done: @escaping (Bool, String) -> Void) {
        HostEngine.queue.async {
            let (rc, out) = self.run("api", cmd, arg)
            DispatchQueue.main.async { done(rc == 0 && out.hasPrefix("ok"), out) }
        }
    }

    func ctlVerb(_ v: String, _ done: @escaping (Bool, String) -> Void) {
        HostEngine.queue.async {
            let (rc, out) = self.run(v)
            DispatchQueue.main.async { done(rc == 0, out) }
        }
    }

    /// Kill switch of last resort: works even if mirrorctl itself is broken (root password).
    func forceStop(password: String, _ done: @escaping (Bool, String) -> Void) {
        let cmd = "launchctl unload /var/run/mirror/rousseaddict.mirror.mirrord.plist 2>/dev/null; " +
                  "launchctl unload /Library/LaunchDaemons/rousseaddict.mirror.mirrord.plist 2>/dev/null; " +
                  "launchctl remove rousseaddict.mirror.mirrord 2>/dev/null; " +
                  "rm -f /var/run/mirror/rousseaddict.mirror.mirrord.plist /Library/LaunchDaemons/rousseaddict.mirror.mirrord.plist; " +
                  "killall -9 mirrord 2>/dev/null; true"
        HostEngine.queue.async {
            var out = [CChar](repeating: 0, count: 2048)
            let rc = mb_run_as_root(password, cmd, &out, Int32(out.count))
            DispatchQueue.main.async { done(rc == 0, String(cString: out)) }
        }
    }
}
#endif
