import Accelerate
import AppKit
import LullSound

// Records each sound without playing it, measures it, and draws it.

let soundNames = ["Rain", "Thunder", "Wind", "Waves", "Stream", "Fire", "Birds", "Crickets"]
let rate = 48_000.0

struct Take { var left: [Float]; var right: [Float] }

func record(seconds: Double, seed: UInt32 = 7, levels: [Int: Float], at change: (time: Double, levels: [Int: Float])? = nil) -> Take {
    let a = ambient_create(Float(rate), seed)!
    defer { ambient_destroy(a) }
    for (k, v) in levels { ambient_set_level(a, Int32(k), v) }
    let total = Int(seconds * rate)
    var take = Take(left: .init(repeating: 0, count: total), right: .init(repeating: 0, count: total))
    var changed = false
    take.left.withUnsafeMutableBufferPointer { l in
        take.right.withUnsafeMutableBufferPointer { r in
            var at = 0
            while at < total {
                if let change, !changed, Double(at) / rate >= change.time {
                    for (k, v) in change.levels { ambient_set_level(a, Int32(k), v) }
                    changed = true
                }
                let n = min(471, total - at)       // an awkward size on purpose
                ambient_render(a, l.baseAddress! + at, r.baseAddress! + at, Int32(n))
                at += n
            }
        }
    }
    return take
}

func biquad(_ x: [Float], _ b: (Double, Double, Double), _ a: (Double, Double)) -> [Float] {
    var y = [Float](repeating: 0, count: x.count)
    var s1 = 0.0, s2 = 0.0
    for i in x.indices {
        let v = Double(x[i]), o = b.0 * v + s1
        s1 = b.1 * v - a.0 * o + s2
        s2 = b.2 * v - a.1 * o
        y[i] = Float(o)
    }
    return y
}

// Integrated loudness, ITU-R BS.1770 (LUFS), and the loudest 0.4 s.
func loudness(_ t: Take) -> Double { loudnessAndPeak(t).whole }
func loudnessAndPeak(_ t: Take) -> (whole: Double, loudest: Double) {
    func k(_ x: [Float]) -> [Float] {
        biquad(biquad(x, (1.53512485958697, -2.69169618940638, 1.19839281085285), (-1.69065929318241, 0.73248077421585)),
               (1, -2, 1), (-1.99004745483398, 0.99007225036621))
    }
    let l = k(t.left), r = k(t.right)
    let size = Int(0.4 * rate), hop = size / 4
    var powers: [Double] = []
    var i = 0
    while i + size <= l.count {
        var pl: Float = 0, pr: Float = 0
        l.withUnsafeBufferPointer { vDSP_measqv($0.baseAddress! + i, 1, &pl, vDSP_Length(size)) }
        r.withUnsafeBufferPointer { vDSP_measqv($0.baseAddress! + i, 1, &pr, vDSP_Length(size)) }
        powers.append(Double(pl + pr)); i += hop
    }
    func lufs(_ p: Double) -> Double { -0.691 + 10 * log10(max(p, 1e-12)) }
    func mean(_ p: [Double]) -> Double { p.isEmpty ? 0 : p.reduce(0, +) / Double(p.count) }
    let loud = powers.filter { lufs($0) > -70 }
    let gate = lufs(mean(loud)) - 10
    return (lufs(mean(loud.filter { lufs($0) > gate })), lufs(powers.max() ?? 0))
}

// Roughly what a laptop speaker lets through: 12 dB an octave off below 130 Hz.
func smallSpeakers(_ t: Take) -> Take {
    let w = 2 * Double.pi * 130 / rate, al = sin(w) / (2 * 0.707), c = cos(w), a0 = 1 + al
    let b = ((1 + c) / 2 / a0, -(1 + c) / a0, (1 + c) / 2 / a0), a = (-2 * c / a0, (1 - al) / a0)
    return Take(left: biquad(t.left, b, a), right: biquad(t.right, b, a))
}

func spectra(_ x: [Float], columns: Int) -> [[Float]] {
    let n = 4096, half = n / 2
    let setup = vDSP_create_fftsetup(12, FFTRadix(kFFTRadix2))!
    defer { vDSP_destroy_fftsetup(setup) }
    var window = [Float](repeating: 0, count: n)
    vDSP_hann_window(&window, vDSP_Length(n), Int32(vDSP_HANN_NORM))
    var out: [[Float]] = []
    for c in 0..<columns {
        let at = min(x.count - n, c * (x.count - n) / max(columns - 1, 1))
        var w = [Float](repeating: 0, count: n)
        x.withUnsafeBufferPointer { vDSP_vmul($0.baseAddress! + at, 1, window, 1, &w, 1, vDSP_Length(n)) }
        var re = [Float](repeating: 0, count: half), im = re, mag = re
        re.withUnsafeMutableBufferPointer { rp in
            im.withUnsafeMutableBufferPointer { ip in
                var split = DSPSplitComplex(realp: rp.baseAddress!, imagp: ip.baseAddress!)
                w.withUnsafeBufferPointer {
                    $0.baseAddress!.withMemoryRebound(to: DSPComplex.self, capacity: half) { vDSP_ctoz($0, 2, &split, 1, vDSP_Length(half)) }
                }
                vDSP_fft_zrip(setup, &split, 1, 12, FFTDirection(FFT_FORWARD))
                vDSP_zvmags(&split, 1, &mag, 1, vDSP_Length(half))
            }
        }
        out.append(mag.map { $0 / Float(n * n) * 4 })
    }
    return out
}

