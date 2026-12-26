# NBA Live 2001 PC: rebuild source

Plan and findings: project docs `nba2001-scope.md`, `nba2001-reference-exe.md`, `nba2001-dx7z-findings.md`
and `nba2001-install-and-registry.md`. The method, the build and the C++ rules come from ultnbalive98 0.7.19
and ultnbalive99 0.1.0 (their `src/README.md` has the history of each part).

Reference exe: the NBA Live Series Center "Windows 10 Fix" `nbawin.exe`, 3,575,808 bytes, SHA-256
`9ed40d69...bd175f7b9`, PE timestamp 0x3A748CD2 (28 Jan 2001): the retail build with SafeDisc removed and
EA's own CD check still in it. There is no official EA patch. Every address in these notes refers to that file.

## C++ rules (from ultnbalive98 0.7.15)

The release code is C++ compiled with mingw-w64 g++ (i686, `g++-mingw-w64-i686`, the win32 thread model), in a
restricted subset so the files stay msvcrt-only and keep the Windows 98 path open:
- `-std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics`, `-static-libgcc`. No `std::thread`, no
  iostreams, little or no STL. The built files must not need libstdc++-6.dll, libgcc_s or libwinpthread-1.dll.
- **Imports must not grow** between releases, and no post-Windows-98 function becomes a static import (look newer
  APIs up at run time). **Exports must not change.** Compare both tables against the last release after every change.
- Each source file includes `common/nba2001_cxx.h` first. A part not yet converted (below) puts its own code
  between `NBA2001_C_BEGIN` and `NBA2001_C_END` (`extern "C"`).
- ANSI file APIs (`...A`), as the game itself uses.

**C++ style, level 1 (Release 3, decided 5 Dec 2026):** classes and member functions, wrappers that close
handles, files and COM objects on their own, namespaces (`nba2001::<part>`), `constexpr` for constants and
tables, small containers of our own (`common/nba2001_types.h`: `Handle`, `FindHandle`, `CFile`, `ComRef`,
`Array`, `CriticalSection` with `Lock`; `common/nba2001_log.h`: `BufferedLog`, the loggers' log file;
`common/nba2001_runtime.h`: `Stopwatch`, `LineLog`, `IniSection`, `ImportTable`, shared by the core and the wrapper). Still no exceptions, no RTTI, msvcrt only, Windows 98 imports only; so no `new` or `delete`, nothing
virtual, no STL. `extern "C"` only at exports and at names called from outside (a `.def` file, inline
assembly, the C runtime). Two things to know:
- A DLL's global objects have no constructors: they are all zero until `DllMain` calls their `init()` or
  `start()`, so nothing depends on the C runtime having run constructors first.
- The core (`ultnbalive2001_core.dll`) has no `.def` file, so the linker exports every global name in it (the 19 names its
  assembly uses). A class with a function that is not folded into its callers adds its C++ names to the
  export table: the core's own classes and `nba2001::Sha256` are in unnamed namespaces for that reason.
- Check a new import before using a new Windows function: the tables are compared with 0.1.0, not only
  checked for Windows 98.
- A `static` buffer inside an inline (in-class) member function is written into the file as initialised data.
  Large buffers go at namespace scope (`static`), where they cost nothing in the file.
- Converted part by part, each with the same import and export tables as 0.1.0 (`tools/tables.sh -d <0.1.0
  files> <new files>`) and its tests passed: installer, launcher, the two loggers, the core and the wrapper: all done. The wrapper's
  COM objects stay in their C form (level 2 not chosen).

Shared pieces: `common/nba2001_build.h` (version and build name), `common/version.rc.in` (version resource),
`common/nba2001_types.h` (the level 1 helpers), `common/nba2001_sha256.h` (our own SHA-256, from 99's launcher:
`nba2001::Sha256`), `common/nba2001_exe.h` (the known nbawin.exe files by size and hash: `nba2001::exe`).
`tools/tables.sh` prints or compares the import and export tables of built files.

## Installer (installer/, installer_game/, ultnbalive2001-<version>-setup.exe)

From 0.4.1 the template's installer (`ulttemplate` `src/installer` at `e4f10ce`, copied unchanged into `installer/`;
`third_party/dr_flac.h` and `tools/build_flac.sh` with it). From 0.5.0 at `ulttemplate` branch `second-source`
(`2453103`): the optional second source. Only `installer_game/` (`game.h`, `game.cpp`, `ps2crowd.h`, `ps2crowd.cpp`) is ours: the game's lists, as
set out in `nba2001-install-and-registry.md` section 4, and the PS2 movies step (`ULT_SECOND_SOURCE`: `SYSTEM.CNF`,
the two MPC files' SHA-256, the MPC chunks to `.m2v`, EA ADPCM R1 to a 48 kHz `.wav`, every output checked by
SHA-256, `ps2movies.ini` last).

