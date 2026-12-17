#!/bin/zsh
# Builds Lull and packs it into a disk image to share.
set -e
cd "${0:A:h}"
./build.sh
version=$(plutil -extract CFBundleShortVersionString raw Resources/Info.plist)
stage=$(mktemp -d)
cp -R ../Lull.app "$stage/"
cp "Resources/Read me first.txt" "$stage/"
ln -s /Applications "$stage/Applications"
hdiutil create -volname "Lull" -srcfolder "$stage" -fs HFS+ -format UDZO -ov "../Lull-$version.dmg" >/dev/null
rm -rf "${stage:?}"
echo "Packed Lull-$version.dmg"
