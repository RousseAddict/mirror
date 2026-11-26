import AppKit

// No nib: the menus and windows are built in code (AppDelegate).
let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.regular)
app.run()
