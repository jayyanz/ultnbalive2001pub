# ultnbalive2001: NBA Live 2001 (PC) on modern Windows

NBA Live 2001 for Windows (February 2001) was built for Windows 95/98/ME and DirectX 7, and its disc
is protected with SafeDisc 2, which Windows 10 and 11 cannot run. This project keeps the game playable on
current PCs without changing any of its files: an installer copies the game from your own disc, and a
launcher and a set of DLLs sit next to the game and fix it in memory as it runs.

![A match in widescreen at 1920x1080](docs/screenshots/screenshot-1.jpg)

| | |
|---|---|
| ![Close-up at 1920x1080](docs/screenshots/screenshot-2.jpg) | ![Close-up at 1920x1080](docs/screenshots/screenshot-3.jpg) |

*Screenshots from a development build of version 0.3.0 (widescreen, texture detail Maximum, 1920x1080).*

Work in progress. Version 0.1.0 is a beta (preview); version 0.2.0 (Release 3) adds sound, game pads and rumble. So far:

**The installer** (`NBALive2001Setup.exe`).

- Copies the full game (every component of the original setup) from your disc, a mounted ISO, or a
  copy of the disc, into a folder of your choice. Portable: nothing is written to the registry, no
  DirectX install, no shortcuts.
- Asks for the NBA Live Series Center "NBA Live 2001 Windows 10 Fix" `nbawin.exe` (the retail exe with
  SafeDisc removed, for owners of the original disc, from [www.nba-live.com](https://www.nba-live.com)) and
  checks it by size and SHA-256. The disc's own exe is refused with an explanation.

**The game on Windows 11 with our own files** (Release 2, beta). A launcher
(`NBALive2001.exe`), a core DLL (`nba2001core.dll`) and our own DirectX 7 on Direct3D 11 (`ddraw.dll`, in place
of dgVoodoo):

- No registry entries and no disc needed once installed.
- Borderless full screen at the desktop's resolution, 4:3 with black bars, the 3D picture at full resolution;
  texture detail up to Maximum.
- Original-game faults fixed: poor motion in a match, the intro movie's dark lines, Alt+Tab, USB devices
  taken for game controllers (which stopped the keyboard playing a match); the Windows keys are blocked while
  the game is in front. Frames are held to 60 a second.
- Screenshot key (Page Down), frame rate display (Ctrl+F11), crash report.

**Sound, game pads and rumble on SDL3** (Release 3, version 0.2.0):

- Sound through SDL3 (`SDL3.dll`, shipped in the package). The game also runs with no sound device.
- Up to four game pads through SDL3 (Xbox, PlayStation and others, USB or Bluetooth), plugged in at any
  time. The default layout is the PlayStation 2 version's and can be changed on the game's own Configure
  Controller screen. The keyboard still plays.
- Rumble on dunks, rim hangs, blocks, knocks and falls, on the pad of the player involved.
- A pad button skips the intro movies, automatic replays and cut scenes.
- The installer no longer copies the disc's `autorun` folder.

Start the game with `NBALive2001.exe`. Settings are in `nba2001fix.ini`; `docs/release-notes.md` has every
change and setting.

**Known problems.** In 0.1.0 a sound device is needed and game pads are not supported (both are Release 3's
work). In 0.2.0 the menus are still for the mouse: on a pad, Cross goes forward and resumes from the pause
menu, Circle goes back; full menu navigation by pad comes in the next release.

Planned after that: pad menu navigation, and the rest of the ultnbalive98 feature set. See `src/README.md`.

**Unofficial.** Not affiliated with or endorsed by Electronic Arts. You need your own copy of the
game. No EA code, data or art, and no exe, is included in this project or its downloads.

## Requirements

- Windows 10 or 11 (also runs under Wine).
- An NBA Live 2001 for Windows disc (or an image of it).
- The NBA Live Series Center Windows 10 Fix `nbawin.exe`: 3,575,808 bytes, SHA-256
  `9ed40d69e9a75576f69c968714096fdcca81cd0ad4afe5d74bfc8dbfd175f7b9`.

## Install

1. Insert the disc or mount the ISO (or have a full copy of the disc in a folder).
2. Run `NBALive2001Setup.exe`. It finds the disc drive by itself; choose the install folder and the
   NLSC `nbawin.exe` (it is picked up automatically if it sits next to the installer).
3. Press Install. The full game is 606 files, about 545 MB. A log is written to `logs\install.log` in the install folder.

Command line, for scripted installs and tests:
`NBALive2001Setup.exe /source=<disc> /target=<folder> /exe=<nbawin.exe> /quiet [/overwrite]`
(exit code 0 done, 1 bad arguments, 2 not the disc, 3 exe refused, 4 target problem, 5 copy failed,
6 not enough space).

## Building

The sources are in `src/`. You need mingw-w64 (i686), Python 3 and zip. On Linux or WSL:

```
cd src
./build.sh
```

Output goes to `src/dist/`. `src/README.md` has the technical notes for every part.

## What we ship

We do not ship EA assets or EA intellectual property: no game files, art, audio, video, text or database
records, nothing made from them, and no exe. Anything that needs the game's own material is copied or
generated on the user's machine from their own files. See [CONTRIBUTING.md](CONTRIBUTING.md) for the full rule.

## Third-party components

| Component | Licence | Licence file |
|---|---|---|
| SDL 3.2.26 (`src/third_party/SDL3.dll`, 32-bit, as built by libsdl.org; the same file as in ultnbalive98) | zlib | `src/third_party/SDL3-LICENSE.txt` |

## Licence

CC0 1.0 Universal (public domain dedication). See LICENSE.
