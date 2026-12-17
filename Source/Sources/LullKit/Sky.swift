import QuartzCore

/// The weather as it stands right now, easing from one kind to the next.
/// The window and every screen's overlay read the same sky, so they always agree.
@MainActor final class Sky {
    private(set) var weights = [Float](repeating: 0, count: Weather.allCases.count)
    private(set) var amount: Float = 0.4
    private(set) var flash: Float = 0
    /// A slow lean in the wind, −1…1.
    private(set) var gust: Float = 0

    /// Called as lightning flashes, with how many seconds later its thunder should arrive.
    var onLightning: (Float) -> Void = { _ in }

    private var weather = Weather.clear
    private var goalAmount: Float = 0.4
    private var last: CFTimeInterval?
    private var clock: Double = 0
    private var nextStrike: Double = 0
    private var struck: Double = -10
    private var double = false

    func set(_ weather: Weather, amount: Float) {
        // First lightning a few seconds in, so a storm announces itself.
        if weather == .storm, self.weather != .storm { nextStrike = clock + 3.5 }
        self.weather = weather
        goalAmount = amount
    }

    subscript(_ weather: Weather) -> Float { weights[weather.rawValue] }

    /// Nothing on screen and nothing on its way.
    var isClear: Bool { weather == .clear && weights.dropFirst().allSatisfy { $0 == 0 } }
    var isSettled: Bool { weights[weather.rawValue] == 1 && abs(goalAmount - amount) < 0.001 && flash == 0 && weather != .storm }

    func advance(to now: CFTimeInterval) {
        let dt = min(0.1, max(0, now - (last ?? now)))
        last = now
        guard dt > 0 else { return }
        clock += dt

        for w in Weather.allCases {
            let goal: Float = w == weather ? 1 : 0
            let next = weights[w.rawValue] + (goal - weights[w.rawValue]) * Float(1 - exp(-dt / 0.45))
            weights[w.rawValue] = abs(next - goal) < 0.004 ? goal : next
        }
        amount += (goalAmount - amount) * Float(1 - exp(-dt / 0.15))
        gust = Float(0.6 * sin(clock * 0.21) + 0.4 * sin(clock * 0.53 + 1.3))

        if weather == .storm, clock >= nextStrike, !Theme.reduceMotion {
            struck = clock
            double = Bool.random()
            nextStrike = clock + .random(in: 9...22)
            onLightning(.random(in: 0.7...2.4))
        }
        // One soft bloom, sometimes a second. Never more, and never bright.
        let since = clock - struck
        var glow = exp(-since / 0.16) * min(1, since / 0.03)
        if double, since > 0.24 { glow += 0.7 * exp(-(since - 0.24) / 0.22) * min(1, (since - 0.24) / 0.03) }
        flash = since < 2 ? Float(glow) * self[.storm] : 0
        if flash < 0.003 { flash = 0 }
    }
}
