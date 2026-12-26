/*
 * nba2001core.dll: the core of the NBA Live 2001 fixes. Loaded into the unchanged nbawin.exe by the
 * launcher (NBALive2001.exe) before any game code runs. Method from ultnbalive99's core; nothing on
 * disc is changed and nothing is written to the registry.
 *
 * Release 2, first part:
 *  - Exe identity: the fixes that depend on addresses are only for the NLSC Windows 10 Fix exe
 *    (size and SHA-256, common/nba2001_exe.h); any other exe gets the general answers below only.
 *  - Virtual registry: HKLM\SOFTWARE\EA Sports\NBA Live 2001 (any case, with or without
 *    WOW6432Node) is answered in memory, for the exe and for 3DSetup.dll: Installed From and
 *    Install Dir are the game folder, plus the 3DSetup values. That passes the game's own CD check
 *    without a patch. Writes to the virtual key are kept for the
 *    session; writes, creates and deletes anywhere else in the registry are not carried out.
 *  - THRASH driver: the exe asks for "dx7z.dll" by name. Debug build, ThrashLog=1: it gets
 *    ultnbalive2001_thrashlog.dll (thrash_log), which loads the real dx7z.dll.
 *  - File-open log (Debug, LogFileOpens=1): every file the game opens, marked when it is outside
 *    the game folder.
 *
 *  - Fixes for original-game faults, reference exe only: DittyFix, DeviceInfoFix, CpuSpeedFix, FocusFix, ControllerFix (see fixes_setup).
 *
 *  - Crash report: logs\<session>\crash.txt (see crash_setup).
 *
 * Settings in ultnbalive2001.ini, section [core]: DittyFix=1/0, CrashReport=1/0, TestCrash=seconds (Debug), Log=0/1 (logs\<session>\core.log, default on in the
 * Debug build), ThrashLog=0/1, LogFileOpens=0/1, RegistryWrites=0/1 (let real registry writes through).
 *
 * Restricted C++ (README "C++ rules"), style level 1 (Release 3): namespace nba2001::core; classes
 * Stopwatch, LineLog, IniSection and ImportTable (common/nba2001_runtime.h) and VirtualValues, all in
 * unnamed namespaces so that none of their functions can turn up in the export table. The replacements for the game's imports and the
 * functions the game is patched to call have to be plain functions with the game's calling
 * conventions, so they stay functions. extern "C" only where a name is used from the assembly
 * (tw0 to tw13, tw_enter, tw_leave, tw_ret, fix_di_info, di_info) and at DllMain. This DLL has no
 * .def file: the linker exports every global name, which is those 19 (kept as they were in 0.1.0).
 */
#include "nba2001_cxx.h"
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <mmsystem.h>
#include <dsound.h>
#define DIRECTINPUT_VERSION 0x0500
#include <dinput.h>
#include "nba2001_build.h"
#include "nba2001_types.h"
#include "nba2001_runtime.h"
#include "nba2001_framelog.h"
#include "nba2001_link.h"
#include "nba2001_sha256.h"
#include "nba2001_exe.h"
#include "mpeg2dec.h"                      /* the PS2 movies' decoder (movies.inc) */

namespace nba2001 {
namespace core {

/* ------------------------------------------------------------------------- */
/* time, log, settings                                                       */
/* ------------------------------------------------------------------------- */
namespace {

Stopwatch g_time;
LineLog g_log;                 /* logs\<session>\core.log */
IniSection g_settings;         /* ultnbalive2001.ini, section [core] */
IniSection g_sound_ini;        /* section [sound] */
IniSection g_pads_ini;         /* section [pads] */
static bool g_reference_exe;   /* the exe is the NLSC one: its addresses may be used */

/* The values of the virtual registry key, by name (any case). */
class VirtualValues {
public:
    struct Value { char name[40]; DWORD type; char sz[MAX_PATH]; DWORD dw; };

    void init() { cs_.init(); }
    CriticalSection &cs() { return cs_; }       /* held by the caller around find() and set() once the game runs */

    void set(const char *name, DWORD type, const char *sz, DWORD dw)
    {
        int i;
        for (i = 0; i < count_; i++) if (!_stricmp(values_[i].name, name)) break;
        if (i == count_) { if (count_ >= kMax) return; count_++; }
        _snprintf(values_[i].name, sizeof values_[i].name, "%s", name);
        values_[i].type = type;
        _snprintf(values_[i].sz, sizeof values_[i].sz, "%s", sz ? sz : "");
        values_[i].dw = dw;
    }
    const Value *find(const char *name) const
    {
        int i;
        for (i = 0; i < count_; i++) if (name && !_stricmp(values_[i].name, name)) return &values_[i];
        return NULL;
    }

private:
    enum { kMax = 40 };
    Value values_[kMax];
    int count_;
    CriticalSection cs_;
};
VirtualValues g_values;

}  /* unnamed namespace */

static char g_exe_dir[MAX_PATH];      /* with trailing backslash */
static bool g_test_pc;                 /* ult-test.txt in the game folder: logs keep names and paths (our test packages) */
static void core_redact(char *line, int cap) { kit_redact(g_exe_dir, line, cap); }

/* "EXE!0x00401234" for the game exe, "name.dll+0x1234" for other modules */
static void addr_name(uint32_t a, char *out, int cap)
{
    HMODULE m = NULL;
    char path[MAX_PATH], *b;
    if (!a) { _snprintf(out, cap, "0"); return; }
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)(uintptr_t)a, &m) || !m) {
        _snprintf(out, cap, "0x%08lx", (unsigned long)a);
        return;
    }
    if (m == GetModuleHandleA(NULL)) { _snprintf(out, cap, "EXE!0x%08lx", (unsigned long)a); return; }
    GetModuleFileNameA(m, path, sizeof path);
    b = strrchr(path, '\\');
    _snprintf(out, cap, "%s+0x%lx", b ? b + 1 : path, (unsigned long)(a - (uint32_t)(uintptr_t)m));
}
#define CALLER(buf) addr_name((uint32_t)(uintptr_t)__builtin_return_address(0), buf, sizeof buf)

/* ------------------------------------------------------------------------- */
/* registry: a virtual HKLM\SOFTWARE\EA Sports\NBA Live 2001                 */
/* ------------------------------------------------------------------------- */
typedef LONG (WINAPI *RegOpenKeyExA_fn)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *RegQueryValueExA_fn)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *RegSetValueExA_fn)(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD);
typedef LONG (WINAPI *RegKey_fn)(HKEY);
static RegOpenKeyExA_fn o_RegOpenKeyExA;
static RegQueryValueExA_fn o_RegQueryValueExA;
static RegSetValueExA_fn o_RegSetValueExA;
static RegKey_fn o_RegFlushKey, o_RegCloseKey;

constexpr uint32_t kVKeyBase = 0x7A010000u;      /* virtual key handles: kVKeyBase + n (never real handles) */
constexpr int kVKeyMax = 16;
static volatile LONG g_vkey_open[kVKeyMax];

/* The values the original setup and 3DSetup wrote, for a portable install:
   "Installed From" is the game folder, so the game's CD check finds nbawin.exe there and any missing
   folder resolves to the game folder. */
static void registry_values(void)
{
    char root[MAX_PATH], drive[4] = "";
    strcpy(root, g_exe_dir);
    if (strlen(root) > 3) root[strlen(root) - 1] = 0;   /* no trailing backslash, as an installer writes it */
    if (g_exe_dir[1] == ':') _snprintf(drive, sizeof drive, "%c:", g_exe_dir[0]);
    g_values.init();
    g_values.set("DisplayName", REG_SZ, "NBA Live 2001", 0);
    g_values.set("Language", REG_SZ, "English", 0);
    g_values.set("Install Dir", REG_SZ, root, 0);
    g_values.set("Installed From", REG_SZ, g_exe_dir, 0);    /* with the trailing backslash */
    g_values.set("CD Drive", REG_SZ, drive, 0);
    g_values.set("Thrash Driver", REG_SZ, "dx", 0);
    g_values.set("Group", REG_SZ, "D3D", 0);
    g_values.set("Thrash Resolution", REG_SZ, "640x480", 0);
    g_values.set("3D Card", REG_SZ, "Direct3D HAL", 0);
    g_values.set("3D Device Description", REG_SZ, "display", 0);
    g_values.set("D3D Device", REG_SZ, "0", 0);
    g_values.set("Triple Buffer", REG_SZ, "1", 0);
    g_values.set("Hardware Acceleration", REG_SZ, "1", 0);
}

static int is_vkey(HKEY k)
{
    uint32_t v = (uint32_t)(uintptr_t)k;
    return v >= kVKeyBase && v < kVKeyBase + kVKeyMax && g_vkey_open[v - kVKeyBase];
}

/* "SOFTWARE\EA Sports\NBA Live 2001", any case, with or without WOW6432Node, under HKLM */
static int is_our_key(HKEY root, const char *sub)
{
    char s[MAX_PATH], *p;
    size_t n;
    if (root != HKEY_LOCAL_MACHINE || !sub) return 0;
    _snprintf(s, sizeof s, "%s", sub);
    s[sizeof s - 1] = 0;
    for (p = s; *p; p++) if (*p == '/') *p = '\\';
    n = strlen(s);
    while (n && s[n - 1] == '\\') s[--n] = 0;
    p = s;
    while (*p == '\\') p++;
    return !_stricmp(p, "SOFTWARE\\EA Sports\\NBA Live 2001") || !_stricmp(p, "SOFTWARE\\WOW6432Node\\EA Sports\\NBA Live 2001");
}

static const char *root_name(HKEY k)
{
    if (k == HKEY_LOCAL_MACHINE) return "HKLM";
    if (k == HKEY_CURRENT_USER) return "HKCU";
    if (k == HKEY_CLASSES_ROOT) return "HKCR";
    if (k == HKEY_USERS) return "HKU";
    return "key";
}

static LONG WINAPI h_RegOpenKeyExA(HKEY root, LPCSTR sub, DWORD opt, REGSAM sam, PHKEY out)
{
    char at[96];
    CALLER(at);
    if (is_our_key(root, sub)) {
        int i;
        for (i = 0; i < kVKeyMax; i++)
            if (!InterlockedCompareExchange(&g_vkey_open[i], 1, 0)) break;
        if (i == kVKeyMax) { g_log.line("registry: too many open virtual keys"); return ERROR_TOO_MANY_OPEN_FILES; }
        if (out) *out = (HKEY)(uintptr_t)(kVKeyBase + i);
        g_log.line("registry: open %s\\%s (access 0x%lx) from %s: virtual key", root_name(root), sub, (unsigned long)sam, at);
        return ERROR_SUCCESS;
    }
    {
        LONG r = o_RegOpenKeyExA(root, sub, opt, sam, out);
        g_log.line("registry: open %s\\%s (access 0x%lx) from %s: real key, result %ld", root_name(root), sub ? sub : "",
            (unsigned long)sam, at, r);
        return r;
    }
}

static LONG WINAPI h_RegQueryValueExA(HKEY k, LPCSTR name, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD cb)
{
    char at[96];
    (void)res;
    CALLER(at);
    if (is_vkey(k)) {
        LONG r = ERROR_FILE_NOT_FOUND;
        char shown[MAX_PATH + 16] = "not found";
        Lock lock(g_values.cs());
        const VirtualValues::Value *v = g_values.find(name);
        if (v) {
            DWORD need = v->type == REG_DWORD ? 4 : (DWORD)strlen(v->sz) + 1;
            if (type) *type = v->type;
            if (!data) r = ERROR_SUCCESS;
            else if (!cb || *cb < need) r = ERROR_MORE_DATA;
            else {
                if (v->type == REG_DWORD) memcpy(data, &v->dw, 4); else memcpy(data, v->sz, need);
                r = ERROR_SUCCESS;
            }
            if (cb) *cb = need;
            if (v->type == REG_DWORD) _snprintf(shown, sizeof shown, "%lu", (unsigned long)v->dw);
            else _snprintf(shown, sizeof shown, "\"%s\"", v->sz);
        }
        g_log.line("registry: read \"%s\" from %s: %s (result %ld)", name ? name : "(default)", at, shown, r);
        return r;
    }
    {
        LONG r = o_RegQueryValueExA(k, name, res, type, data, cb);
        g_log.line("registry: read \"%s\" from a real key, from %s: result %ld", name ? name : "(default)", at, r);
        return r;
    }
}

static LONG WINAPI h_RegSetValueExA(HKEY k, LPCSTR name, DWORD res, DWORD type, const BYTE *data, DWORD cb)
{
    char at[96];
    (void)res;
    CALLER(at);
    if (is_vkey(k)) {
        {
            Lock lock(g_values.cs());
            if (type == REG_DWORD && data && cb >= 4) g_values.set(name ? name : "", REG_DWORD, NULL, *(const DWORD *)data);
            else if ((type == REG_SZ || type == REG_EXPAND_SZ) && data) {
                char sz[MAX_PATH];
                _snprintf(sz, sizeof sz, "%.*s", (int)(cb < sizeof sz ? cb : sizeof sz - 1), (const char *)data);
                g_values.set(name ? name : "", REG_SZ, sz, 0);
            }
        }
        g_log.line("registry: write \"%s\" (type %lu, %lu bytes) from %s: kept in the virtual key for this session",
            name ? name : "(default)", (unsigned long)type, (unsigned long)cb, at);
        return ERROR_SUCCESS;
    }
    if (g_settings.get_int("RegistryWrites", 0)) {
        LONG r = o_RegSetValueExA(k, name, res, type, data, cb);
        g_log.line("registry: write \"%s\" to a real key from %s: written (RegistryWrites=1), result %ld", name ? name : "(default)", at, r);
        return r;
    }
    g_log.line("registry: write \"%s\" (type %lu) to a real key from %s: not written (the registry is left as it was)",
        name ? name : "(default)", (unsigned long)type, at);
    return ERROR_SUCCESS;
}

static LONG WINAPI h_RegFlushKey(HKEY k)
{
    if (is_vkey(k)) return ERROR_SUCCESS;
    return o_RegFlushKey(k);
}

static LONG WINAPI h_RegCloseKey(HKEY k)
{
    uint32_t v = (uint32_t)(uintptr_t)k;
    if (is_vkey(k)) { InterlockedExchange(&g_vkey_open[v - kVKeyBase], 0); return ERROR_SUCCESS; }
    return o_RegCloseKey(k);
}

typedef LONG (WINAPI *RegCreateKeyExA_fn)(HKEY, LPCSTR, DWORD, LPSTR, DWORD, REGSAM, LPSECURITY_ATTRIBUTES, PHKEY, LPDWORD);

/* 3DSetup.dll saves its settings with RegCreateKeyExA: the game key is the virtual one, anything
   else is opened if it exists and never created */
static LONG WINAPI h_RegCreateKeyExA(HKEY root, LPCSTR sub, DWORD res, LPSTR cls, DWORD opt, REGSAM sam,
                                     LPSECURITY_ATTRIBUTES sa, PHKEY out, LPDWORD disp)
{
    LONG r;
    (void)res; (void)cls; (void)opt; (void)sa;
    if (is_our_key(root, sub)) {
        if (disp) *disp = REG_OPENED_EXISTING_KEY;
        return h_RegOpenKeyExA(root, sub, 0, sam, out);
    }
    r = o_RegOpenKeyExA(root, sub, 0, KEY_READ, out);
    g_log.line("registry: create %s\\%s: not created (the registry is left as it was); opened for reading, result %ld",
        root_name(root), sub ? sub : "", r);
    if (r == ERROR_SUCCESS && disp) *disp = REG_OPENED_EXISTING_KEY;
    return r;
}

static LONG WINAPI h_RegDeleteValueA(HKEY k, LPCSTR name)
{
    g_log.line("registry: delete value \"%s\" on %s key: not carried out", name ? name : "", is_vkey(k) ? "the virtual" : "a real");
    return ERROR_SUCCESS;
}

static LONG WINAPI h_RegDeleteKeyA(HKEY k, LPCSTR sub)
{
    (void)k;
    g_log.line("registry: delete key \"%s\": not carried out", sub ? sub : "");
    return ERROR_SUCCESS;
}

static void registry_hook(HMODULE mod, const char *who)
{
    void *a = ImportTable(mod).hook("ADVAPI32.dll", "RegOpenKeyExA", (void *)h_RegOpenKeyExA);
    void *b = ImportTable(mod).hook("ADVAPI32.dll", "RegQueryValueExA", (void *)h_RegQueryValueExA);
    void *c = ImportTable(mod).hook("ADVAPI32.dll", "RegSetValueExA", (void *)h_RegSetValueExA);
    void *d = ImportTable(mod).hook("ADVAPI32.dll", "RegCloseKey", (void *)h_RegCloseKey);
    ImportTable(mod).hook("ADVAPI32.dll", "RegFlushKey", (void *)h_RegFlushKey);
    ImportTable(mod).hook("ADVAPI32.dll", "RegCreateKeyExA", (void *)h_RegCreateKeyExA);
    ImportTable(mod).hook("ADVAPI32.dll", "RegDeleteValueA", (void *)h_RegDeleteValueA);
    ImportTable(mod).hook("ADVAPI32.dll", "RegDeleteKeyA", (void *)h_RegDeleteKeyA);
    g_log.line("registry: virtual HKLM\\SOFTWARE\\EA Sports\\NBA Live 2001 for %s: %s", who, a && b && c && d ? "on" : "INCOMPLETE");
}

