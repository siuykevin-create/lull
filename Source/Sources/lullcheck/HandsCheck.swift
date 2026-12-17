import AppKit
@testable import LullKit

// Uses the window the way a person would: real events, sent through the window's own hit testing.

@MainActor private var failures = 0
@MainActor private func expect(_ ok: Bool, _ what: String, _ detail: String = "") {
    print((ok ? "  ok    " : "  FAIL  ") + what + (detail.isEmpty ? "" : "  (\(detail))"))
    if !ok { failures += 1 }
}

@MainActor private struct Hand {
    let window: NSWindow
    func mouse(_ type: NSEvent.EventType, _ p: NSPoint) {
        window.sendEvent(NSEvent.mouseEvent(with: type, location: p, modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                                            windowNumber: window.windowNumber, context: nil, eventNumber: 0, clickCount: 1, pressure: 1)!)
    }
    func click(_ p: NSPoint) { mouse(.leftMouseDown, p); mouse(.leftMouseUp, p); spin(0.05) }
    func drag(_ points: [NSPoint]) {
        mouse(.leftMouseDown, points[0])
        for p in points.dropFirst() { mouse(.leftMouseDragged, p) }
        mouse(.leftMouseUp, points.last!)
        spin(0.05)
    }
    func key(_ characters: String, _ code: UInt16, _ flags: NSEvent.ModifierFlags = []) {
        let e = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: flags, timestamp: ProcessInfo.processInfo.systemUptime,
                                 windowNumber: window.windowNumber, context: nil, characters: characters, charactersIgnoringModifiers: characters, isARepeat: false, keyCode: code)!
        NSApp.postEvent(e, atStart: false)
        spin(0.06)
    }
    func scroll(_ view: NSView, lines: Int32) {
        let e = CGEvent(scrollWheelEvent2Source: nil, units: .line, wheelCount: 1, wheel1: lines, wheel2: 0, wheel3: 0)!
        view.scrollWheel(with: NSEvent(cgEvent: e)!)
        spin(0.05)
    }
}

