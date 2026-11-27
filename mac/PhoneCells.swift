import AppKit

// Rows of the phones window (ConnectWindow.swift).

final class PhoneCell: NSTableCellView {
    static let id = NSUserInterfaceItemIdentifier("phone")
    private let icon = NSImageView()
    private let name = NSTextField(labelWithString: "")
    private let detail = NSTextField(labelWithString: "")
    private let dot = NSView()
    private let status = NSTextField(labelWithString: "")
    private var dotColor: NSColor = .clear

    init() {
        super.init(frame: .zero)
        identifier = PhoneCell.id
        icon.image = NSImage(systemSymbolName: "iphone.homebutton", accessibilityDescription: nil)
            ?? NSImage(systemSymbolName: "iphone", accessibilityDescription: nil)
        icon.symbolConfiguration = NSImage.SymbolConfiguration(pointSize: 20, weight: .regular)
        name.font = .systemFont(ofSize: 13, weight: .medium)
        detail.font = .systemFont(ofSize: 11)
        detail.lineBreakMode = .byTruncatingTail
        status.font = .systemFont(ofSize: 11)
        dot.wantsLayer = true
        dot.layer?.cornerRadius = 3.5
        let text = NSStackView(views: [name, detail])
        text.orientation = .vertical
        text.alignment = .leading
        text.spacing = 1
        let st = NSStackView(views: [dot, status])
        st.spacing = 5
        st.alignment = .centerY
        for v in [icon, text, st] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            addSubview(v)
        }
        text.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        detail.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        st.setContentCompressionResistancePriority(.required, for: .horizontal)
        NSLayoutConstraint.activate([
            icon.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 4),
            icon.centerYAnchor.constraint(equalTo: centerYAnchor),
            icon.widthAnchor.constraint(equalToConstant: 22),
            text.leadingAnchor.constraint(equalTo: icon.trailingAnchor, constant: 8),
            text.centerYAnchor.constraint(equalTo: centerYAnchor),
            st.leadingAnchor.constraint(greaterThanOrEqualTo: text.trailingAnchor, constant: 8),
            st.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -6),
            st.centerYAnchor.constraint(equalTo: centerYAnchor),
            dot.widthAnchor.constraint(equalToConstant: 7),
            dot.heightAnchor.constraint(equalToConstant: 7)])
        textField = name   // the row's accessibility label
    }
    required init?(coder: NSCoder) { fatalError() }

    func configure(name n: String, detail d: String, status s: String, dot c: NSColor) {
        name.stringValue = n
        detail.stringValue = d
        status.stringValue = s
        dotColor = c
        applyColors()
    }

    override var backgroundStyle: NSView.BackgroundStyle { didSet { applyColors() } }

    private func applyColors() {
        let sel = backgroundStyle == .emphasized
        let white = NSColor.alternateSelectedControlTextColor
        name.textColor = sel ? white : .labelColor
        detail.textColor = sel ? white.withAlphaComponent(0.85) : .secondaryLabelColor
        status.textColor = sel ? white : .labelColor
        icon.contentTintColor = sel ? white : .secondaryLabelColor
        effectiveAppearance.performAsCurrentDrawingAppearance {
            dot.layer?.backgroundColor = dotColor.cgColor
            dot.layer?.borderColor = NSColor.white.cgColor
        }
        dot.layer?.borderWidth = sel ? 1.5 : 0
    }
}

final class HeaderCell: NSTableCellView {
    static let id = NSUserInterfaceItemIdentifier("header")
    let label = NSTextField(labelWithString: "")
    private let spinner = NSProgressIndicator()
    var searching = false {
        didSet { if searching { spinner.startAnimation(nil) } else { spinner.stopAnimation(nil) } }
    }

    init() {
        super.init(frame: .zero)
        identifier = HeaderCell.id
        label.font = .systemFont(ofSize: 11, weight: .semibold)
        label.textColor = .secondaryLabelColor
        spinner.style = .spinning
        spinner.controlSize = .mini
        spinner.isDisplayedWhenStopped = false
        let s = NSStackView(views: [label, spinner])
        s.spacing = 6
        s.alignment = .centerY
        s.translatesAutoresizingMaskIntoConstraints = false
        addSubview(s)
        NSLayoutConstraint.activate([
            s.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 4),
            s.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -4)])
    }
    required init?(coder: NSCoder) { fatalError() }
}

final class NoteCell: NSTableCellView {
    static let id = NSUserInterfaceItemIdentifier("note")
    let label = NSTextField(labelWithString: "")

    init() {
        super.init(frame: .zero)
        identifier = NoteCell.id
        label.font = .systemFont(ofSize: 11)
        label.textColor = .secondaryLabelColor
        label.lineBreakMode = .byTruncatingTail
        label.translatesAutoresizingMaskIntoConstraints = false
        addSubview(label)
        NSLayoutConstraint.activate([
            label.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 6),
            label.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor, constant: -6),
            label.centerYAnchor.constraint(equalTo: centerYAnchor)])
    }
    required init?(coder: NSCoder) { fatalError() }
}
