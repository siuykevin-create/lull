import AppKit
@testable import LullKit

// How quickly the audio device wakes and goes back to sleep, over and over. Silent, no window.
@MainActor func sleepReport() {
    let mix = Mix(store: nil), engine = SoundEngine(volume: 0)
    mix.watch { engine.apply(mix) }
    func wait(_ limit: Double, until done: () -> Bool) -> Double {
        let start = Date()
        while !done() && Date().timeIntervalSince(start) < limit { RunLoop.main.run(until: Date().addingTimeInterval(0.02)) }
        return Date().timeIntervalSince(start)
    }
    mix.turn(.wind, to: 0.6); mix.turn(.waves, to: 0.4)
    for round in 1...6 {
        let running = wait(8) { engine.isRunning }
        let heard = wait(8) { engine.motion(of: .wind) > 0.01 }
        _ = wait(round % 2 == 0 ? 0.1 : 1.5) { false }
        mix.togglePlaying()
        let asleep = wait(15) { !engine.isRunning }
        print(String(format: "round %d: running after %.2f s, sound after another %.2f s, asleep %.2f s after muting", round, running, heard, asleep))
        _ = wait(round > 3 ? 4 : 0.3) { false }
        mix.togglePlaying()
    }
    // Muting and unmuting quickly must end up playing.
    for _ in 0..<7 { mix.togglePlaying(); _ = wait(0.15) { false } }
    _ = wait(4) { false }
    print("after seven quick presses: playing \(mix.playing), running \(engine.isRunning)")
    if !mix.playing { mix.togglePlaying() }
    _ = wait(1) { false }
    print("unmuted again: running \(engine.isRunning), wind \(engine.motion(of: .wind))")
}
