#!/bin/zsh
# Builds Lull.exe and puts it with its instructions in ../Lull-<version>-Windows.zip.
set -e
cd "${0:A:h}"
./build.sh
version=1.1
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir "$stage/Lull"
cp build/Lull.exe "$stage/Lull/"
sed 's/$/\r/' "res/Read me first.txt" > "$stage/Lull/Read me first.txt"      # Windows line endings, for Notepad
out="${0:A:h:h}/Lull-$version-Windows.zip"
rm -f "$out"
(cd "$stage" && TZ=UTC zip -q -X -9 -r "$out" Lull)
echo "made $out"
