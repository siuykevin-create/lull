import AppKit

/// Sets one thing about the weather. Only there when there is some.
@MainActor final class WeatherSlider: NSView {
    enum Kind { case amount, visibility }
    private let kind: Kind
    private let mix: Mix
    private var focusedByKey = false
    private static let labelRoom: CGFloat = 46

    init(_ kind: Kind, frame: NSRect, mix: Mix) {
        self.kind = kind
        self.mix = mix
        super.init(frame: frame)
        wantsLayer = true
        alphaValue = mix.weather == .clear ? 0 : 1
        toolTip = kind == .amount ? "How much weather there is" : "How see-through the weather is"
        setAccessibilityElement(true)
        setAccessibilityRole(.slider)
        setAccessibilityLabel(kind == .amount ? "Amount of weather" : "Visibility of weather")
        mix.watch { [weak self] in self?.update() }
    }
    required init?(coder: NSCoder) { fatalError() }

    private var value: Float {
        get { kind == .amount ? mix.amount : mix.visibility }
        set { if kind == .amount { mix.setAmount(newValue) } else { mix.setVisibility(newValue) } }
    }

    override var isFlipped: Bool { true }
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
    private var isOn: Bool { mix.weather != .clear }
    override func hitTest(_ point: NSPoint) -> NSView? { isOn ? super.hitTest(point) : nil }

    private func update() {
        needsDisplay = true
        setAccessibilityHidden(!isOn)
        NSAnimationContext.runAnimationGroup { $0.duration = 0.3; animator().alphaValue = isOn ? 1 : 0 }
        if !isOn, window?.firstResponder === self { window?.makeFirstResponder(nil) }
    }

    private var track: NSRect { bounds.insetBy(dx: Self.labelRoom + 7, dy: 0) }

    override func draw(_ dirtyRect: NSRect) {
        let y = bounds.midY, x = track.minX + track.width * CGFloat(value)
        let line = NSBezierPath()
        line.move(to: NSPoint(x: track.minX, y: y)); line.line(to: NSPoint(x: track.maxX, y: y))
        line.lineWidth = 1.5; line.lineCapStyle = .round
        Theme.grey(0x0A, 0.22).setStroke(); line.stroke()
        let filled = NSBezierPath()
        filled.move(to: NSPoint(x: track.minX, y: y)); filled.line(to: NSPoint(x: x, y: y))
        filled.lineWidth = 1.5; filled.lineCapStyle = .round
        Theme.ink.setStroke(); filled.stroke()
        Theme.ink.setFill()
        NSBezierPath(roundedRect: NSRect(x: x - 4, y: y - 7.5, width: 8, height: 15), xRadius: 2.5, yRadius: 2.5).fill()
        if focusedByKey {
            let ring = NSBezierPath(roundedRect: NSRect(x: x - 7, y: y - 10.5, width: 14, height: 21), xRadius: 5, yRadius: 5)
            ring.lineWidth = 1; ring.stroke()
        }
        let ends = kind == .amount ? mix.weather.ends : (less: "Faint", more: "Bold")
        let style: [NSAttributedString.Key: Any] = [.font: Theme.font(11), .foregroundColor: Theme.grey(0x20)]
        let more = NSAttributedString(string: ends.more, attributes: style), less = NSAttributedString(string: ends.less, attributes: style)
        less.draw(at: NSPoint(x: 11, y: (y - less.size().height / 2).rounded()))
        more.draw(at: NSPoint(x: bounds.maxX - 11 - more.size().width, y: (y - more.size().height / 2).rounded()))
    }

    private func follow(_ event: NSEvent) {
        value = Float((convert(event.locationInWindow, from: nil).x - track.minX) / track.width)
    }
    override func mouseDown(with event: NSEvent) { window?.makeFirstResponder(self); follow(event) }
    override func mouseDragged(with event: NSEvent) { follow(event) }
    override func scrollWheel(with event: NSEvent) {
        guard event.momentumPhase.isEmpty else { return }
        let up = event.isDirectionInvertedFromDevice ? -event.scrollingDeltaY : event.scrollingDeltaY
        let across = event.isDirectionInvertedFromDevice ? event.scrollingDeltaX : -event.scrollingDeltaX
        value += Float((up + across) * (event.hasPreciseScrollingDeltas ? 1 / 260 : 0.04))
    }

