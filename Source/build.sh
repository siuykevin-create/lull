#!/bin/zsh
# Builds Lull.app next to this folder, for both Apple and Intel Macs. Needs Apple's free Command Line Tools, nothing else.
set -e
cd "${0:A:h}"
app="../Lull.app"
builds=()
for chip in arm64 x86_64; do
  flags=(-c release --triple $chip-apple-macosx14.0 --scratch-path .build/$chip)
  swift build $flags --product Lull
  builds+="$(swift build $flags --show-bin-path)/Lull"
done
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
lipo -create $builds -output "$app/Contents/MacOS/Lull"
strip -S -x "$app/Contents/MacOS/Lull"      # drops debugging notes, which name folders on the Mac that built it
cp Resources/Info.plist "$app/Contents/"
cp Resources/AppIcon.icns "$app/Contents/Resources/"
codesign --force --sign - "$app"
echo "Built Lull.app"
