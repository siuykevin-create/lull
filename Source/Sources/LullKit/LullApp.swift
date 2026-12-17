import AppKit
import ServiceManagement

@MainActor public final class LullApp: NSObject, NSApplicationDelegate, NSWindowDelegate, NSMenuDelegate {
    let mix: Mix
    let mixes: Mixes
    let timer = SleepTimer()
    let engine: SoundEngine
    let sky = Sky()
    let overlay: Overlay
    private(set) var window: NSWindow!
    private(set) var dials: [Dial] = []
    private var backdrop: Backdrop!
    private var weatherItems: [NSMenuItem] = []
    private var muteItem: NSMenuItem!
    private var activity: NSObjectProtocol?
    private(set) var mixesButton: MenuButton!, timerButton: MenuButton!
    private(set) var statusItem: NSStatusItem?
    private let wantsMenuBarIcon: Bool
    private var startsHidden = false
    /// The sleep timer has run out. Stays quiet until something is played again.
    private var silencedByTimer = false

    public init(store: UserDefaults? = .standard, volume: Float = 1, menuBarIcon: Bool = true) {
        mix = Mix(store: store)
        mixes = Mixes(store: store)
        wantsMenuBarIcon = menuBarIcon
        engine = SoundEngine(volume: volume)
        overlay = Overlay(sky: sky)
        super.init()
    }

    public static func run() {
        let app = NSApplication.shared, lull = LullApp()
        app.delegate = lull
        app.setActivationPolicy(.regular)
        withExtendedLifetime(lull) { app.run() }
    }

    public func applicationWillFinishLaunching(_ notification: Notification) {
        // Opened by macOS at login: straight to the menu bar, no window.
        let event = NSAppleEventManager.shared().currentAppleEvent
        startsHidden = event?.eventID == kAEOpenApplication
            && event?.paramDescriptor(forKeyword: keyAEPropData)?.enumCodeValue == keyAELaunchedAsLogInItem
    }

    public func applicationDidFinishLaunching(_ notification: Notification) {
        start()
        if startsHidden && statusItem != nil { NSApp.setActivationPolicy(.accessory) } else { NSApp.activate() }
    }

    func start() {
        buildMenu()
        buildWindow()
        if wantsMenuBarIcon { buildMenuBarIcon() }
        sky.onLightning = { [engine] delay in engine.strike(after: delay) }
        timer.onChange = { [weak self] in self?.timerChanged() }
        timer.onEnd = { [weak self] in
            self?.silencedByTimer = true
            self?.mix.stopAll()
        }
        mix.watch { [weak self] in self?.apply() }
        if !(startsHidden && statusItem != nil) { window.makeKeyAndOrderFront(nil) }
    }

    private func timerChanged() {
        engine.apply(mix, fade: silencedByTimer ? 0 : timer.fade)
        timerButton.label = timer.label
    }

    /// Everything the mix controls, whenever it changes.
    private func apply() {
        if silencedByTimer && mix.playing { silencedByTimer = false }
        engine.apply(mix, fade: silencedByTimer ? 0 : timer.fade)
        sky.set(mix.weather, amount: mix.amount)
        overlay.visibility = mix.visibility
        overlay.refresh()
        backdrop.wake()
        for (weather, item) in zip(Weather.allCases, weatherItems) { item.state = mix.weather == weather ? .on : .off }
        muteItem.title = mix.playing ? "Mute" : "Unmute"

        // Keeps macOS from slowing the sound or the rain down while another app is in front.
        let busy = mix.isSounding || mix.weather != .clear
        if busy, activity == nil {
            activity = ProcessInfo.processInfo.beginActivity(options: .userInitiatedAllowingIdleSystemSleep, reason: "Ambient sound and weather")
        } else if !busy, let activity {
            ProcessInfo.processInfo.endActivity(activity)
            self.activity = nil
        }
    }

    // MARK: Window