    override var acceptsFirstResponder: Bool { isOn }
    override func becomeFirstResponder() -> Bool { focusedByKey = NSApp.currentEvent?.type == .keyDown; needsDisplay = true; return true }
    override func resignFirstResponder() -> Bool { focusedByKey = false; needsDisplay = true; return true }
    override func keyDown(with event: NSEvent) {
        switch event.specialKey {
        case .upArrow?, .rightArrow?: focusedByKey = true; value += 0.05
        case .downArrow?, .leftArrow?: focusedByKey = true; value -= 0.05
        default: super.keyDown(with: event)
        }
    }
    override func accessibilityValue() -> Any? { "\(Int((value * 100).rounded())) percent" }
    override func accessibilityPerformIncrement() -> Bool { value += 0.05; return true }
    override func accessibilityPerformDecrement() -> Bool { value -= 0.05; return true }
}

/// Mutes and unmutes everything. The dials keep their places.
@MainActor final class SpeakerButton: NSView {
    private let mix: Mix
    private var isHovering = false { didSet { needsDisplay = true } }
    private var isPressed = false { didSet { needsDisplay = true } }
    private var focusedByKey = false

    init(frame: NSRect, mix: Mix) {
        self.mix = mix
        super.init(frame: frame)
        wantsLayer = true
        setAccessibilityElement(true)
        setAccessibilityRole(.button)
        mix.watch { [weak self] in self?.update() }
    }
    required init?(coder: NSCoder) { fatalError() }

    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    private var title: String { mix.playing ? "Mute" : "Unmute" }
    private func update() { needsDisplay = true; toolTip = "\(title) (Space)"; setAccessibilityLabel(title) }

    override func draw(_ dirtyRect: NSRect) {
        if isHovering || isPressed {
            Theme.grey(0x0A, isPressed ? 0.18 : 0.10).setFill()
            NSBezierPath(roundedRect: bounds, xRadius: 5, yRadius: 5).fill()
        }
        if focusedByKey {
            Theme.ink.setStroke()
            NSBezierPath(roundedRect: bounds.insetBy(dx: 0.5, dy: 0.5), xRadius: 5, yRadius: 5).stroke()
        }
        let style = NSImage.SymbolConfiguration(pointSize: 13, weight: .medium).applying(.init(paletteColors: [Theme.grey(0x1A)]))
        guard let image = NSImage(systemSymbolName: mix.playing ? "speaker.wave.2.fill" : "speaker.slash.fill", accessibilityDescription: nil)?
            .withSymbolConfiguration(style) else { return }
        // Both symbols start at the same left edge, so the speaker itself stays put when it changes.
        image.draw(in: NSRect(x: 6, y: (bounds.height - image.size.height) / 2, width: image.size.width, height: image.size.height))
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(rect: bounds, options: [.mouseEnteredAndExited, .cursorUpdate, .activeAlways], owner: self))
    }
    override func mouseEntered(with event: NSEvent) { isHovering = true }
    override func mouseExited(with event: NSEvent) { isHovering = false }
    override func cursorUpdate(with event: NSEvent) { NSCursor.pointingHand.set() }
    override func mouseDown(with event: NSEvent) { isPressed = true }
    override func mouseDragged(with event: NSEvent) { isPressed = bounds.contains(convert(event.locationInWindow, from: nil)) }
    override func mouseUp(with event: NSEvent) {
        if isPressed { mix.togglePlaying() }
        isPressed = false
    }

    override var acceptsFirstResponder: Bool { true }
    override func becomeFirstResponder() -> Bool { focusedByKey = NSApp.currentEvent?.type == .keyDown; needsDisplay = true; return true }
    override func resignFirstResponder() -> Bool { focusedByKey = false; needsDisplay = true; return true }
    override func keyDown(with event: NSEvent) {
        if event.specialKey == .carriageReturn || event.specialKey == .enter { mix.togglePlaying() } else { super.keyDown(with: event) }
    }
    override func accessibilityPerformPress() -> Bool { mix.togglePlaying(); return true }
}
