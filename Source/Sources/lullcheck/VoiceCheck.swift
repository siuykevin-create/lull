import AppKit
@testable import LullKit

// Lists what VoiceOver finds in the window, in the order it would read it.
@MainActor func voiceReport() {
    let lull = openQuietly()
    lull.mix.turn(.rain, to: 0.4); lull.mix.choose(.rain); spin(0.5)
    func walk(_ element: Any, _ depth: Int) {
        guard let e = element as? NSAccessibilityProtocol else { return }
        let role = e.accessibilityRole()?.rawValue ?? "-", label = e.accessibilityLabel() ?? "-", value = e.accessibilityValue().map { "\($0)" } ?? "-"
        let f = e.accessibilityFrame()
        print(String(repeating: "  ", count: depth) + "\(role)  \"\(label)\"  value \(value)  \(Int(f.width))x\(Int(f.height))")
        for child in NSAccessibility.unignoredChildren(from: e.accessibilityChildren() ?? []) { walk(child, depth + 1) }
    }
    walk(lull.window!, 0)
    for s in [Sound.rain, .fire] {
        let before = lull.mix.levels[s.rawValue]
        _ = lull.dials[s.rawValue].accessibilityPerformIncrement()
        print("increment \(s.name): \(before) → \(lull.mix.levels[s.rawValue])")
    }
}