static void registry_setup(HMODULE exe)
{
    HMODULE setup = GetModuleHandleA("3DSetup.dll");
    registry_values();
    o_RegOpenKeyExA = RegOpenKeyExA; o_RegQueryValueExA = RegQueryValueExA; o_RegSetValueExA = RegSetValueExA;
    o_RegFlushKey = RegFlushKey; o_RegCloseKey = RegCloseKey;
    registry_hook(exe, "nbawin.exe");
    if (setup) registry_hook(setup, "3DSetup.dll"); else g_log.line("registry: 3DSetup.dll is not loaded");
}

/* ------------------------------------------------------------------------- */
/* THRASH driver choice, file-open log                                       */
/* ------------------------------------------------------------------------- */
typedef HMODULE (WINAPI *LoadLibraryA_fn)(LPCSTR);
typedef HANDLE (WINAPI *CreateFileA_fn)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static LoadLibraryA_fn o_LoadLibraryA;
static CreateFileA_fn o_CreateFileA;
static int g_thrashlog, g_log_opens;

static const char *base_name(const char *p)
{
    const char *b = strrchr(p, '\\'), *c = strrchr(p, '/');
    if (c > b) b = c;
    return b ? b + 1 : p;
}

static HMODULE WINAPI h_LoadLibraryA(LPCSTR name)
{
    char at[96];
    HMODULE m;
    CALLER(at);
    if (g_thrashlog && name && !_stricmp(base_name(name), "dx7z.dll")) {
        char path[MAX_PATH];
        _snprintf(path, sizeof path, "%sultnbalive2001_thrashlog.dll", g_exe_dir);
        m = o_LoadLibraryA(path);
        g_log.line("load %s from %s: answered with ultnbalive2001_thrashlog.dll (ThrashLog=1), %s", name, at, m ? "loaded" : "FAILED, loading the real driver");
        if (m) return m;
    }
    m = o_LoadLibraryA(name);
    g_log.line("load %s from %s: %s", name ? name : "(null)", at, m ? "loaded" : "failed");
    return m;
}

static HANDLE WINAPI h_CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    HANDLE h = o_CreateFileA(name, access, share, sa, disp, flags, tmpl);
    if (g_log_opens && name) {
        char full[MAX_PATH];
        int outside = 0;
        if (GetFullPathNameA(name, sizeof full, full, NULL)) outside = _strnicmp(full, g_exe_dir, strlen(g_exe_dir)) != 0;
        g_log.line("open %s%s%s%s", name, (access & GENERIC_WRITE) ? " (write)" : "", h == INVALID_HANDLE_VALUE ? " FAILED" : "",
            outside ? "  OUTSIDE THE GAME FOLDER" : "");
    }
    return h;
}

/* ------------------------------------------------------------------------- */
/* fixes for the reference exe (addresses of the NLSC exe only)              */
/* ------------------------------------------------------------------------- */

/* replace the target of a "call rel32" at addr, after checking the bytes that are there */
static int patch_call(uint32_t addr, const BYTE *expect, void *target, const char *what)
{
    DWORD old;
    int32_t rel = (int32_t)((uint32_t)(uintptr_t)target - (addr + 5));
    if (memcmp((void *)(uintptr_t)addr, expect, 5)) { g_log.line("fix: %s: the code at 0x%08lx is not what was expected, left alone", what, (unsigned long)addr); return 0; }
    if (!VirtualProtect((void *)(uintptr_t)addr, 5, PAGE_EXECUTE_READWRITE, &old)) { g_log.line("fix: %s: could not write at 0x%08lx", what, (unsigned long)addr); return 0; }
    memcpy((void *)(uintptr_t)(addr + 1), &rel, 4);
    VirtualProtect((void *)(uintptr_t)addr, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)addr, 5);
    g_log.line("fix: %s: on", what);
    return 1;
}

/*
 * Original-game fault: the ditty player (the organ stings, xditty1.asf to xditty41.asf). Its object
 * (0x30 bytes: a shuffled play list of 41 numbers and the position in it) is made on first use by
 * 0x4929A0, whose constructor 0x492980 fills in nothing. The play list is only set up by 0x4929D0,
 * called from the sound start-up (0x48BB5F). When a ditty is asked for before that has run, the
 * position is whatever was in memory and 0x492C18 reads far outside the object: a crash going into
 * a match (seen in the Wine harness, which has no sound device).
 * Fix: the constructor also sets up the play list. [core] DittyFix=0 gives the original back.
 */
/*
 * Original-game fault: the exhibition teams are forgotten. The team screen keeps its pick in the exhibition set-up
 * object (+0x1C8 and +0x1CC, written back by 0x59AA30 when the screen closes), but choosing Exhibition from the main
 * menu throws that object away and makes a new one (0x4E9D90), whose constructor (0x4F1060) sets both teams to -1;
 * the team screen (0x59A710) then falls back to its defaults, Pacers and Lakers.
 * Fix: the teams written back are kept (and saved as [core] ExhibitionTeams, so they last to the next start too) and
 * put into every new set-up object. [core] TeamMemory=0 gives the original back.
 */
static bool ini_save(const char *section, const char *key, const char *value);
static int g_team_a = -1, g_team_b = -1;                  /* the set-up object's +0x1C8, +0x1CC */
static void *__fastcall fix_team_setup_ctor(void *self)
{
    void *r = ((void *(__fastcall *)(void *))0x004F1060)(self);
    if (r && g_team_a >= 0 && g_team_b >= 0) {
        *(int *)((BYTE *)r + 0x1C8) = g_team_a;
        *(int *)((BYTE *)r + 0x1CC) = g_team_b;
        g_log.line("teams: exhibition set up with the last teams chosen (%d, %d)", g_team_a, g_team_b);
    }
    return r;
}
static void __fastcall fix_team_written(void *screen)
{
    ((void (__fastcall *)(void *))0x0059AA30)(screen);    /* the game writes the pick into the set-up object */
    int a = *(int *)((BYTE *)screen + 0x6C), b = *(int *)((BYTE *)screen + 0x70);
    if (a < 0 || b < 0 || a > 63 || b > 63 || (a == g_team_a && b == g_team_b)) return;
    g_team_a = a; g_team_b = b;
    char v[24];
    _snprintf(v, sizeof v, "%d,%d", a, b);
    ini_save("core", "ExhibitionTeams", v);
}
static void *__fastcall fix_ditty_ctor(void *self)
{
    *(int *)0x007CA6F8 = 1;                                   /* what the original constructor does */
    ((void (__fastcall *)(void *))0x004929D0)(self);          /* the game's own play list set-up */
    return self;
}

/* put a "call rel32" over five bytes of other code at addr, after checking the bytes that are there */
static int patch_to_call(uint32_t addr, const BYTE *expect, void *target, const char *what)
{
    DWORD old;
    BYTE code[5] = { 0xE8 };
    int32_t rel = (int32_t)((uint32_t)(uintptr_t)target - (addr + 5));
    memcpy(code + 1, &rel, 4);
    if (memcmp((void *)(uintptr_t)addr, expect, 5)) { g_log.line("fix: %s: the code at 0x%08lx is not what was expected, left alone", what, (unsigned long)addr); return 0; }
    if (!VirtualProtect((void *)(uintptr_t)addr, 5, PAGE_EXECUTE_READWRITE, &old)) { g_log.line("fix: %s: could not write at 0x%08lx", what, (unsigned long)addr); return 0; }
    memcpy((void *)(uintptr_t)addr, code, 5);
    VirtualProtect((void *)(uintptr_t)addr, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)addr, 5);
    g_log.line("fix: %s: on", what);
    return 1;
}

/*
 * Original-game fault: poor motion in a match on Windows 10 and 11. During play the game asks, every
 * frame, for the description of its input devices (0x40E6A0, reached from the joystick, keyboard and
 * mouse code at 0x5DF214, 0x40C957 and 0x5C6221): IDirectInputDevice::GetDeviceInfo (the name and
 * identifiers, which do not change), then GetCapabilities (which says whether the device is still
 * attached) and the list of its buttons and axes. On Windows 98 GetDeviceInfo cost nothing. On Windows
 * 10 and 11 it opens the device and the registry each time: measured on two PCs, 73% to 95% of the time
 * of a match frame, 9 ms to 30 ms a frame with stalls of 90 ms.
 * Fix: the first answer of GetDeviceInfo for each device is kept and given again; everything else is
 * asked of the device as before. The answers are forgotten when the game starts DirectInput again.
 * [core] DeviceInfoFix=0 gives the original back.
 */
constexpr DWORD kDiInfoSize = 0x244;                        /* DIDEVICEINSTANCEA */
static struct { void *dev; BYTE info[kDiInfoSize]; } g_di[16];
static int g_di_n;
static LONG g_di_asked, g_di_real;
static CRITICAL_SECTION g_di_cs;
static int g_di_ready;
static HRESULT (WINAPI *o_DirectInputCreateA)(HINSTANCE, DWORD, void **, void *);

static HRESULT __stdcall di_info(void *dev, void *buf)
{
    HRESULT hr;
    int i;
    InterlockedIncrement(&g_di_asked);
    EnterCriticalSection(&g_di_cs);
    for (i = 0; i < g_di_n; i++) if (g_di[i].dev == dev) { memcpy(buf, g_di[i].info, kDiInfoSize); LeaveCriticalSection(&g_di_cs); return 0; }
    LeaveCriticalSection(&g_di_cs);
    InterlockedIncrement(&g_di_real);
    hr = ((HRESULT (__stdcall *)(void *, void *))(*(void ***)dev)[15])(dev, buf);      /* GetDeviceInfo */
    if (hr == 0) {
        EnterCriticalSection(&g_di_cs);
        if (g_di_n < 16) { g_di[g_di_n].dev = dev; memcpy(g_di[g_di_n].info, buf, kDiInfoSize); g_di_n++; }
        LeaveCriticalSection(&g_di_cs);
    }
    return hr;
}
/* in place of "push ecx; push ebp; call [eax+0x3C]" at 0x40E6DD: ecx = the buffer, ebp = the device */
__asm__(".text\n.globl _fix_di_info\n_fix_di_info:\n  push %ecx\n  push %ebp\n  call _di_info@8\n  ret\n");
extern "C" void fix_di_info(void);
extern "C" HRESULT __stdcall di_info_c(void *dev, void *buf) __asm__("_di_info@8");
HRESULT __stdcall di_info_c(void *dev, void *buf) { return di_info(dev, buf); }

/*
 * Original-game behaviour that fails on Windows 10 and 11: game controllers that are not there. The game's
 * input start-up (0x5DEEB0) asks DirectInput for every installed device, attached or not (EnumDevices with
 * flags 0), and gives the first four joysticks to the controller select screen. Windows keeps an entry for
 * every pad it has ever seen (and for Bluetooth and virtual ones), so four places fill with pads that send
 * nothing, the players are given to them, and the keyboard cannot play a match (seen on a test PC, 4 Dec 2026).
 * [core] ControllerFix=1: the EnumDevices entry of DirectInput's own method table is replaced in place, in
 * this process. (Build 0859 gave each object a copy of the table instead: Windows' dinput.dll finds its object
 * from the table's address and crashed at start, though Wine's did not.) Ours first asks DirectInput which
 * devices are attached, then runs
 * the game's own enumeration and passes on only those that are a keyboard, a mouse or a game controller. Every device is written to the log with its type and
 * whether it is attached. ControllerFix=0 gives the original back (the log lines stay).
 */
#include "sdl3.inc"
static void link_crt_toggle(void);      /* the pad's right stick button: CRT filter off / on (below, with the link) */
#include "pads_sdl.inc"

struct di_instance {                    /* DIDEVICEINSTANCEA */
    DWORD size; GUID instance, product; DWORD type; char name[MAX_PATH], product_name[MAX_PATH];
};
typedef BOOL (WINAPI *di_enum_cb)(const di_instance *, void *);
typedef HRESULT (__stdcall *di_enum_fn)(void *self, DWORD type, di_enum_cb cb, void *ctx, DWORD flags);
constexpr int kDiEnumSlot = 4;
static int g_controller_fix;
typedef HRESULT (__stdcall *di_create_fn)(void *self, const GUID *guid, void **out, void *outer);
constexpr int kDiCreateSlot = 3;
static struct { void **table; di_enum_fn real; di_create_fn real_create; } g_dio[4];      /* method tables patched, and what was there */
static int g_dio_n;
struct di_pass { di_enum_cb cb; void *ctx; GUID attached[64]; int n; int collecting; int sdl_pads; };

static BOOL WINAPI di_enum_each(const di_instance *d, void *ctx)
{
    di_pass *p = (di_pass *)ctx;
    int i, here = 0;
    if (p->collecting) { if (p->n < 64) p->attached[p->n++] = d->instance; return TRUE; }
    for (i = 0; i < p->n; i++) if (!memcmp(&p->attached[i], &d->instance, sizeof(GUID))) { here = 1; break; }
    {
        /* DirectInput's device type, low byte: 1 "device" (any other HID thing: lighting controllers, the many
           collections of a wireless receiver), 2 mouse, 3 keyboard, 4 joystick (game pads and wheels included).
           The game takes type 1 devices for game controllers as well; on one test PC 28 of them were attached. */
        int other = (d->type & 0xFF) == 1;
        int joystick = (d->type & 0xFF) == 4;
        int drop = (g_controller_fix && (!here || other)) || (p->sdl_pads && joystick);
        g_log.line("input device: \"%s\" (\"%s\"), type 0x%lx, %s%s%s", d->name, d->product_name, (unsigned long)d->type,
            here ? "attached" : "not attached", other ? ", not a keyboard, mouse or game controller" : "",
            p->sdl_pads && joystick ? ": left to SDL3" : drop ? ": not given to the game (ControllerFix)" : "");
        if (drop) return TRUE;
    }
    return p->cb(d, p->ctx);
}

static HRESULT __stdcall di_enum(void *self, DWORD type, di_enum_cb cb, void *ctx, DWORD flags)
{
    static di_pass pass;                                    /* the game enumerates from one thread at a time */
    di_enum_fn real = NULL;
    HRESULT hr;
    int i;
    for (i = 0; i < g_dio_n; i++) if (g_dio[i].table == *(void ***)self) real = g_dio[i].real;
    if (!real) return E_FAIL;
    pass.cb = cb; pass.ctx = ctx; pass.n = 0; pass.collecting = 1;
    hr = real(self, type, di_enum_each, &pass, flags | 1 /* DIEDFL_ATTACHEDONLY */);
    pass.collecting = 0;
    g_log.line("input devices asked for by the game (type %lu, flags 0x%lx): %d attached (result 0x%lx)", (unsigned long)type, (unsigned long)flags, pass.n, (unsigned long)hr);
    if (hr != 0) return real(self, type, cb, ctx, flags);      /* could not tell which are attached: as the original */
    pass.sdl_pads = g_pads.start();
    hr = real(self, type, di_enum_each, &pass, flags);
    if (hr == 0 && pass.sdl_pads && (type == 0 || (type & 0xFF) == 4)) {       /* our four pads, after DirectInput's devices */
        for (i = 0; i < kPads; i++) {
            di_instance d;
            memset(&d, 0, sizeof d);
            d.size = sizeof d; d.instance = pad_guid(i); d.product = pad_guid(i); d.type = kPadDevType;
            pad_name(i, d.name, sizeof d.name); pad_name(i, d.product_name, sizeof d.product_name);
            g_log.line("input device: \"%s\", type 0x%lx: ours, attached while SDL3 has a pad in place %d", d.name, (unsigned long)d.type, i + 1);
            if (!cb(&d, ctx)) break;
        }
    }
    return hr;
}

/*
 * Alt+Enter is ours (standard 2: full screen and a window, in the wrapper). The game reads the keyboard through
 * DirectInput, so it saw the Enter as well and went on to the next screen (a test PC, 9 Dec 2026). Enter, and
 * the keypad's, is hidden from the game's keyboard while Alt is held, and until that Enter is let go. The two
 * entries of the keyboard device's method table are replaced in place (as EnumDevices above); the table is
 * shared by DirectInput's devices, so only the keyboard's own object is filtered.
 */
typedef HRESULT (__stdcall *di_qi_fn)(void *self, const GUID *iid, void **out);
typedef HRESULT (__stdcall *di_state_fn)(void *self, DWORD cb, void *data);
typedef HRESULT (__stdcall *di_data_fn)(void *self, DWORD cb, void *data, DWORD *n, DWORD flags);
constexpr int kDiQiSlot = 0, kDiStateSlot = 9, kDiDataSlot = 10;
/* the keyboard's objects (one per interface the game asked for: IDirectInputDevice, ...2, ...7 have tables of their own) */
static struct { void **table; di_qi_fn qi; di_state_fn state; di_data_fn data; } g_kt[6];
static int g_kt_n;
static void *g_kbd[8];
static int g_kbd_n, g_kbd_hiding;
static int alt_down(void) { return (GetAsyncKeyState(VK_MENU) & 0x8000) != 0; }
static int is_kbd(void *self) { for (int i = 0; i < g_kbd_n; i++) if (g_kbd[i] == self) return 1; return 0; }
static int kt_find(void *self) { for (int i = 0; i < g_kt_n; i++) if (g_kt[i].table == *(void ***)self) return i; return -1; }

