import AppKit
import Metal

/// Weather over the whole screen. Every click and scroll goes straight through it.
@MainActor final class Overlay {
    private let sky: Sky
    private var panes: [NSPanel] = []
    /// Fades all of the weather at once, 0…1. Even at 0 a trace is left, so it never looks broken.
    var visibility: Float = 1 { didSet { panes.forEach { $0.alphaValue = alpha } } }
    private var alpha: CGFloat { CGFloat(0.15 + 0.85 * visibility) }

    init(sky: Sky) {
        self.sky = sky
        NotificationCenter.default.addObserver(forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self, !self.panes.isEmpty else { return }
                self.hide()
                self.show()
            }
        }
    }

    /// Call after the weather changes. It takes itself down again once the sky has cleared.
    func refresh() { if !sky.isClear && panes.isEmpty { show() } }

    private func show() {
        for screen in NSScreen.screens {
            let pane = NSPanel(contentRect: screen.frame, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
            pane.ignoresMouseEvents = true
            pane.level = .screenSaver
            // Over every desktop, every full-screen app, and whichever app Stage Manager has in front.
            pane.collectionBehavior = [.canJoinAllSpaces, .canJoinAllApplications, .fullScreenAuxiliary, .stationary, .ignoresCycle]
            pane.isOpaque = false
            pane.alphaValue = alpha
            pane.backgroundColor = .clear
            pane.hasShadow = false
            pane.hidesOnDeactivate = false
            pane.isReleasedWhenClosed = false
            pane.animationBehavior = .none
            pane.isExcludedFromWindowsMenu = true
            pane.setAccessibilityElement(false)
            let weather = WeatherView(frame: NSRect(origin: .zero, size: screen.frame.size), sky: sky)
            weather.onClear = { [weak self] in self?.hide() }
            pane.contentView = weather
            pane.setFrame(screen.frame, display: false)
            pane.orderFrontRegardless()
            weather.isRunning = true
            panes.append(pane)
        }
    }

    private func hide() {
        for pane in panes {
            (pane.contentView as? WeatherView)?.isRunning = false
            pane.close()
        }
        panes = []
    }

    var windowNumbers: [Int] { panes.map(\.windowNumber) }
}

/// Draws the rain, snow, fog and storms for one screen.
@MainActor final class WeatherView: MetalView {
    private struct Air { var size = SIMD2<Float>.zero, drift = SIMD2<Float>.zero; var scale: Float = 1, fog: Float = 0, dim: Float = 0, flash: Float = 0 }
    private struct Mark { var at, along: SIMD2<Float>; var length, radius, strength, round: Float }
    private struct Falling { var at: SIMD2<Float>; var depth, seed: Float }        // depth 0 far … 1 near

    private static let air = GPU.pipeline("fullScreen", "airFragment")
    private static let marks = GPU.pipeline("markVertex", "markFragment")

    private let sky: Sky
    var onClear: () -> Void = {}
    private var drops: [Falling] = [], flakes: [Falling] = []
    private var buffers: [MTLBuffer] = [], turn = 0, count = 0
    private var time: Double = 0, last: CFTimeInterval?

    init(frame: NSRect, sky: Sky) {
        self.sky = sky
        super.init(frame: frame, opaque: false)
        // Enough for the heaviest weather on a screen this size. Less weather simply uses fewer.
        let area = Float(frame.width * frame.height) / 1_000_000
        func scatter(_ count: Float) -> [Falling] {
            (0..<max(1, Int(count * area))).map { _ in
                let depth = Float.random(in: 0...1)
                return Falling(at: SIMD2(.random(in: 0...1) * Float(frame.width), .random(in: 0...1) * Float(frame.height)), depth: depth * depth, seed: .random(in: 0...1))
            }
        }
        drops = scatter(430)
        flakes = scatter(230)
        let room = (drops.count + flakes.count) * MemoryLayout<Mark>.stride
        buffers = (0..<4).compactMap { _ in GPU.device.makeBuffer(length: room, options: .storageModeShared) }
    }
    required init?(coder: NSCoder) { fatalError() }

    /// Fog has no edges, so on its own it can be drawn at a fraction of the cost.
    private var isOnlyFog: Bool { sky[.rain] + sky[.storm] + sky[.snow] < 0.001 }
    override var pixelsPerPoint: CGFloat { isOnlyFog ? 0.5 : super.pixelsPerPoint }