    private func buildWindow() {
        let size = NSSize(width: 360, height: 522)
        window = NSWindow(contentRect: NSRect(origin: .zero, size: size), styleMask: [.titled, .closable, .miniaturizable, .fullSizeContentView], backing: .buffered, defer: false)
        window.title = "Lull"
        window.titleVisibility = .hidden
        window.titlebarAppearsTransparent = true
        window.isMovableByWindowBackground = true
        window.isReleasedWhenClosed = false
        window.appearance = NSAppearance(named: .aqua)
        window.backgroundColor = Theme.sky
        window.delegate = self

        backdrop = Backdrop(frame: NSRect(origin: .zero, size: size), sky: sky, mix: mix) { [engine] in engine.motion(of: $0) }
        window.contentView = backdrop

        // In the title bar, level with the window's own buttons: mixes, the sleep timer, mute and volume.
        let corner = NSTitlebarAccessoryViewController()
        corner.layoutAttribute = .trailing
        corner.view = NSView(frame: NSRect(x: 0, y: 0, width: 216, height: 28))
        mixesButton = MenuButton(.mixes, frame: NSRect(x: 0, y: 2, width: 52, height: 24))
        mixesButton.makeMenu = { [weak self] in self?.mixesMenu() ?? NSMenu() }
        timerButton = MenuButton(.timer, frame: NSRect(x: 54, y: 2, width: 58, height: 24))
        timerButton.makeMenu = { [weak self] in self?.timerMenu() ?? NSMenu() }
        corner.view.addSubview(mixesButton)
        corner.view.addSubview(timerButton)
        corner.view.addSubview(SpeakerButton(frame: NSRect(x: 114, y: 2, width: 30, height: 24), mix: mix))
        corner.view.addSubview(VolumeSlider(frame: NSRect(x: 146, y: 2, width: 64, height: 24), mix: mix))
        window.addTitlebarAccessoryViewController(corner)

        backdrop.addSubview(WeatherPicker(frame: NSRect(x: 22, y: 54, width: 316, height: 28), mix: mix))
        backdrop.addSubview(WeatherSlider(.amount, frame: NSRect(x: 22, y: 88, width: 316, height: 24), mix: mix))
        backdrop.addSubview(WeatherSlider(.visibility, frame: NSRect(x: 22, y: 112, width: 316, height: 24), mix: mix))
        for sound in Sound.allCases {
            let dial = Dial(sound: sound, mix: mix)
            let column = sound.rawValue % 4, row = sound.rawValue / 4
            dial.setFrameOrigin(NSPoint(x: 21 + 80 * column, y: 334 + 90 * row))
            dial.wake = { [weak backdrop] in backdrop?.wake() }
            backdrop.addSubview(dial)
            dials.append(dial)
        }
        backdrop.onFrame = { [weak self] dt in
            guard let self else { return false }
            return self.dials.reduce(false) { $1.advance(dt) || $0 }
        }
        window.center()
        window.setFrameAutosaveName("Lull")
        window.initialFirstResponder = nil
    }

    // MARK: Menu