static HRESULT __stdcall kbd_state(void *self, DWORD cb, void *data)
{
    int t = kt_find(self);
    HRESULT hr = t < 0 ? E_FAIL : g_kt[t].state(self, cb, data);
    if (is_kbd(self) && hr == 0 && data && cb >= 256) {
        BYTE *k = (BYTE *)data;
        int enter = (k[0x1C] | k[0x9C]) & 0x80;                 /* DIK_RETURN, DIK_NUMPADENTER */
        if (enter && alt_down()) g_kbd_hiding = 1;
        if (!enter) g_kbd_hiding = 0;
        if (g_kbd_hiding) k[0x1C] = k[0x9C] = 0;
    }
    return hr;
}
static HRESULT __stdcall kbd_data(void *self, DWORD cb, void *data, DWORD *n, DWORD flags)
{
    int t = kt_find(self);
    HRESULT hr = t < 0 ? E_FAIL : g_kt[t].data(self, cb, data, n, flags);
    if (is_kbd(self) && SUCCEEDED(hr) && data && n && cb >= 8 && !(flags & 1 /* DIGDD_PEEK */)) {
        BYTE *d = (BYTE *)data;
        DWORD i, kept = 0;
        for (i = 0; i < *n; i++) {
            DWORD *e = (DWORD *)(d + i * cb);                      /* dwOfs, dwData */
            if (e[0] == 0x1C || e[0] == 0x9C) {
                if ((e[1] & 0x80) && alt_down()) g_kbd_hiding = 1;
                if (g_kbd_hiding) { if (!(e[1] & 0x80)) g_kbd_hiding = 0; continue; }
            }
            if (kept != i) memmove(d + kept * cb, e, cb);
            kept++;
        }
        *n = kept;
    }
    return hr;
}
static void kbd_patch(void *dev);
static HRESULT __stdcall kbd_qi(void *self, const GUID *iid, void **out)
{
    int t = kt_find(self);
    HRESULT hr = t < 0 ? E_NOINTERFACE : g_kt[t].qi(self, iid, out);
    if (hr == 0 && out && *out && is_kbd(self)) kbd_patch(*out);   /* the keyboard by another interface */
    return hr;
}
static void kbd_patch(void *dev)
{
    void **table = *(void ***)dev;
    DWORD old;
    if (!is_kbd(dev) && g_kbd_n < 8) g_kbd[g_kbd_n++] = dev;
    if (kt_find(dev) >= 0 || g_kt_n >= 6) return;
    if (!VirtualProtect(table, (kDiDataSlot + 1) * sizeof(void *), PAGE_READWRITE, &old)) return;
    g_kt[g_kt_n].table = table; g_kt[g_kt_n].qi = (di_qi_fn)table[kDiQiSlot];
    g_kt[g_kt_n].state = (di_state_fn)table[kDiStateSlot]; g_kt[g_kt_n].data = (di_data_fn)table[kDiDataSlot];
    g_kt_n++;
    table[kDiQiSlot] = (void *)kbd_qi; table[kDiStateSlot] = (void *)kbd_state; table[kDiDataSlot] = (void *)kbd_data;
    VirtualProtect(table, (kDiDataSlot + 1) * sizeof(void *), old, &old);
    g_log.line("input: Enter hidden from the game's keyboard while Alt is held (Alt+Enter is ours), method table %d", g_kt_n);
}

/* CreateDevice: our pads for our ids, DirectInput for everything else */
static HRESULT __stdcall di_create(void *self, const GUID *guid, void **out, void *outer)
{
    static const GUID keyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };     /* GUID_SysKeyboard */
    di_create_fn real = NULL;
    void *ours = pad_device(guid);
    HRESULT hr;
    int i;
    for (i = 0; i < g_dio_n; i++) if (g_dio[i].table == *(void ***)self) real = g_dio[i].real_create;
    if (ours && out) { *out = ours; return 0; }
    hr = real ? real(self, guid, out, outer) : E_FAIL;
    if (hr == 0 && guid && out && *out && !outer && !memcmp(guid, &keyboard, sizeof keyboard)) kbd_patch(*out);
    return hr;
}

static HRESULT WINAPI h_DirectInputCreateA(HINSTANCE inst, DWORD ver, void **out, void *outer)
{
    HRESULT hr;
    if (g_di_ready) { EnterCriticalSection(&g_di_cs); g_di_n = 0; LeaveCriticalSection(&g_di_cs); }      /* new devices follow */
    hr = o_DirectInputCreateA(inst, ver, out, outer);
    if (hr == 0 && out && *out && !outer) {
        void **table = *(void ***)*out;
        DWORD old;
        int i, known = 0;
        for (i = 0; i < g_dio_n; i++) if (g_dio[i].table == table) known = 1;
        if (!known && g_dio_n < 4 && table[kDiEnumSlot] != (void *)di_enum &&
            VirtualProtect(&table[kDiEnumSlot], sizeof(void *), PAGE_READWRITE, &old)) {
            g_dio[g_dio_n].table = table;
            g_dio[g_dio_n].real = (di_enum_fn)table[kDiEnumSlot];
            g_dio[g_dio_n].real_create = (di_create_fn)table[kDiCreateSlot];
            g_dio_n++;
            table[kDiEnumSlot] = (void *)di_enum;
            VirtualProtect(&table[kDiEnumSlot], sizeof(void *), old, &old);
            if (VirtualProtect(&table[kDiCreateSlot], sizeof(void *), PAGE_READWRITE, &old)) {
                table[kDiCreateSlot] = (void *)di_create;
                VirtualProtect(&table[kDiCreateSlot], sizeof(void *), old, &old);
            }
            g_log.line("input: EnumDevices of DirectInput's method table at %p replaced", (void *)table);
        }
    }
    return hr;
}

/*
 * Original-game behaviour that fights Windows 10 and 11: Alt+Tab and the Windows key. The game installs two
 * keyboard hooks (WH_KEYBOARD and WH_KEYBOARD_LL, 0x40531E, 0x40533C and again on every activation) that
 * swallow Alt+Tab, Alt+Escape, the Windows keys and Print Screen while it is in front, and its window thread
 * calls SetForegroundWindow after every message while another program is in front (0x404DA7, and on
 * WM_PAINT 0x405B1A), which pulls it straight back. [core] FocusFix=1: the two hooks are not installed, and
 * SetForegroundWindow is ignored while a window of another program is in front. The game's own keys come
 * from its window's key messages and DirectInput and are not affected. FocusFix=0 gives the original back.
 */
static HHOOK (WINAPI *o_SetWindowsHookExA)(int, HOOKPROC, HINSTANCE, DWORD);
static BOOL (WINAPI *o_UnhookWindowsHookEx)(HHOOK);
static BOOL (WINAPI *o_SetForegroundWindow)(HWND);
static const HHOOK kFakeHook = (HHOOK)(uintptr_t)0x0BADF00D;

/* [core] BlockWinKey=1 (decided 3 Dec 2026): the Windows keys do nothing while the game is in front, so a
   slip of the finger in play does not open the Start menu. Where the game asked for its own low-level
   keyboard hook, ours goes in instead: on the same thread (the game's window thread, which reads messages),
   installed on activation and removed on deactivation as the game does with its own. It lets every other
   key through. */
