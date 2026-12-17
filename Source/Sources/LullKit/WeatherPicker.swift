import AppKit

/// Five words on the sky. The chosen one sits in a small black window with its light on.
@MainActor final class WeatherPicker: NSView {
    private let mix: Mix
    private let dim = CALayer(), lit = CALayer(), frameOfLight = CALayer(), hover = CALayer()
    private var slots: [NSRect] = []
    private var choices: [WeatherChoice] = []
    private let focusRing = CALayer()
    private var hovered: Int? { didSet { if hovered != oldValue { shadeHovered() } } }
    private var focusedByKey = false

    init(frame: NSRect, mix: Mix) {
        self.mix = mix
        super.init(frame: frame)
        wantsLayer = true
        let inset: CGFloat = 11, font = Theme.font(13.5)
        let widths = Weather.allCases.map { ceil(NSAttributedString(string: $0.name, attributes: [.font: font]).size().width) }
        let gap = (bounds.width - widths.reduce(0, +) - inset * 2 * CGFloat(widths.count)) / CGFloat(widths.count - 1)
        var x: CGFloat = 0
        for w in widths { slots.append(NSRect(x: x.rounded(), y: 0, width: w + inset * 2, height: bounds.height)); x += w + inset * 2 + gap }

        // The row is drawn twice, dark on sky and yellow on black. The black window is a
        // sliding mask over the second, so each letter changes exactly as the edge passes it.
        dim.frame = bounds
        lit.frame = bounds
        lit.backgroundColor = Theme.ink.cgColor
        frameOfLight.backgroundColor = NSColor.black.cgColor
        frameOfLight.cornerRadius = 5
        lit.mask = frameOfLight
        hover.backgroundColor = Theme.grey(0x0A, 0.10).cgColor
        hover.cornerRadius = 5
        hover.opacity = 0
        self.layer?.addSublayer(hover)
        for (layer, colour) in [(dim, Theme.grey(0x1A)), (lit, Theme.light)] {
            for (k, weather) in Weather.allCases.enumerated() {
                let text = CATextLayer()
                text.string = weather.name
                text.font = font
                text.fontSize = font.pointSize
                text.foregroundColor = colour.cgColor
                let height = ceil(font.ascender - font.descender)
                text.frame = CGRect(x: slots[k].minX + inset, y: ((bounds.height - height) / 2).rounded(), width: widths[k], height: height)     // whole points, so every word is equally sharp
                layer.addSublayer(text)
            }
            self.layer?.addSublayer(layer)
        }
        focusRing.borderColor = Theme.ink.cgColor
        focusRing.borderWidth = 1
        focusRing.cornerRadius = 8
        focusRing.opacity = 0
        self.layer?.addSublayer(focusRing)

        setAccessibilityElement(true)
        setAccessibilityRole(.radioGroup)
        setAccessibilityLabel("Weather")
        choices = Weather.allCases.map { WeatherChoice(weather: $0, mix: mix, picker: self) }
        setAccessibilityChildren(choices)
        place(animated: false)
        mix.watch { [weak self] in self?.place(animated: true) }
    }
    required init?(coder: NSCoder) { fatalError() }

    override var isFlipped: Bool { true }
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func viewDidChangeBackingProperties() {
        super.viewDidChangeBackingProperties()
        let scale = window?.backingScaleFactor ?? 2
        for text in (dim.sublayers ?? []) + (lit.sublayers ?? []) { text.contentsScale = scale }
    }

    func frameOnScreen(of weather: Weather) -> NSRect {
        guard let window else { return .zero }
        return window.convertToScreen(convert(slots[weather.rawValue], to: nil))
    }

    private func place(animated: Bool) {
        let slot = slots[mix.weather.rawValue]
        guard frameOfLight.frame != slot else { return }
        CATransaction.begin()
        CATransaction.setDisableActions(!animated || Theme.reduceMotion)
        CATransaction.setAnimationDuration(0.26)
        CATransaction.setAnimationTimingFunction(CAMediaTimingFunction(controlPoints: 0.3, 0, 0.1, 1))
        frameOfLight.frame = slot
        focusRing.frame = slot.insetBy(dx: -3, dy: -3)
        CATransaction.commit()
    }

    /// A faint, unlit window under the word the pointer is on.
    private func shadeHovered() {
        CATransaction.begin()
        CATransaction.setDisableActions(hover.opacity == 0)
        if let k = hovered { hover.frame = slots[k] }
        CATransaction.commit()
        hover.opacity = hovered == nil ? 0 : 1
    }

    private func index(at event: NSEvent) -> Int? {
        let p = convert(event.locationInWindow, from: nil)
        return slots.firstIndex { $0.insetBy(dx: -5, dy: -6).contains(p) }
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(rect: bounds, options: [.mouseMoved, .mouseEnteredAndExited, .cursorUpdate, .activeAlways], owner: self))
    }
    override func mouseMoved(with event: NSEvent) { hovered = index(at: event); cursorUpdate(with: event) }
    override func mouseExited(with event: NSEvent) { hovered = nil }
    override func cursorUpdate(with event: NSEvent) { (index(at: event) == nil ? NSCursor.arrow : .pointingHand).set() }
    override func mouseDown(with event: NSEvent) {
        window?.makeFirstResponder(self)
        if let k = index(at: event) { mix.choose(Weather.allCases[k]) }
    }

    override var acceptsFirstResponder: Bool { true }
    override func becomeFirstResponder() -> Bool { ring(NSApp.currentEvent?.type == .keyDown); return true }
    override func resignFirstResponder() -> Bool { ring(false); return true }
    private func ring(_ on: Bool) { focusRing.opacity = on ? 1 : 0 }

    override func keyDown(with event: NSEvent) {
        let step: Int
        switch event.specialKey {
        case .rightArrow?, .downArrow?: step = 1
        case .leftArrow?, .upArrow?: step = -1
        default: super.keyDown(with: event); return
        }
        ring(true)
        let next = min(Weather.allCases.count - 1, max(0, mix.weather.rawValue + step))
        mix.choose(Weather.allCases[next])
    }
}

/// What VoiceOver sees for each word.
@MainActor private final class WeatherChoice: NSAccessibilityElement {
    private let weather: Weather
    private let mix: Mix
    private weak var picker: WeatherPicker?

    init(weather: Weather, mix: Mix, picker: WeatherPicker) {
        self.weather = weather
        self.mix = mix
        self.picker = picker
        super.init()
        setAccessibilityRole(.radioButton)
        setAccessibilityLabel(weather.name)
        setAccessibilityParent(picker)
    }
    nonisolated override func accessibilityValue() -> Any? { MainActor.assumeIsolated { mix.weather == weather ? 1 : 0 } }
    nonisolated override func accessibilityFrame() -> NSRect { MainActor.assumeIsolated { picker?.frameOnScreen(of: weather) ?? .zero } }
    nonisolated override func accessibilityPerformPress() -> Bool { MainActor.assumeIsolated { mix.choose(weather) }; return true }
}
