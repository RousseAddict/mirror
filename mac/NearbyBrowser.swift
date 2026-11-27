import Foundation

/// `_mirror._tcp.` browser, as HostsVC on iOS: one entry per service name (Bonjour reports a service
/// once per interface), resolved to an address, a port and the host ID from the TXT record.
final class NearbyBrowser: NSObject, NetServiceBrowserDelegate, NetServiceDelegate {
    struct Found {
        let name: String, host: String, ipv4: String?, port: Int32, id: String
        var connectAddr: String { return ipv4 ?? host }
    }
    var onChange: (() -> Void)?
    private let browser = NetServiceBrowser()
    private var services: [NetService] = []
    private var dupes: [NetService] = []
    private var info: [ObjectIdentifier: Found] = [:]

    /// MIRROR_BONJOUR_ONLY="Name1,Name2": list only these services (staged screenshots, without the real phones).
    private let only: Set<String>? = ProcessInfo.processInfo.environment["MIRROR_BONJOUR_ONLY"]
        .map { Set($0.components(separatedBy: ",")) }

    var found: [Found] {
        return services.compactMap { info[ObjectIdentifier($0)] }.filter { only?.contains($0.name) ?? true }
    }

    func start() {
        browser.delegate = self
        browser.searchForServices(ofType: "_mirror._tcp.", inDomain: "local.")
    }

    func netServiceBrowser(_ b: NetServiceBrowser, didFind s: NetService, moreComing: Bool) {
        if services.contains(where: { $0.name == s.name }) {
            dupes.append(s)
        } else {
            services.append(s)
            s.delegate = self
            s.resolve(withTimeout: 5)
        }
        if !moreComing { onChange?() }
    }

    func netServiceBrowser(_ b: NetServiceBrowser, didRemove s: NetService, moreComing: Bool) {
        dupes.removeAll { $0 === s }
        if let i = services.firstIndex(where: { $0 === s }) {
            services.remove(at: i)
            info[ObjectIdentifier(s)] = nil
            if let j = dupes.firstIndex(where: { $0.name == s.name }) {
                let d = dupes.remove(at: j)
                services.append(d)
                d.delegate = self
                d.resolve(withTimeout: 5)
            }
        }
        if !moreComing { onChange?() }
    }

    func netServiceDidResolveAddress(_ s: NetService) {
        guard services.contains(where: { $0 === s }) else { return }
        var id = ""
        if let txt = s.txtRecordData(), let d = NetService.dictionary(fromTXTRecord: txt)["id"] {
            id = String(data: d, encoding: .utf8) ?? ""
        }
        var host = s.hostName ?? ""
        if host.hasSuffix(".") { host.removeLast() }   // "iPhone-2.local." → "iPhone-2.local"
        info[ObjectIdentifier(s)] = Found(name: s.name, host: host, ipv4: NearbyBrowser.ipv4(s.addresses ?? []),
                                          port: Int32(s.port), id: id)
        onChange?()
    }

    /// The first IPv4 address, skipping link-local ones.
    private static func ipv4(_ addrs: [Data]) -> String? {
        for d in addrs where d.count >= MemoryLayout<sockaddr_in>.size {
            var sin = sockaddr_in()
            _ = withUnsafeMutableBytes(of: &sin) { d.copyBytes(to: $0, count: MemoryLayout<sockaddr_in>.size) }
            guard sin.sin_family == sa_family_t(AF_INET) else { continue }
            var buf = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
            guard inet_ntop(AF_INET, &sin.sin_addr, &buf, socklen_t(INET_ADDRSTRLEN)) != nil else { continue }
            let s = String(cString: buf)
            if !s.hasPrefix("169.254.") { return s }
        }
        return nil
    }
}