- **Disc:** a drive, a folder, or an image file read directly (`.iso`, `.cue` with its `.bin`, raw `.img`/`.bin`). The
  disc is known by `dx7z.dll` (the game's renderer, the same file in both pressings, size and SHA-256): the disc's
  `nbawin.exe` is SafeDisc and never installed.
- **Not copied:** `setup`, `DirectX`, `Support`, `autorun`, the later pressing's `ndat`, `eDocs` and `automenu.*`; the
  disc's `nbawin.exe`, `AutoRun.exe`, `AUTORUN.INF`, `nba_uninst.exe`, `nbawin.ico`, the SafeDisc files and the
  eight-digit `.TMP`, `.016` and `.256` files.
- **Folders made:** `media`, `saves`, `userfaces`, `db\curdb`, `db\dbtemp`, `db\temp`, `db\profiles`, `db\workdb`,
  `stat\player`, `stat\team`, `stat\user`, `logs`.
- **nbawin.exe:** the NLSC "Windows 10 Fix" exe is a required extra, checked by size and SHA-256 (3,575,808 bytes,
  `9ed40d69...`). Any other exe is refused.
- **The player's files** (saves, rosters, profiles, controller set-ups, the game's `.cfg` and `settings.dat`, our
  settings and `nba2001fix.ini`) are never replaced and are backed up before an update or repair (the kit).
- **Repair** (run on an install): mends missing or damaged game files. **Update** (`/update`): our files only.
  Our files of older versions (`NBALive2001.exe`, `nba2001core.dll`, the old loggers) are left where they are, as in
  0.4.0. A part copy of the disc is refused before anything is written (`cscripts\xpaths.cfg`, `dx7z.dll` and
  `db\origdb\PLAYERS.DBF` must be there), and a first install that fails or is stopped is removed again.
- **Window:** Play starts `nbawin.exe`; a Program Files folder is refused with a reason; sharp at any display scaling.
- **Command line:** `/source <disc> /dest <folder> /extra1 <nbawin.exe> [/update] [/silent]`. `/silent` returns 0 done,
  1 bad arguments, 2 not the disc, 3 exe refused, 4 folder problem, 5 copy failed, 6 not enough space, 8 cancelled.
- **Log:** `<install>\logs\install.log`, with no folder names in it.
- **Not done:** registry (the core answers the game's reads), DirectX, 3DSetup, shortcuts, uninstaller entry.
- Third-party: libFLAC (BSD) and dr_flac (public domain or MIT-0), for the template's CD music rip (not used by this
  game): `third_party/THIRD-PARTY-NOTICES.md`.

## Tests (tests/)

