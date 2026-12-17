import AVFoundation
import LullSound

/// Plays the synthesised sounds. The audio device is only awake while something can be heard.
@MainActor final class SoundEngine {
    private let ambient: OpaquePointer
    private let player: Player

    init(volume: Float = 1) {
        ambient = ambient_create(48_000, UInt32.random(in: 1...UInt32.max))!
        player = Player(ambient: ambient, volume: volume)
    }

    func apply(_ mix: Mix, fade: Float = 1) {
        for sound in Sound.allCases { ambient_set_level(ambient, Int32(sound.rawValue), mix.levels[sound.rawValue]) }
        ambient_set_volume(ambient, mix.volume * fade)
        ambient_set_playing(ambient, mix.playing)
        player.setWanted(mix.isSounding)
    }

    /// How loud a sound is at this moment, 0…1.
    func motion(of sound: Sound) -> Float { ambient_motion(ambient, Int32(sound.rawValue)) }

    /// Thunder, this many seconds from now. Only heard if the thunder dial is up.
    func strike(after seconds: Float) { ambient_strike(ambient, seconds) }

    /// For quitting. Leaves what the person has set alone.
    func fadeOut() { ambient_set_playing(ambient, false) }

    var isRunning: Bool { player.isRunning }
}

/// Starting an audio device can take a moment, more so over Bluetooth, so it all happens on its own queue.
private final class Player: @unchecked Sendable {
    private let queue = DispatchQueue(label: "lull.sound", qos: .userInitiated)
    private let engine = AVAudioEngine()
    private let ambient: OpaquePointer
    private var wanted = false

    init(ambient: OpaquePointer, volume: Float) {
        self.ambient = ambient
        let format = AVAudioFormat(standardFormatWithSampleRate: 48_000, channels: 2)!
        let source = AVAudioSourceNode(format: format) { _, _, frames, list in
            let buffers = UnsafeMutableAudioBufferListPointer(list)
            guard buffers.count >= 2,
                  let left = buffers[0].mData?.assumingMemoryBound(to: Float.self),
                  let right = buffers[1].mData?.assumingMemoryBound(to: Float.self) else { return noErr }
            ambient_render(ambient, left, right, Int32(frames))
            return noErr
        }
        queue.sync {
            engine.attach(source)
            engine.connect(source, to: engine.mainMixerNode, format: format)
            engine.mainMixerNode.outputVolume = volume
        }
        // Headphones in or out, or a new output device: the engine stops itself and has to be set going again.
        NotificationCenter.default.addObserver(forName: .AVAudioEngineConfigurationChange, object: engine, queue: nil) { [weak self] _ in
            self?.queue.async { self?.start() }
        }
    }

    var isRunning: Bool { queue.sync { engine.isRunning } }

    func setWanted(_ wanted: Bool) {
        queue.async { [self] in
            guard wanted != self.wanted else { return }
            self.wanted = wanted
            if wanted { start() } else { stopWhenQuiet(by: .now() + 8) }
        }
    }

    private func start(attempt: Int = 0) {
        guard wanted, !engine.isRunning else { return }
        let output = engine.outputNode.outputFormat(forBus: 0)
        if output.channelCount > 0, output.sampleRate > 0 {
            engine.connect(engine.mainMixerNode, to: engine.outputNode, format: nil)
            engine.prepare()
            do { try engine.start(); return } catch { NSLog("Lull could not start audio: \(error.localizedDescription)") }
        }
        // No usable output just now, for example while a device is switching. Try again for a while.
        if attempt < 10 { queue.asyncAfter(deadline: .now() + 1) { [weak self] in self?.start(attempt: attempt + 1) } }
    }

    /// Lets fades and echoes finish before the device goes to sleep. They take two to four seconds;
    /// after the deadline it stops regardless, in case the device has stalled and will never finish.
    private func stopWhenQuiet(by deadline: DispatchTime) {
        queue.asyncAfter(deadline: .now() + 0.5) { [weak self] in
            guard let self, !self.wanted, self.engine.isRunning else { return }
            if ambient_is_idle(self.ambient) || .now() >= deadline { self.engine.pause() } else { self.stopWhenQuiet(by: deadline) }
        }
    }
}
