import UIKit

/// App icons (D-29): Phosphor glyphs rendered to PNG alpha masks by scripts/build-icons.sh from
/// app/icons/icons.txt. Toolbars and tab bars take the masks as they are: every iOS version draws
/// those from their alpha. iOS 6 navigation bars draw images as they are (see nav()). Anywhere
/// else the mask is tinted here, because template images only exist from iOS 7.
enum Icon {
    private static var cache: [String: UIImage] = [:]

    /// iOS 7+ bars tint template images. Use this, not respondsToSelector: iOS 6's UITabBarItem
    /// already answers to a private -setSelectedImage:, which turns its icons into raw black images.
    static let modernBars = kCFCoreFoundationVersionNumber >= 800

    static func color(_ rgb: UInt32, _ alpha: CGFloat = 1) -> UIColor {
        return UIColor(red: CGFloat((rgb >> 16) & 0xFF) / 255, green: CGFloat((rgb >> 8) & 0xFF) / 255,
                       blue: CGFloat(rgb & 0xFF) / 255, alpha: alpha)
    }

    /// The bare mask, for toolbar and tab bar items (both versions draw those from the alpha).
    static func bar(_ name: String) -> UIImage? { return UIImage(named: name) }

    /// For navigation-bar buttons: iOS 6 draws their images as they are, so make it white there;
    /// iOS 7+ still uses it as a template (tinted).
    static func nav(_ name: String) -> UIImage? { return tinted(name, 0xFFFFFF) }

    /// The glyph in one colour.
    static func tinted(_ name: String, _ rgb: UInt32, _ alpha: CGFloat = 1) -> UIImage? {
        let key = "t \(name) \(rgb) \(alpha)"
        if let c = cache[key] { return c }
        guard let mask = UIImage(named: name) else { return nil }
        let r = CGRect(origin: .zero, size: mask.size)
        let img = draw(mask.size) { ctx in
            mask.draw(in: r)
            ctx.setBlendMode(.sourceIn)            // keep the glyph's coverage, take our colour
            color(rgb, alpha).setFill()
            ctx.fill(r)
        }
        cache[key] = img
        return img
    }

    /// White glyph on a rounded coloured square (29 pt), like the rows of the Settings app.
    static func tile(_ name: String, _ rgb: UInt32) -> UIImage? {
        let key = "s \(name) \(rgb)"
        if let c = cache[key] { return c }
        guard let glyph = tinted(name, 0xFFFFFF) else { return nil }
        let s: CGFloat = 29
        let img = draw(CGSize(width: s, height: s)) { _ in
            color(rgb).setFill()
            UIBezierPath(roundedRect: CGRect(x: 0, y: 0, width: s, height: s), cornerRadius: 6.5).fill()
            let g = glyph.size
            glyph.draw(in: CGRect(x: (s - g.width) / 2, y: (s - g.height) / 2, width: g.width, height: g.height))
        }
        cache[key] = img
        return img
    }

    private static func draw(_ size: CGSize, _ body: (CGContext) -> Void) -> UIImage? {
        UIGraphicsBeginImageContextWithOptions(size, false, 0)
        defer { UIGraphicsEndImageContext() }
        guard let ctx = UIGraphicsGetCurrentContext() else { return nil }
        body(ctx)
        return UIGraphicsGetImageFromCurrentImageContext()
    }

    // Tile colours, one per meaning (same as the picker page).
    static let blue: UInt32 = 0x2F6FD0, sky: UInt32 = 0x2F8FD0, amber: UInt32 = 0xD08A2F, slate: UInt32 = 0x5B6472,
               green: UInt32 = 0x2E9E5B, grey: UInt32 = 0x7A828E, red: UInt32 = 0xC9372C, purple: UInt32 = 0x6A4FC8
}