func soundReport(to path: String, seconds: Double = 60) {
    let W = 1180, rowH = 132, labelW = 120
    let image = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: W, pixelsHigh: rowH * 8, bitsPerSample: 8, samplesPerPixel: 4,
                                 hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    print("sound      LUFS  laptop loudest  peak   crest  DC       L/R    | octave bands, dB: 63 125 250 500 1k 2k 4k 8k 16k")
    for k in 0..<8 {
        var t = record(seconds: seconds, levels: [k: 0.5])
        t.left = vDSP.multiply(4, t.left); t.right = vDSP.multiply(4, t.right)
        let n = vDSP_Length(t.left.count)
        var peakL: Float = 0, peakR: Float = 0, rms: Float = 0, dc: Float = 0, ll: Float = 0, rr: Float = 0, lr: Float = 0
        vDSP_maxmgv(t.left, 1, &peakL, n); vDSP_maxmgv(t.right, 1, &peakR, n)
        vDSP_rmsqv(t.left, 1, &rms, n); vDSP_meanv(t.left, 1, &dc, n)
        vDSP_dotpr(t.left, 1, t.right, 1, &lr, n); vDSP_dotpr(t.left, 1, t.left, 1, &ll, n); vDSP_dotpr(t.right, 1, t.right, 1, &rr, n)
        let bad = t.left.contains { !$0.isFinite } || t.right.contains { !$0.isFinite }
        let peak = max(peakL, peakR)
        let columns = W - labelW
        let s = spectra(t.left, columns: columns)
        var bands: [String] = []
        for centre in [63.0, 125, 250, 500, 1000, 2000, 4000, 8000, 16000] {
            let lo = Int(centre / 1.414 / rate * 4096), hi = min(2047, Int(centre * 1.414 / rate * 4096))
            var p: Float = 0
            for c in s { for b in max(1, lo)...max(1, hi) { p += c[b] } }
            bands.append(String(format: "%4.0f", 10 * log10(p / Float(s.count) + 1e-12)))
        }
        print(String(format: "%@ %6.1f %6.1f %6.1f   %5.2f  %5.1f  %+.5f  %+.2f  | %@%@", soundNames[k].padding(toLength: 9, withPad: " ", startingAt: 0),
                     loudness(t), loudness(smallSpeakers(t)), loudnessAndPeak(t).loudest, peak, 20 * log10(peak / max(rms, 1e-9)), dc, lr / max(sqrt(ll * rr), 1e-9), bands.joined(separator: " "), bad ? "  NOT FINITE" : ""))
        for (c, mags) in s.enumerated() {
            for y in 0..<(rowH - 6) {
                let f = 40 * pow(18000.0 / 40, 1 - Double(y) / Double(rowH - 7))
                let bin = max(1, min(2046, Int(f / rate * 4096)))
                let next = max(bin, min(2046, Int(f * 1.05 / rate * 4096)))
                let p = mags[bin...next].max()!
                let v = CGFloat(max(0, min(1, (10 * log10(p + 1e-14) + 108) / 78)))
                image.setColor(NSColor(deviceRed: v, green: v * v * 0.9 + v * 0.1, blue: v * v * v * 0.7, alpha: 1), atX: labelW + c, y: k * rowH + y)
            }
        }
    }
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: image)
    for k in 0..<8 {
        (soundNames[k] as NSString).draw(at: NSPoint(x: 8, y: CGFloat((7 - k) * rowH + rowH / 2)), withAttributes: [.font: NSFont.systemFont(ofSize: 15, weight: .semibold), .foregroundColor: NSColor.gray])
    }
    NSGraphicsContext.restoreGraphicsState()
    try! image.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: path))

    // Everything at once, flat out, must still be clean.
    let all = record(seconds: 30, levels: Dictionary(uniqueKeysWithValues: (0..<8).map { ($0, 1) }))
    var peak: Float = 0; vDSP_maxmgv(all.left, 1, &peak, vDSP_Length(all.left.count))
    let hot = all.left.filter { abs($0) >= 0.9799 }.count
    print(String(format: "all at 100%%: %.1f LUFS, peak %.2f, samples on the rail: %d", loudness(all), peak, hot))

    let start = Date()
    _ = record(seconds: 60, levels: Dictionary(uniqueKeysWithValues: (0..<8).map { ($0, 1) }))
    print(String(format: "cost with all eight sounds: %.1f %% of one core", Date().timeIntervalSince(start) / 60 * 100))
}
