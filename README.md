# ultnbalive2001: NBA Live 2001 (PC) on modern Windows

NBA Live 2001 for Windows (February 2001) was built for Windows 95/98/ME and DirectX 7, and its disc
is protected with SafeDisc 2, which Windows 10 and 11 cannot run. This project keeps the game playable on
current PCs without changing any of its files: an installer copies the game from your own disc, and a
set of DLLs sit next to the game and fix it in memory as it runs. You start the game with its own `nbawin.exe`.

![A match in widescreen at 1920x1080](media/screenshots/2-play-wide-enhanced.jpg)

| Original | Enhanced |
|---|---|
| ![A match as the game drew it, 4:3](media/screenshots/2-play-wide-original.jpg) | ![The same match in widescreen](media/screenshots/2-play-wide-enhanced.jpg) |
| ![Player introductions as the game drew them, 4:3](media/screenshots/3-play-close-original.jpg) | ![Player introductions in widescreen](media/screenshots/3-play-close-enhanced.jpg) |
| ![The main menu](media/screenshots/1-menu.jpg) | ![The Enhancements screen](media/screenshots/4-options.jpg) |

*Screenshots of version 0.4.1 at 1920x1080: Original is the Original preset, Enhanced the defaults.*

Work in progress. Version 0.1.0 is a beta (preview); version 0.2.0 (Release 3) adds sound, game pads and rumble;
version 0.3.0 (Releases 4 and 5) adds even motion, widescreen matches and the graphics options; version 0.4.0
(Release 6) adds the Enhancements screen; version 0.4.1 (Release 6.1) adds the template's installer, VSync and
variable refresh, the score size, the 16-bit look and presets; version 0.5.0 (Releases 8.1 and 8.3) adds the PS2
version's intro movies and 3D crowd from your own PS2 disc, and keeps your exhibition teams. So far:

**The installer** (`ultnbalive2001-0.5.0-setup.exe`).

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

**PS2 3D crowd** (Release 8.3, version 0.5.0):

- From the same PS2 disc, the installer also makes the PS2 version's 3D crowd (1.8 MB, `ps2crowd\ps2crowd.bin`).
  The PS2's 3D people then sit in the lower stands of the arenas with crowd rows (the team arenas, the All-Star game
  and the historic arena; not One on One's street court), on the PS2's chairs, with the PS2's officials at the
  scorer's table. They clap, cheer and stand with the game's own crowd, and dim with the arena's lights in the
  starting line-ups. The upper stands keep the game's own crowd, which its crowd detail setting still drives.
- Made by our own code from seven files of the disc, each checked by its SHA-256; nothing of the PS2 disc is in this
  project or its downloads. If one is missing or different, the crowd is skipped and the movies are still made (and
  the other way round).
- On the Enhancements screen (Start and Exit): PS2 3D Crowd (on when the file is there) and PS2 Crowd Brightness,
  both at once, in a match too. Without the file, or on any fault, the game draws its own crowd.

**Exhibition teams kept** (version 0.5.0): an original-game fault fixed. The exhibition team screen always went back
to Pacers against Lakers; it now keeps the last teams you chose, through a match and from one start to the next
(`[core] TeamMemory`).

**PS2 intro movies** (Release 8.1, version 0.5.0):

- If you also own NBA Live 2001 for the PlayStation 2 (USA, SLUS-201.02), the installer can make the PS2 version's
  EA Sports movie and intro from that disc, its folder, an `.iso`, a `.cue` with its `.bin`, or a raw `.bin`, `.img`
  or `.mdf` (optional, 47 MB). The game then plays them in place of its own: twice the resolution (640x448 against
  320x240), twice the frame rate (30 against about 15 a second), and 48 kHz sound, in the 4:3 picture.
- The disc is checked by the SHA-256 of its two movie files; a different or damaged disc makes nothing. The movies
  are converted once, by our own code, and nothing of the PS2 disc is in this project or its downloads.
