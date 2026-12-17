import AppKit

/// Dial levels and a weather, kept under a name.
public struct SavedMix: Equatable {
    var name: String
    var levels: [Float]
    var weather: Weather
    var amount: Float

    /// In the order ambient.h lists the sounds: rain, thunder, wind, waves, stream, fire, birds, crickets.
    static let starters: [SavedMix] = [
        SavedMix(name: "Rainy window", levels: [0.6, 0.1, 0.15, 0, 0, 0, 0, 0], weather: .rain, amount: 0.4),
        SavedMix(name: "Night storm", levels: [0.7, 0.45, 0.35, 0, 0, 0, 0, 0], weather: .storm, amount: 0.5),
        SavedMix(name: "Campfire", levels: [0, 0, 0.15, 0, 0, 0.6, 0, 0.35], weather: .clear, amount: 0.4),
        SavedMix(name: "Seaside", levels: [0, 0, 0.3, 0.65, 0, 0, 0.2, 0], weather: .clear, amount: 0.4),
        SavedMix(name: "Forest stream", levels: [0, 0, 0.15, 0, 0.55, 0, 0.4, 0], weather: .clear, amount: 0.4),
        SavedMix(name: "Snowed in", levels: [0, 0, 0.3, 0, 0, 0.35, 0, 0], weather: .snow, amount: 0.35),
    ]
}

/// The person's saved mixes, in the order they were made. A few come ready to try, and can be deleted like any other.
@MainActor final class Mixes {
    private(set) var all: [SavedMix] = []
    private let store: UserDefaults?

    init(store: UserDefaults?) {
        self.store = store
        guard let saved = store?.array(forKey: "mixes") as? [[String: Any]] else { all = SavedMix.starters; return }
        all = saved.compactMap { d in
            guard let name = d["name"] as? String, let levels = d["levels"] as? [Double], levels.count == Sound.allCases.count,
                  let weather = (d["weather"] as? Int).flatMap(Weather.init), let amount = d["amount"] as? Double else { return nil }
            return SavedMix(name: name, levels: levels.map { min(1, max(0, Float($0))) }, weather: weather, amount: min(1, max(0, Float(amount))))
        }
    }

    /// Replaces any mix of the same name.
    func save(_ name: String, from mix: Mix) {
        let saved = SavedMix(name: name, levels: mix.levels, weather: mix.weather, amount: mix.amount)
        if let i = index(of: name) { all[i] = saved } else { all.append(saved) }
        persist()
    }

    func delete(_ name: String) {
        all.removeAll { $0.name == name }
        persist()
    }

    func index(of name: String) -> Int? { all.firstIndex { $0.name.compare(name, options: .caseInsensitive) == .orderedSame } }

    /// The saved mix this is, if any.
    func matching(_ mix: Mix) -> SavedMix? {
        all.first { (saved: SavedMix) -> Bool in
            guard saved.weather == mix.weather else { return false }
            if saved.weather != .clear && abs(saved.amount - mix.amount) >= 0.005 { return false }
            for i in 0..<min(saved.levels.count, mix.levels.count) where abs(saved.levels[i] - mix.levels[i]) >= 0.005 { return false }
            return true
        }
    }

    private func persist() {
        store?.set(all.map { ["name": $0.name, "levels": $0.levels.map(Double.init), "weather": $0.weather.rawValue, "amount": Double($0.amount)] as [String: Any] },
                   forKey: "mixes")
    }
}

/// Fades everything out after a while, then stops it.
@MainActor final class SleepTimer {
    static let choices = [15, 30, 45, 60, 90, 120]
    /// Seconds over which the sound fades before it stops.
    static let fadeTime: TimeInterval = 60

    private(set) var ends: Date?
    /// How loud things may be: 1 until the last minute, then down to 0.
    private(set) var fade: Float = 1
    var onChange: () -> Void = {}
    var onEnd: () -> Void = {}
    private var ticker: Timer?
    private let clock: () -> Date

    init(clock: @escaping () -> Date = Date.init) { self.clock = clock }

    func start(minutes: Int) { start(for: TimeInterval(minutes * 60)) }

    func start(for seconds: TimeInterval) {
        ends = clock().addingTimeInterval(seconds)
        ticker?.invalidate()
        ticker = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { _ in MainActor.assumeIsolated { [weak self] in self?.tick() } }
        ticker?.tolerance = 0.1
        tick()
    }

    func stop() {
        ticker?.invalidate()
        ticker = nil
        ends = nil
        fade = 1
        onChange()
    }

    var remaining: TimeInterval? { ends.map { max(0, $0.timeIntervalSince(clock())) } }

