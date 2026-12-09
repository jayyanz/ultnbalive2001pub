# ultnbalive2001: NBA Live 2001 (PC) on modern Windows

NBA Live 2001 for Windows (February 2001) was built for Windows 95/98/ME and DirectX 7, and its disc
is protected with SafeDisc 2, which Windows 10 and 11 cannot run. This project keeps the game playable on
current PCs without changing any of its files: an installer copies the game from your own disc, and a
set of DLLs sit next to the game and fix it in memory as it runs. You start the game with its own `nbawin.exe`.

![A match in widescreen at 1920x1080](docs/screenshots/screenshot-1.jpg)

| | |
|---|---|
| ![Close-up at 1920x1080](docs/screenshots/screenshot-2.jpg) | ![Close-up at 1920x1080](docs/screenshots/screenshot-3.jpg) |

*Screenshots from a development build of version 0.3.0 (widescreen, texture detail Maximum, 1920x1080).*

Work in progress. Version 0.1.0 is a beta (preview); version 0.2.0 (Release 3) adds sound, game pads and rumble;
version 0.3.0 (Releases 4 and 5) adds even motion, widescreen matches and the graphics options; version 0.4.0
(Release 6) adds the Enhancements screen. So far:

**The installer** (`ultnbalive2001-0.4.0-setup.exe`).

- Copies the full game (every component of the original setup) from your disc, a disc image (`.iso`, or
  `.cue` and `.bin`), or a copy of the disc, into a folder of your choice. Portable: nothing is written to the registry, no
  DirectX install, no shortcuts.
- Asks for the NBA Live Series Center "NBA Live 2001 Windows 10 Fix" `nbawin.exe` (the retail exe with
  SafeDisc removed, for owners of the original disc, from [www.nba-live.com](https://www.nba-live.com)) and
  checks it by size and SHA-256. The disc's own exe is refused with an explanation.
- Carries this release's own files (DLLs, settings, licences) and writes them into the game folder
  after the disc, so one download is a complete install (from 0.3.0).

**The game on Windows 11 with our own files** (Release 2, beta). Our `dinput.dll` (it starts our fixes from the game's own exe; a launcher up to 0.4.0's first builds),
a core DLL (`ultnbalive2001_core.dll`) and our own DirectX 7 on Direct3D 11 (`ddraw.dll`, in place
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

**Even motion, display extras and graphics options** (Releases 4 and 5, version 0.3.0):

- Matches fill a wide screen (the view is widened at the sides, nothing stretched); the score and clocks sit
  at the screen's edges (`WideOverlays=4:3` keeps them in the middle), menus and front end stay 4:3 in the
  middle. `Widescreen=0` gives 4:3 back.
- Every player, bench player and referee at full detail at any distance (`DistanceDetail`).
- The game's own Gamma slider works. The 3D follows the resolution chosen in the game's menu (640x480 there
  means the screen's size).
- The game's smaller texture copies are used for far surfaces, as the game asks (less shimmer).
- The picture the game freezes at a camera cut is kept at full resolution.
- Anisotropic (16x) and trilinear filtering and 4x MSAA on by default; in `ultnbalive2001.ini` also render
  scale, a 32-bit depth buffer, edge smoothing, sharpening and debanding of the 3D, sharp or whole-number
  scaling of the 2D art, and a CRT filter (also switched by a pad's right stick button).
- Even motion in a match: every frame moves the game on by exactly one step (`StepLock`, on by default).
- A window instead of full screen (`FullScreen=0`), centred and moved by its title bar.

**Front end** (Release 6, version 0.4.0):

- An Enhancements screen in the game's own look, from the bottom bar's settings icon (in menus and when paused): every setting
  above without editing the ini. Most changes take effect at once; the rest ask for a restart.
- The start-up movies and screens and the quit question can be skipped (each a setting, off by default).
- The CRT filter has a resolution of its own (Low Definition, Standard Definition, High Definition, Full HD), and the pad's CRT switch is remembered.
- Alt+F4 and closing from the taskbar quit the game.

Keys: Alt+Enter full screen or window, Page Down screenshot (PNG), Ctrl+F11 frame rate, Alt+F4 quit, Shift held at the start for
a safe start (the game as it shipped, that run only). Logs are in `logs\`; your saves are backed up to `backup\` when a new
version first runs.

Start the game with `nbawin.exe` (from 0.4.0 there is no launcher; old shortcuts to `NBALive2001.exe` need to point at
`nbawin.exe`). Settings are in the game (settings icon, Enhancements) and in `ultnbalive2001.ini`; the settings you
changed in an older `nba2001fix.ini` are carried over on the first start; `docs/release-notes.md` has every
change and setting.

**Known problems.** In 0.1.0 a sound device is needed and game pads are not supported (both are Release 3's
work). In 0.2.0 the menus are still for the mouse: on a pad, Cross goes forward and resumes from the pause
menu, Circle goes back; full menu navigation by pad comes in the next release. In 0.3.0 edge smoothing,
sharpening and debanding do not act on the Instant Replay screen, and the pad's CRT switch is not kept for
the next start (it is from 0.4.0).

Planned after that: pad menu navigation, and the rest of the ultnbalive98 feature set. See `src/README.md`.

**Unofficial.** Not affiliated with or endorsed by Electronic Arts. You need your own copy of the
game. No EA code, data or art, and no exe, is included in this project or its downloads.

## Requirements

- Windows 10 or 11. Also runs under Wine and Proton, with the launch option
  `WINEDLLOVERRIDES="dinput,ddraw=n,b" %command%` (Wine otherwise uses its own copies of those two DLLs).
- An NBA Live 2001 for Windows disc (or an image of it).
- The NBA Live Series Center Windows 10 Fix `nbawin.exe`: 3,575,808 bytes, SHA-256
  `9ed40d69e9a75576f69c968714096fdcca81cd0ad4afe5d74bfc8dbfd175f7b9`.

## Install

1. Insert the disc, or have its image (an `.iso`, or a `.cue` with its `.bin`) or a full copy of the disc in
   a folder. An image does not need mounting: choose it with the **Image...** button.
2. Run `ultnbalive2001-0.4.0-setup.exe`. It finds the disc drive by itself; choose the install folder and the
   NLSC `nbawin.exe` (it is picked up automatically if it sits next to the installer).
3. Press Install. The full game is 606 files, about 545 MB, and the installer then writes our own files.
   A log is written to `logs\install.log` in the install folder. Start the game with `nbawin.exe`.

To update an existing install instead, copy the files of the Main zip into the game folder.

Command line, for scripted installs and tests:
`ultnbalive2001-0.4.0-setup.exe /source=<disc> /target=<folder> /exe=<nbawin.exe> /quiet [/overwrite]`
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
| CRT filter shaders: crt-hyllian (The DOSBox Staging Team, Hyllian, Tyrells; mask by hunterk, public domain) and vga-1080p (The DOSBox Staging Team), ported to HLSL in `src/ddraw/d3d11_render.inc`, as in ultnbalive98 | MIT | `src/third_party/CRT-SHADERS-LICENSE.txt` (shipped in every package) |
| Sharpening after the published method of AMD FidelityFX CAS (contrast-adaptive sharpening); our own short shader, no AMD source file included | MIT (the method's reference code) | Notice here; https://github.com/GPUOpen-Effects/FidelityFX-CAS |
| Edge smoothing after the published idea of FXAA (Timothy Lottes, NVIDIA); our own shader, no NVIDIA source included | None needed | Notice here |

## Licence

CC0 1.0 Universal (public domain dedication). See LICENSE.
