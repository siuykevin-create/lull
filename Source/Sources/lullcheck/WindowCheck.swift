import AppKit
@testable import LullKit

// Opens the real window, silently and without saving anything, and takes pictures of it.

@MainActor func spin(_ seconds: Double) {
    let end = Date().addingTimeInterval(seconds)
    while Date() < end {
        while let event = NSApp.nextEvent(matching: .any, until: Date().addingTimeInterval(0.005), inMode: .default, dequeue: true) { NSApp.sendEvent(event) }
    }
}

/// A process may always photograph its own windows.
func photograph(_ windows: [Int], area: CGRect = .null) -> CGImage? {
    typealias One = @convention(c) (CGRect, UInt32, UInt32, UInt32) -> Unmanaged<CGImage>?
    typealias Many = @convention(c) (CGRect, CFArray, UInt32) -> Unmanaged<CGImage>?
    let here = UnsafeMutableRawPointer(bitPattern: -2)
    if windows.count == 1 {
        guard let f = dlsym(here, "CGWindowListCreateImage") else { return nil }
        return unsafeBitCast(f, to: One.self)(area, 8, UInt32(windows[0]), area.isNull ? 1 : 0)?.takeRetainedValue()
    }
    guard let f = dlsym(here, "CGWindowListCreateImageFromArray") else { return nil }
    var ids = windows.map { UnsafeRawPointer(bitPattern: $0) }
    let list = CFArrayCreate(nil, &ids, ids.count, nil)!
    return unsafeBitCast(f, to: Many.self)(area, list, 0)?.takeRetainedValue()
}

func save(_ image: CGImage?, _ path: String) {
    guard let image else { print("no picture for \(path)"); return }
    try! NSBitmapImageRep(cgImage: image).representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: path))
}

/// Pictures side by side, to compare states at a glance.
func sheet(_ images: [CGImage], _ path: String) {
    let gap = 24, w = images.map(\.width).reduce(0, +) + gap * (images.count + 1), h = images.map(\.height).max()! + gap * 2
    let c = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    c.setFillColor(CGColor(gray: 0.55, alpha: 1)); c.fill(CGRect(x: 0, y: 0, width: w, height: h))
    var x = gap
    for i in images { c.draw(i, in: CGRect(x: x, y: h - gap - i.height, width: i.width, height: i.height)); x += i.width + gap }
    save(c.makeImage(), path)
}

@MainActor func openQuietly(store: UserDefaults? = nil, menuBarIcon: Bool = false) -> LullApp {
    NSApplication.shared.setActivationPolicy(.accessory)
    NSApp.finishLaunching()
    let lull = LullApp(store: store, volume: 0, menuBarIcon: menuBarIcon)
    lull.start()
    let screen = NSScreen.main!.visibleFrame
    lull.window.setFrameOrigin(NSPoint(x: screen.maxX - 380, y: screen.minY + 20))
    spin(0.5)
    return lull
}

@MainActor func windowReport(to path: String) {
    let lull = openQuietly(), mix = lull.mix
    var shots: [CGImage] = []
    func shoot() { if let i = photograph([lull.window.windowNumber]) { shots.append(i) } }
    shoot()
    if CommandLine.arguments.contains("quick") { return sheet(shots, path) }
    for (sound, level) in [(Sound.rain, 0.62), (.thunder, 0.35), (.wind, 0.48), (.fire, 0.8)] { mix.turn(sound, to: Float(level)) }
    mix.choose(.rain)
    spin(2.5); shoot()
    for sound in Sound.allCases { mix.turn(sound, to: 1) }
    mix.choose(.storm)
    spin(2.5); shoot()
    mix.togglePlaying(); mix.choose(.fog)
    spin(2.5); shoot()
    lull.window.orderOut(nil)

    // Opened again with settings saved last time.
    let suite = "lullcheck-saved", store = UserDefaults(suiteName: suite)!
    store.removePersistentDomain(forName: suite)
    store.set([0.7, 0, 0.25, 0, 0, 0.45, 0, 0.3], forKey: "levels"); store.set(Weather.snow.rawValue, forKey: "weather"); store.set(0.75, forKey: "amount")
    let again = openQuietly(store: store)
    spin(2)
    if let i = photograph([again.window.windowNumber]) { shots.append(i) }
    store.removePersistentDomain(forName: suite)
    sheet(shots, path)
}
