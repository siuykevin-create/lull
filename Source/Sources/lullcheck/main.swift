import AppKit

let arguments = Array(CommandLine.arguments.dropFirst())
switch (arguments.first, arguments.dropFirst().first) {
case ("sleep", _): MainActor.assumeIsolated { sleepReport() }
case ("cost", _): MainActor.assumeIsolated { costReport() }
case ("voice", _): MainActor.assumeIsolated { voiceReport() }
case ("hands", _): MainActor.assumeIsolated { handsReport() }
case ("extras", _): MainActor.assumeIsolated { extrasReport() }
case ("sound", let path?): soundReport(to: path)
case ("window", let path?): MainActor.assumeIsolated { windowReport(to: path) }
case ("overlay", let path?): MainActor.assumeIsolated { overlayReport(to: path) }
case ("icon", let path?): try makeIcon(at: path)
default: print("usage: lullcheck sound|window <png>, lullcheck overlay <folder>, lullcheck icon <icns>, lullcheck hands|voice|sleep|cost")
}
