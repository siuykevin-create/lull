import AppKit
@testable import LullKit

// The app icon: the same greys sinking to black, with one lit dial. Drawn separately at every size.

private func drawIcon(_ pixels: Int) -> NSBitmapImageRep {
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: pixels, pixelsHigh: pixels, bitsPerSample: 8, samplesPerPixel: 4,
                               hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        .retagging(with: .sRGB)!
    NSGraphicsContext.saveGraphicsState()
    defer { NSGraphicsContext.restoreGraphicsState() }
    let context = NSGraphicsContext(bitmapImageRep: rep)!
    NSGraphicsContext.current = context
    let c = context.cgContext, unit = CGFloat(pixels) / 1024
    // Work in a 1024 square with y pointing down.
    c.translateBy(x: 0, y: CGFloat(pixels)); c.scaleBy(x: unit, y: -unit)
    // Edges sit on whole pixels, or macOS takes the small sizes for an odd shape and frames them.
    let margin = (pixels <= 16 ? 1 : (100 * unit).rounded()) / unit, side = 1024 - 2 * margin
    c.addPath(CGPath(roundedRect: CGRect(x: margin, y: margin, width: side, height: side), cornerWidth: side * 0.2257, cornerHeight: side * 0.2257, transform: nil))
    c.clip()

    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    func fade(_ from: CGFloat, _ to: CGFloat, _ y0: CGFloat, _ y1: CGFloat) {
        let g = CGGradient(colorsSpace: space, colors: [CGColor(gray: from, alpha: 1), CGColor(gray: to, alpha: 1)] as CFArray, locations: nil)!
        c.drawLinearGradient(g, start: CGPoint(x: 0, y: y0), end: CGPoint(x: 0, y: y1), options: [.drawsBeforeStartLocation, .drawsAfterEndLocation])
    }
    fade(0.872, 0.90, 100, 300)
    let bands: [(top: CGFloat, rise: CGFloat, wave: CGFloat, shift: CGFloat, crest: CGFloat, foot: CGFloat)] = [
        (312, 62, 620, 1.1, 0.72, 0.82), (376, 46, 470, 3.0, 0.53, 0.66), (442, 40, 560, 5.2, 0.34, 0.46), (506, 30, 400, 0.4, 0.17, 0.23), (566, 20, 520, 2.2, 0.04, 0.04),
    ]
    for b in bands {
        let path = CGMutablePath()
        path.move(to: CGPoint(x: 40, y: 990))
        for x in stride(from: CGFloat(40), through: 990, by: 4) {
            let a = x / b.wave * 2 * .pi + b.shift
            path.addLine(to: CGPoint(x: x, y: b.top - b.rise * (0.62 * sin(a) + 0.26 * sin(a * 2.3 + 1) + 0.12 * sin(a * 5.1))))
        }
        path.addLine(to: CGPoint(x: 990, y: 990)); path.closeSubpath()
        c.saveGState(); c.addPath(path); c.clip(); fade(b.crest, b.foot, b.top - b.rise, b.top + 90); c.restoreGState()
    }

    // The dial, a touch heavier when it is tiny.
    let centre = CGPoint(x: 512, y: 664), small = pixels <= 64
    let radius: CGFloat = small ? 178 : 168, width: CGFloat = pixels <= 32 ? 62 : small ? 48 : 32
    func arc(_ level: CGFloat, _ colour: CGColor) {
        c.addArc(center: centre, radius: radius, startAngle: .pi * 0.75, endAngle: .pi * (0.75 + 1.5 * level), clockwise: false)
        c.setStrokeColor(colour); c.setLineWidth(width); c.setLineCap(.round); c.strokePath()
    }
    arc(1, CGColor(gray: 0.24, alpha: 1))
    arc(0.66, Theme.light.cgColor)
    if pixels > 32 {
        let a = CGFloat.pi * (0.75 + 1.5 * 0.66)
        c.move(to: CGPoint(x: centre.x + cos(a) * 46, y: centre.y + sin(a) * 46))
        c.addLine(to: CGPoint(x: centre.x + cos(a) * 98, y: centre.y + sin(a) * 98))
        c.setStrokeColor(Theme.light.cgColor); c.setLineWidth(width); c.strokePath()
    }
    return rep
}

func makeIcon(at path: String) throws {
    let set = FileManager.default.temporaryDirectory.appendingPathComponent("Lull-\(UUID().uuidString).iconset")
    try FileManager.default.createDirectory(at: set, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: set) }
    for points in [16, 32, 128, 256, 512] {
        for scale in [1, 2] {
            let name = "icon_\(points)x\(points)\(scale == 2 ? "@2x" : "").png"
            try drawIcon(points * scale).representation(using: .png, properties: [:])!.write(to: set.appendingPathComponent(name))
        }
    }
    let tool = Process()
    tool.executableURL = URL(fileURLWithPath: "/usr/bin/iconutil")
    tool.arguments = ["-c", "icns", set.path, "-o", path]
    try tool.run(); tool.waitUntilExit()
    print(tool.terminationStatus == 0 ? "icon written" : "iconutil failed")
}
