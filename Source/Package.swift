// swift-tools-version: 5.9
import PackageDescription

let package = Package(
    name: "Lull",
    platforms: [.macOS(.v14)],
    targets: [
        // The eight sounds, synthesised in plain C so the audio thread never waits on anything.
        .target(name: "LullSound"),
        // The window, the dials and the weather.
        .target(name: "LullKit", dependencies: ["LullSound"]),
        .executableTarget(name: "Lull", dependencies: ["LullKit"]),
        // Development only: measures the sounds and takes pictures of the window. Not shipped in the app.
        .executableTarget(name: "lullcheck", dependencies: ["LullKit", "LullSound"]),
    ]
)