    /// Anything that falls gets every frame the screen can show. Fog barely moves, so it needs far fewer.
    private var pace: Float { isOnlyFog && sky.isSettled ? 15 : fullRate }

    override func update(to now: CFTimeInterval) {
        let dt = Float(min(0.1, max(0, now - (last ?? now))))
        last = now
        time += Double(dt)
        sky.advance(to: now)
        if sky.isClear { DispatchQueue.main.async { [weak self] in if self?.sky.isClear == true { self?.onClear() } }; return }
        framesPerSecond = pace
        fall(dt)
    }

    private func fall(_ dt: Float) {
        turn = (turn + 1) % buffers.count
        let out = buffers[turn].contents().assumingMemoryBound(to: Mark.self)
        let width = Float(bounds.width), height = Float(bounds.height), area = width * height / 1_000_000
        let amount = sky.amount, rain = sky[.rain], storm = sky[.storm], snow = sky[.snow]
        count = 0

        if rain + storm > 0.001 {
            let wanted = area * (rain * (28 + 190 * amount) + storm * (80 + 350 * amount))
            let pace = 1 + 0.35 * storm, lean = 0.17 + 0.15 * storm + 0.045 * sky.gust
            let along = SIMD2<Float>(lean, 1) / (1 + lean * lean).squareRoot()
            for i in drops.indices {
                let depth = drops[i].depth, speed = (720 + 800 * depth) * pace
                let length = speed * 0.034 * (0.75 + 0.5 * drops[i].seed)
                drops[i].at += SIMD2(lean, 1) * speed * dt
                if drops[i].at.y - length > height {
                    drops[i].at = SIMD2(.random(in: -lean * height...width), -.random(in: 0...90))
                }
                let presence = min(1, max(0, wanted - Float(i)))
                guard presence > 0 else { continue }
                out[count] = Mark(at: drops[i].at - along * length * 0.5, along: along, length: length, radius: 0.55 + 0.5 * depth,
                                  strength: presence * (0.17 + 0.27 * depth) * (0.8 + 0.35 * amount), round: 0)
                count += 1
            }
        }
        if snow > 0.001 {
            let wanted = area * (24 + 200 * amount) * snow
            for i in flakes.indices {
                let depth = flakes[i].depth, seed = flakes[i].seed
                let sway = Float(sin(time * Double(0.5 + 0.5 * seed) + Double(seed) * 40)) * (9 + 12 * depth)
                flakes[i].at += SIMD2(7 + 15 * sky.gust + sway, 26 + 40 * depth + 9 * seed) * dt
                if flakes[i].at.y > height + 8 { flakes[i].at = SIMD2(.random(in: -40...width + 40), -8 - .random(in: 0...30)) }
                if flakes[i].at.x > width + 44 { flakes[i].at.x -= width + 84 } else if flakes[i].at.x < -44 { flakes[i].at.x += width + 84 }
                let presence = min(1, max(0, wanted - Float(i)))
                guard presence > 0 else { continue }
                out[count] = Mark(at: flakes[i].at, along: SIMD2(1, 0), length: 0, radius: 1.5 + 2.6 * depth,
                                  strength: presence * (0.40 + 0.30 * depth) * snow, round: 1)
                count += 1
            }
        }
    }

    override func draw(with encoder: MTLRenderCommandEncoder) {
        let amount = sky.amount
        var air = Air()
        air.size = SIMD2(Float(bounds.width), Float(bounds.height))
        air.scale = Float(pixelsPerPoint)
        air.drift = SIMD2(Float((time * 0.014).truncatingRemainder(dividingBy: 4096)), Float((-time * 0.02).truncatingRemainder(dividingBy: 4096)))
        air.fog = sky[.fog] * (0.06 + 0.21 * amount)
        air.dim = sky[.storm] * (0.04 + 0.09 * amount)
        air.flash = sky.flash * 0.07
        if air.fog + air.dim + air.flash > 0.0005 {
            encoder.setRenderPipelineState(Self.air)
            encoder.setFragmentBytes(&air, length: MemoryLayout<Air>.stride, index: 0)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        }
        if count > 0 {
            encoder.setRenderPipelineState(Self.marks)
            encoder.setVertexBuffer(buffers[turn], offset: 0, index: 0)
            encoder.setVertexBytes(&air.size, length: 8, index: 1)
            encoder.drawPrimitives(type: .triangleStrip, vertexStart: 0, vertexCount: 4, instanceCount: count)
        }
    }
}