    /// Whole minutes left, rounded up: "25m", or "1h 30m".
    var label: String? {
        guard let remaining else { return nil }
        let minutes: Int = max(1, Int((remaining / 60).rounded(.up)))
        if minutes < 60 { return "\(minutes)m" }
        let hours: Int = minutes / 60, rest: Int = minutes % 60
        if rest == 0 { return "\(hours)h" }
        return "\(hours)h \(rest)m"
    }

    func tick() {
        guard let remaining else { return }
        fade = Float(min(1, remaining / Self.fadeTime))
        onChange()
        if remaining <= 0 {
            // Stop everything while still silent, then put the timer away.
            onEnd()
            stop()
        }
    }
}

// MARK: In the title bar

/// Opens a menu: the saved mixes, or the sleep timer.
@MainActor final class MenuButton: NSView {
    enum Kind { case mixes, timer }
    let kind: Kind
    var label: String? { didSet { if label != oldValue { needsDisplay = true; update() } } }
    var makeMenu: () -> NSMenu = { NSMenu() }
    private var isHovering = false { didSet { needsDisplay = true } }
    private var isOpen = false { didSet { needsDisplay = true } }
    private var focusedByKey = false

    init(_ kind: Kind, frame: NSRect) {
        self.kind = kind
        super.init(frame: frame)
        wantsLayer = true
        setAccessibilityElement(true)
        setAccessibilityRole(.menuButton)
        update()
    }
    required init?(coder: NSCoder) { fatalError() }

    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    private func update() {
        let title = kind == .mixes ? "Mixes" : "Sleep timer"
        toolTip = kind == .mixes ? "Saved mixes" : label.map { "Sleep timer: \($0) left" } ?? "Sleep timer"
        setAccessibilityLabel(title)
        setAccessibilityValue(kind == .timer ? (label.map { "\($0) left" } ?? "Off") : nil)
    }

    override func draw(_ dirtyRect: NSRect) {
        if isHovering || isOpen {
            Theme.grey(0x0A, isOpen ? 0.18 : 0.10).setFill()
            NSBezierPath(roundedRect: bounds, xRadius: 5, yRadius: 5).fill()
        }
        if focusedByKey {
            Theme.ink.setStroke()
            NSBezierPath(roundedRect: bounds.insetBy(dx: 0.5, dy: 0.5), xRadius: 5, yRadius: 5).stroke()
        }
        let style: [NSAttributedString.Key: Any] = [.font: Theme.font(12), .foregroundColor: Theme.grey(0x1A)]
        if kind == .mixes {
            let text = NSAttributedString(string: "Mixes", attributes: style)
            text.draw(at: NSPoint(x: ((bounds.width - text.size().width) / 2).rounded(), y: ((bounds.height - text.size().height) / 2).rounded()))
            return
        }
        let symbol = NSImage.SymbolConfiguration(pointSize: 12, weight: .medium).applying(.init(paletteColors: [Theme.grey(0x1A)]))
        guard let moon = NSImage(systemSymbolName: "moon.fill", accessibilityDescription: nil)?.withSymbolConfiguration(symbol) else { return }
        let text = label.map { NSAttributedString(string: $0, attributes: style) }
        let width = moon.size.width + (text.map { 4 + $0.size().width } ?? 0)
        let x = ((bounds.width - width) / 2).rounded()
        moon.draw(in: NSRect(x: x, y: ((bounds.height - moon.size.height) / 2).rounded(), width: moon.size.width, height: moon.size.height))
        text?.draw(at: NSPoint(x: x + moon.size.width + 4, y: ((bounds.height - text!.size().height) / 2).rounded()))
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(rect: bounds, options: [.mouseEnteredAndExited, .cursorUpdate, .activeAlways], owner: self))
    }
    override func mouseEntered(with event: NSEvent) { isHovering = true }
    override func mouseExited(with event: NSEvent) { isHovering = false }
    override func cursorUpdate(with event: NSEvent) { NSCursor.pointingHand.set() }
    override func mouseDown(with event: NSEvent) { open() }

    func open() {
        isOpen = true
        makeMenu().popUp(positioning: nil, at: NSPoint(x: 0, y: bounds.height + 3), in: self)
        isOpen = false
        isHovering = false
    }

    override var acceptsFirstResponder: Bool { true }
    override func becomeFirstResponder() -> Bool { focusedByKey = NSApp.currentEvent?.type == .keyDown; needsDisplay = true; return true }
    override func resignFirstResponder() -> Bool { focusedByKey = false; needsDisplay = true; return true }
    override func keyDown(with event: NSEvent) {
        if [.carriageReturn, .enter, .downArrow].contains(event.specialKey) { open() } else { super.keyDown(with: event) }
    }
    override func accessibilityPerformPress() -> Bool { open(); return true }
}