static int g_block_winkey;
static LRESULT CALLBACK winkey_proc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && lp) {
        DWORD vk = ((KBDLLHOOKSTRUCT *)lp)->vkCode;
        if (vk == VK_LWIN || vk == VK_RWIN) {
            HWND fg = GetForegroundWindow();
            DWORD pid = 0;
            if (fg) GetWindowThreadProcessId(fg, &pid);
            if (pid == GetCurrentProcessId()) return 1;
        }
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

static HHOOK WINAPI h_SetWindowsHookExA(int id, HOOKPROC proc, HINSTANCE mod, DWORD thread)
{
    static LONG said;
    if (id == WH_KEYBOARD || id == WH_KEYBOARD_LL) {
        if (!InterlockedExchange(&said, 1)) g_log.line("fix: the game's keyboard hooks are not installed (FocusFix)%s", g_block_winkey ? "; the Windows keys are blocked while the game is in front (BlockWinKey)" : "");
        if (id == WH_KEYBOARD_LL && g_block_winkey) {
            HHOOK h = o_SetWindowsHookExA(WH_KEYBOARD_LL, winkey_proc, mod, 0);
            return h ? h : kFakeHook;
        }
        return kFakeHook;
    }
    return o_SetWindowsHookExA(id, proc, mod, thread);
}
static BOOL WINAPI h_UnhookWindowsHookEx(HHOOK h) { return h == kFakeHook ? TRUE : o_UnhookWindowsHookEx(h); }
static BOOL WINAPI h_SetForegroundWindow(HWND w)
{
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    static LONG said;
    if (fg && fg != w) GetWindowThreadProcessId(fg, &pid);
    if (pid && pid != GetCurrentProcessId()) {             /* another program is in front: leave it there */
        if (!InterlockedExchange(&said, 1)) g_log.line("fix: SetForegroundWindow ignored while another program is in front (FocusFix)");
        return TRUE;
    }
    return o_SetForegroundWindow(w);
}

static void fixes_setup(HMODULE exe)
{
    static const BYTE ditty[5] = { 0xE8, 0xC2, 0xFF, 0xFF, 0xFF };      /* 0x4929B9: call 0x492980 */
    if (g_settings.get_int("DittyFix", 1)) patch_call(0x004929B9, ditty, (void *)fix_ditty_ctor, "ditty play list set up with its object (DittyFix)");
    if (g_settings.get_int("TeamMemory", 1)) {
        static const BYTE ctor[] = { 0xE8, 0xAD, 0x72, 0x00, 0x00 };
        static const BYTE w1[] = { 0xE8, 0xB8, 0xFF, 0xFF, 0xFF }, w2[] = { 0xE8, 0x36, 0xFE, 0xFF, 0xFF }, w3[] = { 0xE8, 0x1F, 0xFE, 0xFF, 0xFF };
        char t[32];
        g_settings.get_text("ExhibitionTeams", "", t, sizeof t);
        int a = -1, b = -1;
        {   /* "a,b"; no sscanf: MinGW's brings in more of msvcrt and an export of its own */
            char *e1, *e2;
            long x = strtol(t, &e1, 10), y = e1 != t && *e1 == ',' ? strtol(e1 + 1, &e2, 10) : 0;
            if (e1 != t && *e1 == ',' && e2 != e1 + 1) { a = (int)x; b = (int)y; }
        }
        if (a >= 0 && b >= 0 && a <= 63 && b <= 63) { g_team_a = a; g_team_b = b; }
        if (patch_call(0x004E9DAE, ctor, (void *)fix_team_setup_ctor, "exhibition teams kept when the mode starts again (TeamMemory)")) {
            patch_call(0x0059AA73, w1, (void *)fix_team_written, "exhibition teams noted when the team screen closes, 1");
            patch_call(0x0059ABF5, w2, (void *)fix_team_written, "exhibition teams noted when the team screen closes, 2");
            patch_call(0x0059AC0C, w3, (void *)fix_team_written, "exhibition teams noted when the team screen closes, 3");
        }
    }
    /*
     * Original-game fault: the processor speed. The game times the processor for a second at start-up
     * (0x5C46B0, 0x5C4B00) and keeps the result in Hz in a signed 32-bit number (0x727A78): any processor
     * of 2.15 to 4.29 GHz comes out negative, and faster ones as a few hundred MHz. The movie player
     * (0x6149D0) then takes its slow-processor path, which shows every other line dark, and a first start
     * without settings picks the lowest detail preset (0x4147C0). The game skips the timing when the
     * number is already set, so it is set here, before the exe runs, to 1 GHz: above every threshold the
     * game tests (200 MHz for the movies, 890 MHz for the presets). The start-up is also a second
     * shorter. [core] CpuSpeedFix=0 gives the original back.
     */
    if (g_settings.get_int("CpuSpeedFix", 1)) {
        volatile LONG *speed = (volatile LONG *)0x00727A78;
        if (*speed == 0) { *speed = 1000000000; g_log.line("fix: processor speed given to the game as 1 GHz, not measured (CpuSpeedFix): on"); }
        else g_log.line("fix: processor speed: already %ld, left alone", (long)*speed);
    }
    if (g_settings.get_int("FocusFix", 1)) {
        g_block_winkey = g_settings.get_int("BlockWinKey", 1);
        void *a = ImportTable(exe).hook("USER32.dll", "SetWindowsHookExA", (void *)h_SetWindowsHookExA);
        void *b = ImportTable(exe).hook("USER32.dll", "UnhookWindowsHookEx", (void *)h_UnhookWindowsHookEx);
        void *c = ImportTable(exe).hook("USER32.dll", "SetForegroundWindow", (void *)h_SetForegroundWindow);
        o_SetWindowsHookExA = (HHOOK (WINAPI *)(int, HOOKPROC, HINSTANCE, DWORD))a;
        o_UnhookWindowsHookEx = (BOOL (WINAPI *)(HHOOK))b;
        o_SetForegroundWindow = (BOOL (WINAPI *)(HWND))c;
        g_log.line("fix: Alt+Tab and the Windows key left to Windows (FocusFix): %s", a && b && c ? "on" : "an import was not found");
    }
    {
        static const BYTE info[5] = { 0x51, 0x55, 0xFF, 0x50, 0x3C };   /* 0x40E6DD: push ecx; push ebp; call [eax+0x3C] */
        void *o;
        InitializeCriticalSection(&g_di_cs);
        g_controller_fix = g_settings.get_int("ControllerFix", 1);
        o = ImportTable(exe).hook("DINPUT.dll", "DirectInputCreateA", (void *)h_DirectInputCreateA);
        if (!o) g_log.line("fix: input devices: the exe does not import DirectInputCreateA, left alone");
        else {
            o_DirectInputCreateA = (HRESULT (WINAPI *)(HINSTANCE, DWORD, void **, void *))o;
            g_log.line("fix: only attached game controllers given to the game (ControllerFix): %s", g_controller_fix ? "on" : "off, devices only listed");
            if (g_settings.get_int("DeviceInfoFix", 1) && patch_to_call(0x0040E6DD, info, (void *)fix_di_info, "input device descriptions asked for once, not every frame (DeviceInfoFix)")) g_di_ready = 1;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* the game clock                                                            */
/* ------------------------------------------------------------------------- */
/*
 * The game counts time in ticks of 1/120 s (planning note trace-startup-mainloop, 3.2): a winmm one-shot
 * timer (timeSetEvent) re-armed at every tick, its delay worked out from GetTickCount, sets an auto-reset
 * event; a thread counts one tick per wake-up in 0x8C0EBC. Two firings before the thread has woken count
 * as one, so the clock can only lose time, and on Windows 10 and 11 GetTickCount moves in steps of about
 * 15.6 ms, so the firings come in bursts. The simulation runs in 1/60 s steps taken from that count.
 *
 * [core] TimerFix=1: the exe's GetTickCount becomes a millisecond clock from the performance counter, and
 * its timeSetEvent no longer arms a winmm timer: one thread of ours calls the game's own tick routine
 * every 1/120 s by the performance counter and waits for the game's counter to move before the next, so
 * no tick is lost and none comes early. The game's code is otherwise as it was. ("The precise clock".)
 * The hooks pass everything through while g_precise is 0, so the precise clock can be switched on and
 * off while the game runs (Debug, the pacing test key).
 *
 * [core] StepLock=1 (Release 4): see "the step lock" below. It does not need the precise clock.
 * [core] TickLog=1 (Debug): every 5 s, the ticks counted against the ticks due, and the time spent in four
 * calls of the match loop.
 */
static volatile DWORD *const kTickCounter = (volatile DWORD *)0x008C0EBC;
static volatile DWORD *const kTickRate = (volatile DWORD *)0x00727AE4;
static volatile DWORD *const kTickResyncs = (volatile DWORD *)0x0076722C;
typedef void (CALLBACK *tick_cb)(UINT, UINT, DWORD_PTR, DWORD_PTR, DWORD_PTR);
static DWORD (WINAPI *o_GetTickCount)(void);
static DWORD g_tick_base;
static volatile tick_cb g_tick_cb;
static volatile DWORD_PTR g_tick_user;
static volatile LONG g_tick_thread, g_tick_stop;
static int g_nlsc;


static volatile LONG g_precise;            /* 1 = our tick thread and millisecond clock are in force */
static volatile LONG g_step_lock;          /* 1 = the step lock is on (below) */
static MMRESULT (WINAPI *o_timeSetEvent)(UINT, UINT, LPTIMECALLBACK, DWORD_PTR, UINT);
static MMRESULT (WINAPI *o_timeKillEvent)(UINT);

static DWORD WINAPI h_GetTickCount(void)
{
    if (!g_precise) return o_GetTickCount();
    return g_tick_base + (DWORD)(LONGLONG)g_time.now_ms();
}

/* the precise clock on or off; on starts from the value the system clock has now, so the game sees no jump */
static void precise_set(int on)
{
    if (on && !g_precise) g_tick_base = o_GetTickCount() - (DWORD)(LONGLONG)g_time.now_ms();
    InterlockedExchange(&g_precise, on ? 1 : 0);        /* off: our thread hands the tick back to a winmm timer and ends */
}

static DWORD WINAPI tick_thread(LPVOID unused)
{
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
    double period, next;
    DWORD rate = g_nlsc ? *kTickRate : 0;
    (void)unused;
    if (!timer) { timer = CreateWaitableTimerW(NULL, TRUE, NULL); g_log.line("TimerFix: no high resolution timer here, using the system timer"); }
    if (rate < 1 || rate > 10000) rate = 120;
    period = 1000.0 / rate;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    g_log.line("TimerFix: our thread drives the game's tick at %lu a second", rate);
    next = g_time.now_ms() + period;
    while (!g_tick_stop) {
        double wait = next - g_time.now_ms();
        tick_cb cb = g_tick_cb;
        DWORD before;
        int i;
        if (wait > 0.05 && timer) {
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)(wait * 10000.0);
            if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(timer, 100);
        }
        if (g_tick_stop || !cb) break;
        if (!g_precise) {                    /* switched off: the game's own chain of one-shot timers takes over again */
            o_timeSetEvent(1, 1, (LPTIMECALLBACK)cb, g_tick_user, TIME_ONESHOT);
            g_log.line("TimerFix: off, the tick is the game's own winmm timer again");
            break;
        }
        before = g_nlsc ? *kTickCounter : 0;
        cb(1, 0, g_tick_user, 0, 0);
        /* the game's thread must have counted this tick before the next is given (a held clock counts none) */
        for (i = 0; g_nlsc && *kTickCounter == before && i < 200; i++) SwitchToThread();
        next += period;
        if (g_time.now_ms() - next > 250.0) next = g_time.now_ms() + period;        /* a long stall: start again from now */
    }
    if (timer) CloseHandle(timer);
    InterlockedExchange(&g_tick_thread, 0);
    return 0;
}

static MMRESULT WINAPI h_timeSetEvent(UINT delay, UINT res, LPTIMECALLBACK cb, DWORD_PTR user, UINT flags)
{
    if (!g_precise) return o_timeSetEvent(delay, res, cb, user, flags);
    g_tick_user = user;
    g_tick_cb = (tick_cb)cb;
    if (!InterlockedExchange(&g_tick_thread, 1)) {
        g_tick_stop = 0;
        CloseHandle(CreateThread(NULL, 0, tick_thread, NULL, 0, NULL));
    }
    return 1;
}

static MMRESULT WINAPI h_timeKillEvent(UINT id)
{
    if (!g_precise) return o_timeKillEvent(id);
    g_tick_stop = 1;
    return TIMERR_NOERROR;
}

/*
 * [core] FrameLog=1 (Debug; Release 4, spike S4.1): the frame record. One row per frame the game shows
 * through its page flip (0x419B11), in logs\<session>\frames.csv. Times are the performance counter in
 * microseconds.
 *   t_us     when the game called its page flip
 *   flip_us  how long the flip took (the wrapper's frame rate limit and Present are inside it; not the step lock)
 *   tick     the game's 1/120 s tick count (0x8C0EBC) at that moment
 *   gtick    the game clock (ticks, less pauses) the match loop last took its time step from
 *   steps    the 1/60 s simulation steps the match loop asked for since the frame before (0x60FE60; the
 *            same sum as the game's: ticks x 60 / tick rate, the remainder carried, 10 at most)
 *   passes   how many times the match loop took a time step since the frame before (0 = not in play:
 *            menus, pause, loading)
 *   mode     pacing: 0 as 0.2.0, 1 the precise clock (TimerFix), 2 the step lock (StepLock)
 *            (Debug: Ctrl+F9 goes round the three during play)
 *   slip     step lock: ticks the real clock is ahead of what the time step has been told (late frames)
 *   gap_us   from the end of the flip before to this frame's time step
 *   resyncs  step lock: how many times so far the slip passed its limit and the time step caught up
 * then the wrapper's part, handed over from inside its Flip (zeros if the flip did not reach it):
 *   d_t_us      when the Flip reached the wrapper
 *   pace_us     the wait of the frame rate limit (MaxFps)
 *   present_us  from the end of that wait to the return of Present
 *   vblank_us   the desktop compositor's last screen refresh (DwmGetCompositionTimingInfo), after Present
 *   refresh     the compositor's count of screen refreshes at that moment
 *   period_ns   the length of one screen refresh, in nanoseconds
 *   pc, prc, src, sync_us   DXGI's frame statistics: Presents made, the refresh the last one was shown
 *               at, the refresh the statistics were taken at and its time
 *   flags       1 = the compositor answered, 2 = DXGI answered
 *   maxfps      the frame rate limit in force (Debug: Ctrl+F10 switches between 60 and 120 during play)
 * A frame with 0 steps shows the picture before again and one with 2 jumps a step (the judder of the 98
 * fix, its StepLock, in numbers); frames that share a screen refresh or miss one are uneven however even
 * the steps are (its DisplayLock and QueueSkip).
 *
 * The wrapper finds the core through a CoreLink (common/nba2001_link.h), so neither module gains an
 * import or an export.
 */
/*
 * The step lock ([core] StepLock=1; Release 4). The match loop turns the ticks that have passed since its
 * last pass into 1/60 s steps (0x60FE60) and draws one frame per pass. Frames are held to MaxFps by the
 * performance counter, ticks come from a Windows timer in bursts, and the two drift past each other: a
 * frame that sees one tick holds no new step and shows the picture before again, the next sees three and
 * jumps two steps. That is uneven motion at a perfectly steady frame rate (measured in ultnbalive98, whose
 * StepLock held each frame for the clock instead).
 * Here the frame rate limit keeps the time and the lock keeps the count: while play runs on from one frame
 * to the next and the limit is 60 (or 120, or 30) a second, the time step is told that exactly one frame's
 * worth of ticks has passed (2 at 60, 1 at 120, 4 at 30) instead of what the clock read, so every frame at
 * 60 moves the game on by exactly one step. How far the real clock has run ahead of the count (the slip:
 * frames that came late) is carried; past six ticks the time step is told the real clock's ticks once, so
 * a machine that cannot hold the frame rate still plays at full speed. A clock that falls behind the
 * count (the game's timer loses ticks, never gains them) is let go, and one that stands still (held by
 * the game) stops the count. The game clock itself is not changed: only what this one reader is told.
 */
constexpr int kFlCore = 10, kFlDisplay = 12, kSlipMost = 6;
static FrameRecorder g_frames;
static CoreLink g_link;
static void *fl_flip_ret __asm__("_fl_flip_ret") __attribute__((used));
static LONGLONG g_fl_t0, g_fl_end, g_fl_gap_us, g_fl_disp[kFlDisplay];
static LONG g_fl_steps, g_fl_passes, g_fl_slip, g_fl_resyncs;
static DWORD g_fl_gtick, g_fl_told, g_fl_off;
static int g_fl_still;
static int g_fl_running;                                  /* the frame before was drawn in play, by one pass of the match loop */
extern void *fl_addr[2] __asm__("_fl_addr");              /* the two thunks below: labels local to this file */
static void __cdecl fl_flip_enter(void) __asm__("_fl_flip_enter") __attribute__((used));
static void __cdecl fl_flip_leave(void) __asm__("_fl_flip_leave") __attribute__((used));
static DWORD __cdecl fl_step_note(BYTE *match, DWORD now) __asm__("_fl_step_note") __attribute__((used));

static LONGLONG fl_qpc_us(void)                           /* the performance counter in microseconds, as the wrapper's times */
{
    LARGE_INTEGER t;
    LONGLONG f = g_time.ticks_per_second();
    QueryPerformanceCounter(&t);
    return t.QuadPart / f * 1000000 + t.QuadPart % f * 1000000 / f;
}

static void menu_frame(void);
static void __cdecl fl_flip_enter(void) { g_fl_t0 = fl_qpc_us(); }
static void __cdecl fl_flip_leave(void)
{
    LONGLONG v[kFlCore + kFlDisplay];
    int i;
    g_fl_end = fl_qpc_us();
    if (g_frames.on()) {
        v[0] = g_fl_t0; v[1] = g_fl_end - g_fl_t0; v[2] = *kTickCounter; v[3] = g_fl_gtick; v[4] = g_fl_steps; v[5] = g_fl_passes;
        v[6] = g_link.pace_mode; v[7] = g_fl_slip; v[8] = g_fl_gap_us; v[9] = g_fl_resyncs;
        for (i = 0; i < kFlDisplay; i++) { v[kFlCore + i] = g_fl_disp[i]; g_fl_disp[i] = 0; }
        g_frames.add(v);
    }
    g_fl_running = g_fl_passes == 1;
    g_fl_steps = 0; g_fl_passes = 0;
    menu_frame();
}
/*
 * Called in place of the game clock read at the top of the match loop's time step, with what the clock
 * read; what it returns is what the time step is told.
 */
static DWORD __cdecl fl_step_note(BYTE *match, DWORD now)
{
    DWORD rate = *kTickRate ? *kTickRate : 120, steps, tell = now;
    LONG fps = g_link.max_fps;
    g_link.match_runs = 1;
    if (g_step_lock && g_fl_running && !g_fl_passes && fps > 0 && rate % (DWORD)fps == 0) {
        DWORD want = g_fl_told + rate / (DWORD)fps;           /* one frame's worth of ticks on from what was told last */
        LONG slip = (LONG)(now + g_fl_off - want);            /* how far the real clock is ahead of that */
        g_fl_still = now == g_fl_gtick ? g_fl_still + 1 : 0;
        if (g_fl_still >= 3) { tell = g_fl_told; slip = 0; }  /* the game clock stands still (held by the game): so does the count */
        else if (slip > kSlipMost) { tell = want + (DWORD)slip; slip = 0; g_fl_resyncs++; }    /* frames came late: catch up with the clock */
        else tell = want;
        if (slip < 0) slip = 0;                               /* the clock lost time against the frames: let it go */
        g_fl_off = tell + (DWORD)slip - now;                  /* so that slip is measured from here next time */
        g_fl_slip = slip;
    } else { g_fl_slip = 0; g_fl_off = 0; g_fl_still = 0; }
    steps = (*(DWORD *)(match + 0xA4) + (tell - *(DWORD *)(match + 0xA8)) * 60) / rate;
    g_fl_steps += steps > 10 ? 10 : (LONG)steps;
    if (!g_fl_passes) g_fl_gap_us = fl_qpc_us() - g_fl_end;
    g_fl_passes++;
    g_fl_gtick = now;
    g_fl_told = tell;
    return tell;
}
/* the wrapper's part of the row being made (called from its Flip, on the main thread) */
static void __cdecl fl_display(const LONGLONG *v)
{
    int i;
    for (i = 0; i < kFlDisplay; i++) g_fl_disp[i] = v[i];
}
/* Debug, the pacing test key (Ctrl+F9, seen by the wrapper): original -> precise clock -> step lock */
static void __cdecl fl_pace_key(void)
{
    static const char *const name[3] = { "0: as 0.2.0 (the game's own clock, frame rate limit)", "1: precise clock (TimerFix)", "2: step lock (StepLock), the game's own clock" };
    LONG mode = (g_link.pace_mode + 1) % 3;
    precise_set(mode == 1);
    InterlockedExchange(&g_step_lock, mode == 2);
    g_link.pace_mode = mode;
    g_log.line("pacing mode %s (Ctrl+F9)", name[mode]);
}
__asm__(".text\n_fl_flip:\n"
    "    popl _fl_flip_ret\n    pushal\n    call _fl_flip_enter\n    popal\n"
    "    movl $0x00418730, %eax\n    call *%eax\n"
    "    pushal\n    call _fl_flip_leave\n    popal\n    pushl _fl_flip_ret\n    ret\n"
    "_fl_step:\n"
    "    movl $0x0046CA20, %eax\n    call *%eax\n"
    "    pushl %eax\n    pushl %esi\n    call _fl_step_note\n    addl $8, %esp\n    ret\n"
    ".data\n_fl_addr:\n    .long _fl_flip\n    .long _fl_step\n.text\n");

/* the page flip and the match loop's time step pass through us: for the step lock, and for the frame record */
static void frame_hooks(int record, int keys)
{
    static const BYTE flip[5] = { 0xE8, 0x1A, 0xEC, 0xFF, 0xFF }, step[5] = { 0xE8, 0xB4, 0xCB, 0xE5, 0xFF };
    if (record && !g_frames.start(g_exe_dir, "frames.csv",
            "t_us,flip_us,tick,gtick,steps,passes,mode,slip,gap_us,resyncs,d_t_us,pace_us,present_us,vblank_us,refresh,period_ns,pc,prc,src,sync_us,flags,maxfps",
            kFlCore + kFlDisplay)) { g_log.line("FrameLog: could not start the frame record"); record = 0; }
    g_link.frame_row = record ? fl_display : NULL;
    g_link.pace_key = keys ? fl_pace_key : NULL;
    g_link.pace_mode = g_step_lock ? 2 : g_precise ? 1 : 0;
    patch_call(0x00419B11, flip, fl_addr[0], "the page flip passes through the core (step lock, frame record)");
    patch_call(0x0060FE67, step, fl_addr[1], "the match loop's time step passes through the core (step lock, frame record)");
}

/* ------------------------------------------------------------------------- */
/* widescreen matches                                                        */
/* ------------------------------------------------------------------------- */
/*
 * [core] Widescreen=1 (default; Release 5, spike S5.1). The game draws a match in the display its details
 * hold (0x7684F8: width +0x1BC, height +0x1D8), the one source of its viewport, its aspect and its 2D. Its
 * menus are always 640x480. When the game applies its in-game settings (0x4153F0, 0x415410) and the screen
 * is wider than 4:3, the width in the details becomes the width of the screen's shape at that height (854
 * for 480 lines on a 16:9 screen), which the wrapper offers as a display mode; the settings block the game
 * keeps and saves (0x769148) still holds the 4:3 width, because the copy back (0x4153A0) is made narrow.
 * The game's projection keeps the horizontal field of view and takes the vertical one from the picture's
 * shape, so a wider picture alone would lose the top and bottom. The two calls that set the perspective
 * (0x445BC1 for drawing, 0x445D1F for world-to-screen) and the older camera's (0x445B43) therefore get a
 * wider angle: the 4:3 picture's height is kept and width is added (Hor+).
 */
static volatile DWORD *const kDetailsWidth = (volatile DWORD *)0x007686B4;
static volatile DWORD *const kDetailsHeight = (volatile DWORD *)0x007686D0;
static int g_wide_on, g_wide_framing = 1, g_wide_shift = 1;
static void wide_flush_fwd(void);
static int g_wide_edges;                       /* [core] WideOverlays=screen: the match overlays are laid out for the whole wide picture */
static DWORD g_wide_w, g_wide_narrow;          /* the width we put into the details, and the 4:3 width it replaced */
static DWORD g_wide_hud_w = 640;               /* the width the match overlays are laid out for */
static DWORD g_wide_edge_w = 640;              /* for an overlay that belongs at the picture's own right edge: the width that puts it there once the wrapper has moved it */

static void wide_widen(void)
{
    DWORD w = *kDetailsWidth, h = *kDetailsHeight, ww;
    /* A wide size in the game's own setting (the wrapper lists the wide sizes, so the game's resolution menu
       offers them, and one chosen there is saved to details.cfg: a test PC, 6 Dec 2026, 2134x1200 saved and a
       wide match with Widescreen=0). The game's setting is always taken as the 4:3 size of that height. */
    if (h && w * 3 > h * 4 + 4) {
        static DWORD said;
        if (said != w) { said = w; g_log.line("widescreen: the game's setting %lux%lu is a wide size, taken as %lux%lu", w, h, h * 4 / 3, h); }
        *kDetailsWidth = w = h * 4 / 3;
    }
    g_wide_hud_w = g_wide_edge_w = w;
    if (!g_wide_on || w * 3 != h * 4) return;
    ww = wide_width(h, (DWORD)g_link.screen_w, (DWORD)g_link.screen_h);
    if (ww <= w) return;
    g_wide_edge_w = ww - (ww - w) / 2;
    if (g_wide_edges) g_wide_hud_w = ww;       /* (the "Live from" screen keeps g_wide_edge_w: it is always drawn in the middle, see wide_overlays) */
    if (ww != g_wide_w) g_log.line("widescreen: the match display is %lux%lu (the game's setting is %lux%lu)", ww, h, w, h);
    g_wide_narrow = w; g_wide_w = ww;
    *kDetailsWidth = ww;
}
/* in place of 0x4146D0 at 0x4153FA and 0x41541A: the in-game settings block is copied into the details */
static void __fastcall wide_apply(void *details, void *edx, void *block)
{
    (void)edx;
    ((void (__fastcall *)(void *, void *, void *))0x004146D0)(details, NULL, block);
    g_link.match_runs = 0;
    g_link.match_view = 1;
    wide_widen();
}
/* the same in the three routines that change one in-game setting (0x414930, 0x414990, 0x414F50): they copy the
   block into the details, change it, copy it back, and apply it at once when the match view is the one shown */
static void __fastcall wide_apply_one(void *details, void *edx, void *block)
{
    void *gfx = ((void *(__cdecl *)(void))0x004190C0)();
    (void)edx;
    ((void (__fastcall *)(void *, void *, void *))0x004146D0)(details, NULL, block);
    if (!((BYTE (__fastcall *)(void *))0x00419C30)(gfx)) wide_widen();
}
/* in place of 0x4146D0 at 0x41543A: the front-end settings (640x480) are copied into the details */
static void __fastcall wide_apply_menus(void *details, void *edx, void *block)
{
    (void)edx;
    ((void (__fastcall *)(void *, void *, void *))0x004146D0)(details, NULL, block);
    g_link.match_view = 0;
    g_wide_hud_w = g_wide_edge_w = *kDetailsWidth;
}
/* in place of 0x413B40 (0x4153AA and the three routines above): the details are copied back into the in-game block */
static void __fastcall wide_store(void *block, void *edx, void *details)
{
    DWORD w = *kDetailsWidth, h = *kDetailsHeight;
    int wide = h && w * 3 > h * 4 + 4;             /* ours, or a wide size from the game's own menu or details.cfg */
    (void)edx;
    if (wide) *kDetailsWidth = h * 4 / 3;
    ((void (__fastcall *)(void *, void *, void *))0x00413B40)(block, NULL, details);
    if (wide && g_wide_w && w == g_wide_w) *kDetailsWidth = g_wide_w;
}
/* in place of 0x4146D0 at 0x41523B: the block is copied into the details, which are then saved (details.cfg) */
static void __fastcall wide_apply_save(void *details, void *edx, void *block)
{
    DWORD w, h;
    (void)edx;
    ((void (__fastcall *)(void *, void *, void *))0x004146D0)(details, NULL, block);
    w = *kDetailsWidth; h = *kDetailsHeight;
    if (h && w * 3 > h * 4 + 4) *kDetailsWidth = h * 4 / 3;
}
/* the horizontal angle (radians, whole) that keeps a 4:3 picture's height in a picture of this shape */
__attribute__((optimize("unsafe-math-optimizations"))) static double wide_angle(double angle, double aspect)
{
    return 2.0 * __builtin_atan(__builtin_tan(angle * 0.5) * aspect * 0.75);
}
static void __fastcall wide_perspective(void *view, void *edx, float fov, float aspect, float znear, float zfar)
{
    (void)edx;
    if (g_wide_on && aspect > 1.34f) fov = (float)(wide_angle(fov * 0.017453292519943295, aspect) * 57.29577951308232);
    ((void (__fastcall *)(void *, void *, float, float, float, float))0x005DC310)(view, NULL, fov, aspect, znear, zfar);
}
static void __cdecl wide_oldcam(int x, int y, int w, int h, float znear, float zfar, float half_revs)
{
    if (g_wide_on && h > 0 && w * 3 > h * 4 + 4)
        half_revs = (float)(wide_angle(half_revs * 12.566370614359172, (double)w / h) / 12.566370614359172);
    ((void (__cdecl *)(int, int, int, int, float, float, float))0x005D1E40)(x, y, w, h, znear, zfar, half_revs);
}

/*
 * The match overlays (score, clocks, stat boxes, menus over the arena) are laid out from the left edge for a
 * picture 4:3 of the display's height. They are all drawn by one routine (0x611DC0, reached through the table
 * entry at 0x716100). While it runs the wrapper moves what it is given to the right by half the added width,
 * so the overlays keep their 4:3 layout in the middle of a wide picture. The game batches what it draws, so
 * the batch is sent off (0x5D6760) before and after. Some overlays place themselves from the right edge
 * (the stat boxes) or use the width in other ways (the player's name under him): the twenty places where
 * the overlay code reads the display's width (mov ecx or edx, [details+0x1BC], 0x61DE1E to 0x62BF4A) read
 * g_wide_hud_w instead, the 4:3 width for the display's height.
 */
/* everything drawn so far goes to the wrapper now: the exe's own batch (0x5D6760), then what its renderer
   dx7z.dll still holds (flushwindow, its entry in the exe's table at 0x8C2764). Without the second, triangles
   dx7z was still holding crossed the line: the last of the overlays were drawn after the shift was taken away
   again (a shot clock digit beside its box, replay text left of its box; found in a PC test of build 2050). */
static void wide_flush(void);
static void wide_flush_fwd(void) { wide_flush(); }
static void wide_flush(void)
{
    void (__stdcall *flushwindow)(void) = *(void (__stdcall **)(void))0x008C2764;
    ((void (__cdecl *)(void))0x005D6760)();
    if (flushwindow) flushwindow();
}
/* Debug, WideViewTest=1: which of the overlay routine's seven layers holds what. Each layer in turn is drawn
   moved to the middle for two seconds; the log says which. */
static int g_wide_view_test;
static void __fastcall wide_view(void *view, void *edx, void *arg)
{
    static const uint32_t ret[] = { 0x00611DE1, 0x00611E08, 0x00611E3A, 0x00611E55, 0x00611E61, 0x00611E76, 0x00611E90 };
    static int last = -1;
    uint32_t back = (uint32_t)(uintptr_t)__builtin_return_address(0);
    int i, slot = (int)((GetTickCount() / 2000) % 7), mine = -1;
    DWORD w = *kDetailsWidth, h = *kDetailsHeight;
    (void)edx;
    for (i = 0; i < 7; i++) if (ret[i] == back) mine = i;
    if (slot != last) { last = slot; g_log.line("widescreen test: layer %d is the one moved now", slot); }
    wide_flush_fwd();
    g_link.shift_x = mine == slot && w * 3 > h * 4 ? (LONG)(w - h * 4 / 3) / 2 : 0;
    ((void (__fastcall *)(void *, void *, void *))0x00426D90)(view, NULL, arg);
    wide_flush_fwd();
    g_link.shift_x = 0;
}

/* The first of the overlay routine's seven layers (the call at 0x611DDC) holds the presentation screens, laid out
   from fixed places for a 640-wide picture ("Live from" before the tip-off; found with Debug WideViewTest). With
   WideOverlays=screen everything else is laid out for the whole width and not moved; this layer still is, so
   its banner stays in the middle and its corner art (g_wide_edge_w) reaches the picture's corner. */
static LONG g_wide_mid;
/* Every layer of the overlay routine passes through here, so the wrapper knows which one draws (CoreLink.overlay_layer:
   HudScale grows the corner panels from their corner; the player markers are not overlays and keep their size). The first layer is the
   presentation one (see above); the return address says which layer this is. */
static void __fastcall overlay_layer(void *view, void *edx, void *arg);
static void __fastcall wide_first_layer(void *view, void *edx, void *arg)
{
    (void)edx;
    g_link.overlay_layer = 1;
    if (g_wide_edges && g_wide_mid && g_wide_shift) {
        wide_flush_fwd();
        g_link.shift_x = g_wide_mid;
        ((void (__fastcall *)(void *, void *, void *))0x00426D90)(view, NULL, arg);
        wide_flush_fwd();
        g_link.shift_x = 0;
    } else ((void (__fastcall *)(void *, void *, void *))0x00426D90)(view, NULL, arg);
    g_link.overlay_layer = 0;
}
static void __fastcall overlay_layer(void *view, void *edx, void *arg)
{
    static const uint32_t ret[] = { 0x00611E08, 0x00611E3A, 0x00611E55, 0x00611E61, 0x00611E76, 0x00611E90 };
    uint32_t back = (uint32_t)(uintptr_t)__builtin_return_address(0);
    int i;
    (void)edx;
    for (i = 0; i < 6 && ret[i] != back; i++) ;
    wide_flush_fwd();                                   /* what the game batched so far belongs to the layer before */
    g_link.overlay_layer = i < 6 ? i + 2 : 0;
    ((void (__fastcall *)(void *, void *, void *))0x00426D90)(view, NULL, arg);
    wide_flush_fwd();
    g_link.overlay_layer = 0;
}

static void __fastcall wide_overlays(void *self, void *edx, void *arg)
{
    DWORD w = *kDetailsWidth, h = *kDetailsHeight;
    LONG shift = g_wide_w && w == g_wide_w && w * 3 > h * 4 ? (LONG)(w - h * 4 / 3) / 2 : 0;
    (void)edx;
    wide_flush();                                     /* what is drawn so far is 3D */
    g_link.overlays = 1;                              /* the wrapper's sharpening and smoothing of the 3D happen here */
    g_wide_mid = shift;
    if (g_wide_edges) shift = 0;                      /* WideOverlays=screen: laid out for the whole width, nothing to move (but see wide_first_layer) */
    g_link.shift_x = g_wide_shift ? shift : 0;
    ((void (__fastcall *)(void *, void *, void *))0x00611DC0)(self, NULL, arg);
    wide_flush();
    g_link.shift_x = 0;
    g_link.overlays = 0;
}

/*
 * The cameras that follow the play (0x432C00 to 0x433F00 and the camera classes' own code) project points
 * to the screen with 0x433870 and compare the result with a 640x480 picture (the literals at 0x6EC784 and
 * 0x6EC780, and margins in those units). 0x433870 itself turns its pixels into those units over the whole
 * viewport (its end, 0x433991: (x - left) * 640 / width), so in a wide picture 0 and 640 are the picture's
 * own edges and the cameras would let the play run out to them before following. Here the result is
 * stretched about the middle by the picture's shape over 4:3, so 0 and 640 are the edges of the 4:3 middle
 * again: the cameras move exactly as in a 4:3 picture, and the added width shows more at both sides.
 * (Until build 2050 this took 0x433870's result for pixels and moved it left by half the added width: the
 * cameras then sat too far left, and the right end of the court ran off the picture. Found in a PC test.)
 */
static DWORD __fastcall wide_frame_point(void *cam, void *edx, void *world, float *out)
{
    DWORD r = ((DWORD (__fastcall *)(void *, void *, void *, float *))0x00433870)(cam, NULL, world, out);
    DWORD w = *kDetailsWidth, h = *kDetailsHeight;
    (void)edx;
    if (g_wide_on && g_wide_framing && h && w * 3 > h * 4)
        out[0] = (out[0] - 320.0f) * ((float)w * 3.0f / ((float)h * 4.0f)) + 320.0f;
    return r;
}

/* the overlay routine passes through us whatever the settings: the wrapper needs to know where the 3D ends */
static void overlays_setup(void)
{
    void **slot = (void **)0x00716100;
    DWORD old;
    if (*slot == (void *)0x00611DC0 && VirtualProtect(slot, 4, PAGE_READWRITE, &old)) {
        *slot = (void *)wide_overlays;
        VirtualProtect(slot, 4, old, &old);
        g_log.line("fix: the match overlays pass through the core (kept 4:3 in a wide match; the 3D ends here): on");
    } else g_log.line("fix: the match overlays' table entry at 0x716100 is not what was expected, left alone");
}

static void wide_setup(void)
{
    static const uint32_t frame[] = { 0x00432C69, 0x00432F40, 0x004332F1, 0x00433304, 0x00433692, 0x004336CE, 0x00433EB1,
                                      0x0044F4BB, 0x00451F0C, 0x00454A4A, 0x00454A5B, 0x00454E78, 0x00454E87 };
    static const uint32_t width[] = { 0x0061DE1E, 0x0061E3C4, 0x0061E82D, 0x0061F354, 0x0061FE01, 0x0062064D, 0x00620B7B, 0x00620F08, 0x00621626, 0x006219A1,
                                      0x00621C7C, 0x00622306, 0x00622781, 0x00622B3C, 0x00622E99, 0x006233A3, 0x0062400F, 0x00624F95, 0x00625E1C, 0x0062BF4A };
    DWORD old;
    static const struct { uint32_t at; BYTE code[5]; void *to; const char *what; } h[] = {
        { 0x004153FA, { 0xE8, 0xD1, 0xF2, 0xFF, 0xFF }, (void *)wide_apply, "in-game settings applied (no mode change)" },
        { 0x0041541A, { 0xE8, 0xB1, 0xF2, 0xFF, 0xFF }, (void *)wide_apply, "in-game settings applied (mode change)" },
        { 0x0041493A, { 0xE8, 0x91, 0xFD, 0xFF, 0xFF }, (void *)wide_apply_one, "one setting changed (1)" },
        { 0x0041499A, { 0xE8, 0x31, 0xFD, 0xFF, 0xFF }, (void *)wide_apply_one, "one setting changed (2)" },
        { 0x00414F5A, { 0xE8, 0x71, 0xF7, 0xFF, 0xFF }, (void *)wide_apply_one, "details applied" },
        { 0x0041543A, { 0xE8, 0x91, 0xF2, 0xFF, 0xFF }, (void *)wide_apply_menus, "menu settings applied" },
        { 0x004153AA, { 0xE8, 0x91, 0xE7, 0xFF, 0xFF }, (void *)wide_store, "in-game settings kept 4:3 (frame)" },
        { 0x00414952, { 0xE8, 0xE9, 0xF1, 0xFF, 0xFF }, (void *)wide_store, "in-game settings kept 4:3 (1)" },
        { 0x004149B2, { 0xE8, 0x89, 0xF1, 0xFF, 0xFF }, (void *)wide_store, "in-game settings kept 4:3 (2)" },
        { 0x00414FFE, { 0xE8, 0x3D, 0xEB, 0xFF, 0xFF }, (void *)wide_store, "in-game settings kept 4:3 (details)" },
        { 0x0041523B, { 0xE8, 0x90, 0xF4, 0xFF, 0xFF }, (void *)wide_apply_save, "settings saved 4:3" },
        { 0x00445BC1, { 0xE8, 0x4A, 0x67, 0x19, 0x00 }, (void *)wide_perspective, "perspective for drawing" },
        { 0x00445D1F, { 0xE8, 0xEC, 0x65, 0x19, 0x00 }, (void *)wide_perspective, "perspective for world-to-screen" },
        { 0x00445B43, { 0xE8, 0xF8, 0xC2, 0x18, 0x00 }, (void *)wide_oldcam, "the older camera" } };
    char what[96];
    int i, ok = 1;
    g_wide_on = g_settings.get_int("Widescreen", 1);
    if (!g_wide_on) {                              /* the first eleven still: they keep the game's setting 4:3 */
        for (i = 0; i < 11; i++) { _snprintf(what, sizeof what, "4:3: %s", h[i].what); patch_call(h[i].at, h[i].code, h[i].to, what); }
        g_log.line("widescreen: off (Widescreen=0)");
        return;
    }
    for (i = 0; i < (int)(sizeof h / sizeof h[0]); i++) {
        _snprintf(what, sizeof what, "widescreen: %s", h[i].what);
        ok &= patch_call(h[i].at, h[i].code, h[i].to, what);
    }
    for (i = 0; i < (int)(sizeof width / sizeof width[0]); i++) {         /* mov reg, [eax+0x1BC] becomes mov reg, [g_wide_hud_w] */
        BYTE *at = (BYTE *)(uintptr_t)width[i];
        /* the "Live from" screen at the start of a match (0x61F354, 0x61FE01) uses the width only for the corner art
           with the EA Sports logo at the bottom right: that goes to the picture's own corner (6 Dec 2026) */
        void *var = width[i] == 0x0061F354 || width[i] == 0x0061FE01 ? &g_wide_edge_w : &g_wide_hud_w;
        if (at[0] == 0x8B && (at[1] == 0x88 || at[1] == 0x90) && at[2] == 0xBC && at[3] == 0x01 && !at[4] && !at[5] && VirtualProtect(at, 6, PAGE_EXECUTE_READWRITE, &old)) {
            at[1] = at[1] == 0x88 ? 0x0D : 0x15;
            memcpy(at + 2, &var, 4);
            VirtualProtect(at, 6, old, &old);
        } else { ok = 0; g_log.line("fix: widescreen: the code at 0x%08lx is not what was expected, left alone", (unsigned long)width[i]); }
    }
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
    g_wide_framing = (int)g_settings.get_int("WideFraming", 1);
    g_wide_shift = (int)g_settings.get_int("WideShift", 1);
    if (NBA2001_DEBUG && g_settings.get_int("WideViewTest", 0)) {
        static const uint32_t at[] = { 0x00611DDC, 0x00611E03, 0x00611E35, 0x00611E50, 0x00611E5C, 0x00611E71, 0x00611E8B };
        for (i = 0; i < 7; i++) {
            BYTE code[5] = { 0xE8 };
            int32_t rel = (int32_t)(0x00426D90 - (at[i] + 5));
            memcpy(code + 1, &rel, 4);
            patch_call(at[i], code, (void *)wide_view, "widescreen test: an overlay layer");
        }
        g_wide_view_test = 1;
    } else {
        static const BYTE code[5] = { 0xE8, 0xAF, 0x4F, 0xE1, 0xFF };      /* call 0x426D90 at 0x611DDC */
        patch_call(0x00611DDC, code, (void *)wide_first_layer, "widescreen: the presentation layer of the overlays");
        static const uint32_t at[] = { 0x00611E03, 0x00611E35, 0x00611E50, 0x00611E5C, 0x00611E71, 0x00611E8B };
        int ok_layers = 1;
        for (i = 0; i < 6; i++) {
            BYTE lc[5] = { 0xE8 };
            int32_t rel = (int32_t)(0x00426D90 - (at[i] + 5));
            memcpy(lc + 1, &rel, 4);
            if (memcmp((void *)(uintptr_t)at[i], lc, 5)) { ok_layers = 0; break; }
        }
        if (ok_layers) for (i = 0; i < 6; i++) {
            BYTE lc[5] = { 0xE8 };
            int32_t rel = (int32_t)(0x00426D90 - (at[i] + 5));
            memcpy(lc + 1, &rel, 4);
            patch_call(at[i], lc, (void *)overlay_layer, "the overlay routine's layers tell the wrapper which one draws (HudScale)");
        }
    }
    {   /* WideOverlays=screen (default since build 20261206.1000, the project's choice at the final check): the score, clocks and
           boxes are laid out for the whole picture, so what sits at an edge sits at the screen's edge;
           4:3: they keep their original places in the middle of a wide match */
        char t[16];
        g_settings.get_text("WideOverlays", "screen", t, sizeof t);
        g_wide_edges = (t[0] | 0x20) == 's' || (t[0] | 0x20) == 'e';
        g_log.line("widescreen: match overlays laid out for %s", g_wide_edges ? "the whole picture (WideOverlays=screen)" : "the 4:3 middle");
    }
    for (i = 0; i < (int)(sizeof frame / sizeof frame[0]); i++) {
        BYTE code[5] = { 0xE8 };
        int32_t rel = (int32_t)(0x00433870 - (frame[i] + 5));
        memcpy(code + 1, &rel, 4);
        _snprintf(what, sizeof what, "widescreen: camera framing (%d)", i + 1);
        ok &= patch_call(frame[i], code, (void *)wide_frame_point, what);
    }
    if (ok) return;
    g_log.line("widescreen: not every hook went in; matches may be wrong (Widescreen=0 turns it off)");
}

/* ------------------------------------------------------------------------- */
/* player distance detail                                                    */
/* ------------------------------------------------------------------------- */
/*
 * [core] DistanceDetail=full (default) | auto | original (Release 5, spike S5.3; after ultnbalive98's).
 * The game gives every player, bench player and referee a level of detail a to g (a the finest) each
 * frame (0x427CD0, one caller 0x412B05): nearest first, by distance x zoom against a limit per level
 * (r_lod.lodX.dist), with only so many places per level (r_lod.lodX.size: 4 at a, 7 at b) and a polygon
 * budget on top (r_lod.detail<setting>, r_lod.maxcost). The values come from xgamelod.cfg and were made
 * for 640x480; the routine reads them afresh every frame. Just before it runs we write them:
 *   full      no limit by distance, 64 places at every level, no budget: each takes the finest level it has
 *             (an object starts at a level by its kind; with places only at level a the game crashed going
 *             into a match, so the other levels keep their places)
 *   auto      distances, places at a and b, and budgets multiplied by the picture's height / 480
 *   original  nothing is touched (no hook)
 * The game's own values are kept (noticed again whenever its script has re-run), so auto always starts
 * from them.
 */
static int g_lod_mode, g_lod_show;                       /* 0 original, 1 auto, 2 full; Debug ShowLod */
static struct lodval { float wrote, orig; int has; } g_lod_f[7];
static struct lodint { int wrote, orig, has; } g_lod_n[7], g_lod_cost[7];

static float lod_f(struct lodval *k, float *var, float want_scale, float full)
{
    if (!k->has || *var != k->wrote) { k->orig = *var; k->has = 1; }           /* the script set it again */
    k->wrote = k->orig <= 0 ? k->orig : g_lod_mode == 2 ? full : k->orig * want_scale;      /* -1 = no limit: left */
    *var = k->wrote;
    return k->wrote;
}
static void lod_n(struct lodint *k, int *var, float want_scale, int full)
{
    if (!k->has || *var != k->wrote) { k->orig = *var; k->has = 1; }
    k->wrote = g_lod_mode == 2 ? full : (int)((float)k->orig * want_scale);
    *var = k->wrote;
}
static void __fastcall lod_update(void *mgr, void *edx, void *camera)
{
    BYTE **rows = *(BYTE ***)0x0076D928;
    DWORD h = g_link.screen_h ? (DWORD)g_link.screen_h : *kDetailsHeight;
    float k = h > 480 ? (float)h / 480.0f : 1.0f;
    int i;
    (void)edx;
    if (rows && !g_lod_mode && g_lod_f[0].has) {          /* switched to original from the in-game menu: the game's own values back, once */
        for (i = 0; i < 7; i++) {
            if (!rows[i]) continue;
            if (g_lod_f[i].has && *(float *)(rows[i] + 0x4C) == g_lod_f[i].wrote) *(float *)(rows[i] + 0x4C) = g_lod_f[i].orig;
            if (g_lod_n[i].has && *(int *)(rows[i] + 0x68) == g_lod_n[i].wrote) *(int *)(rows[i] + 0x68) = g_lod_n[i].orig;
        }
        if (g_lod_cost[6].has && *(int *)0x0076D8EC == g_lod_cost[6].wrote) *(int *)0x0076D8EC = g_lod_cost[6].orig;
        for (i = 0; i < 6; i++) {
            BYTE *v = *(BYTE **)(uintptr_t)(0x0076D984 + 4 * i);
            if (v && g_lod_cost[i].has && *(int *)(v + 0x18) == g_lod_cost[i].wrote) *(int *)(v + 0x18) = g_lod_cost[i].orig;
        }
        memset(g_lod_f, 0, sizeof g_lod_f); memset(g_lod_n, 0, sizeof g_lod_n); memset(g_lod_cost, 0, sizeof g_lod_cost);
    }
    if (rows && g_lod_mode) {
        for (i = 0; i < 7; i++) {
            if (!rows[i]) continue;
            lod_f(&g_lod_f[i], (float *)(rows[i] + 0x4C), k, 1.0e6f);
            lod_n(&g_lod_n[i], (int *)(rows[i] + 0x68), i < 2 ? k : 1.0f, 64);
        }
        lod_n(&g_lod_cost[6], (int *)0x0076D8EC, k, 100000000);                 /* r_lod.maxcost */
        for (i = 0; i < 6; i++) {
            BYTE *v = *(BYTE **)(uintptr_t)(0x0076D984 + 4 * i);
            if (v) lod_n(&g_lod_cost[i], (int *)(v + 0x18), k, 100000000);     /* r_lod.detailminimum ... detailmaximum */
        }
    }
    ((void (__fastcall *)(void *, void *, void *))0x00427CD0)(mgr, NULL, camera);
    if (NBA2001_DEBUG && g_lod_show) {                    /* Debug, ShowLod=1: how many objects each level holds, now and then */
        static DWORD calls;
        *(BYTE *)0x00898F98 = 1;                          /* r_showlod: the level in place of the player's name */
        if (rows && ++calls % 300 == 1) {
            BYTE *t = *(BYTE **)((BYTE *)mgr + 0x18);     /* the manager's table: 0x20 bytes a level, objects held at +8, places at +0xC */
            int n[7], cap[7], levels = *(int *)mgr;
            for (i = 0; i < 7; i++) { n[i] = t && i < levels ? *(int *)(t + i * 0x20 + 8) : -1; cap[i] = t && i < levels ? *(int *)(t + i * 0x20 + 0xC) : -1; }
            g_log.line("distance detail: objects at levels a to g: %d %d %d %d %d %d %d; places %d %d %d %d %d %d %d; cost %d", n[0], n[1], n[2], n[3], n[4], n[5], n[6],
                       cap[0], cap[1], cap[2], cap[3], cap[4], cap[5], cap[6], *(int *)0x0076D908);
        }
    }
}

static void lod_setup(void)
{
    static const BYTE code[5] = { 0xE8, 0xC6, 0x51, 0x01, 0x00 };
    char v[16];
    g_settings.get_text("DistanceDetail", "full", v, sizeof v);
    g_lod_mode = !_stricmp(v, "original") ? 0 : !_stricmp(v, "auto") ? 1 : 2;
    g_lod_show = NBA2001_DEBUG && g_settings.get_int("ShowLod", 0);
    patch_call(0x00412B05, code, (void *)lod_update, g_lod_mode == 2 ? "distance detail: every player at full detail" : g_lod_mode ? "distance detail: limits scaled by the picture's height" : "distance detail: original (the game's own limits)");
}

/* calls in the match loop's running case (0x610179) and inside one frame (0x419B20, 0x4198A0), timed (TickLog) */
constexpr int kTwCount = 14;
static const char *const tw_name[kTwCount] = { "simulation", "network", "FRAME (all of draw and flip)", "after frame", "script idle 1", "script idle 2", "0x41A0C0", "0x4153A0", "select buffer", "clear", "scene draw", "frame end", "unlock", "flip" };
extern "C" { void *tw_ret[kTwCount]; void tw0(void); void tw1(void); void tw2(void); void tw3(void); void tw4(void); void tw5(void); void tw6(void); void tw7(void); void tw8(void); void tw9(void); void tw10(void); void tw11(void); void tw12(void); void tw13(void); }
static LARGE_INTEGER tw_t0[kTwCount];
static volatile LONG tw_calls[kTwCount];
static double tw_ms[kTwCount], tw_max[kTwCount];
static volatile LONG g_in_frame;          /* inside 0x419B20 called from the match loop (for the profiler) */
extern "C" void __cdecl tw_enter(int n) { QueryPerformanceCounter(&tw_t0[n]); if (n == 2) g_in_frame = 1; }
extern "C" void __cdecl tw_leave(int n)
{
    LARGE_INTEGER t;
    double ms;
    QueryPerformanceCounter(&t);
    ms = g_time.ticks_to_ms(t.QuadPart - tw_t0[n].QuadPart);
    tw_ms[n] += ms;
    if (ms > tw_max[n]) tw_max[n] = ms;
    InterlockedIncrement(&tw_calls[n]);
    if (n == 2) g_in_frame = 0;
}
/* the game's return address is taken off so that the callee sees its arguments where it expects them */
#define TW(n, target) __asm__(".text\n.globl _tw" #n "\n_tw" #n ":\n" \
    "    popl _tw_ret+4*" #n "\n    pushal\n    pushl $" #n "\n    call _tw_enter\n    addl $4, %esp\n    popal\n" \
    "    movl $" #target ", %eax\n    call *%eax\n" \
    "    pushal\n    pushl $" #n "\n    call _tw_leave\n    addl $4, %esp\n    popal\n    pushl _tw_ret+4*" #n "\n    ret\n")
TW(0, 0x0060FF10);
TW(1, 0x00474EC0);
TW(2, 0x00419B20);
TW(3, 0x0061DA90);
TW(4, 0x004AEDA0);
TW(5, 0x004AF6A0);
TW(6, 0x0041A0C0);
TW(7, 0x004153A0);
TW(8, 0x004188F0);
TW(9, 0x00418630);
TW(10, 0x00425150);
TW(11, 0x004198A0);
TW(12, 0x00418640);
TW(13, 0x00418730);

/* the main thread's time inside Sleep (the game calls Sleep(0) at the start of every frame) */
static void (WINAPI *o_Sleep)(DWORD);
static DWORD g_main_thread;
static double g_sleep_ms, g_sleep_max;
static volatile LONG g_sleep_calls;
static void WINAPI h_Sleep(DWORD ms)
{
    double t0, d;
    if (GetCurrentThreadId() != g_main_thread) { o_Sleep(ms); return; }
    t0 = g_time.now_ms();
    o_Sleep(ms);
    d = g_time.now_ms() - t0;
    g_sleep_ms += d;
    if (d > g_sleep_max) g_sleep_max = d;
    InterlockedIncrement(&g_sleep_calls);
}

/*
 * Calls of the exe that can block, timed on the main thread (TickLog): which Windows call the game is
 * waiting in, for how long, and from where in the exe (the call site with the most time).
 */
enum { B_READ, B_WRITE, B_SEEK, B_CREATE, B_SIZE, B_ENTERCS, B_WAIT1, B_WAITN, B_SLEEPEX, B_FLUSH, B_N };
static const char *const b_name[B_N] = { "ReadFile", "WriteFile", "SetFilePointer", "CreateFileA", "GetFileSize", "EnterCriticalSection",
                                         "WaitForSingleObject", "WaitForMultipleObjectsEx", "SleepEx", "FlushFileBuffers" };
static struct bstat { LONG calls; double ms, max; uint32_t bytes; struct { uint32_t at; double ms; LONG calls; } site[12]; } g_b[B_N];
static BOOL (WINAPI *o_ReadFile)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
static BOOL (WINAPI *o_WriteFile)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
static DWORD (WINAPI *o_SetFilePointer)(HANDLE, LONG, PLONG, DWORD);
static HANDLE (WINAPI *o_CreateFileA2)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static DWORD (WINAPI *o_GetFileSize)(HANDLE, LPDWORD);
static void (WINAPI *o_EnterCriticalSection)(LPCRITICAL_SECTION);
static DWORD (WINAPI *o_WaitForSingleObject)(HANDLE, DWORD);
static DWORD (WINAPI *o_WaitForMultipleObjectsEx)(DWORD, const HANDLE *, BOOL, DWORD, BOOL);
static DWORD (WINAPI *o_SleepEx)(DWORD, BOOL);
static BOOL (WINAPI *o_FlushFileBuffers)(HANDLE);

static void b_rec(int api, double t0, void *ret, DWORD bytes)
{
    struct bstat *b = &g_b[api];
    double ms = g_time.now_ms() - t0;
    uint32_t at = (uint32_t)(uintptr_t)ret;
    int i, low = 0;
    b->calls++; b->ms += ms; b->bytes += bytes;
    if (ms > b->max) b->max = ms;
    for (i = 0; i < 12; i++) {
        if (b->site[i].at == at) { b->site[i].ms += ms; b->site[i].calls++; return; }
        if (b->site[i].ms < b->site[low].ms) low = i;
    }
    b->site[low].at = at; b->site[low].ms = ms; b->site[low].calls = 1;
}
#define B_MAIN (GetCurrentThreadId() == g_main_thread)
static BOOL WINAPI hb_ReadFile(HANDLE h, LPVOID p, DWORD n, LPDWORD got, LPOVERLAPPED ov)
{ double t; BOOL r; if (!B_MAIN) return o_ReadFile(h, p, n, got, ov); t = g_time.now_ms(); r = o_ReadFile(h, p, n, got, ov); b_rec(B_READ, t, __builtin_return_address(0), n); return r; }
static BOOL WINAPI hb_WriteFile(HANDLE h, LPCVOID p, DWORD n, LPDWORD got, LPOVERLAPPED ov)
{ double t; BOOL r; if (!B_MAIN) return o_WriteFile(h, p, n, got, ov); t = g_time.now_ms(); r = o_WriteFile(h, p, n, got, ov); b_rec(B_WRITE, t, __builtin_return_address(0), n); return r; }
static DWORD WINAPI hb_SetFilePointer(HANDLE h, LONG lo, PLONG hi, DWORD how)
{ double t; DWORD r; if (!B_MAIN) return o_SetFilePointer(h, lo, hi, how); t = g_time.now_ms(); r = o_SetFilePointer(h, lo, hi, how); b_rec(B_SEEK, t, __builtin_return_address(0), 0); return r; }
static HANDLE WINAPI hb_CreateFileA(LPCSTR n, DWORD a, DWORD sh, LPSECURITY_ATTRIBUTES sa, DWORD cr, DWORD fl, HANDLE tp)
{ double t; HANDLE r; if (!B_MAIN) return o_CreateFileA2(n, a, sh, sa, cr, fl, tp); t = g_time.now_ms(); r = o_CreateFileA2(n, a, sh, sa, cr, fl, tp); b_rec(B_CREATE, t, __builtin_return_address(0), 0); return r; }
static DWORD WINAPI hb_GetFileSize(HANDLE h, LPDWORD hi)
{ double t; DWORD r; if (!B_MAIN) return o_GetFileSize(h, hi); t = g_time.now_ms(); r = o_GetFileSize(h, hi); b_rec(B_SIZE, t, __builtin_return_address(0), 0); return r; }
static void WINAPI hb_EnterCriticalSection(LPCRITICAL_SECTION cs)
{ double t; if (!B_MAIN) { o_EnterCriticalSection(cs); return; } t = g_time.now_ms(); o_EnterCriticalSection(cs); b_rec(B_ENTERCS, t, __builtin_return_address(0), 0); }
static DWORD WINAPI hb_WaitForSingleObject(HANDLE h, DWORD ms)
{ double t; DWORD r; if (!B_MAIN) return o_WaitForSingleObject(h, ms); t = g_time.now_ms(); r = o_WaitForSingleObject(h, ms); b_rec(B_WAIT1, t, __builtin_return_address(0), 0); return r; }
static DWORD WINAPI hb_WaitForMultipleObjectsEx(DWORD n, const HANDLE *h, BOOL all, DWORD ms, BOOL al)
{ double t; DWORD r; if (!B_MAIN) return o_WaitForMultipleObjectsEx(n, h, all, ms, al); t = g_time.now_ms(); r = o_WaitForMultipleObjectsEx(n, h, all, ms, al); b_rec(B_WAITN, t, __builtin_return_address(0), 0); return r; }
static DWORD WINAPI hb_SleepEx(DWORD ms, BOOL al)
{ double t; DWORD r; if (!B_MAIN) return o_SleepEx(ms, al); t = g_time.now_ms(); r = o_SleepEx(ms, al); b_rec(B_SLEEPEX, t, __builtin_return_address(0), 0); return r; }
static BOOL WINAPI hb_FlushFileBuffers(HANDLE h)
{ double t; BOOL r; if (!B_MAIN) return o_FlushFileBuffers(h); t = g_time.now_ms(); r = o_FlushFileBuffers(h); b_rec(B_FLUSH, t, __builtin_return_address(0), 0); return r; }

/* one line per call that took 1 ms or more in the period, then the figures start again */
static void b_report(void)
{
    static struct bstat snap[B_N];
    int i, j;
    memcpy(snap, g_b, sizeof snap);                 /* the main thread may be writing: figures are near enough */
    memset(g_b, 0, sizeof g_b);
    for (i = 0; i < B_N; i++) {
        char line[700], at[96];
        int n;
        if (snap[i].ms < 1.0) continue;
        n = _snprintf(line, sizeof line, "TickLog:   main thread in %s: %ld calls, %.0f ms, longest %.1f", b_name[i], snap[i].calls, snap[i].ms, snap[i].max);
        if (snap[i].bytes) n += _snprintf(line + n, sizeof line - n, ", %lu bytes", (unsigned long)snap[i].bytes);
        for (j = 0; j < 12 && n < (int)sizeof line - 80; j++)
            if (snap[i].site[j].ms >= snap[i].ms * 0.05) {
                addr_name(snap[i].site[j].at, at, sizeof at);
                n += _snprintf(line + n, sizeof line - n, "; from %s %ld calls %.0f ms", at, snap[i].site[j].calls, snap[i].site[j].ms);
            }
        g_log.line("%s", line);
    }
}

static DWORD WINAPI ticklog_thread(LPVOID unused)
{
    DWORD t0 = *kTickCounter, r0 = *kTickResyncs;
    double m0 = g_time.now_ms(), s0[kTwCount] = { 0 };
    LONG c0[kTwCount] = { 0 };
    (void)unused;
    for (;;) {
        DWORD t, r, rate = *kTickRate ? *kTickRate : 120;
        double m, due;
        char line[1600];
        int n, len = 0;
        static LONG sc0; static double ss0;
        Sleep(5000);
        t = *kTickCounter; r = *kTickResyncs; m = g_time.now_ms();
        due = (m - m0) * rate / 1000.0;
        line[0] = 0;
        for (n = 0; n < kTwCount; n++) {
            LONG c = tw_calls[n];
            double sm = tw_ms[n];
            if (c != c0[n]) len += _snprintf(line + len, sizeof line - len, "; %s %ld, %.0f ms, max %.1f", tw_name[n], c - c0[n], sm - s0[n], tw_max[n]);
            tw_max[n] = 0; c0[n] = c; s0[n] = sm;
        }
        { static LONG a0, r0_; if (g_di_asked != a0) { len += _snprintf(line + len, sizeof line - len, "; device descriptions asked %ld times, %ld from the device", g_di_asked - a0, g_di_real - r0_); a0 = g_di_asked; r0_ = g_di_real; } }
        if (g_sleep_calls != sc0) len += _snprintf(line + len, sizeof line - len, "; Sleep on the main thread %ld calls, %.0f ms, longest %.1f", g_sleep_calls - sc0, g_sleep_ms - ss0, g_sleep_max);
        sc0 = g_sleep_calls; ss0 = g_sleep_ms; g_sleep_max = 0;
        g_log.line("TickLog: %lu ticks in %.0f ms, %.0f due (%.1f%% of real time)%s%s", t - t0, m - m0, due, due > 0 ? (t - t0) * 100.0 / due : 0.0,
            r != r0 ? "; the game's timer started again from now" : "", line);
        b_report();
        t0 = t; r0 = r; m0 = m;
    }
}

/*
 * [core] Profile=1 (Debug, with TickLog=1): a sampling profiler for the match. About a thousand times a
 * second our thread stops the game's main thread for an instant and notes where it is running and the
 * nearest caller inside the exe or dx7z.dll found on its stack. Only samples taken inside a match frame
 * count. Every 30 s the log gets the busiest places (64-byte blocks of code), once for all samples and
 * once for those taken when the frame had already lasted more than 25 ms (the stalls).
 */
constexpr int kProfMax = 40000;
static struct psample { uint32_t ip, caller; unsigned char late; } g_ps[kProfMax];
static volatile LONG g_ps_n;
static uint32_t g_exe_lo, g_exe_hi, g_drv_lo, g_drv_hi;

static void mod_range(HMODULE m, uint32_t *lo, uint32_t *hi)
{
    IMAGE_DOS_HEADER *d = (IMAGE_DOS_HEADER *)m;
    IMAGE_NT_HEADERS *n;
    *lo = *hi = 0;
    if (!m) return;
    n = (IMAGE_NT_HEADERS *)((BYTE *)m + d->e_lfanew);
    *lo = (uint32_t)(uintptr_t)m;
    *hi = *lo + n->OptionalHeader.SizeOfImage;
}

/* a name for a place in a system DLL: the nearest export at or below it (exact for the system call stubs) */
static void export_name(uint32_t a, char *out, int cap)
{
    HMODULE m = NULL;
    IMAGE_DOS_HEADER *d;
    IMAGE_NT_HEADERS *n;
    IMAGE_EXPORT_DIRECTORY *e;
    DWORD rva, i, best = 0, *names, *funcs;
    WORD *ords;
    const char *bn = NULL;
    char mod[96], *dot;
    addr_name(a, out, cap);
    if (!a || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)a, &m) || !m) return;
    if (m == GetModuleHandleA(NULL)) return;
    d = (IMAGE_DOS_HEADER *)m; n = (IMAGE_NT_HEADERS *)((BYTE *)m + d->e_lfanew);
    rva = n->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    if (!rva) return;
    e = (IMAGE_EXPORT_DIRECTORY *)((BYTE *)m + rva);
    names = (DWORD *)((BYTE *)m + e->AddressOfNames); funcs = (DWORD *)((BYTE *)m + e->AddressOfFunctions); ords = (WORD *)((BYTE *)m + e->AddressOfNameOrdinals);
    for (i = 0; i < e->NumberOfNames; i++) {
        DWORD f = funcs[ords[i]];
        if (f <= a - (uint32_t)(uintptr_t)m && f > best) { best = f; bn = (const char *)m + names[i]; }
    }
    if (!bn) return;
    _snprintf(mod, sizeof mod, "%s", out);
    if ((dot = strchr(mod, '+')) != NULL) *dot = 0;
    _snprintf(out, cap, "%s!%s+0x%lx", mod, bn, (unsigned long)(a - (uint32_t)(uintptr_t)m - best));
    out[cap - 1] = 0;
}

/* does a call instruction end just before this address? (so it can be a return address, not just a number) */
static int after_call(uint32_t v)
{
    const BYTE *p = (const BYTE *)(uintptr_t)v;
    if (p[-5] == 0xE8) return 1;
    if (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10) return 1;
    if (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10) return 1;
    if (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10) return 1;
    if (p[-7] == 0xFF && (p[-6] & 0x38) == 0x10) return 1;
    return 0;
}

static int prof_cmp(const void *a, const void *b)
{
    const uint32_t *x = (const uint32_t *)a, *y = (const uint32_t *)b;
    return x[0] < y[0] ? -1 : x[0] > y[0] ? 1 : x[1] < y[1] ? -1 : x[1] > y[1];
}

/* the busiest (place, caller) pairs among the samples with late >= min_late */
static void prof_report(const struct psample *ps, int n, int min_late, const char *title)
{
    static uint32_t key[kProfMax][2];
    static int runs[kProfMax][2];                 /* start index, length */
    struct { uint32_t k[2]; int c; } top[16];
    int i, j, m = 0, run, nruns = 0, ntop = 0;
    char a[96], b[96];
    for (i = 0; i < n; i++) if (ps[i].late >= min_late) { key[m][0] = ps[i].ip & ~15u; key[m][1] = ps[i].caller & ~63u; m++; }
    if (!m) { g_log.line("Profile, %s: no samples", title); return; }
    qsort(key, m, sizeof key[0], prof_cmp);
    for (i = 0; i < m; i += run) {
        for (run = 1; i + run < m && key[i + run][0] == key[i][0] && key[i + run][1] == key[i][1]; run++) ;
        runs[nruns][0] = i; runs[nruns][1] = run; nruns++;
    }
    for (ntop = 0; ntop < 16 && ntop < nruns; ntop++) {
        int best = 0;
        for (j = 1; j < nruns; j++) if (runs[j][1] > runs[best][1]) best = j;
        top[ntop].k[0] = key[runs[best][0]][0]; top[ntop].k[1] = key[runs[best][0]][1]; top[ntop].c = runs[best][1];
        runs[best][1] = 0;
    }
    g_log.line("Profile, %s: %d samples. Busiest places (16-byte blocks) and their nearest caller in the game:", title, m);
    for (j = 0; j < ntop; j++) {
        export_name(top[j].k[0], a, sizeof a);
        addr_name(top[j].k[1], b, sizeof b);
        g_log.line("  %5.1f%%  %-48s <- %s", top[j].c * 100.0 / m, a, top[j].k[1] ? b : "(none found)");
    }
}

static DWORD WINAPI prof_thread(LPVOID arg)
{
    HANDLE main_thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, (DWORD)(uintptr_t)arg);
    static struct psample copy[kProfMax];
    DWORD last = GetTickCount();
    if (!main_thread) { g_log.line("Profile: the main thread could not be opened"); return 0; }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    g_log.line("Profile: sampling the main thread during match frames");
    for (;;) {
        Sleep(1);
        if (!g_drv_lo) mod_range(GetModuleHandleA("dx7z.dll"), &g_drv_lo, &g_drv_hi);
        if (g_in_frame && g_ps_n < kProfMax) {
            CONTEXT c;
            static uint32_t stack[2048];
            int have = 0, i;
            double age;
            LARGE_INTEGER now;
            c.ContextFlags = CONTEXT_CONTROL;
            if (SuspendThread(main_thread) == (DWORD)-1) continue;
            if (GetThreadContext(main_thread, &c) && g_in_frame) {
                MEMORY_BASIC_INFORMATION mi;
                /* nothing here may take a lock the stopped thread could hold: VirtualQuery and a copy only */
                if (VirtualQuery((void *)(uintptr_t)c.Esp, &mi, sizeof mi) && mi.State == MEM_COMMIT) {
                    size_t room = (size_t)((BYTE *)mi.BaseAddress + mi.RegionSize - (BYTE *)(uintptr_t)c.Esp) / 4;
                    have = (int)(room < 2048 ? room : 2048);
                    memcpy(stack, (void *)(uintptr_t)c.Esp, (size_t)have * 4);
                }
                QueryPerformanceCounter(&now);
                age = g_time.ticks_to_ms(now.QuadPart - tw_t0[2].QuadPart);
                ResumeThread(main_thread);
                {
                    struct psample *p = &g_ps[g_ps_n];
                    p->ip = c.Eip; p->caller = 0; p->late = age > 25.0;
                    /* the first stack word that points into the exe or the driver, other than where we are */
                    for (i = 0; i < have; i++) {
                        uint32_t v = stack[i];
                        if (((v >= g_exe_lo + 0x1000 && v < g_exe_lo + 0x2EA000) || (g_drv_lo && v >= g_drv_lo + 0x1000 && v < g_drv_lo + 0xD000)) && (v & ~63u) != (c.Eip & ~63u) && after_call(v)) { p->caller = v; break; }
                    }
                    g_ps_n++;
                }
            } else ResumeThread(main_thread);
        }
        if (GetTickCount() - last >= 30000) {
            int n = g_ps_n;
            last = GetTickCount();
            if (n > 500) {
                memcpy(copy, g_ps, n * sizeof copy[0]);
                g_ps_n = 0;
                if (!g_drv_lo) mod_range(GetModuleHandleA("dx7z.dll"), &g_drv_lo, &g_drv_hi);
                prof_report(copy, n, 0, "all of the match frames");
                prof_report(copy, n, 1, "frames already longer than 25 ms");
            } else g_ps_n = 0;
        }
    }
}

