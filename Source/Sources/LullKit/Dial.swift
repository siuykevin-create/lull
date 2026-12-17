import AppKit

/// One sound. Push or turn it to set the level, scroll over it, or click to switch it on and off.
@MainActor final class Dial: NSView {
    static let size = NSSize(width: 78, height: 84)
    private static let centre = NSPoint(x: 39, y: 31)
    private static let start: CGFloat = 135, sweep: CGFloat = 270      // degrees, clockwise from seven o'clock

    let sound: Sound
    private let mix: Mix
    private var shown: CGFloat = 0          // the level being drawn, on its way to the real one
    private var lit: CGFloat = 1            // 1 playing, 0 muted
    private var hover: CGFloat = 0
    private var number: CGFloat = 0         // seconds left showing the number instead of the name
    private var isHovering = false, focusedByKey = false
    private var turn: Turn?
    var wake: () -> Void = {}

    init(sound: Sound, mix: Mix) {
        self.sound = sound
        self.mix = mix
        super.init(frame: NSRect(origin: .zero, size: Self.size))
        wantsLayer = true
        toolTip = "Drag, turn or scroll to set the level. Click to switch on or off."
        setAccessibilityElement(true)
        setAccessibilityRole(.slider)
        setAccessibilityLabel(sound.name)
    }
    required init?(coder: NSCoder) { fatalError() }

    override var isFlipped: Bool { true }
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    private var level: Float { mix.levels[sound.rawValue] }

    private func set(_ level: Float) {
        mix.turn(sound, to: level)
        number = 1.1
        wake()
    }

    // MARK: Moving

    /// Returns true while there is still something to animate.
    func advance(_ dt: Float) -> Bool {
        let dt = CGFloat(dt), goal = CGFloat(level)
        var moving = false
        func ease(_ value: inout CGFloat, to goal: CGFloat, over seconds: CGFloat) {
            guard value != goal else { return }
            value += (goal - value) * (1 - exp(-dt / seconds))
            if abs(goal - value) < 0.002 { value = goal }
            moving = true
        }
        // Stuck to the hand while turning, a quick sweep after a click.
        ease(&shown, to: goal, over: turn == nil ? 0.085 : 0.018)
        ease(&lit, to: mix.playing ? 1 : 0, over: 0.12)
        ease(&hover, to: isHovering || turn != nil ? 1 : 0, over: 0.06)
        if number > 0 && turn == nil { number = max(0, number - dt); moving = true }
        if moving { needsDisplay = true }
        return moving || turn != nil
    }

    // MARK: Drawing

    override func draw(_ dirtyRect: NSRect) {
        guard let context = NSGraphicsContext.current?.cgContext else { return }
        let c = Self.centre, on = min(1, shown / 0.03)

        func arc(to level: CGFloat) -> NSBezierPath {
            let path = NSBezierPath()
            path.appendArc(withCenter: c, radius: 25.5, startAngle: Self.start, endAngle: Self.start + Self.sweep * level)
            path.lineWidth = 2.5
            path.lineCapStyle = .round
            return path
        }
        Theme.grey(Int(0x2A + 0x16 * hover)).setStroke()
        arc(to: 1).stroke()
        let light = Theme.grey(0x8C).blended(withFraction: lit, of: Theme.light)!
        if shown > 0.001 {
            light.setStroke()
            arc(to: shown).stroke()
        }

        // The face carries the photo's gradient: pale at the top, gone by the bottom.
        let face = NSRect(x: c.x - 18.5, y: c.y - 18.5, width: 37, height: 37)
        context.saveGState()
        context.addEllipse(in: face)
        context.clip()
        let top = Int(0x4A + 0x0E * hover + 0x1A * on * lit)
        let stops = [Theme.grey(top).cgColor, Theme.grey(0x24).cgColor, Theme.grey(0x12).cgColor] as CFArray
        let gradient = CGGradient(colorsSpace: CGColorSpace(name: CGColorSpace.sRGB), colors: stops, locations: [0, 0.55, 1])!
        context.drawLinearGradient(gradient, start: CGPoint(x: c.x, y: face.minY), end: CGPoint(x: c.x, y: face.maxY), options: [])
        context.restoreGState()

        let angle = (Self.start + Self.sweep * shown) * .pi / 180
        let pointer = NSBezierPath()
        pointer.move(to: NSPoint(x: c.x + cos(angle) * 8.5, y: c.y + sin(angle) * 8.5))
        pointer.line(to: NSPoint(x: c.x + cos(angle) * 14.5, y: c.y + sin(angle) * 14.5))
        pointer.lineWidth = 2.5
        pointer.lineCapStyle = .round
        Theme.grey(0x80).blended(withFraction: on, of: light)!.setStroke()
        pointer.stroke()

        if focusedByKey, window?.firstResponder === self {
            Theme.grey(0xDF).setStroke()
            let ring = NSBezierPath(ovalIn: NSRect(x: c.x - 30, y: c.y - 30, width: 60, height: 60))
            ring.lineWidth = 1
            ring.stroke()
        }

        let showsNumber = number > 0 || turn.map { !$0.isClick } == true
        let text = showsNumber ? "\(Int((level * 100).rounded()))" : sound.name
        let tone = Int(0x96 + (0xE4 - 0x96) * max(on * lit, hover))
        let label = NSAttributedString(string: text, attributes: [.font: Theme.font(12), .foregroundColor: Theme.grey(tone)])
        let size = label.size()
        label.draw(at: NSPoint(x: (c.x - size.width / 2).rounded(), y: 64))
    }

