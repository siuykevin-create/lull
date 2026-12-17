# Lull

A small ambient sound app for Mac and Windows. Turn dials to mix rain, wind, waves and more, and let soft weather drift across your screen.

## Download

Visit the website: **https://siuykevin-create.github.io/lull/**, or get the latest version from the [Releases page](../../releases):

- **Mac** (macOS 14 or later, Apple or Intel): `Lull-1.1.dmg`
- **Windows** (10 or 11, 64-bit): `Lull-1.1-Windows.zip`

**Mac, one line:** paste this into Terminal. It installs Lull in Applications and opens it, with no security warning:

```
curl -fsSL https://siuykevin-create.github.io/lull/install.sh | sh
```

Lull isn't signed by Apple or Microsoft yet, so the first launch shows a warning. Each download has a "Read me first" file that explains how to open it.

## What it does

- Sound dials you can mix freely, with a master volume
- Weather over your screen: rain, storm, snow or fog, with adjustable transparency. Clicks go straight through it
- Saved mixes, with a few starters
- Sleep timer that fades out gently
- Keeps playing from the menu bar (Mac) or tray (Windows) when you close the window, and can open at login

## Building it yourself

**Mac:** needs Apple's free Command Line Tools.

```
Source/build.sh      # builds Lull.app
Source/package.sh    # builds the disk image
```

**Windows:** cross-compiled with [Zig](https://ziglang.org) from a Mac or any other machine.

```
Windows/build.sh     # builds Windows/build/Lull.exe
Windows/package.sh   # builds the zip
```

Both versions share the sound engine in `Source/Sources/LullSound`.