/* The right stick button of any pad switches the CRT filter off and on again, at once, as in ultnbalive98. On is
   the filter last in use (standard if there was none). Saved to the ini (Release 6), by a thread of its own
   so that a slow disc does not hold up the game. */
static bool ini_save(const char *section, const char *key, const char *value);
static DWORD WINAPI crt_save_thread(LPVOID mode)
{
    static const char *const name[4] = { "off", "standard", "sharp", "soft" };
    ini_save("ddraw", "CRT", name[(int)(intptr_t)mode & 3]);
    return 0;
}
static void link_crt_toggle(void)
{
    static LONG last = 1;
    LONG now = g_link.crt_now, want;
    if (now > 0) last = now;
    want = now > 0 ? 0 : last;
    g_link.crt_want = want;
    g_log.line("pads: right stick button, CRT filter %s", want ? "on" : "off");
    CloseHandle(CreateThread(NULL, 0, crt_save_thread, (LPVOID)(intptr_t)want, 0, NULL));
}

static void __cdecl link_ddraw_text(const char *key, const char *def, char *out, int cap)
{
    static IniSection ini;         /* section [ddraw] */
    static int ready;
    if (!ready) { ini.init(g_exe_dir, "ddraw"); ready = 1; }
    ini.get_text(key, def, out, cap);
}