/// How loud Lull is as a whole, beside the speaker.
@MainActor final class VolumeSlider: NSView {
    private let mix: Mix
    private var focusedByKey = false

    init(frame: NSRect, mix: Mix) {
        self.mix = mix
        super.init(frame: frame)
        wantsLayer = true
        toolTip = "Volume"
        setAccessibilityElement(true)
        setAccessibilityRole(.slider)
        setAccessibilityLabel("Volume")
        mix.watch { [weak self] in self?.needsDisplay = true }
    }
    required init?(coder: NSCoder) { fatalError() }

    override var isFlipped: Bool { true }
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
    private var track: NSRect { bounds.insetBy(dx: 5, dy: 0) }

    override func draw(_ dirtyRect: NSRect) {
        let y = bounds.midY, x = track.minX + track.width * CGFloat(mix.volume)
        let line = NSBezierPath()
        line.move(to: NSPoint(x: track.minX, y: y)); line.line(to: NSPoint(x: track.maxX, y: y))
        line.lineWidth = 1.5; line.lineCapStyle = .round
        Theme.grey(0x0A, 0.22).setStroke(); line.stroke()
        let filled = NSBezierPath()
        filled.move(to: NSPoint(x: track.minX, y: y)); filled.line(to: NSPoint(x: x, y: y))
        filled.lineWidth = 1.5; filled.lineCapStyle = .round
        Theme.grey(0x1A).setStroke(); filled.stroke()
        Theme.grey(0x1A).setFill()
        NSBezierPath(ovalIn: NSRect(x: x - 4.5, y: y - 4.5, width: 9, height: 9)).fill()
        if focusedByKey {
            Theme.ink.setStroke()
            NSBezierPath(ovalIn: NSRect(x: x - 7, y: y - 7, width: 14, height: 14)).stroke()
        }
    }

    private func follow(_ event: NSEvent) { mix.setVolume(Float((convert(event.locationInWindow, from: nil).x - track.minX) / track.width)) }
    override func mouseDown(with event: NSEvent) { window?.makeFirstResponder(self); follow(event) }
    override func mouseDragged(with event: NSEvent) { follow(event) }
    override func scrollWheel(with event: NSEvent) {
        guard event.momentumPhase.isEmpty else { return }
        let up = event.isDirectionInvertedFromDevice ? -event.scrollingDeltaY : event.scrollingDeltaY
        let across = event.isDirectionInvertedFromDevice ? event.scrollingDeltaX : -event.scrollingDeltaX
        mix.setVolume(mix.volume + Float((up + across) * (event.hasPreciseScrollingDeltas ? 1 / 260 : 0.04)))
    }

    override var acceptsFirstResponder: Bool { true }
    override func becomeFirstResponder() -> Bool { focusedByKey = NSApp.currentEvent?.type == .keyDown; needsDisplay = true; return true }
    override func resignFirstResponder() -> Bool { focusedByKey = false; needsDisplay = true; return true }
    override func keyDown(with event: NSEvent) {
        switch event.specialKey {
        case .upArrow?, .rightArrow?: focusedByKey = true; mix.setVolume(mix.volume + 0.05)
        case .downArrow?, .leftArrow?: focusedByKey = true; mix.setVolume(mix.volume - 0.05)
        default: super.keyDown(with: event)
        }
    }
    override func accessibilityValue() -> Any? { "\(Int((mix.volume * 100).rounded())) percent" }
    override func accessibilityPerformIncrement() -> Bool { mix.setVolume(mix.volume + 0.05); return true }
    override func accessibilityPerformDecrement() -> Bool { mix.setVolume(mix.volume - 0.05); return true }
}

/// The menu bar icon: a small dial, drawn as a template so it follows the menu bar's colour.
@MainActor func menuBarImage() -> NSImage {
    let image = NSImage(size: NSSize(width: 18, height: 18), flipped: false) { _ in
        let c = NSPoint(x: 9, y: 9)
        let ring = NSBezierPath()
        ring.appendArc(withCenter: c, radius: 6.5, startAngle: 225, endAngle: -45, clockwise: true)
        ring.lineWidth = 1.8
        ring.lineCapStyle = .round
        NSColor.black.setStroke()
        ring.stroke()
        let pointer = NSBezierPath()
        let a = CGFloat.pi * 0.25
        pointer.move(to: NSPoint(x: c.x + cos(a) * 1.5, y: c.y + sin(a) * 1.5))
        pointer.line(to: NSPoint(x: c.x + cos(a) * 4.2, y: c.y + sin(a) * 4.2))
        pointer.lineWidth = 1.8
        pointer.lineCapStyle = .round
        pointer.stroke()
        return true
    }
    image.isTemplate = true
    image.accessibilityDescription = "Lull"
    return image
}
