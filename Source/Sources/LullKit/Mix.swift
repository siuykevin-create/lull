import Foundation

/// In the order ambient.h lists them.
public enum Sound: Int, CaseIterable {
    case rain, thunder, wind, waves, stream, fire, birds, crickets
    var name: String { String(describing: self).capitalized }
}

public enum Weather: Int, CaseIterable {
    case clear, rain, storm, snow, fog
    var name: String { String(describing: self).capitalized }
    /// The two ends of the amount slider.
    var ends: (less: String, more: String) { self == .fog ? ("Thin", "Thick") : ("Light", "Heavy") }
}

/// Everything the person has set: eight dials, the weather, how much of it and how visible. Remembered between launches.
@MainActor public final class Mix {
    public private(set) var levels = [Float](repeating: 0, count: Sound.allCases.count)
    public private(set) var playing = true
    public private(set) var weather = Weather.clear
    public private(set) var amount: Float = 0.4
    /// 0 barely there, 1 as bold as it gets.
    public private(set) var visibility: Float = 1
    /// How loud Lull is as a whole.
    public private(set) var volume: Float = 1
    /// Closing the window leaves Lull playing in the menu bar.
    public var keepsPlaying = true { didSet { changed() } }

    /// Where a click brings each dial back to.
    private var lastLevels = [Float](repeating: 0.5, count: Sound.allCases.count)
    private var watchers: [() -> Void] = []
    private let store: UserDefaults?
    private var pendingSave: DispatchWorkItem?

    public init(store: UserDefaults?) {
        self.store = store
        guard let store else { return }
        if let saved = store.array(forKey: "levels") as? [Double], saved.count == levels.count {
            levels = saved.map { min(1, max(0, Float($0))) }
        }
        if let saved = store.array(forKey: "lastLevels") as? [Double], saved.count == levels.count {
            lastLevels = saved.map { min(1, max(0.05, Float($0))) }
        }
        if let saved = store.object(forKey: "playing") as? Bool { playing = saved }
        if let saved = store.object(forKey: "weather") as? Int { weather = Weather(rawValue: saved) ?? .clear }
        if let saved = store.object(forKey: "amount") as? Double { amount = min(1, max(0, Float(saved))) }
        if let saved = store.object(forKey: "visibility") as? Double { visibility = min(1, max(0, Float(saved))) }
        if let saved = store.object(forKey: "volume") as? Double { volume = min(1, max(0, Float(saved))) }
        if let saved = store.object(forKey: "keepsPlaying") as? Bool { keepsPlaying = saved }
    }

    var isSounding: Bool { playing && levels.contains { $0 > 0 } }

    func watch(_ change: @escaping () -> Void) { watchers.append(change); change() }

    public func turn(_ sound: Sound, to level: Float) {
        let level = min(1, max(0, level)), i = sound.rawValue
        guard level != levels[i] else { return }
        // Like the volume keys: turning something up also takes the mute off.
        if level > levels[i] { playing = true }
        levels[i] = level
        if level >= 0.05 { lastLevels[i] = level }
        changed()
    }

    public func toggle(_ sound: Sound) {
        turn(sound, to: levels[sound.rawValue] > 0 ? 0 : lastLevels[sound.rawValue])
    }

    public func togglePlaying() { playing.toggle(); changed() }

    public func choose(_ weather: Weather) {
        guard weather != self.weather else { return }
        self.weather = weather
        changed()
    }

    public func setAmount(_ amount: Float) {
        self.amount = min(1, max(0, amount))
        changed()
    }

    public func setVolume(_ volume: Float) {
        self.volume = min(1, max(0, volume))
        changed()
    }

    /// Everything a saved mix holds, all at once, and playing.
    func use(_ saved: SavedMix) {
        for (i, level) in saved.levels.enumerated() where i < levels.count {
            levels[i] = level
            if level >= 0.05 { lastLevels[i] = level }
        }
        weather = saved.weather
        if saved.weather != .clear { amount = saved.amount }
        playing = true
        changed()
    }

    /// Quiet, and clear skies. The dials stay where they are.
    func stopAll() {
        playing = false
        weather = .clear
        changed()
    }

    public func setVisibility(_ visibility: Float) {
        self.visibility = min(1, max(0, visibility))
        changed()
    }

    private func changed() {
        watchers.forEach { $0() }
        pendingSave?.cancel()
        let save = DispatchWorkItem { [weak self] in self?.save() }
        pendingSave = save
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.5, execute: save)
    }

    func save() {
        guard let store else { return }
        store.set(levels.map(Double.init), forKey: "levels")
        store.set(lastLevels.map(Double.init), forKey: "lastLevels")
        store.set(playing, forKey: "playing")
        store.set(weather.rawValue, forKey: "weather")
        store.set(Double(amount), forKey: "amount")
        store.set(Double(visibility), forKey: "visibility")
        store.set(Double(volume), forKey: "volume")
        store.set(keepsPlaying, forKey: "keepsPlaying")
    }
}