- `tests/mockdisc.py`: builds a mock disc (the disc's file names, dummy contents, no EA files) from a directory
  listing of the user's own disc copy or install. The listings stay on the user's machine.
- `tests/installer_test.sh`: the installer's checks in Wine on mock discs of both pressings: file set, sizes,
  the 12 folders, images, refusals, a folder holding other files, repair, update and the backup (0.4.1).
  `installer_test.sh <work> <NLSC nbawin.exe> <early.json> <late.json> <dx7z.dll>`: the user's own files stay local.
- `tests/harness.sh`: the Wine harness driver for the game itself (set-up in its header): registry in the Wine
  prefix until the core exists, loggers into the harness copy, start, keys, clicks, screenshots.

## Spike and Debug tools (build.sh spike)

Never part of a release.

- `ddraw_log/` (ddraw.dll): DirectX 7 call logger. A proxy in the game folder that loads the real ddraw and
  follows the interfaces it hands out by patching their vtables with generated thunks
  (`tools/gen_ddraw_thunks.py` from `ddraw_log/ddraw_ifaces.txt`: IDirectDraw, 2, 4 and 7, IDirectDrawSurface7,
  IDirect3D3 and 7, IDirect3DDevice7, IDirect3DVertexBuffer7, clipper, palette; 248 methods). Logs set-up calls
  in full, the first 40 calls of every other method, the first use of each render state, texture stage state and
  draw call shape, a line per second, and a summary file rewritten every ten seconds.
- `thrash_log/` (ultnbalive2001_thrashlog.dll): THRASH call logger from ultnbalive99, for dx7z.dll's 45 exports
  (`tools/gen_thrash_thunks.py` from `thrash_log/thrash_exports.txt`).

## Release 2 files (build.sh main, build.sh debug)

- `loader/loader.cpp` (dinput.dll, 0.4.0; the launcher before it): nbawin.exe imports DINPUT.dll, so Windows loads
  this from the game folder with the exe. `DllMain` puts a jump at the exe's entry point; the stub runs once every import
  is loaded, waits for an old game after a restart, makes or adds to `ultnbalive2001.ini` (`loader/settings.inc`,
  tested by `tests/settings_test.cpp`), checks the exe by size and SHA-256 (`common/nba2001_exe.h`) and the version line
  of our other files, loads the core, puts the entry point back and goes on. Its exports pass to Windows' own
  dinput.dll, loaded by full path at the first call. `[loader] Quiet=1` logs messages instead of showing them (test
  harness); Debug `TestExe=2|3|4` treats the exe as the disc's, the cracked or an unknown one. Exit codes: 1 our
  files are not complete, 2 exe refused, 3 file versions do not match.
- `ultnbalive2001_ddrawlog.dll` (Debug): `src/ddraw_log` built a second time. `[ddraw] CallLog=1` makes our `ddraw.dll` pass
  its entry points through it; it calls back into the wrapper through the `NBA2001_` exports (`ddraw/ddraw.def`).
- `core/nba2001core.cpp` (ultnbalive2001_core.dll): virtual registry for the exe and 3DSetup.dll (the game's CD check
  passes on it), `ThrashLog`, `LogFileOpens`, logs per start (`logs\<session>\`, helpers in
  `common/nba2001_build.h`).
- `core/sdl3.inc`: SDL3 loaded at run time with our own declarations (sound, game pads, the test pad).
  `core/sound_sdl.inc`: the stand-in DirectSound that feeds an SDL3 audio stream (`[sound]`).
  `core/pads_sdl.inc`: up to four SDL3 game pads as stand-in DirectInput joysticks (`[pads]`); the Debug
  build's `TestPad=<file>` drives an SDL virtual pad from a file ("<SDL button mask, hex> <x> <y>").
  `core/rumble_events.inc`: the six match events that will rumble, hooked at the game's event dispatcher,
  and which pad has the player. `gamecontrollerdb.txt` (pinned, `third_party/`) is added to SDL's mappings at start when
  `[pads] ControllerDb=1`. Debug `[sound] MixRate` and `MixDump=<seconds>` (spike S6.5, check 35).
  `core/movies.inc` (0.5.0): the PS2 movies. A jump at the MAD player 0x6140D0 (the game's own set-up, skip test and
  tidy-up around it), the start-up check of `ps2movies\`, the picture through the wrapper's movie entry
  (`common/nba2001_link.h`), the sound on a logical SDL3 device of its own, the pictures on the sound's clock.
  `core/mpeg2dec.cpp` (built with `-msse2 -mfpmath=sse`): our MPEG-2 decoder for the subset the two movies use;
  `tests/mpeg2dec_test.cpp` compares it with reference frames made in the workspace.
- `ddraw/ddraw.cpp` (ddraw.dll): our DirectDraw 7 / Direct3D 7 on Direct3D 11:
  the interfaces, surfaces and device. `ddraw/d3d11_render.inc`: the Direct3D 11 renderer (render target,
  triangles, textures, the 2D layer for locked pixels, read-back, shaders compiled at start; from 0.4.1 `HudScale` on
  the overlay layers the core names, `VSync` and `VariableRefresh` on the flip-model swap chain, `Look16` in the
  main shader with the `ps_vfilter` pass for the Voodoo 2 and 3 output filters). `tools/gen_ddraw_stubs.py` makes `ddraw/ddraw_stubs.inc` from
  `ddraw_log/ddraw_ifaces.txt`: a stub per method that logs its first call until the method is written.
- `kit/` (do not edit here): the shared ult kit from the ulttemplate project, updated by `tools/ult/kit_update.sh`; built into the
  core and the wrapper (`build.sh`). `common/nba2001_kit.h` joins it to our code: settings through `kit::get`/`set`, the safe
  start's values (`kSafe`), log lines without names or paths.
- `common/ultnbalive2001.ini.default`: the settings file as shipped. `common/nba2001_file.h`: a settings file written
  whole beside the old one, which then takes its place.
