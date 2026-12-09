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

## Installer (installer/installer.cpp, ultnbalive2001-<version>-setup.exe)

A full portable install from the user's disc, as set out in `nba2001-install-and-registry.md` section 4.

- **Disc check:** the source (drive, mounted ISO or copied disc folder) must hold `cscripts\xpaths.cfg`, `dx7z.dll`,
  `setup\setup.inx` and `db\origdb\PLAYERS.DBF`. With no source given, the first CD/DVD drive holding them is used
  (a mounted ISO is a CD/DVD drive).
- **What is copied:** every folder and file on the disc except the disc-only ones, which is the original setup's
  Custom set with all components (Program Files, art, front end art, high res textures, animations, ditties, sound
  FX, music, speech, movies, Castanet). Skipped at the disc root: folders `setup`, `DirectX`, `Support`; files
  `nbawin.exe` (SafeDisc), `AutoRun.exe`, `AUTORUN.INF`, `nba_uninst.exe`, `nbawin.ico`, `secdrv.sys`, `drvmgt.dll`,
  and the eight-digit `.TMP`, `.016` and `.256` files (SafeDisc and setup bitmaps). Our own copy loop (1 MB
  buffer) keeps file times, clears the disc's read-only flag, checks each file's size and deletes a partial copy.
- **Folders made:** `media`, `saves`, `userfaces`, `db\curdb`, `db\dbtemp`, `db\temp`, `db\profiles`, `db\workdb`,
  `stat\player`, `stat\team`, `stat\user`, `logs`. The game sends any of its 47 virtual-path folders that does not
  exist locally to `<Installed From>` (the disc), so every folder must exist. `xpaths.cfg` names `.\db\temp` for
  `dbtemp` while the disc has `db\dbtemp`: both are made until a run-time log shows which is used.
- **nbawin.exe:** identified by size and SHA-256 (`nba2001_exe.h`). The NLSC exe is copied in and checked again.
  The retail SafeDisc exe (`d3a5e92c...`, 4,332,730 bytes) and the cracked copy (`681bfb07...`, 4,338,328 bytes,
  the retail exe with a third-party SafeDisc injector added) are refused with an explanation; anything else is
  refused as unknown.
- **Not done:** registry, DirectX, 3DSetup, EA registration, Matchup, shortcuts, uninstaller entry. The core
  (later) answers the game's registry reads, with `Installed From` = the game folder.
- **Space:** total size plus 16 MB, checked with GetDiskFreeSpaceExA (looked up at run time) or GetDiskFreeSpaceA.
- **Log:** `<install>\logs\install.log`: paths, exe size and hash, every skipped disc-only item, totals, errors.
- **Command line:** `/source= /target= /exe= /quiet /overwrite` (values may be quoted). `/quiet` needs all three
  paths, refuses a folder that already holds `nbawin.exe` unless `/overwrite`, and returns 0 done, 1 bad
  arguments, 2 not the disc, 3 exe refused, 4 target problem, 5 copy failed, 6 not enough space.
- **Window:** three fields with Browse buttons (SHBrowseForFolderA, GetOpenFileNameA), a progress bar by bytes,
  the current file, Install and Cancel. The copy runs on a worker thread; Cancel stops after the current block and
  deletes the partial file. Copying over an existing install asks first (saves and settings are not on the disc,
  so they are kept). A manifest gives common controls 6 and DPI awareness on current Windows; Windows 98 ignores it.
- **Imports:** COMCTL32 (InitCommonControls), COMDLG32 (GetOpenFileNameA), GDI32, KERNEL32, msvcrt, SHELL32
  (SHBrowseForFolderA, SHGetMalloc, SHGetPathFromIDListA), USER32. All Windows 95/98 functions.

## Tests (tests/)

- `tests/mockdisc.py`: builds a mock disc (the disc's file names, dummy contents, no EA files) from a directory
  listing of the user's own disc copy or install. The listings stay on the user's machine.
- `tests/installer_test.sh`: the installer's checks in Wine on mock discs of both pressings: file set, sizes,
  the 12 folders, refusals, spaces in the path, cancel from the window and a second run (28 checks).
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
  and which pad has the player.
- `ddraw/ddraw.cpp` (ddraw.dll): our DirectDraw 7 / Direct3D 7 on Direct3D 11:
  the interfaces, surfaces and device. `ddraw/d3d11_render.inc`: the Direct3D 11 renderer (render target,
  triangles, textures, the 2D layer for locked pixels, read-back, shaders compiled at start). `tools/gen_ddraw_stubs.py` makes `ddraw/ddraw_stubs.inc` from
  `ddraw_log/ddraw_ifaces.txt`: a stub per method that logs its first call until the method is written.
- `kit/` (do not edit here): the shared ult kit from the ulttemplate project, updated by `tools/ult/kit_update.sh`; built into the
  core and the wrapper (`build.sh`). `common/nba2001_kit.h` joins it to our code: settings through `kit::get`/`set`, the safe
  start's values (`kSafe`), log lines without names or paths.
- `common/ultnbalive2001.ini.default`: the settings file as shipped. `common/nba2001_file.h`: a settings file written
  whole beside the old one, which then takes its place.
