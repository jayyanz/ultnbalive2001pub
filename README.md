# ultnbalive2001: NBA Live 2001 (PC) on modern Windows

**NBA Live 2001, the way you remember it, on Windows 10 and 11. Sharper, smoother, wider, and with the PlayStation 2
version's best bits brought across.**

NBA Live 2001 for Windows was built for Windows 98 and DirectX 7, and its disc's copy protection does not run on
Windows 10 or 11. ultnbalive2001 installs the game from your own disc and fixes it in memory as it runs, with a set of
DLLs next to the game. None of the game's own files are changed, nothing goes in the registry, and you start the game
with its own `nbawin.exe`.

![A match in widescreen at 1920x1080](media/screenshots/2-play-wide-enhanced.jpg)

| Original | Enhanced |
|---|---|
| ![A match as the game drew it, 4:3](media/screenshots/2-play-wide-original.jpg) | ![The same match in widescreen](media/screenshots/2-play-wide-enhanced.jpg) |
| ![Player introductions as the game drew them, 4:3](media/screenshots/3-play-close-original.jpg) | ![Player introductions in widescreen, with the PS2 crowd](media/screenshots/3-play-close-enhanced.jpg) |
| ![The main menu](media/screenshots/1-menu.jpg) | ![The Enhancements screen](media/screenshots/4-options.jpg) |

*Original is the Original preset, Enhanced the defaults, at 1920x1080 (versions 0.4.1 and 0.5.0).*

**Latest: version 0.5.0.** Download it from [Releases](../../releases).

## Features

### Plays on today's PCs
- **Windows 10 and 11**, and Wine, Proton and Steam Deck.
- **One installer** copies the whole game from your disc, an `.iso`, a `.cue` and `.bin`, or a copy of the disc. No
  mounting, no DirectX install, no registry, no shortcuts. Repair and Update built in.
- **No disc needed** once it is installed. Portable: move the folder anywhere.
- **Our own DirectX 7 on Direct3D 11.** No dgVoodoo, no compatibility settings.

### Widescreen, done properly
- **True widescreen (Hor+):** the camera sees more of the court and arena at the sides, nothing stretched or
  cropped. Works at any width: **16:9, 16:10, 21:9 and 32:9** (16:9 tested on PCs at 1080p and 4K; 21:9 and 32:9
  checked in our Wine test set-up).
- **Menus stay 4:3** in the middle, so the game's art is never stretched.
- **Score and clocks at the screen's edges**, or kept in the 4:3 middle as the original, and sized from **50 to 200
  per cent**.
- One switch gives the original **4:3** picture back.

### Sharp, high-resolution 3D
- **Your screen's full resolution, up to 4K and beyond.** The game's own resolution menu
  works too.
- **Supersampling:** render the 3D at **50 to 400 per cent** and scale it to the screen.
- **Texture detail up to Maximum**, the game's top setting, which modern graphics cards could not use.
- **Every player at full detail**, bench players included, however far from the camera.
- **Texture filtering:** **16x anisotropic** (2x to 16x) and **trilinear**, with the game's own mip levels, so the
  floor stays sharp and far textures don't shimmer.
- **Anti-aliasing:** **4x MSAA** by default (2x, 4x or 8x), plus **FXAA** edge smoothing.
- **Sharpening** (contrast-adaptive, after AMD FidelityFX CAS) and **debanding** of the game's 16-bit textures and fog.
- **A 32-bit depth buffer** for far surfaces that flicker.
- **Camera cuts at full resolution**, in place of the game's blurry 256x256 freeze frame.
- **Menu scaling your way:** smooth, **sharp pixels**, or **integer** (whole multiples of 480 lines, pixel-perfect).

### Retro looks
- **CRT filter:** the picture as the lines of a CRT, with crt-hyllian and vga-1080p from DOSBox Staging. Three
  filters (**standard, sharp, soft**) and four TV types:
  - **Low Definition:** a 240-line TV, the PS1 look;
  - **Standard Definition:** 480 lines, the PS2 look;
  - **High Definition:** 720 lines;
  - **Full HD:** 1080 lines, like an HD tube or a good monitor.
  Lines are fitted so every one is equally thick on your screen. Switch it on and off in a match with a pad's right
  stick button.
- **The 16-bit 3dfx look:** the game as a **3dfx Voodoo** drew it, in **16-bit colour (5-6-5) with the Voodoo's
  ordered dither**, at the game's own pixel size at any resolution. Pick **Voodoo 1** (the raw dither), **Voodoo 2**
  (its 4x1 output filter) or **Voodoo 3** (its 2x2 filter, which smoothed the dither away).
- Both are off by default; our default is clean 32-bit colour.

