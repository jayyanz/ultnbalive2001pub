# NBA Live 2001 (ultnbalive2001): Release Notes

Owned by the development chat. One section per release, written as the work is done and checked again at the
release candidate. Every change is listed, original-game faults fixed included (decisions P5).

## Version 0.5.0: PS2 intro movies (Release 8.1), PS2 3D crowd (Release 8.3), exhibition teams kept

Status: finalised on 26 Dec 2026 (build 20261226.2130, final candidate 6). Tested on a desktop (3840x2160) with
candidate 5: every test passed; candidate 6 changes one log line and was checked in Wine only. Not tested: the Windows
11 handheld (not available). With the crowd on, the desktop held the 60 cap (median 16.67 ms a frame, 99% under
17.5 ms; the crowd 1.7 to 2.7 ms).

| Package (in `Builds\Setup`, `Main` and `Debug 0.5.0 (20261226.2130)\`) | SHA-256 |
|---|---|
| `ultnbalive2001-0.5.0-setup.exe` | `42e3ff76f3da9eedeedf6fd9e951f83746e88174de97e0428abfeac639bc9826` |
| `ultnbalive2001-0.5.0.zip` | `ac15f95af3e20c4b3fe3b5e77f70e0a332afe733303fe9694b497b530ef323fc` |
| `ultnbalive2001-0.5.0-debug.zip` | `4d062dad6fa2eac317e5b97dfb680ace0f58df79abd7d386c4e0e5e2e7ad4893` |

The installer carries the zip's files and writes them after the disc, so a fresh install needs only the installer.
To update an install, run the installer on the game folder with Update (it can add the PS2 movies and crowd then),
or unzip `ultnbalive2001-0.5.0.zip` into it.

### New and changed

- **PS2 intro movies** from the player's own NBA Live 2001 PS2 disc (USA, SLUS-201.02): the EA Sports logo and the
  intro in place of the PC's, at 640x448 and 30 (logo) or 29.97 (intro) pictures a second, with 48 kHz stereo sound
  (the PC's are 320x240, about 15 a second, 22 kHz). Shown in the 4:3 picture, stretched as a TV showed them, with no
  CRT filter or 2D scaling. The pictures follow the sound's clock. The skip rules are the game's own: the EA logo
  cannot be skipped, the intro ends on a key, a pad button (pad extras) or Alt+Tab, as the original.
  `[movies] Ps2Movies=1` (on when the files are there; Enhancements, Start and Exit: PS2 Movies); they need
  `[sound] Sdl=1`. Without the files, with Ps2Movies=0, with Sdl=0, or on any fault before the first picture, the
  game's own movie plays and `logs\<session>\core.log` says why. While they are in use, `[core] SkipIntroMovie`
  defaults to 0 so the PS2 intro is seen (a value set in the ini or on the Enhancements screen wins; `SkipEaMovie`
  stays on by default).
- **Our own MPEG-2 decoder** (CC0, the subset the two movies use), written for this project; anything outside that
  subset is refused and the game's own movie plays.
- **Installer:** an optional PS2 movies step: your PS2 disc, its folder, an `.iso`, a `.cue` with its `.bin`, or a
  raw `.bin`, `.img` or `.mdf` (2048, 2352 or 2448-byte sectors). The SHA-256 of its two movie files decides; the
  outputs (`ps2movies\intro.m2v`, `intro.wav`, `ealogo.m2v`, `ealogo.wav`, 47 MB) are checked against their own
  SHA-256 before they are kept, and `ps2movies\ps2movies.ini` is written last. A wrong or damaged disc makes nothing
  and says why. Also with Update, so the movies can be added to an install later; command line `/source2 <disc>`.
  The step is the template installer's new optional second source.
- `install.log` has the game's own lines too (the PS2 movies step).
- **PS2 3D crowd** (Release 8.3) from the same PS2 disc: the PS2's 3D people in the lower stands of the arenas with
  crowd rows (the modern arena, the All-Star game, the historic arena; not One on One's street court), sitting on the
  PS2's chairs in each team's colours, with the PS2's officials at the scorer's table in place of the PC's flat
  cards. The PC's sprite rows where they sit are taken away; the upper stands keep the game's sprite crowd, which the
  game's crowd detail setting still drives. Moved onto the PC's sections and corners, turned towards centre court as
  the PS2 turns them, two more corner rows than the PS2 has. They animate by the PS2's own rules (64 players, the
  PS2's speed at 30 steps a second, mixed clips), clap, cheer and stand with the game's own crowd noise at the PC
  sprite crowd's steps, shade row by row like the sprites behind them, and dim and tint with the arena's lights in
  the starting line-ups. Drawn after the arena, so in play, replays and cut-scenes. `[crowd] Ps2Crowd=1` (on when
  the file is there; Enhancements, Start and Exit: PS2 3D Crowd, and PS2 Crowd Brightness, both at once, in a match
  too: turned off, the PC's sprite rows come back as they were). Without the file, with
  Ps2Crowd=0, in a safe start, or on any fault in the file or the game's code, nothing is changed and the game draws
  its own crowd; `logs\<session>\core.log` says why.
- **Installer:** the PS2 step makes the crowd too (`ps2crowd\ps2crowd.bin`, 1.8 MB) from seven files of the disc,
  each checked by its SHA-256, by our own code (the people's shapes are worked out from the PS2's drawing program on
  the disc). The file is checked against its own SHA-256 before it is kept. The movies and the crowd are made each
  on its own: a missing or different file skips that one, with the reason, and the other is still made.
- **Original-game fault fixed: exhibition teams kept.** The game always went back to Pacers against Lakers on the
  exhibition team screen. The last teams chosen are now kept, through a match and from one start to the next
  (`[core] TeamMemory=1`; 0 = as the original). Saved to `[core] ExhibitionTeams`.

### Settings

| Setting | Default | |
|---|---|---|
| `[movies] Ps2Movies` | 1 | the PS2 movies when the installer has made them; 0 = the game's own |
| `[movies] Verify` | 0 | Debug build: check the PS2 movie files' SHA-256 at every start |
| `[core] SkipIntroMovie` | 1; 0 while the PS2 movies are in use | a value set wins |
| `[crowd] Ps2Crowd` | 1 | the PS2 3D crowd when the installer has made it; 0 = the game's own crowd |
| `[crowd] BrightPct` | 160 | how bright the 3D people are (100 = the PS2's own blend) |
| `[crowd] AnimSpeedPct` | 100 | how fast they move (100 = the PS2's speed) |
| `[crowd] MoodSteps` | 1 | when they clap, cheer and stand: 1 = with the PC sprite crowd, 0 = the PS2's later steps |
| `[crowd] FollowLight` | 1 | they dim and tint with the arena's lights; 0 = always fully lit |
| `[crowd] Verify` | 0 | Debug build: check the crowd file's SHA-256 at every start |
| `[core] TeamMemory` | 1 | the exhibition teams are kept; 0 = Pacers against Lakers every time, as the original |

## Release 6.1: standards catch-up (version 0.4.1)

Status: finalised on 10 Dec 2026 (build 20261210.2100). Tested on a desktop (3840x2160, 120 Hz) and a Windows 11 handheld (1920x1080)
with installs made by this build's installer from the disc's ISO. Every test passed, apart from two that could not be
done: the later pressing of the disc (tested in Wine only) and a pad SDL does not know (untested).

| Package (in `Builds\Release 0.4.1 (20261210.2100)\`) | SHA-256 |
|---|---|
| `ultnbalive2001-0.4.1-setup.exe` | `325200590f51ed7dc21c5341d92f9cda895a7ee6acce1119f92a7010b46d11bd` |
| `ultnbalive2001-0.4.1.zip` | `1528e93010a4a6ea28c1798eaab0513b5c2b0289d8e40b300288b2ee2e2b03fc` |
| `ultnbalive2001-0.4.1-debug.zip` | `ee57e175e1b9ca5ecd9f03d65eded037a24077e914efac653a34d60a443f050a` |
| `THIRD-PARTY-NOTICES.txt` | `af8d71844586e9632149b0a39f0081b9f149852bd2372ed279599c8367538433` |

The installer carries the zip's ten files and writes them after the disc, so a fresh install needs only the installer.
To update an install, run the installer on the game folder with Update, or unzip `ultnbalive2001-0.4.1.zip` into it.

### New and changed

- **Installer:** the template's installer. Repair (mends missing or damaged game files, keeps and backs up your saves
  and settings), Update (our files only), a Play button, refuses Program Files, sharp at any display scaling. A copy
  of the disc with a game folder missing is refused before anything is written (one file of every folder is checked), and a first install that fails or is stopped leaves nothing
  behind. Files of older versions are left where they are, as in 0.4.0.
  New command line: `/source <disc> /dest <folder> /extra1 <nbawin.exe> [/update] [/silent]`.
- **Controller database:** the community `gamecontrollerdb.txt` (SDL_GameControllerDB) ships beside SDL3 and maps pads
  SDL does not know by itself (`[pads] ControllerDb=1`; 0 = SDL's own only). On the Enhancements screen (Sound and Pads).
- **Score and clock size** (`[ddraw] HudScale`, 50 to 200 per cent; 100 = as the game draws them; Enhancements, Picture):
  the match overlays grow or shrink from their corner or edge, panel and text together. Player names are not
  overlays and keep their size.
- **VSync** (`[ddraw] VSync=0|1|2`: off as 0.4.0, on, or adaptive) and **variable refresh** (`VariableRefresh=1`, the
  default: the flip model with tearing allowed, so G-Sync and FreeSync screens follow the game in its borderless
  window; 0 = 0.4.0's swap chain). Both on the Enhancements screen (Picture). The frame rate limit and the even motion
  are unchanged.
- **Sound follows the output device:** plugging in a headset, choosing other speakers or pulling out a USB device moves
  the game's sound to Windows' new default output without a restart (SDL3 does it; the log now says when).
- **Presets** (Enhancements, Start and Exit, outside a match): Original puts every setting back as the game was before
  these fixes; Enhanced, our defaults. Picking one shows its values on every page at once, before anything is kept;
  changing any of them shows Custom. Display, the sound buffer and the Windows key are left as you set them.
- **16-bit look** (`[ddraw] Look16`; Enhancements, 3D Graphics; off by default): 16-bit colour (5, 6, 5) with the 3dfx
  ordered dither, in steps of the game's own pixels. Voodoo 1 shows the dither; Voodoo 2 and Voodoo 3 add the card's
  output filter (4x1 along the line, or 2x2), which smooths the dither and keeps edges sharp. Works with widescreen
  and the CRT filter.
- **Not done, after a look:** cleaner mixing (the game's music is 24 kHz, the rate it mixes at), smooth see-through
  edges (the game already blends all of them) and mip levels for textures without them (every 3D texture has its own).
  See `docs/investigations.md` 11.1, 11.2 and 11.5.

### New and changed files

| File | What changed |
|---|---|
| `ultnbalive2001-0.4.1-setup.exe` | The template's installer (repair, update, Play, part copies refused). Imports now ADVAPI32, bcrypt, COMCTL32, GDI32, KERNEL32, msvcrt, ole32, SHELL32, USER32 (COMDLG32 gone) |
| `ultnbalive2001_core.dll` | Controller database, presets, the overlay layers for the score size |
| `ddraw.dll` | Score and clock size, VSync and variable refresh, the 16-bit look |
| `ultnbalive2001.ini.default` | New settings: `[pads] ControllerDb`, `[ddraw] HudScale`, `VSync`, `VariableRefresh`, `Look16`; a note on presets |
| `gamecontrollerdb.txt`, `gamecontrollerdb-LICENSE.txt` | New: the community controller database and its zlib licence |
| `THIRD-PARTY-NOTICES.txt` | New: the libFLAC notice (the installer carries libFLAC), in the game folder and beside the setup |

`dinput.dll`, `ddraw.dll` and `ultnbalive2001_core.dll` import the same DLLs and export the same names as in 0.4.0.

## Release 6: front end (version 0.4.0, build 20261209.2100)

Status: finalised on 9 Dec 2026. Tested on two PCs: a desktop (3840x2160, 120 Hz) with the Debug builds of every
candidate and a release install made by the installer over it, and a Windows 11 handheld (1920x1080) with a fresh install
from the disc's ISO by the installer of this build (the CRT levels checked there). Every item of the candidate checklists
passed. Not tested: starting the game through a handheld's own launcher (outside what we support).

| Package (in `Builds\Release 0.4.0 (20261209.2100)\`) | SHA-256 |
|---|---|
| `ultnbalive2001-0.4.0-setup.exe` | `33bdc4cd743fe471a8174315b723743552357f35381b91485c1309c5090d4b41` |
| `ultnbalive2001-0.4.0.zip` | `fbbd70decb0eb75cf56d4c7d06dd143a1bd9d1067071e3c5f1b1722252709584` |
| `ultnbalive2001-0.4.0-debug.zip` | `82b293c38fd7b282515e6c0c7ea315ba1f4c6922b49e0dabe2b3acd420ca7f13` |

The installer carries the zip's seven files and writes them after the disc, so a fresh install needs only the installer.
To update an install, unzip `ultnbalive2001-0.4.0.zip` into the game folder and start `nbawin.exe`.

### The same in every game

- **Start-up movies and screens skipped by default** (EA Sports movie, intro movie, legal, logos, title); each has a setting to
  show it again (Enhancements, Start and Exit). The quit question is as before. A setting you had at its old default is reset
  to the new one when your settings are carried over.
- **Alt+Enter** switches between full screen and a window, and is remembered.
- **Display scaling:** the game is no longer blurred at 125%, 150% or 200%; a window is enlarged sharply to match.
- **The screen does not go to sleep** while the game is in front.
- **In the background the game is quiet** as well as stopped (`[core] PauseWhenAway=1`; 0 = as the original, the sound plays on).
- **Screenshots are PNG** (Page Down), `screenshots\ultnbalive2001_<date>.png`.
- **Safe start:** hold Shift as the game starts. That run only: the game as it shipped, in a window, with only the fixes it
  needs. A message says so; your settings file is not changed.
- **Logs in every build:** `logs\ultnbalive2001.log` with the version, Windows version, graphics card and driver, and the exit
  code, but no PC name, user name or folder paths (nor in any other log). Debug builds keep their session folders, now
  without the PC's name.
- **Saves backed up** before a new version first runs: `backup\<date> before 0.4.0\` in the game folder (saves, databases,
  profiles, configurations, settings). Never deleted by us. The installer does the same before writing over an install.
- **The version** is shown on the Enhancements screen.

### No launcher: start the game with `nbawin.exe`

- There is no `NBALive2001.exe` any more: our files are DLLs only, and the game is started with its own `nbawin.exe`
  (Explorer, a shortcut, Steam as a non-Steam game). Old shortcuts to `NBALive2001.exe` need to point at `nbawin.exe`.
- Our `dinput.dll` in the game folder starts our fixes before any of the game's code runs, and passes DirectInput on to
  Windows. It checks the exe and our other files as the launcher did. The disc's SafeDisc exe cannot be refused this way
  (Windows does not load our file with it; Windows 10 and 11 do not run it anyway, and the installer refuses it).
- New names: the core is `ultnbalive2001_core.dll`, the settings file `ultnbalive2001.ini` (made from
  `ultnbalive2001.ini.default`), the Debug loggers `ultnbalive2001_thrashlog.dll` and `ultnbalive2001_ddrawlog.dll`.
- **Your settings come with you.** On the first start, the settings you changed in `nba2001fix.ini` are carried over
  into `ultnbalive2001.ini`; everything else gets today's defaults. A later version adds its new settings, with their text,
  to your `ultnbalive2001.ini`.
- **Files you can delete** after the first start: `NBALive2001.exe`, `nba2001core.dll`, `nba2001fix.ini`,
  `nba2001fix.ini.default`, `thrashlog.dll`, `ddrawlog.dll`. Nothing is deleted for you. If the old `NBALive2001.exe` is
  started, the game says to use `nbawin.exe` and runs without the new fixes.
- Start-up arguments (such as `-window`) go in `[loader] Args=`. A restart from the game's menu starts `nbawin.exe` again.
- Wine and Proton: launch option `WINEDLLOVERRIDES="dinput,ddraw=n,b" %command%`.
- Saving settings: the new file is written whole beside the old one and only then takes its place, so a save that fails
  (a network share, seen on 9 Dec 2026 with build 0930) can no longer lose settings.

### New and changed files

| File | What changed |
|---|---|
| `dinput.dll` | New: starts our fixes from the game's own exe (the launcher's work) |
| `ultnbalive2001_core.dll` | Was `nba2001core.dll`. The Enhancements screen, the start-up and exit skips, saving settings, closing the window, start-up arguments, restart |
| `ddraw.dll` | Settings read again while the game runs; CRT resolution; closing the window |
| `ultnbalive2001.ini.default` | Was `nba2001fix.ini.default`. New settings (below); `[launcher]` is now `[loader]` |
| `ultnbalive2001-0.4.0-setup.exe` | Was `NBALive2001Setup.exe`. Carries the new file set; says to start `nbawin.exe`; backs up the saves of an install it writes over |
| `NBALive2001.exe` | Gone |

### In the game

- **Enhancements**: a screen of ours in the game's own look, in the list of the bottom bar's settings icon (under Configure
  Controller), in the menus and in a paused match. Four pages: Picture, 3D Graphics, Sound and Pads, Start and Exit. The right arrow keeps the changes, the
  left arrow leaves without them. During a match only what can change there is shown.
- Changes are saved to `ultnbalive2001.ini`; its comments and every other line stay as they were. Almost everything takes effect
  at once. Widescreen matches, mip maps, the sound buffer and the Windows key block need a restart: the game asks, and Yes
  starts it again.
- **CRT filter** (`[ddraw] CRT=off|standard|sharp|soft`; `auto` still works and means `standard`) and a new **CRT resolution**
  (`CRTResolution=ld|sd|hd|fullhd`): Low Definition (240 lines, a TV of the PS1's time), Standard Definition (480, PS2),
  High Definition (720) and Full HD (1080, good monitors). The lines are fitted to the screen so that all are equally thick.
  `Scaling=integer` now works with the CRT filter and gives the exact line count, with a black border where needed. The
  menus are drawn as Standard Definition when Low Definition is on. High Definition needs a screen of 1440 rows to show its lines,
  Full HD one of about 1900; smaller screens show only the mask.
- A pad's right stick button still switches the CRT filter, and the choice is now saved.

### Start-up and exit

- Each on its own (`[core]`), on by default: `SkipEaMovie`, `SkipIntroMovie`, `SkipLegal`, `SkipLogos`, `SkipTitle` (the three
  pictures stay only while the game loads, not five seconds). `SkipQuitQuestion` is off by default.
- Original-game fault fixed: Alt+F4 and closing from the taskbar did nothing. They now quit the game, a match included.

### Fixed during testing

- The settings changed in an older `nba2001fix.ini` were not carried over on the first start.
- Alt+Enter also pressed Enter in the game, which went on to the next screen.
- Alt+Enter to a window stretched the window's picture over the whole screen; the right Alt key did not work for it.
- The Enhancements button on the pause menus is gone: the bottom bar's settings list has it there too.

## Releases 4 and 5: even motion, display extras and graphics options (version 0.3.0, build 20261206.1100)

Status: finalised on 6 Dec 2026. Tested on two PCs: a desktop (3840x2160, 120 Hz, G-Sync) with the Debug
builds of every candidate and the Main build of candidate 11 (every setting run at least once, the final
checklist passed), and a Windows 11 handheld (1920x1080) with the Debug builds of candidates 12 and 13 (a
match at 60 frames a second with the defaults, the pad's CRT switch, quit and exit). The Main build of this
stamp was run on the desktop from a fresh install made by the installer from the disc's ISO (no issues). Not
tested on a PC: `MaxFps=120` on the handheld, an install from the disc in a drive.

| Package (in `Builds\Release 0.3.0 (20261206.1100)\`) | SHA-256 |
|---|---|
| `NBALive2001-0.3.0-Main.zip` | `66de8f1810725ba39fd7fd593f599caf3e0e7821305a622edcae943c3e5517df` |
| `NBALive2001-0.3.0-Debug.zip` | `1375ae1749cd1e2d47549802520095572cbbec99ab1892b55c2b283c4a84c6d6` |
| `NBALive2001Setup-0.3.0.zip` | `b468b50bdac37de6a939967a35ffb739f637beb8dd63b016aa9b3018968fd84a` |

The installer (build `Setup 0.3.0 (20261207.1000)`) carries the Main zip's seven files and writes them into
the game folder after the disc: a fresh install needs no zip. Tested on a PC: an install from the real
disc's ISO onto a network drive, and the game started and played from it.

### New and changed files

| File | What changed |
|---|---|
| `ddraw.dll` | Everything under "Display" and "Graphics options" below |
| `nba2001core.dll` | Widescreen, distance detail, the step lock, the frame record; the pad's CRT switch |
| `CRT-SHADERS-LICENSE.txt` | New. The MIT licence of the CRT filter's shaders. Copy it into the game folder with the other files |
| `nba2001fix.ini.default` | New settings in `[core]` and `[ddraw]` |
| `NBALive2001.exe`, `SDL3.dll`, `SDL3-LICENSE.txt` | No change in what they do |
| `NBALive2001Setup.exe` | Carries our release files and writes them after the disc (each checked by SHA-256; `nba2001fix.ini` is never written). Its Browse buttons open Windows' Explorer-style boxes (every drive Explorer shows, mapped network drives included; a path can be typed). The disc can also be an image file: an `.iso`, or a `.cue` with its `.bin` (also raw `.img`/`.bin`), read directly with no mounting |

### Motion (Release 4)

- `[core] StepLock=1` (default): in play every frame moves the game on by exactly one step, for even
  motion. The original takes none, one or two steps a frame as its clock's ticks fall. `0` = as 0.2.0.
- `[core] CardFix=1` (default): above 60 frames a second the animated card between plays keeps its speed.
  Original-game fault: its animation drops parts of a sixtieth of a second, so at 120 it ran at about half
  speed and stuttered. `0` = original.
- `[core] TimerFix=1` (off): the game's 1/120 s clock driven from the performance counter.
- Debug build: `FrameLog=1` writes a record of every frame to `logs\<session>\frames.csv`
  (`src/tools/framelog.py` reads it); with it Ctrl+F9 goes round the pacing modes and Ctrl+F10 switches
  `MaxFps` between 60 and 120.

### Display (Release 5)

- **Widescreen matches**, on by default (`[core] Widescreen=1`): on a screen wider than 4:3 the match view is
  widened at the sides (same height, nothing stretched). The menus and the front end stay 4:3 in the middle. The Instant Replay screen's controls sit at the left edge and its clocks
  at the right. `0` = 4:3 with black bars, as 0.2.0.
- **Where the overlays sit in a wide match** (`[core] WideOverlays=screen|4:3`, `screen` by default): the
  score, clocks and stat boxes are laid out for the whole picture, so what sits at an edge sits at the
  screen's edge; `4:3` keeps them in their original places in the middle. The "Live from" screen keeps its banner in the middle either way.
- **Distance detail**, full by default (`[core] DistanceDetail=full|auto|original`): every player, bench
  player and referee keeps full detail at any distance.
- **The camera-cut card at full resolution** (`[ddraw] FullResHeld=1`, default): the picture the game freezes
  at a camera cut is kept at the drawn resolution, not the game's 256x256. Pause and replay hold no frame in
  this game, so nothing changes there.
- **The 3D follows the game's resolution menu**: a size chosen there is the size the 3D is drawn at, scaled to
  the screen. 640x480, the setting of every existing install, means "the screen's size", as 0.2.0.
- **The game's Gamma slider works** (Detail Settings): its ramp is applied to the whole picture, menus and
  movies included. Original-game setting that did nothing with our 0.1.0 and 0.2.0.
- **Mip levels** (`[ddraw] MipMaps=1`, default): the game's smaller texture copies are used for far surfaces,
  as the game asks. Fix: 0.1.0 and 0.2.0 left them out, so far textures shimmered. `0` = as 0.2.0.
- **2D scaling** (`[ddraw] Scaling=standard|sharp|integer`, standard by default): how the menus and other 2D
  art are enlarged. Movies stay smooth in every mode.
- **CRT filter** (`[ddraw] CRT=off|auto|sharp|soft`, off by default): the picture as the game's own 480 lines
  on a simulated CRT. A pad's right stick button switches off and auto while the game runs (not kept for the
  next start).

### Graphics options

- `Anisotropy=16` and `Trilinear=1`, both on by default: texture filtering (`Anisotropy=0|2|4|8|16`).
- `Msaa=4`, on by default: smoother edges (`0|2|4|8`); the game's own reads of the picture get the finished
  one. Holds 60 on the handheld tested; on a slower PC set `Msaa=0`.
- The rest are off until set:
- `RenderScale=50..400`: the 3D drawn larger or smaller than its size and scaled.
- `DepthBits=32`: a finer depth buffer; the shadows stay whole.
- `Fxaa=1`, `Sharpen=1..100`, `Deband=1`: on the 3D of a match, before the score and menus are drawn.

### Fixed in release candidate 2 (found in the first PC run of candidate 1)

- Widescreen: the cameras did not follow the play far enough to the right.
- Widescreen: a shot clock digit or a line of text could be drawn beside its box.
- Widescreen: the EA Sports logo of the "Live from" screen is at the picture's own corner.
- Screenshots (Page Down) no longer hold the game up for over a second at 3840x2160.

### Fixed in the later candidates (found in the PC runs)

- With `Scaling=sharp` or `integer`, the edges of 2D art that 3D had touched (the heads on the starting
  line-ups) kept dots of the 3D's colours.
- `Widescreen=0` still gave a wide match when a wide size had been chosen in the game's resolution menu: the
  game's setting is now always kept 4:3, and widescreen widens it or not.
- In a window (`FullScreen=0`) a match showed its top left corner enlarged.
- A match ran at about 50 frames a second on the handheld, with a jerk when it caught up: the wrapper threw
  away its whole vertex buffers for every draw. It now fills them one draw after another.

### Known limits of 0.3.0

- `Fxaa`, `Sharpen` and `Deband` do not act on the Instant Replay screen.
- In a window (`FullScreen=0`) the window has the size set in the game's resolution menu (a match is wide
  with `Widescreen=1`, in the screen's shape), starts in the middle of the screen and is moved by its title
  bar. It cannot be resized, and has no close button (leave through the game's menu).
- Debug keys in the Debug build: Ctrl+F7 CRT off and auto, Ctrl+F8 the three passes off and on, Ctrl+F9 and
  Ctrl+F10 as above.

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