/*
 * [core] CardFix=1: the animated card between plays above 60 frames a second. Its animation (0x42D330) takes the
 * game ticks since its last frame and turns them into sixtieths with a whole-number division, ticks * 60 / 120.
 * At 60 frames a second a frame is two ticks, one sixtieth. At 120 it is one tick, which the division makes
 * nothing: the card then moved only on the frames that happened to span two ticks, at about half speed and
 * unevenly (on a test PC, 6 Dec 2026; the same in the record: 1 tick a frame 51% of the time, 2 ticks 23%).
 * Above 60 the two clock reads of that routine (0x42D350, 0x42D380) are given the tick rounded down to a whole
 * sixtieth, so no part of a sixtieth is lost: the card moves on every second frame, at its proper speed.
 * At 60 and below nothing is changed.
 */
static DWORD __cdecl card_ticks(void)
{
    DWORD t = ((DWORD (__cdecl *)(void))0x0046CA20)(), per = *(const DWORD *)0x00727AE4 / 60;
    LONG fps = g_link.max_fps;
    if ((fps == 0 || fps > 60) && per > 1) t -= t % per;
    return t;
}
static void card_setup(void)
{
    static const BYTE a[5] = { 0xE8, 0xCB, 0xF6, 0x03, 0x00 }, b[5] = { 0xE8, 0x9B, 0xF6, 0x03, 0x00 };
    if (!g_settings.get_int("CardFix", 1)) { g_log.line("fix: the card between plays above 60 frames a second (CardFix): off"); return; }
    patch_call(0x0042D350, a, (void *)card_ticks, "the card between plays above 60 frames a second (CardFix), 1");
    patch_call(0x0042D380, b, (void *)card_ticks, "the card between plays above 60 frames a second (CardFix), 2");
}

