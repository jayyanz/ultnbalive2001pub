/*
 * dinput.dll in the game folder: starts our code inside nbawin.exe. There is no launcher (0.4.0).
 *
 * nbawin.exe imports one function from DINPUT.dll (DirectInputCreateA), so Windows loads this file with the exe,
 * from the game folder. DllMain only points the exe's entry point at entry_stub; Windows then loads the rest of
 * the exe's imports, and the stub runs, outside the loader lock and before any of the game's own code:
 *   - after a restart from the game's menu: waits for the game that closed
 *   - the old launcher (NBALive2001.exe, up to 0.4.0's first builds) has loaded its nba2001core.dll: a message, and
 *     nothing else, so the game never runs with two cores
 *   - the settings file (settings.inc)
 *   - the exe check (size and SHA-256, common/nba2001_exe.h): the disc's SafeDisc exe and the known cracked copy are
 *     refused (see late_check); any other exe but the NBA Live Series Center "Windows 10 Fix" one gets a question, and the general
 *     fixes only
 *   - the version line of our other files
 *   - ultnbalive2001_core.dll is loaded, which does everything else
 * Then the exe's entry point is put back as it was and runs.
 *
 * In any other program (the game folder's other exes), or loaded later on, this is only a way to Windows' own
 * dinput.dll, loaded by its full path when the first of the functions is called.
 *
 * Settings, ultnbalive2001.ini, [loader]: Log=0/1 (logs\<session>\loader.log, default on in the Debug build), Args=
 * (read by the core), Quiet=1 (test harness: messages are logged, not shown; a question is answered no).
 * Exit codes: 1 our files are not complete, 2 exe refused, 3 versions differ.
 * Windows 98 functions only.
 */
#define WIN32_LEAN_AND_MEAN
#include "nba2001_cxx.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nba2001_build.h"
#include "nba2001_types.h"
#include "nba2001_sha256.h"
#include "nba2001_exe.h"
#include "nba2001_runtime.h"
#include "nba2001_file.h"

