import UIKit

/// UIAlertView with a closure, iOS 6-safe: built property by property (the variadic convenience
/// initializer traps on the 5.1.5 runtime), and kept alive until dismissed (its delegate is unowned).
final class Alert: NSObject, UIAlertViewDelegate {
    enum Input { case none, plain, secure, number }

    private static var live: [Alert] = []
    private let view = UIAlertView()
    private var handler: ((Int, String) -> Void)?

    /// Button 0 is the cancel button when `cancel` is non-nil. `handler(index, text)`.
    @discardableResult
    static func show(_ title: String, _ message: String, cancel: String? = "Cancel", buttons: [String] = [],
                     input: Input = .none, placeholder: String = "", text: String = "",
                     handler: ((Int, String) -> Void)? = nil) -> Alert {
        let a = Alert()
        a.handler = handler
        a.view.title = title
        a.view.message = message
        a.view.delegate = a
        switch input {
        case .none: break
        case .plain: a.view.alertViewStyle = .plainTextInput
        case .secure: a.view.alertViewStyle = .secureTextInput
        case .number: a.view.alertViewStyle = .plainTextInput
        }
        if input != .none, let tf = a.view.textField(at: 0) {
            tf.placeholder = placeholder
            tf.text = text
            tf.autocorrectionType = .no
            tf.autocapitalizationType = .none
            if input == .number { tf.keyboardType = .numberPad }
        }
        if let c = cancel {
            a.view.addButton(withTitle: c)
            a.view.cancelButtonIndex = 0
        }
        for b in buttons { a.view.addButton(withTitle: b) }
        live.append(a)
        a.view.show()
        return a
    }

    /// A non-dismissable "working…" alert; call close() when done.
    static func progress(_ title: String) -> Alert {
        return show(title, "\n", cancel: nil)
    }

    func close() {
        view.dismiss(withClickedButtonIndex: -1, animated: true)
        Alert.live.removeAll { $0 === self }
    }

    func alertView(_ alertView: UIAlertView, clickedButtonAt buttonIndex: Int) {
        var text = ""
        if alertView.alertViewStyle != .default, let tf = alertView.textField(at: 0) { text = tf.text ?? "" }
        handler?(buttonIndex, text)
        handler = nil
        Alert.live.removeAll { $0 === self }
    }
}
