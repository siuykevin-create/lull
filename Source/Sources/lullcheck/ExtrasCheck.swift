import AppKit
@testable import LullKit
import LullSound

// The sleep timer, saved mixes, the volume and staying in the menu bar.

@MainActor private var failures = 0
@MainActor private func expect(_ ok: Bool, _ what: String, _ detail: String = "") {
    print((ok ? "  ok    " : "  FAIL  ") + what + (detail.isEmpty ? "" : "  (\(detail))"))
    if !ok { failures += 1 }
}

/// Loudness of the engine's output over `seconds`, and the biggest jump between neighbouring samples.
private func listen(_ a: OpaquePointer, _ seconds: Double) -> (rms: Float, jump: Float) {
    var l = [Float](repeating: 0, count: 480), r = l, power: Double = 0, n = 0, jump: Float = 0, last: Float = 0
    for _ in 0..<Int(seconds * 100) {
        ambient_render(a, &l, &r, 480)
        for x in l { power += Double(x * x); n += 1; jump = max(jump, abs(x - last)); last = x }
    }
    return (Float((power / Double(n)).squareRoot()), jump)
}

@MainActor func extrasReport() {
    print("Volume, in the sound itself")
    let a = ambient_create(48_000, 7)!
    ambient_set_level(a, Int32(AMBIENT_RAIN), 0.6)
    _ = listen(a, 3)
    let full = listen(a, 3).rms
    ambient_set_volume(a, 0.5)
    _ = listen(a, 0.5)
    let half = listen(a, 3).rms
    expect(abs(half / full - 0.25) < 0.04, "half way is a quarter of the power, which sounds about half as loud", String(format: "%.3f of full", half / full))
    ambient_set_volume(a, 1)
    _ = listen(a, 0.5)
    let steady = listen(a, 2).jump
    ambient_set_volume(a, 0)
    _ = listen(a, 0.5)
    ambient_set_volume(a, 1)
    let rising = listen(a, 0.2).jump
    expect(rising <= steady * 1.1, "jumping the volume glides rather than clicks", String(format: "largest step %.4f, %.4f while steady", rising, steady))
    ambient_set_volume(a, 0)
    _ = listen(a, 0.5)
    expect(listen(a, 1).rms < 1e-5, "nothing at all at zero")
    ambient_destroy(a)

    print("Sleep timer")
    var t = Date(timeIntervalSince1970: 0)
    let timer = SleepTimer(clock: { t })
    var ended = 0
    timer.onEnd = { ended += 1 }
    timer.start(minutes: 90)
    expect(timer.label == "1h 30m" && timer.fade == 1, "shows the time left", timer.label ?? "none")
    t += 60 * 89 + 30; timer.tick()
    expect(timer.label == "1m" && abs(timer.fade - 0.5) < 0.001, "fades over the last minute", "\(timer.label ?? "none"), \(timer.fade)")
    t += 31; timer.tick()
    expect(ended == 1 && timer.ends == nil && timer.fade == 1 && timer.label == nil, "then stops, once")
    timer.start(minutes: 45); timer.stop()
    expect(ended == 1 && timer.label == nil, "Off cancels it")

    print("Saved mixes")
    let suite = "lullcheck-extras", store = UserDefaults(suiteName: suite)!
    store.removePersistentDomain(forName: suite)
    let mixes = Mixes(store: store), mix = Mix(store: nil)
    expect(mixes.all.map(\.name) == SavedMix.starters.map(\.name), "six to try at first", mixes.all.map(\.name).joined(separator: ", "))
    mix.togglePlaying()
    mix.use(mixes.all[2])
    expect(mix.playing && mix.levels[Sound.fire.rawValue] == 0.6 && mix.levels[Sound.rain.rawValue] == 0 && mix.weather == .clear, "choosing Campfire sets the dials and plays")
    expect(mixes.matching(mix)?.name == "Campfire", "and it is ticked as the one playing")
    mix.turn(.birds, to: 0.3)
    expect(mixes.matching(mix) == nil, "turning a dial makes it a mix of its own")
    mix.choose(.fog); mix.setAmount(0.7)
    mixes.save("Evening", from: mix)
    mixes.save("evening", from: mix)
    mixes.delete("Seaside")
    let again = Mixes(store: store)
    expect(again.all.count == 6 && again.all.last?.name == "evening" && again.all.last?.weather == .fog && abs(again.all.last!.amount - 0.7) < 0.001,
           "saved, replaced by the same name, deleted, and all remembered", again.all.map(\.name).joined(separator: ", "))
    store.set([["name": "Broken", "levels": [1.0]]], forKey: "mixes")
    expect(Mixes(store: store).all.isEmpty, "a damaged mix is left out")
    store.removePersistentDomain(forName: suite)

    print("In the window")
    let lull = openQuietly(menuBarIcon: true)
    let window = lull.window!
    func all<T: NSView>(_ type: T.Type) -> [T] {
        func walk(_ v: NSView) -> [T] { ((v as? T).map { [$0] } ?? []) + v.subviews.flatMap(walk) }
        return walk(window.contentView!.superview!)
    }
    let volume = all(VolumeSlider.self), buttons = all(MenuButton.self)
    expect(volume.count == 1 && buttons.count == 2 && (volume + buttons).allSatisfy { !$0.mouseDownCanMoveWindow && $0.window === window }, "mixes, timer and volume are in the title bar")
    let titles = lull.mixesMenu().items.map(\.title)
    expect(titles.starts(with: SavedMix.starters.map(\.name)) && titles.contains("Save Current Mix…") && titles.contains("Delete Mix"), "the Mixes menu lists them", titles.joined(separator: " | "))
    lull.mix.use(lull.mixes.all[1])
    expect(lull.mixesMenu().items[1].state == .on, "and ticks the one playing")
    expect(lull.timerMenu().items.map(\.title) == ["Off", "15 Minutes", "30 Minutes", "45 Minutes", "1 Hour", "90 Minutes", "2 Hours"], "the timer offers sensible lengths")
    let track = volume[0].convert(volume[0].bounds, to: nil)
    for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
        window.sendEvent(NSEvent.mouseEvent(with: type, location: NSPoint(x: track.midX, y: track.midY), modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                                            windowNumber: window.windowNumber, context: nil, eventNumber: 0, clickCount: 1, pressure: 1)!)
    }
    expect(abs(lull.mix.volume - 0.5) < 0.03, "clicking the middle of the volume halves it", "\(lull.mix.volume)")

    lull.timer.start(for: 2)
    spin(0.5)
    expect(buttons.first { $0.kind == .timer }?.label == "1m", "the moon shows the time left")
    spin(2.2)
    expect(!lull.mix.playing && lull.mix.weather == .clear && lull.timer.ends == nil, "when it runs out, the sound stops and the sky clears")
    lull.mix.setVolume(1)
    lull.mix.togglePlaying()
    expect(lull.mix.playing, "playing again afterwards works as normal")

    print("Closing")
    expect(lull.statusItem != nil, "an icon in the menu bar")
    let items = { () -> [String] in let m = lull.statusItem!.menu!; lull.menuNeedsUpdate(m); return m.items.map(\.title) }()
    expect(items.contains("Open Lull") && items.contains("Mixes") && items.contains("Sleep Timer") && items.contains("Keep Playing When Closed") && items.contains("Quit Lull"),
           "with the menu", items.joined(separator: " | "))
    window.performClose(nil)
    spin(0.3)
    expect(!window.isVisible && NSApp.activationPolicy() == .accessory && lull.mix.playing, "closing the window keeps playing, out of the Dock")
    lull.showWindow()
    spin(0.3)
    expect(window.isVisible && NSApp.activationPolicy() == .regular, "the menu bar brings it back")
    lull.mix.keepsPlaying = false
    expect(lull.windowShouldClose(window), "with that switched off, closing quits as before")
    lull.mix.keepsPlaying = true
    lull.window.orderOut(nil)
    print(failures == 0 ? "all good" : "\(failures) failed")
}
