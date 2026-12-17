import AppKit

/// The photo's palette: pale sky, greys sinking to black, and one yellow light.
enum Theme {
    static let sky = grey(0xDF)
    static let ink = grey(0x0A)
    static let light = NSColor(srgbRed: 0xF2 / 255, green: 0xE2 / 255, blue: 0x50 / 255, alpha: 1)

    static func grey(_ value: Int, _ alpha: CGFloat = 1) -> NSColor {
        NSColor(srgbRed: CGFloat(value) / 255, green: CGFloat(value) / 255, blue: CGFloat(value) / 255, alpha: alpha)
    }

    static func font(_ size: CGFloat, _ weight: NSFont.Weight = .medium) -> NSFont {
        let name = weight == .semibold ? "AvenirNext-DemiBold" : "AvenirNext-Medium"
        return NSFont(name: name, size: size) ?? .systemFont(ofSize: size, weight: weight)
    }

    static var reduceMotion: Bool { NSWorkspace.shared.accessibilityDisplayShouldReduceMotion }
}