    private func buildMenu() {
        let bar = NSMenu()
        func menu(_ title: String, _ items: [NSMenuItem]) {
            let holder = NSMenuItem(), menu = NSMenu(title: title)
            items.forEach(menu.addItem)
            holder.submenu = menu
            bar.addItem(holder)
        }
        func item(_ title: String, _ action: Selector?, _ key: String = "", _ modifiers: NSEvent.ModifierFlags = .command, target: AnyObject? = nil) -> NSMenuItem {
            let i = NSMenuItem(title: title, action: action, keyEquivalent: key)
            i.keyEquivalentModifierMask = modifiers
            i.target = target
            return i
        }
        menu("Lull", [
            item("About Lull", #selector(NSApplication.orderFrontStandardAboutPanel(_:))),
            .separator(),
            item("Hide Lull", #selector(NSApplication.hide(_:)), "h"),
            item("Hide Others", #selector(NSApplication.hideOtherApplications(_:)), "h", [.command, .option]),
            item("Show All", #selector(NSApplication.unhideAllApplications(_:))),
            .separator(),
            item("Keep Playing When Closed", #selector(toggleKeepPlaying), target: self),
            item("Open at Login", #selector(toggleOpenAtLogin), target: self),
            .separator(),
            item("Quit Lull", #selector(NSApplication.terminate(_:)), "q"),
        ])
        muteItem = item("Mute", #selector(toggleMute), " ", [], target: self)
        menu("Sound", [muteItem])
        weatherItems = Weather.allCases.map { weather in
            let i = item(weather.name, #selector(chooseWeather(_:)), "\(weather.rawValue + 1)", target: self)
            i.tag = weather.rawValue
            return i
        }
        menu("Weather", weatherItems)
        for title in ["Mixes", "Sleep Timer"] {
            let holder = NSMenuItem(), live = NSMenu(title: title)
            live.delegate = self
            holder.submenu = live
            bar.addItem(holder)
        }
        menu("Window", [
            item("Minimize", #selector(NSWindow.performMiniaturize(_:)), "m"),
            item("Close", #selector(NSWindow.performClose(_:)), "w"),
        ])
        NSApp.mainMenu = bar
    }

    // MARK: Mixes, sleep timer and the menu bar

    private func item(_ title: String, _ action: Selector?, state: Bool = false, object: Any? = nil) -> NSMenuItem {
        let i = NSMenuItem(title: title, action: action, keyEquivalent: "")
        i.target = self
        i.state = state ? .on : .off
        i.representedObject = object
        return i
    }

    func mixesMenu() -> NSMenu {
        let menu = NSMenu(title: "Mixes")
        fillMixes(menu)
        return menu
    }

    private func fillMixes(_ menu: NSMenu) {
        menu.removeAllItems()
        let current = mixes.matching(mix)?.name
        for saved in mixes.all { menu.addItem(item(saved.name, #selector(useMix(_:)), state: saved.name == current, object: saved.name)) }
        if !mixes.all.isEmpty { menu.addItem(.separator()) }
        menu.addItem(item("Save Current Mix…", #selector(saveMix)))
        if !mixes.all.isEmpty {
            let holder = item("Delete Mix", nil), list = NSMenu(title: "Delete Mix")
            for saved in mixes.all { list.addItem(item(saved.name, #selector(deleteMix(_:)), object: saved.name)) }
            holder.submenu = list
            menu.addItem(holder)
        }
    }

    func timerMenu() -> NSMenu {
        let menu = NSMenu(title: "Sleep Timer")
        fillTimer(menu)
        return menu
    }

    private func fillTimer(_ menu: NSMenu) {
        menu.removeAllItems()
        if let left = timer.label {
            let note = NSMenuItem(title: "Fades out and stops in \(left)", action: nil, keyEquivalent: "")
            note.isEnabled = false
            menu.addItem(note)
            menu.addItem(.separator())
        }
        menu.addItem(item("Off", #selector(setTimer(_:)), state: timer.ends == nil, object: 0))
        for minutes in SleepTimer.choices {
            var title = "\(minutes) Minutes"
            if minutes == 60 { title = "1 Hour" } else if minutes == 120 { title = "2 Hours" }
            menu.addItem(item(title, #selector(setTimer(_:)), object: minutes))
        }
    }

    private func fillWeather(_ menu: NSMenu) {
        menu.removeAllItems()
        for weather in Weather.allCases {
            let i = item(weather.name, #selector(chooseWeather(_:)), state: mix.weather == weather)
            i.tag = weather.rawValue
            menu.addItem(i)
        }
    }

    /// Menus whose contents change: filled in as they open.
    public func menuNeedsUpdate(_ menu: NSMenu) {
        switch menu.title {
        case "Mixes": fillMixes(menu)
        case "Sleep Timer": fillTimer(menu)
        case "Weather": fillWeather(menu)
        case "Lull in the menu bar": fillMenuBarMenu(menu)
        default: break
        }
    }

    private func buildMenuBarIcon() {
        let status = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        status.button?.image = menuBarImage()
        status.button?.toolTip = "Lull"
        let menu = NSMenu(title: "Lull in the menu bar")
        menu.delegate = self
        status.menu = menu
        statusItem = status
    }

    private func fillMenuBarMenu(_ menu: NSMenu) {
        menu.removeAllItems()
        menu.addItem(item("Open Lull", #selector(showWindow)))
        menu.addItem(.separator())
        menu.addItem(item(mix.playing ? "Mute" : "Unmute", #selector(toggleMute)))
        for title in ["Mixes", "Weather", "Sleep Timer"] {
            let holder = NSMenuItem(title: title, action: nil, keyEquivalent: ""), sub = NSMenu(title: title)
            sub.delegate = self
            holder.submenu = sub
            menu.addItem(holder)
        }
        menu.addItem(.separator())
        menu.addItem(item("Keep Playing When Closed", #selector(toggleKeepPlaying), state: mix.keepsPlaying))
        menu.addItem(item("Open at Login", #selector(toggleOpenAtLogin), state: opensAtLogin))
        menu.addItem(.separator())
        menu.addItem(item("Quit Lull", #selector(NSApplication.terminate(_:))))
        menu.items.last?.target = NSApp
    }

    @objc private func useMix(_ item: NSMenuItem) {
        guard let name = item.representedObject as? String, let i = mixes.index(of: name) else { return }
        mix.use(mixes.all[i])
    }

    @objc private func deleteMix(_ item: NSMenuItem) {
        if let name = item.representedObject as? String { mixes.delete(name) }
    }

    @objc func saveMix() {
        showWindow()
        let alert = NSAlert()
        alert.messageText = "Save this mix"
        alert.informativeText = "Saves the dials and the weather. A mix with the same name is replaced."
        let field = NSTextField(frame: NSRect(x: 0, y: 0, width: 240, height: 24))
        var suggestion = "My mix"
        var count = 1
        while mixes.index(of: suggestion) != nil { count += 1; suggestion = "My mix \(count)" }
        field.stringValue = mixes.matching(mix)?.name ?? suggestion
        alert.accessoryView = field
        alert.addButton(withTitle: "Save")
        alert.addButton(withTitle: "Cancel")
        alert.window.initialFirstResponder = field
        alert.beginSheetModal(for: window) { [weak self] answer in
            let name = field.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
            guard answer == .alertFirstButtonReturn, !name.isEmpty, let self else { return }
            self.mixes.save(String(name.prefix(40)), from: self.mix)
        }
    }

    @objc private func setTimer(_ item: NSMenuItem) {
        guard let minutes = item.representedObject as? Int else { return }
        if minutes == 0 { timer.stop() } else { timer.start(minutes: minutes) }
    }

    @objc private func toggleKeepPlaying() { mix.keepsPlaying.toggle() }

    var opensAtLogin: Bool { SMAppService.mainApp.status == .enabled }

    @objc private func toggleOpenAtLogin() {
        do {
            if opensAtLogin { try SMAppService.mainApp.unregister() } else { try SMAppService.mainApp.register() }
        } catch {
            if SMAppService.mainApp.status == .requiresApproval { SMAppService.openSystemSettingsLoginItems(); return }
            let alert = NSAlert()
            alert.messageText = "Lull couldn't change whether it opens at login"
            alert.informativeText = "You can add or remove it yourself in System Settings > General > Login Items."
            alert.runModal()
        }
    }

    @objc func showWindow() {
        NSApp.setActivationPolicy(.regular)
        window.makeKeyAndOrderFront(nil)
        NSApp.activate()
        backdrop.wake()
    }

    /// Off the screen and out of the Dock. The sound, the weather and the menu bar icon carry on.
    func hideWindow() {
        window.orderOut(nil)
        NSApp.setActivationPolicy(.accessory)
    }

    public func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        showWindow()
        return false
    }

    @objc private func toggleMute() { mix.togglePlaying() }
    @objc private func chooseWeather(_ item: NSMenuItem) { if let w = Weather(rawValue: item.tag) { mix.choose(w) } }

    /// No point drawing a window nobody can see. The sound and the weather carry on.
    public func windowDidChangeOcclusionState(_ notification: Notification) {
        if window.occlusionState.contains(.visible) { backdrop.wake() } else { backdrop.rest() }
    }

    // MARK: Leaving

    /// Closing the window leaves Lull in the menu bar, if the person wants that and the icon is there.
    public func windowShouldClose(_ sender: NSWindow) -> Bool {
        guard mix.keepsPlaying, statusItem != nil else { return true }
        hideWindow()
        return false
    }

    /// Otherwise it quits, so weather can never be left on the screen with nothing to turn it off.
    public func windowWillClose(_ notification: Notification) { NSApp.terminate(nil) }

    public func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        mix.save()
        guard mix.isSounding else { return .terminateNow }
        // Fade out rather than cut off.
        engine.fadeOut()
        sender.windows.forEach { $0.orderOut(nil) }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.7) { sender.reply(toApplicationShouldTerminate: true) }
        return .terminateLater
    }
}
