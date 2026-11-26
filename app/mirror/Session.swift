#if os(macOS)
import AppKit
import SystemConfiguration
#else
import UIKit
#endif

/// The client identity + saved hosts (libmirror `mclient`), shared by the whole app.
final class ClientCore {
    static let shared = ClientCore()
    let handle: OpaquePointer?

    private init() {
#if os(macOS)
        // MIRROR_DATADIR: a separate identity for tests (spikes/P5-mac-spike.md)
        let dir = ProcessInfo.processInfo.environment["MIRROR_DATADIR"]
            ?? NSHomeDirectory() + "/Library/Application Support/mirror"
        let name = (SCDynamicStoreCopyComputerName(nil, nil) as String?) ?? "Mac"
        var size = 0
        sysctlbyname("hw.model", nil, &size, nil, 0)
        var m = [CChar](repeating: 0, count: max(size, 1))
        sysctlbyname("hw.model", &m, &size, nil, 0)
        let v = ProcessInfo.processInfo.operatingSystemVersion
        handle = mclient_open(dir, name, String(cString: m), "macOS \(v.majorVersion).\(v.minorVersion).\(v.patchVersion)")
#else
        let dir = NSHomeDirectory() + "/Library/MirrorClient"
        var m = [CChar](repeating: 0, count: 32)
        mb_machine(&m, 32)
        handle = mclient_open(dir, UIDevice.current.name, String(cString: m), "iOS " + UIDevice.current.systemVersion)
#endif
    }

    /// `ip`: the IPv4 it was last reached at ("" unknown). libmirror tries it when `addr` fails.
    struct SavedHost { let id: String; let fp: String; let port: Int32; let addr: String; let ip: String; let name: String }

    /// lines "host_id fp_hex port addr last_ipv4|- name"
    func savedHosts() -> [SavedHost] {
        guard let h = handle else { return [] }
        var buf = [CChar](repeating: 0, count: 16384)
        mclient_saved_hosts(h, &buf, buf.count)
        var out: [SavedHost] = []
        for line in String(cString: buf).components(separatedBy: "\n") {
            let p = line.components(separatedBy: " ")
            guard p.count >= 5 else { continue }
            let name = p.count > 5 ? p[5...].joined(separator: " ") : p[3]
            out.append(SavedHost(id: p[0], fp: p[1], port: Int32(p[2]) ?? Int32(M_PORT), addr: p[3],
                                 ip: p[4] == "-" ? "" : p[4], name: name))
        }
        return out
    }

    func forget(_ id: String) { if let h = handle { mclient_forget(h, id) } }

    /// 8-hex-digit short form, like the host shows: XXXX-XXXX
    static func shortFP(_ hex: String) -> String {
        let up = hex.uppercased()
        guard up.count >= 8 else { return up }
        let a = up.prefix(4), b = up.dropFirst(4).prefix(4)
        return "\(a)-\(b)"
    }
}

protocol SessionDelegate: AnyObject {
    func session(_ s: Session, frame: CGImage)
    func sessionClosed(_ s: Session, reason: String)
}

/// One connection to a host. Connect is blocking C, so it runs on a static serial queue.
final class Session {
    static let connectQueue = DispatchQueue(label: "mirror.connect")
    static var current: Session?

    weak var delegate: SessionDelegate?
    private(set) var width = 0, height = 0, role = 0
    private(set) var hostName = "", hostID = ""
    private(set) var addr = "", port: Int32 = 0   // for reconnects

    private var client: OpaquePointer { return ClientCore.shared.handle! }

    /// method: M_AUTH_TRUSTED / M_AUTH_PIN / M_AUTH_PASSWORD. `expectFP` pins a saved host.
    func connect(addr: String, port: Int32, method: Int32, secret: String?, remember: Bool, expectFP: String?,
                 done: @escaping (_ error: String?, _ code: Int32) -> Void) {
        guard ClientCore.shared.handle != nil else { done("client identity unavailable", Int32(M_E_PROTO)); return }
        self.addr = addr
        self.port = port
        Session.connectQueue.async {
            var g = mgrant()
            var err = [CChar](repeating: 0, count: 200)
            var fpBytes: [UInt8]? = nil
            if let hex = expectFP, hex.count == 64 {
                var b = [UInt8](repeating: 0, count: 32)
                let chars = Array(hex.utf8)
                for i in 0..<32 {
                    let s = String(bytes: chars[(2 * i)..<(2 * i + 2)], encoding: .ascii) ?? "00"
                    b[i] = UInt8(s, radix: 16) ?? 0
                }
                fpBytes = b
            }
            let rc: Int32
            if var fp = fpBytes {
                rc = mclient_connect(self.client, addr, port, method, secret, remember ? 1 : 0, &fp, &g, &err, err.count)
            } else {
                rc = mclient_connect(self.client, addr, port, method, secret, remember ? 1 : 0, nil, &g, &err, err.count)
            }
            if rc == 0 {
                self.width = Int(g.width)
                self.height = Int(g.height)
                self.role = Int(g.role)
                self.hostName = Session.str(&g.host_name)
                self.hostID = Session.str(&g.host_id)
            }
            let msg = rc == 0 ? nil : String(cString: err)
            DispatchQueue.main.async { done(msg, rc) }
        }
    }

    func start() {
        Session.current = self
        let ctx = Unmanaged.passUnretained(self).toOpaque()
        mb_session_start(client, ctx, { ctx, img, w, h in
            guard let ctx = ctx, let img = img else { mb_frame_done(); return }
            let s = Unmanaged<Session>.fromOpaque(ctx).takeUnretainedValue()
            let image = Unmanaged<CGImage>.fromOpaque(img).takeRetainedValue()
            DispatchQueue.main.async {
                s.delegate?.session(s, frame: image)
                mb_frame_done()
            }
        }, { ctx, reason in
            guard let ctx = ctx else { return }
            let s = Unmanaged<Session>.fromOpaque(ctx).takeUnretainedValue()
            let r = reason != nil ? String(cString: reason!) : "closed"
            DispatchQueue.main.async {
                s.delegate?.sessionClosed(s, reason: r)
                if Session.current === s { Session.current = nil }
            }
        })
    }

    func touch(_ phase: Int32, _ x: Double, _ y: Double) { mclient_touch(client, phase, x, y) }
    func button(_ code: Int32) { mclient_button(client, code) }
    func intent(_ code: Int32) { mclient_intent(client, code) }
    func disconnect() { mclient_disconnect(client) }
    func keyframe() { mclient_keyframe(client) }
    /// UTF-8 into the host's frontmost app; "\u{8}" deletes backward, "\n" is Return.
    func text(_ s: String) {
        let bytes = Array(s.utf8)
        var i = 0
        while i < bytes.count {   // ≤ M_TEXT_MAX per message, never splitting a UTF-8 sequence
            var j = min(i + Int(M_TEXT_MAX), bytes.count)
            while j < bytes.count && j > i && (bytes[j] & 0xC0) == 0x80 { j -= 1 }
            bytes.withUnsafeBufferPointer { b in
                b.baseAddress!.withMemoryRebound(to: CChar.self, capacity: bytes.count) { mclient_text(client, $0 + i, j - i) }
            }
            i = j
        }
    }
    func stats(_ rtt: inout Int32, _ rx: inout UInt64) { mclient_stats(client, &rtt, &rx) }

    private static func str<T>(_ tuple: inout T) -> String {
        return withUnsafePointer(to: &tuple) {
            $0.withMemoryRebound(to: CChar.self, capacity: MemoryLayout<T>.size) { String(cString: $0) }
        }
    }
}
