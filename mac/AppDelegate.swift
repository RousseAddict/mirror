import AppKit

/// Mac client (Phase 5, spikes/P5-mac-spike.md): the phones window (research/08), one viewer at a time.
final class AppDelegate: NSObject, NSApplicationDelegate {
    private(set) var connect: ConnectWindowController?
    private(set) var viewer: ViewerWindowController?
    private var selfTest: SelfTest?

    func applicationDidFinishLaunching(_ n: Notification) {
        NSApp.mainMenu = AppDelegate.buildMenu()
        // MIRROR_APPEARANCE=light|dark: screenshots in either theme (scripts/mac-screenshots.sh)
        switch ProcessInfo.processInfo.environment["MIRROR_APPEARANCE"] {
        case "light": NSApp.appearance = NSAppearance(named: .aqua)
        case "dark": NSApp.appearance = NSAppearance(named: .darkAqua)
        default: break
        }
        guard ClientCore.shared.handle != nil else {
            let a = NSAlert()
            a.messageText = "Mirror can't start"
            a.informativeText = "The client identity couldn't be created."
            a.runModal()
            NSApp.terminate(nil)
            return
        }
        let c = ConnectWindowController()
        c.canConnect = { [weak self] in self?.viewer == nil && Session.current == nil }
        c.onConnected = { [weak self] s in self?.openViewer(s) }
        c.showViewer = { [weak self] in
            guard let self = self, let v = self.viewer else { return }
            if self.selfTest == nil { v.showWindow(nil) } else { v.window?.orderFront(nil) }
        }
        connect = c
        // --selftest <script>: drive the UI from a script, without taking the focus (SelfTest.swift)
        let args = CommandLine.arguments
        if let i = args.firstIndex(of: "--selftest"), i + 1 < args.count, let t = SelfTest(path: args[i + 1], app: self) {
            selfTest = t
            c.window?.orderFront(nil)
            t.run()
        } else {
            c.showWindow(nil)
            NSApp.activate(ignoringOtherApps: true)
        }
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ s: NSApplication) -> Bool { return true }

    func applicationWillTerminate(_ n: Notification) {
        if let v = viewer { v.window?.close() }   // sends BYE
    }

    func openViewer(_ s: Session) {
        let v = ViewerWindowController(session: s)
        v.log = selfTest.map { t in { t.log($0) } }
        v.onClose = { [weak self] in
            guard let self = self else { return }
            self.viewer = nil
            self.connect?.openHostID = nil
            self.connect?.reload()
            if self.selfTest == nil { self.connect?.showWindow(nil) } else { self.connect?.window?.orderFront(nil) }
        }
        viewer = v
        connect?.openHostID = s.hostID   // the phones window shows it as "Viewer open" (C8)
        connect?.window?.orderOut(nil)
        if selfTest != nil { v.window?.orderFront(nil) } else { v.showWindow(nil) }
    }

    @objc func showConnect(_ sender: Any?) {
        connect?.reload()
        connect?.showWindow(nil)
    }

    // MARK: menus

    static func buildMenu() -> NSMenu {
        let main = NSMenu()
        func item(_ title: String, _ action: Selector?, _ key: String = "",
                  _ mods: NSEvent.ModifierFlags = .command) -> NSMenuItem {
            let i = NSMenuItem(title: title, action: action, keyEquivalent: key)
            i.keyEquivalentModifierMask = mods
            return i
        }
        @discardableResult
        func sub(_ title: String, _ items: [NSMenuItem]) -> NSMenu {
            let m = NSMenu(title: title)
            for i in items { m.addItem(i) }
            let top = NSMenuItem(title: title, action: nil, keyEquivalent: "")
            top.submenu = m
            main.addItem(top)
            return m
        }
        let up = String(utf16CodeUnits: [unichar(NSUpArrowFunctionKey)], count: 1)
        let down = String(utf16CodeUnits: [unichar(NSDownArrowFunctionKey)], count: 1)
        sub("Mirror", [
            item("About Mirror", #selector(NSApplication.orderFrontStandardAboutPanel(_:))),
            .separator(),
            item("Hide Mirror", #selector(NSApplication.hide(_:)), "h"),
            item("Hide Others", #selector(NSApplication.hideOtherApplications(_:)), "h", [.command, .option]),
            item("Show All", #selector(NSApplication.unhideAllApplications(_:))),
            .separator(),
            item("Quit Mirror", #selector(NSApplication.terminate(_:)), "q")])
        sub("File", [
            item("Connect…", #selector(AppDelegate.showConnect(_:)), "n"),
            item("Close", #selector(NSWindow.performClose(_:)), "w")])
        sub("Edit", [
            item("Cut", #selector(NSText.cut(_:)), "x"),
            item("Copy", #selector(NSText.copy(_:)), "c"),
            item("Paste", #selector(NSText.paste(_:)), "v"),
            item("Select All", #selector(NSText.selectAll(_:)), "a")])
        // Shortcuts like the iOS Simulator (⌘⇧H Home, ⌘L lock).
        sub("Device", [
            item("Home", #selector(ViewerWindowController.home(_:)), "h", [.command, .shift]),
            item("Sleep/Wake", #selector(ViewerWindowController.lock(_:)), "l"),
            item("Unlock", #selector(ViewerWindowController.unlock(_:)), "u"),
            .separator(),
            item("Volume Up", #selector(ViewerWindowController.volUp(_:)), up),
            item("Volume Down", #selector(ViewerWindowController.volDown(_:)), down),
            .separator(),
            item("Refresh Screen", #selector(ViewerWindowController.refreshScreen(_:)), "r")])
        let win = sub("Window", [
            item("Minimize", #selector(NSWindow.performMiniaturize(_:)), "m"),
            item("Zoom", #selector(NSWindow.performZoom(_:)))])
        NSApp.windowsMenu = win
        return main
    }
}
