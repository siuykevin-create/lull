import AppKit
import Metal
import QuartzCore

@MainActor enum GPU {
    static let device = MTLCreateSystemDefaultDevice()!
    static let queue = device.makeCommandQueue()!
    private static let library = try! device.makeLibrary(source: shaderSource, options: nil)

    static func pipeline(_ vertex: String, _ fragment: String) -> MTLRenderPipelineState {
        let d = MTLRenderPipelineDescriptor()
        d.vertexFunction = library.makeFunction(name: vertex)
        d.fragmentFunction = library.makeFunction(name: fragment)
        let c = d.colorAttachments[0]!
        c.pixelFormat = .bgra8Unorm
        c.isBlendingEnabled = true          // premultiplied "over"
        c.sourceRGBBlendFactor = .one
        c.sourceAlphaBlendFactor = .one
        c.destinationRGBBlendFactor = .oneMinusSourceAlpha
        c.destinationAlphaBlendFactor = .oneMinusSourceAlpha
        return try! device.makeRenderPipelineState(descriptor: d)
    }
}

/// A view that draws itself with Metal, and only runs its clock when asked to.
@MainActor class MetalView: NSView {
    private let surface = CAMetalLayer()
    private var clock: CADisplayLink?

    /// Pixels drawn per point. Soft things can ask for fewer.
    var pixelsPerPoint: CGFloat { window?.backingScaleFactor ?? 2 }
    /// As often as this screen can show a new picture.
    var fullRate: Float { Float(max(60, window?.screen?.maximumFramesPerSecond ?? 60)) }
    var framesPerSecond: Float = 60 { didSet { if framesPerSecond != oldValue { applyFrameRate() } } }

    init(frame: NSRect, opaque: Bool) {
        super.init(frame: frame)
        surface.device = GPU.device
        surface.pixelFormat = .bgra8Unorm
        surface.colorspace = CGColorSpace(name: CGColorSpace.sRGB)
        surface.isOpaque = opaque
        surface.framebufferOnly = true
        wantsLayer = true
        layerContentsRedrawPolicy = .never
    }
    required init?(coder: NSCoder) { fatalError() }

    override func makeBackingLayer() -> CALayer { surface }
    override var isFlipped: Bool { true }

    var isRunning: Bool {
        get { clock != nil }
        set {
            guard newValue != isRunning else { return }
            if newValue {
                clock = displayLink(target: self, selector: #selector(tick))
                applyFrameRate()
                clock?.add(to: .main, forMode: .common)
            } else {
                clock?.invalidate()
                clock = nil
            }
        }
    }

    private func applyFrameRate() {
        clock?.preferredFrameRateRange = CAFrameRateRange(minimum: min(20, framesPerSecond), maximum: framesPerSecond, preferred: framesPerSecond)
    }

    @objc private func tick(_ link: CADisplayLink) { frame(at: link.targetTimestamp) }

    override func viewDidChangeBackingProperties() { super.viewDidChangeBackingProperties(); frame(at: CACurrentMediaTime()) }
    override func viewDidMoveToWindow() { super.viewDidMoveToWindow(); if window != nil { frame(at: CACurrentMediaTime()) } }
    override func setFrameSize(_ size: NSSize) { super.setFrameSize(size); if window != nil { frame(at: CACurrentMediaTime()) } }

    private func frame(at time: CFTimeInterval) {
        update(to: time)
        let size = CGSize(width: max(1, bounds.width * pixelsPerPoint), height: max(1, bounds.height * pixelsPerPoint))
        if surface.drawableSize != size { surface.drawableSize = size }
        let pass = MTLRenderPassDescriptor()
        guard let drawable = surface.nextDrawable(), let buffer = GPU.queue.makeCommandBuffer() else { return }
        pass.colorAttachments[0].texture = drawable.texture
        pass.colorAttachments[0].loadAction = .clear
        pass.colorAttachments[0].storeAction = .store
        pass.colorAttachments[0].clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0)
        guard let encoder = buffer.makeRenderCommandEncoder(descriptor: pass) else { return }
        draw(with: encoder)
        encoder.endEncoding()
        buffer.present(drawable)
        buffer.commit()
    }

    /// Move things along. Called once before each frame.
    func update(to time: CFTimeInterval) {}
    func draw(with encoder: MTLRenderCommandEncoder) {}
}