static void clock_setup(HMODULE exe, int nlsc)
{
    static const struct { uint32_t at; BYTE code[5]; void (*to)(void); } tw[kTwCount] = {
        { 0x00610182, { 0xE8, 0x89, 0xFD, 0xFF, 0xFF }, tw0 },
        { 0x006101CB, { 0xE8, 0xF0, 0x4C, 0xE6, 0xFF }, tw1 },
        { 0x00610232, { 0xE8, 0xE9, 0x98, 0xE0, 0xFF }, tw2 },
        { 0x00610237, { 0xE8, 0x54, 0xD8, 0x00, 0x00 }, tw3 },
        { 0x00419B30, { 0xE8, 0x6B, 0x52, 0x09, 0x00 }, tw4 },
        { 0x00419B37, { 0xE8, 0x64, 0x5B, 0x09, 0x00 }, tw5 },
        { 0x00419B4D, { 0xE8, 0x6E, 0x05, 0x00, 0x00 }, tw6 },
        { 0x00419BAE, { 0xE8, 0xED, 0xB7, 0xFF, 0xFF }, tw7 },
        { 0x00419BB5, { 0xE8, 0x36, 0xED, 0xFF, 0xFF }, tw8 },
        { 0x00419BC4, { 0xE8, 0x67, 0xEA, 0xFF, 0xFF }, tw9 },
        { 0x00419BD9, { 0xE8, 0x72, 0xB5, 0x00, 0x00 }, tw10 },
        { 0x00419C19, { 0xE8, 0x82, 0xFC, 0xFF, 0xFF }, tw11 },
        { 0x00419A6A, { 0xE8, 0xD1, 0xEB, 0xFF, 0xFF }, tw12 },
        { 0x00419B11, { 0xE8, 0x1A, 0xEC, 0xFF, 0xFF }, tw13 },
    };
    int n, framelog, steplock;
    g_nlsc = nlsc;
    framelog = NBA2001_DEBUG && nlsc && g_settings.get_int("FrameLog", 0);
    steplock = nlsc && g_settings.get_int("StepLock", 1);
    if (g_settings.get_int("TimerFix", 0) || framelog) {
        o_GetTickCount = (DWORD (WINAPI *)(void))ImportTable(exe).hook("KERNEL32.dll", "GetTickCount", (void *)h_GetTickCount);
        *(void **)&o_timeSetEvent = ImportTable(exe).hook("WINMM.dll", "timeSetEvent", (void *)h_timeSetEvent);
        *(void **)&o_timeKillEvent = ImportTable(exe).hook("WINMM.dll", "timeKillEvent", (void *)h_timeKillEvent);
        if (o_GetTickCount && o_timeSetEvent && o_timeKillEvent) {
            precise_set(g_settings.get_int("TimerFix", 0));
            g_log.line("the game clock: precise clock (TimerFix) %s%s", g_precise ? "on" : "off", framelog ? "; Ctrl+F9 goes round the pacing modes" : "");
        } else {
            if (!o_GetTickCount) o_GetTickCount = GetTickCount;
            g_log.line("fix: TimerFix: the exe's timer imports were not found, left alone");
        }
    }
    g_step_lock = steplock;
    if (steplock) g_log.line("fix: every frame in play moves the game on by one step (StepLock): on");
    g_link.size = sizeof g_link;
    g_link.crt_want = -1;
    g_link.ddraw_text = link_ddraw_text;
    g_link.max_fps = 60;                                      /* until the wrapper's first Flip says */
    core_link_publish(&g_link);
    if (nlsc) frame_hooks(framelog, framelog);                /* always: the step lock can be switched from the in-game menu */
    if (nlsc) { overlays_setup(); wide_setup(); lod_setup(); card_setup(); }
    if (NBA2001_DEBUG && nlsc && g_settings.get_int("TickLog", 0)) {
        for (n = 0; n < kTwCount; n++)
            if (tw[n].at != 0x00419B11) patch_call(tw[n].at, tw[n].code, (void *)tw[n].to, tw_name[n]);   /* the step lock and the frame record have the flip */
        g_main_thread = GetCurrentThreadId();               /* the core is loaded on the game's main thread */
        o_Sleep = (void (WINAPI *)(DWORD))ImportTable(exe).hook("KERNEL32.dll", "Sleep", (void *)h_Sleep);
        if (!o_Sleep) o_Sleep = Sleep;
#define BH(fn, slot) do { void *o_ = ImportTable(exe).hook("KERNEL32.dll", #fn, (void *)hb_##fn); *(void **)&slot = o_ ? o_ : (void *)fn; } while (0)
        BH(ReadFile, o_ReadFile); BH(WriteFile, o_WriteFile); BH(SetFilePointer, o_SetFilePointer); BH(GetFileSize, o_GetFileSize);
        BH(EnterCriticalSection, o_EnterCriticalSection); BH(WaitForSingleObject, o_WaitForSingleObject);
        BH(WaitForMultipleObjectsEx, o_WaitForMultipleObjectsEx); BH(SleepEx, o_SleepEx); BH(FlushFileBuffers, o_FlushFileBuffers);
        { void *o_ = ImportTable(exe).hook("KERNEL32.dll", "CreateFileA", (void *)hb_CreateFileA); *(void **)&o_CreateFileA2 = o_ ? o_ : (void *)CreateFileA; }
        if (g_settings.get_int("Profile", 0)) {
            mod_range(exe, &g_exe_lo, &g_exe_hi);
            CloseHandle(CreateThread(NULL, 0, prof_thread, (LPVOID)(uintptr_t)g_main_thread, 0, NULL));
        }
        CloseHandle(CreateThread(NULL, 0, ticklog_thread, NULL, 0, NULL));
    }
}

