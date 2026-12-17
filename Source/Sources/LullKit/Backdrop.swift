import AppKit
import Metal

/// The window's gradient: pale sky over eight bands of grey, one for each sound, sinking to black.
/// Turn a dial up and its band rises and begins to move with the sound.
@MainActor final class Backdrop: MetalView {
    /// Far to near.
    private static let order: [Sound] = [.thunder, .wind, .birds, .rain, .waves, .stream, .fire, .crickets]
    /// Points per second sideways, and how quickly the outline changes shape.
    private static let drift: [Float] = [0, 9, 0, 3, 11, 13, 0, 0]
    private static let morph: [Float] = [0.03, 0.06, 0.05, 0.05, 0.05, 0.16, 0.22, 0.10]

    private struct Scene {
        var size: SIMD2<Float> = .zero
        var scale: Float = 2, dim: Float = 1, mist: Float = 0, flash: Float = 0, pad0: Float = 0, pad1: Float = 0
        var band: (SIMD4<Float>, SIMD4<Float>, SIMD4<Float>, SIMD4<Float>, SIMD4<Float>, SIMD4<Float>, SIMD4<Float>, SIMD4<Float>)
            = (.zero, .zero, .zero, .zero, .zero, .zero, .zero, .zero)
    }

    private static let pipeline = GPU.pipeline("fullScreen", "sceneFragment")
    private let sky: Sky
    private let mix: Mix
    private let motion: (Sound) -> Float
    /// Runs with every frame. Returns true while something on the window is still moving.
    var onFrame: (Float) -> Bool = { _ in false }

    private var bands = [SIMD4<Float>](repeating: .zero, count: 8)
    private var last: CFTimeInterval?

    init(frame: NSRect, sky: Sky, mix: Mix, motion: @escaping (Sound) -> Float) {
        self.sky = sky
        self.mix = mix
        self.motion = motion
        super.init(frame: frame, opaque: true)
    }
    required init?(coder: NSCoder) { fatalError() }

    override var mouseDownCanMoveWindow: Bool { true }

    override func update(to time: CFTimeInterval) {
        let dt = Float(min(0.1, max(0, time - (last ?? time))))
        last = time
        sky.advance(to: time)

        // Full speed while something is being handled or changing, half speed for the slow drift.
        var quick = onFrame(dt), moving = quick || !sky.isSettled
        for (k, sound) in Self.order.enumerated() {
            let level = mix.playing ? mix.levels[sound.rawValue] : 0
            let now = level > 0 ? motion(sound) : 0
            // Mostly the dial, with a little of the sound itself.
            let goal = level * 0.72 + now * 0.5 * level.squareRoot()
            let step = goal - bands[k].x
            bands[k].x += step * (1 - exp(-dt / 0.28))
            if abs(step) < 0.0008 { bands[k].x = goal }
            if level > 0 && !Theme.reduceMotion {
                bands[k].y += dt * Self.drift[k]
                bands[k].z += dt * Self.morph[k] * (0.6 + 1.6 * now)
            }
            if abs(step) > 0.03 { quick = true }
            if level > 0 || step != 0 { moving = true }
        }
        framesPerSecond = quick ? fullRate : 30
        // Nothing sounding, nothing changing: hold the last frame and use no power.
        if isRunning && !moving { rest() }
    }

    /// Starts moving again, unless the window is minimised or completely covered.
    func wake() { if window?.occlusionState.contains(.visible) == true { isRunning = true } }
    func rest() { isRunning = false; last = nil }

    override func draw(with encoder: MTLRenderCommandEncoder) {
        var scene = Scene()
        scene.size = SIMD2(Float(bounds.width), Float(bounds.height))
        scene.scale = Float(pixelsPerPoint)
        scene.dim = 1 - 0.10 * sky[.rain] - 0.36 * sky[.storm] - 0.05 * sky[.fog]
        scene.mist = sky[.fog] + 0.25 * sky[.snow]
        scene.flash = sky.flash
        withUnsafeMutableBytes(of: &scene.band) { raw in
            for (k, band) in bands.enumerated() { raw.storeBytes(of: band, toByteOffset: k * 16, as: SIMD4<Float>.self) }
        }
        encoder.setRenderPipelineState(Self.pipeline)
        encoder.setFragmentBytes(&scene, length: MemoryLayout<Scene>.stride, index: 0)
        encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
    }
}