namespace nba2001 {
namespace {

const char *strstr_i(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (; *hay; hay++) if (!_strnicmp(hay, needle, n)) return hay;
    return NULL;
}

constexpr char kTitle[] = "NBA Live 2001 fixes";
Stopwatch g_time;
LineLog g_log;
char g_dir[MAX_PATH], g_exe[MAX_PATH];
bool g_quiet, g_safe;
HMODULE g_self, g_windows;

/* standard 10: no folder paths in a public log (the kit's redact is for Windows 10 and up; the loader's paths are only
   these two folders). Our test packages carry ult-test.txt and keep them. */
char g_sys[MAX_PATH];
void replace_all(char *line, int cap, const char *what, const char *with)
{
    size_t n = strlen(what);
    char *p;
    if (n < 4) return;
    for (p = line; (p = (char *)(uintptr_t)strstr_i(p, what)); ) {
        size_t rest = strlen(p + n), w = strlen(with);
        if ((size_t)(p - line) + w + rest + 1 > (size_t)cap) return;
        memmove(p + w, p + n, rest + 1);
        memcpy(p, with, w);
        p += w;
    }
}
void loader_redact(char *line, int cap)
{
    replace_all(line, cap, g_dir, "<game>\\");
    if (g_sys[0]) replace_all(line, cap, g_sys, "<windows system>\\");
}

#include "settings.inc"

int box(const char *text, UINT flags)
{
    g_log.line("message%s: %s", g_quiet ? " not shown (Quiet=1)" : "", text);
    if (g_quiet) return IDNO;
    return MessageBoxA(NULL, text, kTitle, flags | MB_SETFOREGROUND);
}
void stop(UINT code)
{
    g_log.line("stopped, exit code %u", code);
    ExitProcess(code);
}

void file_version(const char *path, char *out, int cap)              /* "" if it has none */
{
    DWORD h, n = GetFileVersionInfoSizeA(path, &h);
    void *buf, *val;
    UINT len;
    out[0] = 0;
    if (!n || !(buf = malloc(n))) return;
    if (GetFileVersionInfoA(path, 0, n, buf) && VerQueryValueA(buf, "\\StringFileInfo\\0c0904b0\\FileVersion", &val, &len) && len)
        _snprintf(out, cap, "%s", (char *)val);
    out[cap - 1] = 0;
    free(buf);
}

/* Our files must come from one build. A ddraw.dll from somewhere else (dgVoodoo, say) shows up here too. */
void check_versions()
{
    static constexpr struct { const char *name; bool optional; } files[] = {
        { "ultnbalive2001_core.dll", false }, { "ddraw.dll", false }, { "ultnbalive2001_thrashlog.dll", true }, { "ultnbalive2001_ddrawlog.dll", true } };
    char msg[1500], v[128], want[128], path[MAX_PATH];
    int len;
    bool bad = false;
    _snprintf(want, sizeof want, "%s %s (%s)", NBA2001_VERSION, NBA2001_BUILD_NAME, NBA2001_BUILD_STAMP);
    len = _snprintf(msg, sizeof msg, "These files do not match our dinput.dll (%s):\n\n", want);
    for (const auto &f : files) {
        _snprintf(path, sizeof path, "%s%s", g_dir, f.name);
        bool missing = GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES;
        if (missing && f.optional) continue;
        file_version(path, v, sizeof v);
        g_log.line("%-28s %s", f.name, missing ? "missing" : v[0] ? v : "no version");
        if (!strcmp(v, want)) continue;
        bad = true;
        len += _snprintf(msg + len, sizeof msg - len, "%s: %s\n", f.name, missing ? "missing" : v[0] ? v : "not one of our files (no version)");
    }
    if (!bad) return;
    _snprintf(msg + len, sizeof msg - len, "\nCopy all files from one release into the game folder.\nStart the game anyway?");
    if (box(msg, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) stop(3);
}

/* nbawin.exe, or one of the exes we know under another name */
bool is_game()
{
    const char *name = strrchr(g_exe, '\\');
    if (!_stricmp(name ? name + 1 : g_exe, "nbawin.exe")) return true;
    Handle h(CreateFileA(g_exe, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL));
    DWORD size = h.ok() ? GetFileSize(h, NULL) : 0;
    return size == exe::kNlscSize || size == exe::kRetailSize || size == exe::kCrackedSize;
}
void check_exe(bool late)
{
    DWORD size = 0;
    char hex[65], msg[1024];
    exe::Kind kind = exe::identify(g_exe, &size, hex);
#if NBA2001_DEBUG
    { IniSection ini; ini.init(g_dir, "loader"); kind = (exe::Kind)ini.get_int("TestExe", kind); }       /* 2 as the disc's exe, 3 as the cracked one, 4 as unknown */
#endif
    if (late && kind != exe::Retail && kind != exe::Cracked) return;
    if (kind == exe::Unreadable) { g_log.line("exe check: could not read %s (error %lu)", g_exe, GetLastError()); return; }
    g_log.line("exe check: %s, %lu bytes, SHA-256 %s", g_exe, size, hex);
    if (kind == exe::Nlsc) { g_log.line("exe check: the NLSC Windows 10 Fix nbawin.exe, the reference exe"); return; }
    if (kind == exe::Retail || kind == exe::Cracked) {
        _snprintf(msg, sizeof msg, "%s\n\nUse the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
                  "(for owners of the original disc, from www.nba-live.com).", kind == exe::Retail ?
                  "This nbawin.exe is the one from the disc. It is protected with SafeDisc, which cannot run on Windows 10 or 11." :
                  "This nbawin.exe is the disc's exe with a third-party crack loader added. It is not supported.");
        box(msg, MB_ICONERROR);
        stop(2);
    }
    _snprintf(msg, sizeof msg, "%s is not the nbawin.exe these fixes are made for (%lu bytes; the NBA Live Series Center Windows 10 Fix "
              "exe is 3,575,808 bytes).\n\nOnly the general fixes would apply. Start the game anyway?", g_exe, size);
    msg[sizeof msg - 1] = 0;
    if (box(msg, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) stop(2);
}

/* The disc's exe has no import of DINPUT.dll (SafeDisc keeps it packed), so it does not load this file at its start, and
   Windows 10 and 11 do not run it. A copy that unpacks itself and gets as far as DirectInput is refused there. */
bool g_started;
void late_check()
{
    static bool once;
    if (once || g_started || !is_game()) return;
    once = true;
    g_time.init();
    g_log.init(&g_time, 2000);
    check_exe(true);
}

/* The game's menu started this copy as the old one closed ("Restart the game now?"): wait until it has gone. */
void wait_for_old_game()
{
    char pid[16];
    DWORD n = GetEnvironmentVariableA("NBA2001_RESTART", pid, sizeof pid);
    if (!n || n >= sizeof pid) return;
    SetEnvironmentVariableA("NBA2001_RESTART", NULL);
    Handle old(OpenProcess(SYNCHRONIZE, FALSE, (DWORD)atol(pid)));
    if (old.ok()) WaitForSingleObject(old, 20000);
}

void start()
{
    g_started = true;
    IniSection ini;
    char said[200] = "", path[MAX_PATH];
    wait_for_old_game();
    SetCurrentDirectoryA(g_dir);
    g_time.init();
    if (GetSystemDirectoryA(g_sys, MAX_PATH - 2)) strcat(g_sys, "\\"); else g_sys[0] = 0;
    {   char t[MAX_PATH]; _snprintf(t, sizeof t, "%sult-test.txt", g_dir);
        g_log.init(&g_time, 2000, GetFileAttributesA(t) == INVALID_FILE_ATTRIBUTES ? loader_redact : NULL); }
    ini.init(g_dir, "loader");
    if (g_safe) _snprintf(said, sizeof said, "not touched: a safe start (Shift held)");
    else settings_make(g_dir, said, sizeof said);                  /* before the message: it says nba2001fix.ini can go */
    {   char made[200];                                             /* made already by the wrapper, which loads with the exe */
        DWORD n = GetEnvironmentVariableA("NBA2001_SETTINGS", made, sizeof made);
        if (n && n < sizeof made) { _snprintf(said, sizeof said, "%s (by our DLLs, as the exe loaded)", made); SetEnvironmentVariableA("NBA2001_SETTINGS", NULL); } }
    if (GetModuleHandleA("nba2001core.dll")) {
        g_quiet = ini.get_int("Quiet", 0) != 0;
        box("Start the game with nbawin.exe. The old launcher (NBALive2001.exe) is no longer used.\n\n"
            "The game goes on without the new fixes. NBALive2001.exe, nba2001core.dll and nba2001fix.ini can be deleted.", MB_ICONWARNING);
        return;
    }
    g_quiet = ini.get_int("Quiet", 0) != 0;
    if (ini.get_int("Log", NBA2001_LOG_DEFAULT)) {
        nba2001_log_path(g_dir, "loader.log", path, sizeof path);
        g_log.open(path);
    }
    g_log.line("NBA Live 2001 fixes %s %s, folder %s", NBA2001_VERSION_LINE, NBA2001_BUILD_NAME, g_dir);
    g_log.line("settings: %s", said);
    check_exe(false);
    check_versions();
    if (g_safe) box("Safe start (Shift was held): this time the game runs as it shipped, in a window, with only the fixes it "
                    "needs to run. Your settings are not changed.\n\nStart the game without Shift for your own settings again.", MB_ICONINFORMATION);
    _snprintf(path, sizeof path, "%sultnbalive2001_core.dll", g_dir);
    if (!LoadLibraryA(path)) {
        DWORD err = GetLastError();
        _snprintf(said, sizeof said, "ultnbalive2001_core.dll could not be loaded (error %lu).\n\nCopy all files from one release into the game folder.", err);
        box(said, MB_ICONERROR);
        stop(1);
    }
    typedef void (__cdecl *after_t)(void);
    after_t after = (after_t)(void *)GetProcAddress(GetModuleHandleA(path), "ultnbalive2001_core_after_load");
    if (after) after();
    g_log.line("core loaded%s, on to the game", after ? "" : " (it has no after-load step)");
}

/* ---- the exe's entry point ---- */
BYTE g_entry_was[5];
__attribute__((used)) void *loader_entry __asm__("_loader_entry");
extern "C" void loader_entry_stub(void) __asm__("_loader_entry_stub");

bool put_code(void *at, const BYTE *code)
{
    DWORD old;
    if (!VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(at, code, 5);
    VirtualProtect(at, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
    return true;
}
extern "C" __attribute__((used, force_align_arg_pointer)) void __cdecl loader_start(void) __asm__("_loader_start");
extern "C" void __cdecl loader_start(void)
{
    put_code(loader_entry, g_entry_was);
    start();
}
__asm__(".text\n.globl _loader_entry_stub\n_loader_entry_stub:\n\tpushfl\n\tpushal\n\tcld\n\tcall _loader_start\n\tpopal\n\tpopfl\n\tjmp *_loader_entry\n");

void attach(bool with_exe)
{
    char *s;
    BYTE *base = (BYTE *)GetModuleHandleA(NULL), jump[5] = { 0xE9 };
    GetModuleFileNameA(NULL, g_exe, sizeof g_exe);
    GetModuleFileNameA(g_self, g_dir, sizeof g_dir);
    if ((s = strrchr(g_dir, '\\'))) s[1] = 0;
    if (!with_exe || !is_game()) return;
    /* standard 37: Shift held as the game starts is a safe start, for this run only (a restart from the menu drops it) */
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) { g_safe = true; SetEnvironmentVariableA("NBA2001_SAFE", "1"); }
    loader_entry = base + ((IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew))->OptionalHeader.AddressOfEntryPoint;
    memcpy(g_entry_was, loader_entry, 5);
    DWORD rel = (DWORD)(uintptr_t)loader_entry_stub - (DWORD)(uintptr_t)loader_entry - 5;
    memcpy(jump + 1, &rel, 4);
    put_code(loader_entry, jump);
}

/* ---- Windows' dinput.dll ---- */
FARPROC real(const char *name)
{
    late_check();
    if (!g_windows) {
        char path[MAX_PATH];
        UINT n = GetSystemDirectoryA(path, MAX_PATH - 16);
        if (!n || n >= MAX_PATH - 16) return NULL;
        strcat(path, "\\dinput.dll");
        HMODULE m = LoadLibraryA(path);
        if (m == g_self) m = NULL;                                   /* never round in circles */
        g_log.line("Windows' own %s: %s", path, m ? "loaded" : "could not be loaded");
        g_windows = m;
    }
    return g_windows ? GetProcAddress(g_windows, name) : NULL;
}

}  /* unnamed namespace */
}  /* namespace nba2001 */

using nba2001::real;
#define PASS(name, none, sig, args) extern "C" HRESULT WINAPI L_##name sig { typedef HRESULT (WINAPI *fn) sig; fn f = (fn)(void *)real(#name); return f ? f args : none; }
PASS(DirectInputCreateA, E_FAIL, (HINSTANCE i, DWORD v, void **o, void *u), (i, v, o, u))
PASS(DirectInputCreateW, E_FAIL, (HINSTANCE i, DWORD v, void **o, void *u), (i, v, o, u))
PASS(DirectInputCreateEx, E_FAIL, (HINSTANCE i, DWORD v, const void *r, void **o, void *u), (i, v, r, o, u))
PASS(DllGetClassObject, (HRESULT)0x80040111L, (const void *c, const void *r, void **o), (c, r, o))
PASS(DllCanUnloadNow, S_FALSE, (void), ())
PASS(DllRegisterServer, E_FAIL, (void), ())
PASS(DllUnregisterServer, E_FAIL, (void), ())

extern "C" BOOL WINAPI DllMain(HINSTANCE inst, DWORD why, LPVOID with_exe)
{
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        nba2001::g_self = inst;
        nba2001::attach(with_exe != NULL);
    }
    return TRUE;
}
