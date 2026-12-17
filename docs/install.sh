#!/bin/sh
# Installs Lull on a Mac.
#
#   curl -fsSL https://siuykevin-create.github.io/lull/install.sh | sh
#
# Downloads the latest Lull from GitHub, puts it in Applications and opens it.
# Lull's code is open at https://github.com/siuykevin-create/lull
set -eu

repo="siuykevin-create/lull"
dest="${LULL_DIR:-/Applications}"

say() { printf '%s\n' "$*"; }
fail() { say "Lull: $*" >&2; exit 1; }

[ "$(uname -s)" = Darwin ] || fail "this installer is for Macs. On Windows, download Lull from https://siuykevin-create.github.io/lull/"
major=$(sw_vers -productVersion | cut -d. -f1)
[ "$major" -ge 14 ] || fail "Lull needs macOS 14 or later. This Mac has $(sw_vers -productVersion)."

# Find the newest disk image; fall back to the known one if GitHub's API is busy.
url=$(curl -fsSL "https://api.github.com/repos/$repo/releases/latest" 2>/dev/null \
  | grep -o '"browser_download_url": *"[^"]*\.dmg"' | head -n 1 | sed 's/.*"\(https[^"]*\)"/\1/') || true
[ -n "${url:-}" ] || url="https://github.com/$repo/releases/latest/download/Lull-1.1.dmg"

tmp=$(mktemp -d)
mnt="$tmp/disk"
cleanup() { hdiutil detach -quiet "$mnt" 2>/dev/null || true; rm -rf "$tmp"; }
trap cleanup EXIT INT TERM

say "Downloading $(basename "$url")..."
curl -fL --progress-bar -o "$tmp/Lull.dmg" "$url" || fail "the download didn't work. Check your internet connection and try again."

mkdir "$mnt"
hdiutil attach -quiet -nobrowse -readonly -noautoopen -mountpoint "$mnt" "$tmp/Lull.dmg" || fail "couldn't open the downloaded disk image."
[ -d "$mnt/Lull.app" ] || fail "the download didn't contain Lull.app."

# Applications needs no password on most Macs; if it does, use the personal one.
mkdir -p "$dest" 2>/dev/null || true
if [ ! -w "$dest" ]; then
  dest="$HOME/Applications"
  mkdir -p "$dest"
fi

# Quit Lull if the copy being replaced is running (other copies are left alone).
running() { ps -axo command= | grep -F "$dest/Lull.app/Contents/MacOS/Lull" | grep -v grep >/dev/null 2>&1; }
if running; then
  say "Quitting the Lull that's running..."
  osascript -e "tell application \"$dest/Lull.app\" to quit" >/dev/null 2>&1 || true
  i=0; while running && [ $i -lt 20 ]; do sleep 0.25; i=$((i + 1)); done
fi

rm -rf "$dest/Lull.app"
ditto "$mnt/Lull.app" "$dest/Lull.app"
xattr -dr com.apple.quarantine "$dest/Lull.app" 2>/dev/null || true

say "Lull is installed in $dest."
if [ -z "${LULL_NO_OPEN:-}" ]; then
  open "$dest/Lull.app"
fi
