/* What the template installer (src/installer, from ulttemplate) knows about NBA Live 2001. Names, sizes and hashes
   only: no game data. Project doc nba2001-install-and-registry.md, section 4; 0.4.0's own installer had the same
   lists. */
#pragma once
#include "install.h"

namespace game {
constexpr wchar_t kTitle[]   = L"NBA Live 2001";
constexpr wchar_t kStart[]   = L"nbawin.exe";               /* Play: the NLSC exe, which loads our dinput.dll */
/* The disc's nbawin.exe is SafeDisc and never installed, so the disc is known by the game's renderer, the same
   file in both pressings (110,592 bytes); its presence also marks a game folder. */
constexpr wchar_t kExe[]     = L"dx7z.dll";

inline const std::vector<const wchar_t *> kRoots = { L"" };

inline const std::vector<Known> kVersions = {
    { 110592, "29bb5a1b448d23cfecef1250f21bf8e786c52e19cc91d236d63dfd29f8a6e297", L"NBA Live 2001 PC disc" },
};
constexpr wchar_t kWrongVersion[] = L"This is not the NBA Live 2001 PC disc (its dx7z.dll is not the one the game shipped with).";

/* copied, and nothing else: empty = everything on the source but kSkip */
inline const std::vector<const wchar_t *> kOnly = {};
/* must be on the source, so a part copy of the disc is refused before anything is written: 0.4.0's disc marks,
   less setup\setup.inx (skipped) */
/* 10 Dec 2026 (0.4.1 RC1 test 3, a copy without art\ installed): one file from every game folder too, each on
   both pressings, so a copy with a folder left out is refused before anything is written */
inline const std::vector<const wchar_t *> kNeeded = { L"cscripts\\xpaths.cfg", L"dx7z.dll", L"db\\origdb\\PLAYERS.DBF",
    L"anims\\mcpaitr.bin", L"art\\datagrid\\xaag.gcd", L"built\\columns.viv", L"configs\\aftershock.fec",
    L"ditties\\xcharge.asf", L"movies\\eas_bbav.mad", L"music\\xmsong1.asf", L"scripts\\cutoff.tes",
    L"sfxbanks\\xamb1.tbl", L"speech\\arena\\english\\xarn.bn" };

/* the disc-only items: setup, DirectX, support, the AutoRun menu and its art (the owner's choice, 4 Dec 2026), the
   uninstaller, SafeDisc and the disc's SafeDisc nbawin.exe, and the later pressing's CD menu, data and manual */
inline const std::vector<const wchar_t *> kSkip = {
    L"setup\\", L"DirectX\\", L"Support\\", L"autorun\\", L"ndat\\", L"eDocs\\",
    L"nbawin.exe", L"AutoRun.exe", L"AUTORUN.INF", L"nba_uninst.exe", L"nbawin.ico", L"secdrv.sys", L"drvmgt.dll",
    L"automenu.exe", L"automenu.apm", L"automenu.ico",
    L"00000001.TMP", L"00000002.TMP", L"00000409.016", L"00000409.256", L"00001009.016", L"00001009.256",   /* SafeDisc */
};
/* the player's own files: saves, rosters and profiles, controller set-ups, the game's own settings, ours */
inline const std::vector<const wchar_t *> kKeep = {
    L"saves\\", L"db\\curdb\\", L"db\\workdb\\", L"db\\profiles\\", L"configs\\", L"userfaces\\",
    L"cscripts\\current.cfg", L"cscripts\\camera.cfg", L"cscripts\\details.cfg", L"built\\settings.dat",
    L"ultnbalive2001.ini", L"nba2001fix.ini",
};
/* empty on the disc, or used by the game */
inline const std::vector<const wchar_t *> kMakeDirs = {
    L"media", L"saves", L"userfaces", L"db", L"db\\curdb", L"db\\dbtemp", L"db\\temp", L"db\\profiles", L"db\\workdb",
    L"stat", L"stat\\player", L"stat\\team", L"stat\\user", L"logs",
};
/* nothing after_copy makes */
inline const std::vector<const wchar_t *> kMade = {};

/* none: our files of older versions (NBALive2001.exe, nba2001core.dll, the old loggers) are left where they are, as
   0.4.0 decided; the player may delete them (planning, 9 Dec 2026) */
inline const std::vector<const wchar_t *> kRetired = {};

/* the NBA Live Series Center "Windows 10 Fix" nbawin.exe: the only exe these fixes support */
inline const std::vector<Extra> kExtras = {
    { L"NBA Live Series Center \"Windows 10 Fix\" nbawin.exe:", L"nbawin.exe", L"nbawin.exe", true,
      { 3575808, "9ed40d69e9a75576f69c968714096fdcca81cd0ad4afe5d74bfc8dbfd175f7b9", L"the NBA Live Series Center Windows 10 Fix nbawin.exe" } },
};

constexpr bool kCdMusic = false;                            /* the music is in files on the disc */
constexpr wchar_t kMusicDir[] = L"Music";

bool after_copy(Context &c, std::wstring &err);
}

/* Release 8.1 and 8.3: the PS2 movies and the PS2 3D crowd, made from the player's own NBA Live 2001 PS2 disc (USA, SLUS-201.02), its folder, an
   .iso, a .cue with its .bin, or a raw .bin, .img or .mdf (the template's second source, ULT_SECOND_SOURCE). Optional;
   also with "Update our files only", or /update /dest <folder> /source2 <disc> for a re-run. game.cpp */
#define ULT_SECOND_SOURCE 1
namespace game {
constexpr wchar_t kSecondName[] = L"PS2 movies and crowd";
constexpr wchar_t kSecondLabel[] = L"Optional, the PS2 movies and 3D crowd (49 MB): your NBA Live 2001 PS2 disc (USA), a folder or an image:";
inline const std::vector<const wchar_t *> kSecondMade = { L"ps2movies\\ps2movies.ini", L"ps2movies\\intro.m2v", L"ps2movies\\intro.wav",
    L"ps2movies\\ealogo.m2v", L"ps2movies\\ealogo.wav", L"ps2crowd\\ps2crowd.bin" };
bool second_check(Disc &d, Context &c, std::wstring &err);
bool second_make(Disc &d, Context &c, std::wstring &err);
}
