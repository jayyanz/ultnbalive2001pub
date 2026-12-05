# NBA Live 2001 (ultnbalive2001): Release Notes

Owned by the development chat. One section per release, written as the work is done and checked again at the
release candidate. Every change is listed, original-game faults fixed included (decisions P5).

## Release 3: sound, game pads and rumble on SDL3 (version 0.2.0, build 20261205.1700)

Status: finalised on 5 Dec 2026. Tested on one PC (a Windows 11 handheld) with the Debug build and an
Xbox Series pad by Bluetooth: sound, the pad and its layout, pause and resume, rumble, the movie and replay
skips, a pad switched off during play, and two players (pad and keyboard) all passed. The Main build of this
stamp was not run on a PC; it passed in our own test set-up (Wine). Not tested on a PC: a pad by USB, a
PlayStation pad, two pads at once (a virtual pad only), and a fresh install from a disc with this installer.

| Package (in `Builds\Release 0.2.0 (20261205.1700)\`) | SHA-256 |
|---|---|
| `NBALive2001-0.2.0-Main.zip` | `8f612bdb83bdfdb14eec13001a28d83d81612a859ccf52dfd2b6f158b4030b71` |
| `NBALive2001-0.2.0-Debug.zip` | `469b26c38decaa75b061785d1b22e977c2802f6330f1e9b12b5d27b95fa8dd36` |
| `NBALive2001Setup-0.2.0.zip` | `7ee35586d7c59a5a87e17c7d7c520f84dd0fdb41092c14e2f09f3863870f7b18` |

### New and changed files

| File | What changed |
|---|---|
| `SDL3.dll`, `SDL3-LICENSE.txt` | New. SDL 3.2.26, 32-bit, as built by libsdl.org (zlib licence). Copy both into the game folder with the other files |
| `nba2001core.dll` | Sound, game pads, rumble and pad extras, below |
| `nba2001fix.ini.default` | New sections `[sound]` and `[pads]` |
| `NBALive2001Setup.exe` | Does not copy the disc's `autorun` folder (the disc menu's art, 114 files the game never opens) |
| `NBALive2001.exe`, `ddraw.dll`, the two loggers | Rebuilt from the converted source; no change in what they do |

Without `SDL3.dll` in the game folder the game keeps its own DirectSound and DirectInput, as 0.1.0.

### Sound

- All sound (music, commentary, effects, the organ, movie sound) goes through SDL3. The game still mixes it
  itself; we hand its mix to SDL, which plays it on any device at any rate.
- With no sound device the game now runs: the sound is played into nothing. This ends the original game's
  crash on quitting a match without a sound device.
- Windows still loads `dsound.dll`, because the game's exe names it; nothing in it is called.

### Game pads

- Up to four pads through SDL3: Xbox, PlayStation and others, by USB or Bluetooth. DirectInput's own
  joysticks are no longer given to the game. A pad can be plugged in at any time; open Controller Select
  again to see it.
- Layout, the PlayStation 2 version's (Xbox names in brackets): Cross (A) pass or switch player; Circle (B)
  shoot or push; Square (X) crossover or steal; Triangle (Y) back down or jump; L1 (LB) direct pass or direct
  switch; R1 (RB) turbo; L2 (LT) direct shoot or last man back; R2 (RT) fake or face up; Select (Back) call
  play; Start pause. Left stick or D-pad moves. Controller Select shows the pad as "GENERIC"; the game's own
  Configure Controller screen changes the layout.
- In the menus a pad does only what the original game's pads did: Cross forward (and resume from the pause
  menu), Circle back, the stick left and right. A pause made from a pad is that pad's: the mouse does nothing
  until the pad resumes. Menu navigation by pad comes in the next release.
- A pad unplugged during play: the game pauses, and the next pad plugged in takes over. (Left to itself the
  game went to Controller Select and could hang.) Until a pad is plugged in again, Controller Select still
  shows the one that was removed.
- The keyboard plays as before, with or without a pad.

### Rumble

- On the six events the PlayStation 2 version rumbles on: dunk, rim hang, block, a knock between players (both
  feel it), a hard knock, landing on the floor. Only the pad of the user who has that player rumbles.
- The strengths and lengths are our own: the patterns of ultnbalive99's rumble.

### Pad extras

- Cross, Circle, Square or Start skips the start-up movies.
- Cross, Circle or Square ends an automatic replay or a cut scene (it presses the game's own "continue" key,
  Enter, which does nothing in live play).

### Settings added to `nba2001fix.ini`

| Section, name | Default | Meaning |
|---|---|---|
| `[sound] Sdl` | 1 | Sound through SDL3; 0 = the game's own DirectSound |
| `[sound] LatencyMs` | 40 | Sound kept ahead, 20 to 250 ms; raise it if the sound crackles |
| `[sound] Driver`, `DiskFile` | empty | An SDL audio driver by name, for tests |
| `[pads] Sdl` | 1 | Game pads through SDL3; 0 = DirectInput's own joysticks |
| `[pads] DeadZone` | 0 | Extra stick dead zone in per cent, on top of the game's own |
| `[pads] Rumble` | 1 | 0 = no rumble |
| `[pads] RumbleStrength` | 100 | Per cent, up to 200 |
| `[pads] Extras` | 1 | 0 = pad buttons do not skip movies, replays and cut scenes |
| `[pads] TestPad` | empty | Debug build: a file that drives a virtual pad, for our tests |

### Under the bonnet

- The whole source was converted to C++ (classes, handle wrappers, namespaces; no exceptions, no run-time
  type information, the same Windows 98 imports).

## Release 2: the game on Windows 11 with our own files (version 0.1.0, build 20261204.1009)

Status: finalised on 4 Dec 2026, released as a public beta (preview). Every
checklist item passed on two PCs with build 20261203.1301; this build adds the controller fix to it, which was
then confirmed on a PC with the Debug build. The Main build of this stamp was not run on a PC;
it passed in our own test set-up.

| Package (in `Builds\Release 0.1.0 (20261204.1009)\`) | SHA-256 |
|---|---|
| `NBALive2001-0.1.0-Main.zip` | `238c8fbb5874a36a0f7a2407ee578556017d722bdf3037d2de01f069c29d6631` |
| `NBALive2001-0.1.0-Debug.zip` | `87d3f506189392138e429e1e189f695f564b6ce031c0a4d0382cbf24cc2f22c7` |

The packages of build 20261203.1301 (`Builds\Release 0.1.0 (20261203.1301)\`) are superseded.

### New files (copy all of them into the game folder, next to `nbawin.exe`)

| File | What it is |
|---|---|
| `NBALive2001.exe` | The launcher. Start the game with this |
| `nba2001core.dll` | Fixes applied to the game in memory as it runs |
| `ddraw.dll` | Our DirectX 7 on Direct3D 11. Replaces dgVoodoo's `ddraw.dll`, `D3DImm.dll` and `dgVoodoo.conf`, which must be removed from the game folder |
| `nba2001fix.ini.default` | Settings. Copied to `nba2001fix.ini` on the first start; your `nba2001fix.ini` is never replaced |
| `thrashlog.dll`, `ddrawlog.dll` | Debug build only: loggers for fault finding, off unless switched on |

The game's own files are not changed.

### What is new

- **No registry entries needed.** The launcher and core answer the game's registry questions themselves, with
  the game folder as the place it was installed from. No disc is needed once installed.
- **No dgVoodoo.** The game's renderer (`dx7z.dll`, unchanged) draws through our own `ddraw.dll` on Direct3D 11.
- **Borderless full screen** at the desktop's resolution, the 4:3 picture centred with black bars; the 3D
  picture is drawn at full resolution. `[ddraw] FullScreen=0` gives a window of the game's own size.
- **Texture detail up to Maximum.** The game's compressed textures go to the graphics card as they are, so
  the Maximum setting is available. The detail setting itself stays yours, in the game's options.
- **Frame rate held to 60** by default, as the original was held to the display's rate (`[ddraw] MaxFps`).
- **Screenshots:** Page Down saves the picture to `screenshots\` in the game folder (BMP).
- **Frame rate display:** Ctrl+F11.
- **Crash report:** if the game crashes, `logs\<date and time>\crash.txt` says where.
- **The launcher checks its files:** the exe by size and SHA-256 (the NLSC Windows 10 Fix `nbawin.exe` is the
  supported one; the disc's own exe is refused with an explanation), and that our own files come from one build.

### Original-game faults fixed

- **Crash going into a match with no sound device** (seen in our test set-up, which had none; not yet seen or
  tried on a PC). The game's player for the organ stings read its play list before it had been set up. Fixed by setting it up when the player is made
  (`[core] DittyFix=0` gives the original behaviour back).
- **Poor motion in a match on Windows 10 and 11** (measured fixed on one PC: frames no longer wait on it). In every frame the game
  asked Windows to describe its keyboard, mouse and controllers. That was free on Windows 98; now it takes most
  of the time of a frame, with regular stalls. The description is now asked for once per device
  (`[core] DeviceInfoFix=0` gives the original behaviour back).

- **Intro movie with every other line dark.** The game measured the processor's speed in a way that overflows
  on processors of 2.15 GHz and up, and then played its movies in the mode meant for slow processors. The same
  fault made a first start pick the lowest detail preset. The game is now given a speed instead of measuring
  one (`[core] CpuSpeedFix=0` gives the original behaviour back).

- **Alt+Tab** (confirmed on a PC, with the Windows key block). The game swallowed these keys, pulled its
  window back to the front whenever another program was chosen, and kept its window always on top. The keys
  Alt+Tab is now left to Windows and the window is an ordinary one
  (`[core] FocusFix=0` gives the original behaviour back). Print Screen works again too. The Windows keys
  still do nothing while the game is in front, so a slip in play does not open the Start menu
  (`[core] BlockWinKey=0` lets them through).

- **Game controllers that are not connected** (confirmed on a PC, build 1009). The game took every controller
  Windows has ever listed, connected or not, and other USB devices that are not controllers at all (lighting controllers,
  wireless receivers), so Controller Select could fill with pads that are not there and the keyboard could
  not play a match. Only connected keyboards, mice and game controllers are now given to the game
  (`[core] ControllerFix=0` gives the original behaviour back).

### Known problems

- **A sound device is needed.** With none (no speakers, headphones or other output at all) the game still
  crashes when a match is quit to the menu. This is the original game's behaviour and is not fixed in this
  release.
- Sound, music and controllers are the original game's own (DirectSound, DirectInput). Our own come in Release 3.
- Wine, Proton and Steam Deck: should work, untested outside our own test set-up.

### Settings (`nba2001fix.ini`)

| Section | Setting | Default | Meaning |
|---|---|---|---|
| `[ddraw]` | `FullScreen` | 1 | 1 borderless over the desktop; 0 a window of the game's size |
| `[ddraw]` | `CompressedTextures` | 1 | 1 offers compressed textures to the game (needed for Maximum) |
| `[ddraw]` | `ScreenshotKey` | 1 | Page Down saves a screenshot |
| `[ddraw]` | `FpsKey` | 1 | Ctrl+F11 shows or hides the frame rate |
| `[ddraw]` | `ShowFps` | 0 | 1 shows the frame rate from the start |
| `[ddraw]` | `MaxFps` | 60 | Most frames a second (the original waited for the display); 0 = no limit |
| `[ddraw]` | `CallLog` | 0 | Debug build: 1 logs every DirectX 7 call of the game's renderer (large, slow) |
| `[core]` | `ThrashLog` | 0 | Debug build: 1 logs the game's calls to its renderer |
| `[core]` | `DittyFix` | 1 | The fix above |
| `[core]` | `DeviceInfoFix` | 1 | The motion fix above |
| `[core]` | `CpuSpeedFix` | 1 | The movie fix above |
| `[core]` | `FocusFix` | 1 | The Alt+Tab fix above |
| `[core]` | `BlockWinKey` | 1 | Windows keys do nothing while the game is in front |
| `[core]` | `ControllerFix` | 1 | The controller fix above |
| `[core]` | `CrashReport` | 1 | Write `crash.txt` on a crash |
| `[launcher]` | `Exe`, `Args` | | Another exe name, extra arguments |
| any | `Log` | 0 (Debug build: 1) | Write a log for that part to `logs\<date and time>\` |

## Release 1: the installer

`NBALive2001Setup.exe` copies the full game from your own disc, a mounted ISO or a copy of the disc: 606
files, about 545 MB, with nothing written to the registry. It asks for the NLSC Windows 10 Fix `nbawin.exe`
and checks it. The later pressing's disc extras (`automenu.*`, `ndat\`, `eDocs\`) are not copied.
