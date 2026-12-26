/*
 * The shared ult kit (src/kit, kept in the ulttemplate project) in the core and the wrapper. Both need Windows 10 or 11
 * (Direct3D 11), so the kit may go in them; the loader (dinput.dll) keeps to Windows 98 and has its own small parts.
 * Included by nba2001_runtime.h when NBA2001_KIT is defined (build.sh), before its classes.
 *   - settings: ultnbalive2001.ini through kit::get and kit::set, opened once per DLL. A safe start (Shift held at
 *     start-up, the loader sets NBA2001_SAFE) reads the values in kSafe instead of the file, for that run only.
 *     The file is made here as in the loader (settings.inc), changed settings of nba2001fix.ini carried over: the
 *     wrapper loads with the exe, before the loader's start, and the kit alone would make it from the default only
 *     (RC7 on a test PC, 9 Dec 2026).
 *   - logs: every line written by our session logs has the PC name, user name and folder paths taken out, unless
 *     ult-test.txt is in the game folder (our test packages).
 */
#ifndef NBA2001_KIT_H
#define NBA2001_KIT_H
#include "kit.h"
#include <string.h>
#include <stdlib.h>
#include "nba2001_file.h"

namespace nba2001 {
namespace {

#include "../loader/settings.inc"

/* Standard 37, safe start: the game as it shipped, in a window, with the fixes that let it run at all. Settings not
   listed keep their file's value: the compatibility fixes, SDL3 sound and pads, logs, keys. */
const kit::Value kSafe[] = {
    { "core", "TimerFix", "0" }, { "core", "StepLock", "0" }, { "core", "CardFix", "0" }, { "core", "Widescreen", "0" },
    { "core", "WideOverlays", "4:3" }, { "core", "DistanceDetail", "original" }, { "core", "SkipEaMovie", "0" },
    { "core", "SkipIntroMovie", "0" }, { "core", "SkipLegal", "0" }, { "core", "SkipLogos", "0" }, { "core", "SkipTitle", "0" },
    { "core", "SkipQuitQuestion", "0" }, { "core", "PauseWhenAway", "0" },
    { "pads", "Rumble", "0" }, { "pads", "Extras", "0" }, { "crowd", "Ps2Crowd", "0" },
    { "ddraw", "FullScreen", "0" }, { "ddraw", "Trilinear", "0" }, { "ddraw", "Anisotropy", "0" }, { "ddraw", "Msaa", "0" },
    { "ddraw", "RenderScale", "100" }, { "ddraw", "CRT", "off" }, { "ddraw", "Scaling", "standard" }, { "ddraw", "FullResHeld", "0" },
    { "ddraw", "DepthBits", "16" }, { "ddraw", "Fxaa", "0" }, { "ddraw", "Sharpen", "0" }, { "ddraw", "Deband", "0" },
    { "ddraw", "MaxFps", "60" }, { "ddraw", "ShowFps", "0" },
};

inline std::wstring kit_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_ACP, 0, s, -1, &w[0], n);
    return w;
}
/* the game folder without its last backslash, as the kit wants it */
inline std::wstring kit_dir(const char *game_dir)
{
    std::wstring w = kit_wide(game_dir);
    if (!w.empty() && w.back() == L'\\') w.pop_back();
    return w;
}
inline bool kit_safe_start() { char v[4]; DWORD n = GetEnvironmentVariableA("NBA2001_SAFE", v, sizeof v); return n == 1 && v[0] == '1'; }

/* once per DLL, before the first setting is read */
inline void kit_settings(const char *game_dir)
{
    static bool open;
    if (open) return;
    open = true;
    char ini[MAX_PATH], said[200];
    _snprintf(ini, sizeof ini, "%sultnbalive2001.ini", game_dir); ini[sizeof ini - 1] = 0;
    if (GetFileAttributesA(ini) == INVALID_FILE_ATTRIBUTES) {
        settings_make(game_dir, said, sizeof said);                                    /* a safe start too */
        SetEnvironmentVariableA("NBA2001_SETTINGS", said);                             /* for the loader's log */
    }
    kit::settings_open(kit_dir(game_dir), L"ultnbalive2001", kit_safe_start(), std::vector<kit::Value>(kSafe, kSafe + sizeof kSafe / sizeof kSafe[0]));
}

/* our test packages carry ult-test.txt: their logs keep names and paths */
inline bool kit_test_pc(const char *game_dir)
{
    char p[MAX_PATH];
    _snprintf(p, sizeof p, "%sult-test.txt", game_dir); p[sizeof p - 1] = 0;
    return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
}
/* a session log line with the personal details taken out, in place */
inline void kit_redact(const char *game_dir, char *line, int cap)
{
    std::string s = kit::redact(line, kit_dir(game_dir));
    _snprintf(line, (size_t)cap, "%s", s.c_str()); line[cap - 1] = 0;
}

}  /* unnamed namespace */
}  /* namespace nba2001 */
#endif