- On the Enhancements screen (Start and Exit): PS2 Movies, on when the files are there. They need the SDL3 sound
  (on by default). While they are in use, Skip Intro Movie is off by default, so the PS2 intro is seen; Skip EA Sports
  Movie stays on (turn it off to see the PS2 logo too). Your own choice there wins. Without the files, or on any
  fault, the game's own movies play.

**Standards catch-up** (Release 6.1, version 0.4.1):

- The template's installer: Repair (mends the game files, keeps your saves and settings), Update (our files only),
  a Play button. A part copy of the disc is refused before anything is written.
- VSync (off, on or adaptive) and variable refresh (G-Sync and FreeSync follow the game; on by default).
- Score and clock size (`HudScale`, 50 to 200 per cent).
- The 16-bit look (`Look16`, off by default): 16-bit colour with the 3dfx dither, and the Voodoo 2 or Voodoo 3 output filter.
- Presets on the Enhancements screen: Original (as the game was before our fixes) and Enhanced (our defaults).
- The community controller database for pads SDL does not know by itself (`ControllerDb`), and the sound follows
  Windows when you change the output device.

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
- Optional, for the PS2 intro movies and 3D crowd: an NBA Live 2001 for PlayStation 2 disc (USA, SLUS-201.02), or an
  image of it.

## Install

1. Insert the disc, or have its image (an `.iso`, or a `.cue` with its `.bin`) or a full copy of the disc in
   a folder. An image does not need mounting.
2. Run `ultnbalive2001-0.5.0-setup.exe`. Choose the disc, the install folder (not in Program Files) and the
   NLSC `nbawin.exe`. Optionally choose your NBA Live 2001 PS2 disc (USA) or its image for the PS2 movies and crowd
   (49 MB).
3. Press Install. The full game is about 545 MB, and the installer then writes our own files. A log is written to
   `logs\install.log` in the install folder. Press Play, or start the game with `nbawin.exe`.

Run the installer on an install to repair it (missing or damaged files; your saves and settings are kept and backed
up first), or tick Update to write our files only. Or copy the files of the zip into the game folder. To add the
PS2 movies and crowd to an install later, choose the PS2 disc and press Update.

Command line, for scripted installs:
`ultnbalive2001-0.5.0-setup.exe /source <disc> /dest <folder> /extra1 <nbawin.exe> [/source2 <PS2 disc>] [/update] [/silent]`
(exit code 0 done, 1 bad arguments, 2 not the disc, 3 exe or PS2 disc refused, 4 folder problem, 5 copy failed,
6 not enough space, 8 cancelled). For the PS2 movies and crowd alone on an install: `/update /dest <folder> /source2 <PS2 disc> /silent`.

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
| SDL_GameControllerDB `gamecontrollerdb.txt` (commit c0f11d40, the community controller database), read by our core | zlib | `src/third_party/gamecontrollerdb-LICENSE.txt` (shipped beside it) |
| libFLAC 1.4.3 and dr_flac, in the installer (the template's CD music rip, not used by this game) | BSD and public domain or MIT-0 | `src/third_party/THIRD-PARTY-NOTICES.md` (shipped as `THIRD-PARTY-NOTICES.txt` beside the setup and in the game folder) |
| CRT filter shaders: crt-hyllian (The DOSBox Staging Team, Hyllian, Tyrells; mask by hunterk, public domain) and vga-1080p (The DOSBox Staging Team), ported to HLSL in `src/ddraw/d3d11_render.inc`, as in ultnbalive98 | MIT | `src/third_party/CRT-SHADERS-LICENSE.txt` (shipped in every package) |
| Sharpening after the published method of AMD FidelityFX CAS (contrast-adaptive sharpening); our own short shader, no AMD source file included | MIT (the method's reference code) | Notice here; https://github.com/GPUOpen-Effects/FidelityFX-CAS |
| Edge smoothing after the published idea of FXAA (Timothy Lottes, NVIDIA); our own shader, no NVIDIA source included | None needed | Notice here |

## Licence

CC0 1.0 Universal (public domain dedication). See LICENSE.