/* ------------------------------------------------------------------------- */
/* crash report                                                              */
/* ------------------------------------------------------------------------- */
/*
 * An unhandled exception in the game writes logs\<session>\crash.txt: what happened and where (game
 * exe addresses as they are, other modules as name+offset), the registers, the stack, a walk up the
 * frame pointers, and the modules loaded. [core] CrashReport=1 (default). The exe's own later calls to
 * SetUnhandledExceptionFilter are answered without replacing ours.
 * Debug build: [core] TestCrash=N makes a deliberate crash N seconds after start, to test this.
 */
static char g_crash_path[MAX_PATH];
static LPTOP_LEVEL_EXCEPTION_FILTER g_game_filter;

static void crash_line(HANDLE f, const char *fmt, ...)
{
    char buf[900];
    DWORD w;
    int n;
    va_list ap;
    va_start(ap, fmt);
    n = _vsnprintf(buf, sizeof buf - 3, fmt, ap);
    va_end(ap);
    if (n < 0 || n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
    if (!g_test_pc) { buf[n] = 0; core_redact(buf, (int)sizeof buf - 3); n = (int)strlen(buf); }
    buf[n++] = '\r'; buf[n++] = '\n';
    WriteFile(f, buf, (DWORD)n, &w, NULL);
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep)
{
    static LONG once;
    EXCEPTION_RECORD *r = ep->ExceptionRecord;
    CONTEXT *c = ep->ContextRecord;
    HANDLE f;
    char at[96];
    uint32_t *sp, *bp;
    int i;
    if (InterlockedExchange(&once, 1)) return EXCEPTION_CONTINUE_SEARCH;
    nba2001_log_path(g_exe_dir, "crash.txt", g_crash_path, sizeof g_crash_path);    /* the folder is made only now */
    f = CreateFileA(g_crash_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    addr_name((uint32_t)(uintptr_t)r->ExceptionAddress, at, sizeof at);
    g_log.line("CRASH: exception 0x%08lx at %s; report: %s", r->ExceptionCode, at, g_crash_path);
    kit::log("CRASH: exception 0x%08lx at %s; the report is crash.txt in the newest folder in logs", r->ExceptionCode, at);
    if (f == INVALID_HANDLE_VALUE) return EXCEPTION_CONTINUE_SEARCH;
    crash_line(f, "NBA Live 2001 fixes: crash report (ultnbalive2001_core %s %s)", NBA2001_VERSION_LINE, NBA2001_BUILD_NAME);
    crash_line(f, "exception 0x%08lx at %s, thread %lu", r->ExceptionCode, at, GetCurrentThreadId());
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
        crash_line(f, "%s address 0x%08lx", r->ExceptionInformation[0] == 1 ? "write to" : r->ExceptionInformation[0] == 8 ? "execution of" : "read of",
                   (unsigned long)r->ExceptionInformation[1]);
    crash_line(f, "eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx", c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
    crash_line(f, "ebp %08lx esp %08lx eip %08lx flags %08lx", c->Ebp, c->Esp, c->Eip, c->EFlags);
    crash_line(f, "frames:");
    bp = (uint32_t *)(uintptr_t)c->Ebp;
    for (i = 0; i < 24 && bp && !IsBadReadPtr(bp, 8); i++) {
        uint32_t *next = (uint32_t *)(uintptr_t)bp[0];
        addr_name(bp[1], at, sizeof at);
        crash_line(f, "  %s", at);
        if (next <= bp) break;
        bp = next;
    }
    crash_line(f, "stack (addresses that fall in a module are named):");
    sp = (uint32_t *)(uintptr_t)c->Esp;
    for (i = 0; i < 96 && !IsBadReadPtr(sp + i, 4); i++) {
        HMODULE m = NULL;
        if (sp[i] >= 0x10000 && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)sp[i], &m) && m) {
            addr_name(sp[i], at, sizeof at);
            crash_line(f, "  +%03x %08lx %s", i * 4, (unsigned long)sp[i], at);
        } else crash_line(f, "  +%03x %08lx", i * 4, (unsigned long)sp[i]);
    }
    {
        static const char *const mods[] = { NULL, "dx7z.dll", "ddraw.dll", "3DSetup.dll", "ultnbalive2001_core.dll", "ultnbalive2001_thrashlog.dll", "gimex.dll", "d3d11.dll", "dsound.dll", "dinput.dll" };
        crash_line(f, "modules:");
        for (i = 0; i < (int)(sizeof mods / sizeof mods[0]); i++) {
            HMODULE m = GetModuleHandleA(mods[i]);
            char path[MAX_PATH];
            if (m && GetModuleFileNameA(m, path, sizeof path)) crash_line(f, "  0x%08lx %s", (unsigned long)(uintptr_t)m, path);
        }
    }
    CloseHandle(f);
    return g_game_filter ? g_game_filter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI h_SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER fn)
{
    LPTOP_LEVEL_EXCEPTION_FILTER old = g_game_filter;
    g_game_filter = fn;                 /* the game's filter runs after ours has written the report */
    return old;
}

static DWORD WINAPI test_crash(LPVOID arg)
{
    Sleep((DWORD)(uintptr_t)arg * 1000);
    g_log.line("TestCrash: writing to address 0 now");
    *(volatile int *)0 = 1;
    return 0;
}

static void crash_setup(HMODULE exe)
{
    int t;
    if (!g_settings.get_int("CrashReport", 1)) return;
    SetUnhandledExceptionFilter(crash_filter);
    ImportTable(exe).hook("KERNEL32.dll", "SetUnhandledExceptionFilter", (void *)h_SetUnhandledExceptionFilter);
    g_log.line("crash report: on (crash.txt in the session's log folder)");
    t = NBA2001_DEBUG ? g_settings.get_int("TestCrash", 0) : 0;
    if (t > 0) CloseHandle(CreateThread(NULL, 0, test_crash, (LPVOID)(uintptr_t)t, 0, NULL));
}

/* ------------------------------------------------------------------------- */
/* start                                                                     */
/* ------------------------------------------------------------------------- */
#include "sound_sdl.inc"

#include "rumble_events.inc"

#include "menu.inc"

#include "movies.inc"
#include "crowd.inc"

/* The exe's start-up arguments ([loader] Args, in front of its own), and its exit code for the log. */
static char g_command_line[2048];
static void (WINAPI *o_ExitProcess)(UINT);
static LPSTR WINAPI h_GetCommandLineA(void) { return g_command_line; }
static void WINAPI h_ExitProcess(UINT code)
{
    g_log.line("game closed, exit code 0x%08x", code);
    kit::log("game closed, exit code 0x%08x", code);
    o_ExitProcess(code);
}
static void process_setup(HMODULE exe)
{
    static IniSection ini;
    char args[256];
    const char *own = GetCommandLineA(), *c = own;
    ini.init(g_exe_dir, "loader");
    ini.get_text("Args", "", args, sizeof args);
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
    else while (*c && *c != ' ' && *c != '\t') c++;
    _snprintf(g_command_line, sizeof g_command_line, "%.*s%s%s%s", (int)(c - own), own, args[0] ? " " : "", args, c);
    g_command_line[sizeof g_command_line - 1] = 0;
    if (args[0]) g_log.line("start-up arguments: %s", ImportTable(exe).hook("KERNEL32.dll", "GetCommandLineA", (void *)h_GetCommandLineA) ? g_command_line : "the exe does not ask for them");
    o_ExitProcess = ExitProcess;
    ImportTable(exe).hook("KERNEL32.dll", "ExitProcess", (void *)h_ExitProcess);
}

static void start(void)
{
    HMODULE exe = GetModuleHandleA(NULL), setup;
    char path[MAX_PATH], hex[65], *s;
    DWORD size = 0;
    exe::Kind kind;
    g_time.init();
    GetModuleFileNameA(NULL, g_exe_dir, sizeof g_exe_dir);
    _snprintf(path, sizeof path, "%s", g_exe_dir);
    s = strrchr(g_exe_dir, '\\');
    if (s) s[1] = 0;
    g_test_pc = kit_test_pc(g_exe_dir);
    g_log.init(&g_time, 2400, g_test_pc ? NULL : core_redact);
    g_settings.init(g_exe_dir, "core");
    if (g_settings.get_int("Log", NBA2001_LOG_DEFAULT)) {
        char lp[MAX_PATH];
        nba2001_log_path(g_exe_dir, "core.log", lp, sizeof lp);
        g_log.open(lp);
    }
    g_log.line("ultnbalive2001_core %s %s, game folder %s", NBA2001_VERSION_LINE, NBA2001_BUILD_NAME, g_exe_dir);
    kind = exe::identify(path, &size, hex);
    g_log.line("exe: %s, %lu bytes, SHA-256 %s: %s", path, size, kind ? hex : "-",
        kind == exe::Nlsc ? "the NLSC Windows 10 Fix exe (reference)" : "NOT the reference exe: general answers only");
    crash_setup(exe);
    process_setup(exe);
    registry_setup(exe);
    if (kind == exe::Nlsc) fixes_setup(exe);
    clock_setup(exe, kind == exe::Nlsc);
    g_thrashlog = NBA2001_DEBUG ? g_settings.get_int("ThrashLog", 0) : 0;
    if (g_thrashlog == 2) SetEnvironmentVariableA("NBA2001_THRASH_MODE", "times");   /* ThrashLog=2: per-second totals only */
    g_log_opens = NBA2001_DEBUG && g_settings.get_int("LogFileOpens", 0);
    o_LoadLibraryA = (LoadLibraryA_fn)ImportTable(exe).hook("KERNEL32.dll", "LoadLibraryA", (void *)h_LoadLibraryA);
    if (!o_LoadLibraryA) { o_LoadLibraryA = LoadLibraryA; g_log.line("LoadLibraryA hook: FAILED"); }
    if (g_log_opens) {
        o_CreateFileA = (CreateFileA_fn)ImportTable(exe).hook("KERNEL32.dll", "CreateFileA", (void *)h_CreateFileA);
        setup = GetModuleHandleA("3DSetup.dll");
        if (setup) ImportTable(setup).hook("KERNEL32.dll", "CreateFileA", (void *)h_CreateFileA);
        if (!o_CreateFileA) { o_CreateFileA = CreateFileA; g_log.line("CreateFileA hook: FAILED"); }
    }
    g_log.line("settings: ThrashLog=%d LogFileOpens=%d", g_thrashlog, g_log_opens);
    g_reference_exe = kind == exe::Nlsc;
    if (kind == exe::Nlsc) sound_install(exe);
    if (kind == exe::Nlsc) rumble_hooks();
    if (kind == exe::Nlsc) menu_setup();
    if (kind == exe::Nlsc) movies_setup();
    if (kind == exe::Nlsc) crowd_setup();
    g_log.line("core ready%s", kit_safe_start() ? "; SAFE START: every enhancement at its original value for this run" : "");
}

/* ---- once the core has loaded: the loader calls this, outside the loader lock, before any of the game's code ---- */
static void on_front(bool front);
static bool g_after_load_done;

/* standard 3: the game window is not blown up and blurred by Windows' display scaling */
static void dpi_aware(void)
{
    HMODULE u = GetModuleHandleA("user32.dll");
    typedef BOOL (WINAPI *ctx_t)(HANDLE);
    typedef BOOL (WINAPI *old_t)(void);
    ctx_t ctx = u ? (ctx_t)(void *)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
    old_t old = u ? (old_t)(void *)GetProcAddress(u, "SetProcessDPIAware") : NULL;
    if (ctx && ctx((HANDLE)(intptr_t)-4)) g_log.line("display scaling: the game is per-monitor DPI aware (v2)");
    else if (old && old()) g_log.line("display scaling: the game is DPI aware (system)");
    else g_log.line("display scaling: could not make the game DPI aware (error %lu)", GetLastError());
}

static void after_load(void)
{
    std::wstring dir = kit_dir(g_exe_dir), err;
    if (g_after_load_done) return;
    g_after_load_done = true;
    dpi_aware();
    /* standard 10: logs\ultnbalive2001.log in every build, with the Windows version, graphics card and driver */
    kit::log_open(dir, L"ultnbalive2001", NBA2001_VERSION_LINE NBA2001_DEBUG_WORD);
    kit::log_system();
    kit::log("exe: %s", g_reference_exe ? "the NLSC Windows 10 Fix nbawin.exe" : "NOT the reference exe: general fixes only");
    if (kit_safe_start()) kit::log("safe start (Shift held): every enhancement at its original value for this run");
    /* standard 40: the player's saves and settings, once for each version, before this version's code touches them */
    static const wchar_t *const keep[] = { L"saves\\", L"db\\curdb\\", L"db\\workdb\\", L"db\\profiles\\", L"configs\\",
        L"cscripts\\current.cfg", L"cscripts\\camera.cfg", L"cscripts\\details.cfg", L"built\\settings.dat",
        L"ultnbalive2001.ini", L"nba2001fix.ini" };
    if (kit::backup_saves(dir, kit_wide(NBA2001_VERSION), std::vector<std::wstring>(keep, keep + sizeof keep / sizeof keep[0]), err))
        g_log.line("saves: backed up for %s (or before)", NBA2001_VERSION);
    else { g_log.line("saves: the backup could NOT be made (a file could not be copied)"); kit::log("saves: the backup could not be made"); }
    /* standards 6 and 39: the screen kept awake while the game is in front; told when it goes to the back. The Windows
       key is ours already (BlockWinKey). */
    kit::Guard guard;
    guard.keep_awake = true; guard.block_windows_key = false; guard.front_changed = on_front;
    g_log.line("guard: %s (screen kept awake while in front; pause and mute when away: PauseWhenAway=%d)",
               kit::guard_start(guard) ? "on" : "FAILED", g_settings.get_int("PauseWhenAway", 1));
}

/* the game goes to the back (front = false) or returns, on the kit's thread. The game itself already waits in its
   renderer while it is not the active program (0x5D2D28), menus and matches alike; with PauseWhenAway=1 it is quiet
   too. 0 = as the original: the picture waits, the sound plays on. */
static void on_front(bool front)
{
    bool quiet = !front && g_settings.get_int("PauseWhenAway", 1) != 0;
    g_sound.mute(quiet);
    g_log.line("guard: the game is %s%s", front ? "in front again" : "in the background", quiet ? ", quiet" : "");
}

}  /* namespace core */
}  /* namespace nba2001 */

/* called by our loader (dinput.dll) as soon as LoadLibrary has returned */
extern "C" void __cdecl ultnbalive2001_core_after_load(void) { nba2001::core::after_load(); }

extern "C" BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        nba2001::core::start();
    }
    return TRUE;
}
