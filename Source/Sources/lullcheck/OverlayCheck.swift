import AppKit
@testable import LullKit

// Puts the weather over a white page and a dark editor, the two hardest things to stay out of the way of.

@MainActor private func page(_ rect: NSRect, dark: Bool) -> NSWindow {
    let w = NSWindow(contentRect: rect, styleMask: [.titled], backing: .buffered, defer: false)
    w.isReleasedWhenClosed = false
    w.title = dark ? "notes.py" : "Letter"
    w.appearance = NSAppearance(named: dark ? .darkAqua : .aqua)
    let text = NSTextView(frame: NSRect(origin: .zero, size: rect.size))
    text.textContainerInset = NSSize(width: 26, height: 22)
    text.backgroundColor = dark ? Theme.grey(0x1E) : .white
    let body = dark
        ? (1...22).map { "def step_\($0)(value, scale=\($0 * 3)):\n    return value * scale + \($0)" }.joined(separator: "\n")
        : Array(repeating: "The road over the pass was closed for most of the winter, so letters came by the long way round and were often read weeks after they were written. Nobody minded very much. There was bread, there was wood, and the light came back a little earlier each morning.", count: 7).joined(separator: "\n\n")
    text.textStorage?.setAttributedString(NSAttributedString(string: body, attributes: [
        .font: dark ? NSFont.monospacedSystemFont(ofSize: 12, weight: .regular) : NSFont(name: "Georgia", size: 13)!,
        .foregroundColor: dark ? Theme.grey(0xC8) : Theme.grey(0x1A)]))
    w.contentView = text
    w.orderFrontRegardless()
    return w
}

@MainActor func overlayReport(to folder: String) {
    let lull = openQuietly(), mix = lull.mix
    let screen = NSScreen.main!.frame
    let left = page(NSRect(x: 40, y: 120, width: 440, height: 470), dark: false)
    let right = page(NSRect(x: 490, y: 120, width: 440, height: 470), dark: true)
    lull.window.setFrameOrigin(NSPoint(x: 945, y: 105))
    lull.window.orderFrontRegardless()
    mix.turn(.rain, to: 0.6); mix.turn(.wind, to: 0.35); mix.turn(.fire, to: 0.5)
    let area = CGRect(x: 30, y: screen.height - 640, width: 1290, height: 550)      // y down from the top of the screen
    func shoot(_ name: String) {
        let ids = lull.overlay.windowNumbers + [lull.window.windowNumber, left.windowNumber, right.windowNumber]
        save(photograph(ids, area: area), "\(folder)/overlay-\(name).png")
    }
    /// Ordinary windows stay out of another app's full-screen space, so comparing the two shows what is in front.
    func whereIsIt() {
        let pane = NSApp.windows.first { lull.overlay.windowNumbers.contains($0.windowNumber) }!
        let shown = (CGWindowListCopyWindowInfo(.optionOnScreenOnly, kCGNullWindowID) as? [[String: Any]] ?? []).contains { $0[kCGWindowNumber as String] as? Int == pane.windowNumber }
        print("in front: \(left.isOnActiveSpace ? "a desktop" : "a full-screen app"); weather on it: \(pane.isOnActiveSpace && shown), being drawn: \(pane.occlusionState.contains(.visible))")
    }
    shoot("clear")
    let wanted = [Weather.rain, .storm, .snow, .fog].filter { w in CommandLine.arguments.count < 4 || CommandLine.arguments.contains("\(w)") }
    for weather in wanted {
        mix.setAmount(0.4); mix.choose(weather); spin(2.2); shoot("\(weather)"); whereIsIt()
        mix.setVisibility(0.5); spin(0.2); shoot("\(weather)-half")
        mix.setVisibility(0); spin(0.2); shoot("\(weather)-faint"); mix.setVisibility(1)
        mix.setAmount(1); spin(1.2); shoot("\(weather)-heavy")
    }
    mix.choose(.clear); spin(3)
    print("after clearing, overlay windows left: \(lull.overlay.windowNumbers.count)")
}
