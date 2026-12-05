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
 *    thrashlog.dll (thrash_log), which loads the real dx7z.dll.
 *  - File-open log (Debug, LogFileOpens=1): every file the game opens, marked when it is outside
 *    the game folder.
 *
 *  - Fixes for original-game faults, reference exe only: DittyFix, DeviceInfoFix, CpuSpeedFix, FocusFix, ControllerFix (see fixes_setup).
 *
 *  - Crash report: logs\<session>\crash.txt (see crash_setup).
 *
 * Settings in nba2001fix.ini, section [core]: DittyFix=1/0, CrashReport=1/0, TestCrash=seconds (Debug), Log=0/1 (logs\<session>\core.log, default on in the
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
#include "nba2001_sha256.h"
#include "nba2001_exe.h"

namespace nba2001 {
namespace core {

/* ------------------------------------------------------------------------- */
/* time, log, settings                                                       */
/* ------------------------------------------------------------------------- */
namespace {

Stopwatch g_time;
LineLog g_log;                 /* logs\<session>\core.log */
IniSection g_settings;         /* nba2001fix.ini, section [core] */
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
        _snprintf(path, sizeof path, "%sthrashlog.dll", g_exe_dir);
        m = o_LoadLibraryA(path);
        g_log.line("load %s from %s: answered with thrashlog.dll (ThrashLog=1), %s", name, at, m ? "loaded" : "FAILED, loading the real driver");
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

/* CreateDevice: our pads for our ids, DirectInput for everything else */
static HRESULT __stdcall di_create(void *self, const GUID *guid, void **out, void *outer)
{
    di_create_fn real = NULL;
    void *ours = pad_device(guid);
    int i;
    for (i = 0; i < g_dio_n; i++) if (g_dio[i].table == *(void ***)self) real = g_dio[i].real_create;
    if (ours && out) { *out = ours; return 0; }
    return real ? real(self, guid, out, outer) : E_FAIL;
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
 * no tick is lost and none comes early. The game's code is otherwise as it was.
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


static DWORD WINAPI h_GetTickCount(void)
{
    return g_tick_base + (DWORD)(LONGLONG)g_time.now_ms();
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
    (void)delay; (void)res; (void)flags;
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
    (void)id;
    g_tick_stop = 1;
    return TIMERR_NOERROR;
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
    int n;
    g_nlsc = nlsc;
    if (g_settings.get_int("TimerFix", 0)) {
        g_tick_base = GetTickCount();
        o_GetTickCount = (DWORD (WINAPI *)(void))ImportTable(exe).hook("KERNEL32.dll", "GetTickCount", (void *)h_GetTickCount);
        if (ImportTable(exe).hook("WINMM.dll", "timeSetEvent", (void *)h_timeSetEvent) && ImportTable(exe).hook("WINMM.dll", "timeKillEvent", (void *)h_timeKillEvent))
            g_log.line("fix: the game clock driven by the performance counter (TimerFix): on");
        else g_log.line("fix: TimerFix: the exe's timer imports were not found, left alone");
    }
    if (NBA2001_DEBUG && nlsc && g_settings.get_int("TickLog", 0)) {
        for (n = 0; n < kTwCount; n++) patch_call(tw[n].at, tw[n].code, (void *)tw[n].to, tw_name[n]);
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
    char buf[400];
    DWORD w;
    int n;
    va_list ap;
    va_start(ap, fmt);
    n = _vsnprintf(buf, sizeof buf - 3, fmt, ap);
    va_end(ap);
    if (n < 0 || n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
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
    if (f == INVALID_HANDLE_VALUE) return EXCEPTION_CONTINUE_SEARCH;
    crash_line(f, "NBA Live 2001 fixes: crash report (nba2001core %s %s)", NBA2001_VERSION_LINE, NBA2001_BUILD_NAME);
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
        static const char *const mods[] = { NULL, "dx7z.dll", "ddraw.dll", "3DSetup.dll", "nba2001core.dll", "thrashlog.dll", "gimex.dll", "d3d11.dll", "dsound.dll", "dinput.dll" };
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

static void start(void)
{
    HMODULE exe = GetModuleHandleA(NULL), setup;
    char path[MAX_PATH], hex[65], ev[64], *s;
    DWORD size = 0;
    exe::Kind kind;
    g_time.init();
    g_log.init(&g_time, 2400);
    GetModuleFileNameA(NULL, g_exe_dir, sizeof g_exe_dir);
    _snprintf(path, sizeof path, "%s", g_exe_dir);
    s = strrchr(g_exe_dir, '\\');
    if (s) s[1] = 0;
    g_settings.init(g_exe_dir, "core");
    if (g_settings.get_int("Log", NBA2001_LOG_DEFAULT)) {
        char lp[MAX_PATH];
        nba2001_log_path(g_exe_dir, "core.log", lp, sizeof lp);
        g_log.open(lp);
    }
    g_log.line("nba2001core %s %s, game folder %s", NBA2001_VERSION_LINE, NBA2001_BUILD_NAME, g_exe_dir);
    kind = exe::identify(path, &size, hex);
    g_log.line("exe: %s, %lu bytes, SHA-256 %s: %s", path, size, kind ? hex : "-",
        kind == exe::Nlsc ? "the NLSC Windows 10 Fix exe (reference)" : "NOT the reference exe: general answers only");
    crash_setup(exe);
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
    _snprintf(ev, sizeof ev, "NBA2001CORE_READY_%lu", GetCurrentProcessId());
    Handle ready(OpenEventA(EVENT_MODIFY_STATE, FALSE, ev));   /* the launcher waits for this */
    if (ready.ok()) SetEvent(ready);
    g_log.line("core ready%s", ready.ok() ? "" : " (no launcher waiting)");
}

}  /* namespace core */
}  /* namespace nba2001 */

extern "C" BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        nba2001::core::start();
    }
    return TRUE;
}
