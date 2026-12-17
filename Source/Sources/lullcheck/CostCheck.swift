import AppKit
import Metal
@testable import LullKit

// What it costs to leave running: processor time for Lull and for the system's window drawing, and memory.
@MainActor func costReport() {
    func own() -> Double {
        var u = rusage(); getrusage(RUSAGE_SELF, &u)
        return Double(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + Double(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6
    }
    func shell(_ command: String) -> String {
        let p = Process(), out = Pipe()
        p.executableURL = URL(fileURLWithPath: "/bin/zsh"); p.arguments = ["-c", command]; p.standardOutput = out
        try! p.run(); p.waitUntilExit()
        return String(decoding: out.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
    }
    // Total processor seconds the window server has used so far.
    func server() -> Double {
        shell("ps -axo time,comm | awk '/WindowServer/ {print $1; exit}'").split(separator: ":").reduce(0) { $0 * 60 + (Double($1) ?? 0) }
    }
    func memory() -> Double {
        var info = task_vm_info_data_t(), count = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / 4)
        _ = withUnsafeMutablePointer(to: &info) { $0.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &count) } }
        return Double(info.phys_footprint) / 1_048_576
    }
    // A running app empties its autorelease pool after every event, so do the same here.
    func idle(_ seconds: Double) {
        let end = Date().addingTimeInterval(seconds)
        while Date() < end { autoreleasepool { _ = RunLoop.main.run(mode: .default, before: min(end, Date().addingTimeInterval(0.05))) } }
    }

    let lull = openQuietly(), mix = lull.mix
    if CommandLine.arguments.contains("memory") {
        mix.turn(.rain, to: 0.5); mix.turn(.fire, to: 0.5)
        for round in 1...5 {
            for w in [Weather.rain, .snow, .fog, .storm, .clear] {
                autoreleasepool { mix.choose(w) }
                idle(w == .clear ? 3.2 : 0.8)
            }
            let alive = shell("heap \(getpid()) 2>/dev/null | awk '$NF==\"lullcheck\" && /WeatherView / {print $1}'")
            print(String(format: "after %d times round the weather: %.0f MB, %@ overlays still alive", round, memory(), alive.isEmpty ? "0" : alive))
        }
        mix.choose(.rain); idle(3)
        for step in 0...3 { print(String(format: "steady rain, %d s: %.0f MB", step * 12, memory())); if step < 3 { idle(12) } }
        return
    }
    if CommandLine.arguments.contains("server") {
        // Alternate each weather with clear, several times, so other activity on the Mac evens out.
        var sums: [String: [Double]] = [:]
        func sample(_ name: String) {
            let s = server(), t = Date(); idle(4)
            sums[name, default: []].append((server() - s) / Date().timeIntervalSince(t) * 100)
        }
        for _ in 1...4 {
            for w in [Weather.clear, .rain, .clear, .snow, .clear, .fog] { mix.choose(w); idle(w == .clear ? 3.5 : 1.5); sample(w.name) }
        }
        for (name, values) in sums.sorted(by: { $0.key < $1.key }) {
            print(name.padding(toLength: 7, withPad: " ", startingAt: 0), String(format: "middle %5.1f %%   ", values.sorted()[values.count / 2]), values.map { String(format: "%.0f", $0) }.joined(separator: " "))
        }
        return
    }
    print("                         Lull    window server   memory")
    func measure(_ name: String, _ seconds: Double = 5) {
        idle(2.5)
        let a = own(), s = server(), t = Date()
        idle(seconds)
        let wall = Date().timeIntervalSince(t)
        print(String(format: "%@ %5.1f %%   %5.1f %%        %4.0f MB", name.padding(toLength: 22, withPad: " ", startingAt: 0), (own() - a) / wall * 100, (server() - s) / wall * 100, memory()))
    }
    idle(1)
    measure("open, nothing on")
    mix.choose(.rain); measure("rain only")
    mix.choose(.snow); measure("snow only")
    mix.choose(.fog); measure("fog only")
    mix.choose(.storm); mix.setAmount(1); measure("heaviest storm")
    mix.choose(.clear)
    for s in [Sound.rain, .wind, .fire] { mix.turn(s, to: 0.5) }
    measure("three sounds")
    mix.choose(.rain); mix.setAmount(0.4); measure("three sounds + rain")
    lull.window.orderOut(nil); measure("same, window hidden"); lull.window.orderFrontRegardless()
    for s in Sound.allCases { mix.turn(s, to: 1) }
    mix.choose(.storm); mix.setAmount(1); measure("everything flat out")
    mix.togglePlaying(); mix.choose(.clear); idle(6); measure("muted and clear")
}