    // MARK: Pointer

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(rect: bounds, options: [.mouseEnteredAndExited, .cursorUpdate, .activeAlways], owner: self))
    }
    override func mouseEntered(with event: NSEvent) { isHovering = true; wake() }
    override func mouseExited(with event: NSEvent) { isHovering = false; wake() }
    override func cursorUpdate(with event: NSEvent) { NSCursor.resizeUpDown.set() }

    private func fromCentre(_ location: NSPoint) -> CGPoint {
        let p = convert(location, from: nil)
        return CGPoint(x: p.x - Self.centre.x, y: Self.centre.y - p.y)
    }

    /// Whether the screen ends right beside this point, leaving the pointer nowhere to go.
    private func isAtScreenEdge(_ location: NSPoint) -> Bool {
        guard let p = window?.convertPoint(toScreen: location) else { return false }
        return [(-2, 0), (2, 0), (0, -2), (0, 2)].contains { dx, dy in
            !NSScreen.screens.contains { $0.frame.contains(NSPoint(x: p.x + dx, y: p.y + dy)) }
        }
    }

    override func mouseDown(with event: NSEvent) {
        window?.makeFirstResponder(self)
        turn = Turn(at: fromCentre(event.locationInWindow), level: CGFloat(level))
        wake()
    }

    override func mouseDragged(with event: NSEvent) {
        drag(to: event.locationInWindow, hand: CGVector(dx: event.deltaX, dy: -event.deltaY), fine: event.modifierFlags.contains(.shift))
    }

    /// `hand` is the movement the event itself reports. It only matters once the pointer is stuck at the
    /// edge of the screen: anywhere else the pointer says it better, and events made by software can report nonsense.
    func drag(to location: NSPoint, hand: CGVector, fine: Bool = false) {
        guard turn != nil else { return }
        turn!.move(to: fromCentre(location), hand: isAtScreenEdge(location) ? hand : nil, fine: fine)
        if !turn!.isClick { set(Float(turn!.level)) }
    }

    override func mouseUp(with event: NSEvent) {
        if turn?.isClick == true { mix.toggle(sound) }
        turn = nil
        wake()
    }

    override func scrollWheel(with event: NSEvent) {
        guard event.momentumPhase.isEmpty else { return }       // no coasting on after the fingers lift
        // Fingers up means more, whichever way this Mac scrolls.
        let up = event.isDirectionInvertedFromDevice ? -event.scrollingDeltaY : event.scrollingDeltaY
        guard up != 0 else { return }
        set(level + Float(event.hasPreciseScrollingDeltas ? up / 260 : up * 0.04))
    }

    // MARK: Keyboard and VoiceOver

    override var acceptsFirstResponder: Bool { true }
    override func becomeFirstResponder() -> Bool {
        focusedByKey = NSApp.currentEvent?.type == .keyDown
        needsDisplay = true
        return true
    }
    override func resignFirstResponder() -> Bool { focusedByKey = false; needsDisplay = true; return true }

    override func keyDown(with event: NSEvent) {
        let step: Float = event.modifierFlags.contains(.shift) ? 0.01 : 0.05
        switch event.specialKey {
        case .upArrow?, .rightArrow?: set(level + step)
        case .downArrow?, .leftArrow?: set(level - step)
        case .home?: set(0)
        case .end?: set(1)
        case .carriageReturn?, .enter?: mix.toggle(sound); wake()
        default: super.keyDown(with: event)
        }
        if !focusedByKey { focusedByKey = true; needsDisplay = true }
    }

    override func accessibilityValue() -> Any? { "\(Int((level * 100).rounded())) percent" }
    override func accessibilityPerformIncrement() -> Bool { set(level + 0.05); return true }
    override func accessibilityPerformDecrement() -> Bool { set(level - 0.05); return true }
    override func accessibilityPerformPress() -> Bool { mix.toggle(sound); wake(); return true }
}