@MainActor func handsReport() {
    let lull = openQuietly(), mix = lull.mix, hand = Hand(window: lull.window)
    func level(_ s: Sound) -> Float { mix.levels[s.rawValue] }
    func near(_ a: Float, _ b: Float, _ by: Float = 0.03) -> Bool { abs(a - b) <= by }
    func centre(_ s: Sound) -> NSPoint { lull.dials[s.rawValue].convert(NSPoint(x: 39, y: 31), to: nil) }
    func all<T: NSView>(_ type: T.Type, in view: NSView) -> [T] { (view as? T).map { [$0] } ?? view.subviews.flatMap { all(type, in: $0) } }
    let root = lull.window.contentView!, picker = all(WeatherPicker.self, in: root)[0], sliders = all(WeatherSlider.self, in: root), slider = sliders[0]
    let speaker = all(SpeakerButton.self, in: root.superview!)[0]

    print("Dials")
    let parked = lull.window.frame.origin
    expect(mix.levels.allSatisfy { $0 == 0 } && mix.weather == .clear && !lull.engine.isRunning, "starts silent and clear, audio device asleep")
    let r = centre(.rain)
    hand.click(r)
    expect(level(.rain) == 0.5, "click switches a sound on")
    hand.drag([r] + (1...30).map { NSPoint(x: r.x, y: r.y + CGFloat($0)) })
    expect(near(level(.rain), 0.7), "pushing up 30 pt adds a fifth", "\(level(.rain))")
    hand.click(r); expect(level(.rain) == 0, "click switches it off")
    hand.click(r); expect(near(level(.rain), 0.7), "and back on where it was", "\(level(.rain))")
    hand.drag([r] + (1...200).map { NSPoint(x: r.x, y: r.y - CGFloat($0)) })
    expect(level(.rain) == 0, "pushing down past the end stops at silent")
    func circle(_ c: NSPoint, from: CGFloat, to: CGFloat, out: CGFloat = 0) -> [NSPoint] {
        (0...60).map { let a = (from + (to - from) * CGFloat($0) / 60) * .pi / 180, radius = 24 + out * CGFloat($0) / 60; return NSPoint(x: c.x + cos(a) * radius, y: c.y + sin(a) * radius) }
    }
    let w = centre(.wind)
    hand.drag(circle(w, from: 225, to: -45))
    expect(near(level(.wind), 1), "turning it right round like a knob fills it", "\(level(.wind))")
    hand.drag(circle(w, from: -45, to: 90))
    expect(near(level(.wind), 0.5), "turning back to the top halves it", "\(level(.wind))")
    hand.drag(circle(w, from: 90, to: 0, out: 9))
    expect(near(level(.wind), 0.83), "a quarter turn adds a third, even when it drifts outwards", "\(level(.wind))")
    hand.drag([w] + (1...30).map { NSPoint(x: w.x - CGFloat($0), y: w.y) })
    expect(near(level(.wind), 0.63), "pushing left takes a fifth away", "\(level(.wind))")
    let edge = NSPoint(x: centre(.waves).x + 20, y: centre(.waves).y)
    hand.drag([edge] + (1...60).map { NSPoint(x: edge.x, y: edge.y + CGFloat($0)) })
    expect(near(level(.waves), 0.4), "a straight push that starts on the rim is still a push", "\(level(.waves))")
    let hardware = CGEvent(mouseEventSource: nil, mouseType: .leftMouseDragged, mouseCursorPosition: .zero, mouseButton: .left)!
    hardware.setIntegerValueField(.mouseEventDeltaY, value: -15)
    expect(NSEvent(cgEvent: hardware)!.deltaY == -15, "the hardware counts upward movement as negative, as the dial assumes")

    let dial = lull.dials[Sound.stream.rawValue], d = centre(.stream)
    hand.mouse(.leftMouseDown, d)
    dial.drag(to: d, hand: CGVector(dx: 0, dy: 85))
    hand.mouse(.leftMouseUp, d)
    expect(level(.stream) == 0.5, "a click that reports movement the pointer never made is still a click", "\(level(.stream))")

    // With the window at the very bottom of the screen, the pointer runs out of room on the way down.
    mix.turn(.stream, to: 0.9)
    lull.window.setFrameOrigin(NSPoint(x: parked.x, y: 0))
    hand.mouse(.leftMouseDown, d)
    for y in stride(from: d.y, through: 0, by: -1) { dial.drag(to: NSPoint(x: d.x, y: y), hand: CGVector(dx: 0, dy: -1)) }
    let atEdge = level(.stream)
    for _ in 0..<80 { dial.drag(to: NSPoint(x: d.x, y: 0), hand: CGVector(dx: 0, dy: -1)) }
    hand.mouse(.leftMouseUp, NSPoint(x: d.x, y: 0))
    expect(near(atEdge, 0.9 - Float(d.y) / 150) && level(.stream) == 0, "it can still be turned right down from the bottom of the screen", "\(atEdge) at the edge, then \(level(.stream))")
    lull.window.setFrameOrigin(parked)
    hand.scroll(lull.dials[Sound.fire.rawValue], lines: 5)
    let wheelUp = level(.fire)
    expect(wheelUp > 0, "wheel up gives more", "\(wheelUp)")
    expect(lull.window.frame.origin == parked, "none of that dragged the window along")
    expect(root.mouseDownCanMoveWindow && ([picker, speaker] + sliders + lull.dials).allSatisfy { !$0.mouseDownCanMoveWindow }, "the background moves the window, the controls do not")

    print("Sound")
    spin(1.2)
    expect(lull.engine.isRunning, "audio is running")
    expect(lull.engine.motion(of: .waves) > 0 && lull.engine.motion(of: .wind) > 0, "the dialled-up sounds are being made", "waves \(lull.engine.motion(of: .waves)), wind \(lull.engine.motion(of: .wind))")
    expect(lull.engine.motion(of: .birds) == 0, "the others are not")
    hand.click(speaker.convert(NSPoint(x: 12, y: 12), to: nil))
    expect(!mix.playing, "speaker button mutes")
    var asleepAfter = 0.0
    while lull.engine.isRunning && asleepAfter < 12 { spin(0.25); asleepAfter += 0.25 }
    expect(!lull.engine.isRunning, "audio device goes back to sleep once muted", "after \(asleepAfter) s")
    hand.click(centre(.birds)); expect(mix.playing && level(.birds) == 0.5, "turning a sound on unmutes")
    spin(1); expect(lull.engine.isRunning, "audio wakes again")

    print("Weather")
    expect(sliders.count == 2 && sliders.allSatisfy { $0.hitTest(NSPoint(x: $0.frame.midX, y: $0.frame.midY)) == nil }, "no sliders when clear")
    let words = picker.accessibilityChildren() as! [NSAccessibilityElement]
    func click(word k: Int) { let f = words[k].accessibilityFrame(); hand.click(lull.window.convertPoint(fromScreen: NSPoint(x: f.midX, y: f.midY))) }
    for (k, weather) in Weather.allCases.enumerated().reversed() {
        click(word: k); expect(mix.weather == weather, "clicking \(weather.name) chooses it")
    }
    click(word: 1); spin(0.6)
    let track = slider.convert(slider.bounds, to: nil)
    hand.drag([NSPoint(x: track.minX + 70, y: track.midY), NSPoint(x: track.midX, y: track.midY)])
    expect(near(mix.amount, 0.5), "dragging the slider to the middle", "\(mix.amount)")
    func panes() -> [NSWindow] { NSApp.windows.filter { lull.overlay.windowNumbers.contains($0.windowNumber) } }
    expect(mix.visibility == 1 && panes().allSatisfy { $0.alphaValue == 1 }, "weather starts at full visibility")
    let faint = sliders[1].convert(sliders[1].bounds, to: nil)
    hand.drag([NSPoint(x: faint.maxX - 60, y: faint.midY), NSPoint(x: faint.midX, y: faint.midY)])
    expect(near(mix.visibility, 0.5) && near(mix.amount, 0.5) && panes().allSatisfy { near(Float($0.alphaValue), 0.575) }, "the second slider fades the weather and nothing else", "\(mix.visibility), drawn at \(panes()[0].alphaValue)")
    hand.drag([NSPoint(x: faint.midX, y: faint.midY), NSPoint(x: faint.minX, y: faint.midY)])
    expect(mix.visibility == 0 && panes().allSatisfy { near(Float($0.alphaValue), 0.15, 0.001) }, "all the way down still leaves a trace", "\(panes()[0].alphaValue)")

    let overlay = lull.overlay.windowNumbers
    expect(overlay.count == NSScreen.screens.count, "weather covers every screen", "\(overlay.count)")
    let behind = NSWindow(contentRect: NSRect(x: 200, y: 200, width: 300, height: 200), styleMask: [.titled], backing: .buffered, defer: false)
    behind.isReleasedWhenClosed = false; behind.level = .floating; behind.orderFrontRegardless(); spin(0.2)
    expect(NSWindow.windowNumber(at: NSPoint(x: 350, y: 300), belowWindowWithWindowNumber: 0) == behind.windowNumber, "clicks go through the rain to the window behind")
    let onDial = lull.window.convertPoint(toScreen: centre(.fire))
    expect(NSWindow.windowNumber(at: onDial, belowWindowWithWindowNumber: 0) == lull.window.windowNumber, "and to Lull itself")
    behind.orderOut(nil)

    print("Storm")
    mix.turn(.thunder, to: 0.7); spin(0.5)
    click(word: 2)
    var flashed: Date?, rumbled: Date?, brightest: Float = 0
    let began = Date()
    while Date().timeIntervalSince(began) < 12, rumbled == nil {
        spin(0.03)
        brightest = max(brightest, lull.sky.flash)
        if flashed == nil, lull.sky.flash > 0.2 { flashed = Date() }
        if let f = flashed, Date().timeIntervalSince(f) > 0.6, lull.engine.motion(of: .thunder) > 0.25 { rumbled = Date() }
    }
    if Theme.reduceMotion { expect(flashed == nil, "no lightning with Reduce Motion on") } else {
        expect(flashed != nil && rumbled != nil, "lightning, then thunder", flashed.flatMap { f in rumbled.map { String(format: "%.1f s apart", $0.timeIntervalSince(f)) } } ?? "none")
        expect(brightest * 0.07 < 0.1, "the flash stays gentle", String(format: "at most %.0f %% white", brightest * 7))
    }
    click(word: 1)

    print("Keyboard")
    lull.window.makeFirstResponder(nil)
    var visited: [String] = []
    for _ in 0..<12 {
        hand.key("\t", 48)
        visited.append((lull.window.firstResponder as? Dial)?.sound.name ?? (lull.window.firstResponder as? NSView).map { String(describing: type(of: $0)) } ?? "?")
    }
    print("        tab order: " + visited.joined(separator: " → "))
    expect(visited.filter { $0 == "WeatherSlider" }.count >= 2 && Set(visited).count >= 10, "tab reaches the weather, both sliders and every dial")
    lull.window.makeFirstResponder(lull.dials[Sound.crickets.rawValue])
    hand.key(String(UnicodeScalar(NSUpArrowFunctionKey)!), 126, [.function, .numericPad])
    expect(near(level(.crickets), 0.05, 0.001), "up arrow adds five", "\(level(.crickets))")
    let was = mix.playing
    hand.key(" ", 49); expect(mix.playing != was, "space mutes")
    hand.key(" ", 49); expect(mix.playing == was, "space unmutes")
    hand.key("4", 21, .command); expect(mix.weather == .snow, "⌘4 makes it snow")
    hand.key("1", 18, .command); expect(mix.weather == .clear, "⌘1 clears it")
    spin(3.5); expect(lull.overlay.windowNumbers.isEmpty, "the overlay takes itself down when clear")

    print("Memory")
    let suite = "lullcheck-saved", store = UserDefaults(suiteName: suite)!
    store.removePersistentDomain(forName: suite)
    let first = Mix(store: store)
    first.turn(.stream, to: 0.37); first.choose(.fog); first.setAmount(0.8); first.setVisibility(0.3); first.togglePlaying(); first.save()
    let second = Mix(store: store)
    expect(near(second.levels[Sound.stream.rawValue], 0.37, 0.001) && second.weather == .fog && near(second.amount, 0.8, 0.001) && near(second.visibility, 0.3, 0.001) && !second.playing, "levels, weather, both sliders and mute come back")
    store.set(["x"], forKey: "levels"); store.set(99, forKey: "weather")
    let third = Mix(store: store)
    expect(third.levels.allSatisfy { $0 == 0 } && third.weather == .clear, "damaged settings fall back to silent and clear")
    store.removePersistentDomain(forName: suite)

    print(failures == 0 ? "all good" : "\(failures) failed")
}