### Smooth play
- **Even motion:** every frame moves the game on by exactly one step.
- **60 or 120 frames a second**, with VSync, adaptive VSync, and G-Sync or FreeSync.
- **No stalls** in a match on Windows 10 and 11.

### The PlayStation 2 version's extras, from your own PS2 disc
- **The PS2 intro movies:** the EA Sports logo and the intro at twice the resolution (640x448), twice the frame rate
  (30 a second) and 48 kHz sound.
- **The PS2 3D crowd:** the PS2's 3D fans in the lower stands, on the PS2's chairs in the team's colours, with the
  PS2's officials at the scorer's table. They clap, cheer and stand with the crowd noise, and dim with the arena
  lights in the line-ups.
- Made once by the installer from your NBA Live 2001 PS2 disc (USA). Nothing from the disc is in our downloads.

### Sound and game pads
- **Sound through SDL3:** any device, any rate. The game runs even with no sound device.
- **Up to four game pads:** Xbox, PlayStation and others, USB or Bluetooth, plugged in any time. The PlayStation 2
  layout by default; change it on the game's own Configure Controller screen. Pads Windows does not know by name
  work from the community controller database. The keyboard still plays.
- **Rumble**, which the PC version never had: dunks, rim hangs, blocks, knocks and falls, on the pad of the player
  involved, as on the PS2.
- **A pad button skips** the intro movies, automatic replays and cut-scenes.

### Settings in the game
- **An Enhancements screen** in the game's own look, from the settings icon in the menus and when paused. Every
  setting without editing a file. Most changes take effect at once.
- **Presets:** Original (the game as it shipped) and Enhanced (our defaults), one click each.
- **Start straight into the game:** the start-up movies skipped and the legal, logos and title screens shortened by
  default; each one can be shown again.

### Handy extras
- **Page Down** for a screenshot (PNG), **Ctrl+F11** for the frame rate, **Alt+Enter** for full screen or a window,
  **Alt+F4** to quit.
- **Shift held at start-up** for a safe start: the game as it shipped, for that run only.
- **Your saves backed up** before a new version first runs. Logs and a crash report in `logs\`.
- **The screen stays awake** in a match, and the game pauses and goes quiet when you switch away.

## Bugs fixed

Faults in the original game, or ones Windows 10 and 11 bring out, fixed in memory. Each fix has a setting to put the
original behaviour back.

- **Won't start on Windows 10 or 11.** The disc's copy protection does not run there. Fixed with the community's
  `nbawin.exe` (see Requirements) and our DLLs; no disc or registry needed.
- **Poor motion and stalls in a match.** Every frame the game asked Windows to describe the keyboard, mouse and
  controllers, which takes most of a frame now. It now asks once.
- **Uneven motion.** The game took none, one or two steps a frame as its clock fell. It now takes exactly one.
- **Intro movie with every other line dark, and the lowest detail on a first start.** The game's processor speed
  check overflows on processors of 2.15 GHz and up, and then took the PC for a slow one.
- **Keyboard can't play a match.** The game took every controller Windows ever listed, and USB devices that are not
  controllers at all, so Controller Select filled up with pads that are not there. Only connected devices are given
  to it now.
- **Alt+Tab broken.** The game swallowed the keys, pulled itself back to the front and stayed always on top. It now
  behaves like any other window. The Windows keys still do nothing in a match, so a slip doesn't open the Start menu.
- **Alt+F4 and closing from the taskbar did nothing.** They now quit the game, a match included.
- **Crash with no sound device**, going into a match and on quitting one. The game now plays its sound into nothing.
- **Camera-cut card stutters above 60 frames a second.** Its animation now keeps its speed at 120.
- **Exhibition teams forgotten.** The team screen always went back to Pacers against Lakers. It now keeps your last
  teams, through a match and from one start to the next.

Every change, with its setting, is in [docs/release-notes.md](docs/release-notes.md).

**Unofficial.** Not affiliated with or endorsed by Electronic Arts. You need your own copy of the game. No EA code,
data or art, and no exe, is included in this project or its downloads.

## Requirements

- Windows 10 or 11. Also runs under Wine and Proton, with the launch option
  `WINEDLLOVERRIDES="dinput,ddraw=n,b" %command%` (Wine otherwise uses its own copies of those two DLLs).
- An NBA Live 2001 for Windows disc (or an image of it).
- The NBA Live Series Center "NBA Live 2001 Windows 10 Fix" `nbawin.exe`, for owners of the original disc, from
  [www.nba-live.com](https://www.nba-live.com): 3,575,808 bytes, SHA-256
  `9ed40d69e9a75576f69c968714096fdcca81cd0ad4afe5d74bfc8dbfd175f7b9`. The installer checks it.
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
