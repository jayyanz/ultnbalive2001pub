/*
 * NBALive2001.exe: launcher for the NBA Live 2001 fixes. From ultnbalive99's launcher.
 *
 * Starts the unchanged game exe (nbawin.exe) from its own folder and loads nba2001core.dll
 * into it before any game code runs: the process is created suspended and LoadLibraryA is
 * queued as an APC on its main thread, which Windows runs right after the exe's own imports
 * are loaded and before the exe's entry point. Works the same under Wine and Proton.
 *
 * Exe check (size and SHA-256, common/nba2001_exe.h): the NBA Live Series Center "Windows 10
 * Fix" nbawin.exe is the only exe the fixes are made for. The disc's SafeDisc exe and the
 * known cracked copy are refused with a message; any other exe gets a warning and, if the
 * user goes on, the general fixes only.
 *
 * Any extra command line arguments are passed on to the game.
 * Releases ship nba2001fix.ini.default; the launcher copies it to nba2001fix.ini only when
 * there is no nba2001fix.ini yet, so updates keep the user's settings.
 * Settings (optional) in nba2001fix.ini, section [launcher]:
 *   Exe=nbawin.exe        game exe to start
 *   Args=                 arguments given to the game before any of ours
 *   Log=0/1               logs\<session>\launcher.log (default on in the Debug build)
 *   WatchGame=1           Debug build: report a crash (exception exit code) when the game closes
 *   Quiet=0/1             no message boxes (for the test harness): refusals and warnings stop
 *                         the start and are only logged; exit code 2 exe refused, 1 other failure
 *
 * Both builds wait for the game to close (no window, no CPU use) and log its exit code.
 */
#define WIN32_LEAN_AND_MEAN
#include "nba2001_cxx.h"   /* C++ build settings, first (0.7.15) */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "nba2001_build.h"

NBA2001_C_BEGIN
static char g_dir[MAX_PATH];
static HANDLE g_log = INVALID_HANDLE_VALUE;

static void lg(const char *fmt, ...)
{
    char buf[1024];
    int n;
    va_list ap;
    DWORD w;
    SYSTEMTIME st;
    if (g_log == INVALID_HANDLE_VALUE) return;
    GetLocalTime(&st);
    n = _snprintf(buf, 32, "[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    va_start(ap, fmt);
    n += _vsnprintf(buf + n, sizeof buf - n - 3, fmt, ap);
    va_end(ap);
    if (n < 0 || n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';
    WriteFile(g_log, buf, (DWORD)n, &w, NULL);
}

#if NBA2001_DEBUG
/* newest crash\*.txt written since 'since' (file time), or "" */
/* the core's crash report for this start: logs\<session>\crash.txt */
static int file_exists(const char *p);
static void newest_crash_report(const FILETIME *since, char *out, int cap)
{
    char ses[128], path[MAX_PATH];
    (void)since;
    out[0] = 0;
    nba2001_log_session(ses, sizeof ses);
    _snprintf(path, sizeof path, "%slogs\\%s\\crash.txt", g_dir, ses);
    if (file_exists(path)) _snprintf(out, cap, "logs\\%s\\crash.txt\n", ses);
}
#endif

#include "nba2001_sha256.h"
#include "nba2001_exe.h"

static int g_quiet;
static int box(const char *text, UINT flags)
{
    if (g_quiet) { lg("message not shown (Quiet=1): %s", text); return IDNO; }
    return MessageBoxA(NULL, text, "NBA Live 2001 launcher", flags);
}

static int file_exists(const char *p);

/* FileVersion string of one of our files ("" if it has none) */
static void file_version(const char *name, char *out, int cap)
{
    char path[MAX_PATH];
    DWORD h, n;
    void *buf, *val;
    UINT len;
    out[0] = 0;
    _snprintf(path, sizeof path, "%s%s", g_dir, name);
    n = GetFileVersionInfoSizeA(path, &h);
    if (!n || !(buf = HeapAlloc(GetProcessHeap(), 0, n))) return;
    if (GetFileVersionInfoA(path, 0, n, buf) && VerQueryValueA(buf, "\\StringFileInfo\\0c0904b0\\FileVersion", &val, &len) && len)
        _snprintf(out, cap, "%s", (char *)val);
    out[cap - 1] = 0;
    HeapFree(GetProcessHeap(), 0, buf);
}

/*
 * Our files must come from one build: nba2001core.dll and ddraw.dll carry the same version line as this
 * launcher (thrashlog.dll and ddrawlog.dll too when they are there). A ddraw.dll from somewhere else (dgVoodoo, say) shows up
 * here as "not one of our files". Returns 0 to stop.
 */
static int check_versions(void)
{
    static const char *files[] = { "nba2001core.dll", "ddraw.dll", "thrashlog.dll", "ddrawlog.dll" };
    char msg[1500], v[128], want[128];
    int i, bad = 0, len;
    _snprintf(want, sizeof want, "%s %s (%s)", NBA2001_VERSION, NBA2001_BUILD_NAME, NBA2001_BUILD_STAMP);
    want[sizeof want - 1] = 0;
    len = _snprintf(msg, sizeof msg, "These files do not match this launcher (%s):\n\n", want);
    for (i = 0; i < 4; i++) {
        char path[MAX_PATH];
        int missing;
        _snprintf(path, sizeof path, "%s%s", g_dir, files[i]);
        missing = !file_exists(path);
        if (missing && i >= 2) continue;                          /* the loggers are optional */
        file_version(files[i], v, sizeof v);
        lg("%-16s %s", files[i], missing ? "missing" : v[0] ? v : "no version");
        if (strcmp(v, want) != 0) {
            bad = 1;
            len += _snprintf(msg + len, sizeof msg - len, "%s: %s\n", files[i], missing ? "missing" : v[0] ? v : "not one of our files (no version)");
        }
    }
    if (!bad) return 1;
    _snprintf(msg + len, sizeof msg - len, "\nCopy all files from one release (Main or Debug) into the game folder.\n"
              "Start the game anyway?");
    msg[sizeof msg - 1] = 0;
    return box(msg, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
}

/* 1 = start the game, 0 = stop */
static int check_exe(const char *exe)
{
    DWORD size = 0;
    char hex[65], msg[1024];
    int kind = exe_identify(exe, &size, hex);
    if (kind == EXE_UNREADABLE) {
        lg("exe check: could not read %s (error %lu)", exe, GetLastError());
        return 1;   /* CreateProcess will report it */
    }
    lg("exe check: %s, %lu bytes, SHA-256 %s", exe, size, hex);
    if (kind == EXE_NLSC) { lg("exe check: the NLSC Windows 10 Fix nbawin.exe, the reference exe"); return 1; }
    if (kind == EXE_RETAIL) {
        lg("exe check: the disc's SafeDisc exe: refused");
        box("This nbawin.exe is the one from the disc. It is protected with SafeDisc, which cannot run on "
            "Windows 10 or 11.\n\nUse the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
            "(for owners of the original disc, from www.nba-live.com).", MB_ICONERROR);
        return 0;
    }
    if (kind == EXE_CRACKED) {
        lg("exe check: the disc's exe with a crack loader added: refused");
        box("This nbawin.exe is the disc's exe with a third-party crack loader added. It is not supported.\n\n"
            "Use the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
            "(for owners of the original disc, from www.nba-live.com).", MB_ICONERROR);
        return 0;
    }
    lg("exe check: unknown exe");
    _snprintf(msg, sizeof msg, "%s is not the nbawin.exe these fixes are made for (%lu bytes; the NBA Live Series "
              "Center Windows 10 Fix exe is 3,575,808 bytes).\n\nOnly the general fixes would apply. "
              "Start the game anyway?", exe, size);
    msg[sizeof msg - 1] = 0;
    return box(msg, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
}

static void fail(const char *fmt, const char *a, DWORD err)
{
    char msg[1024];
    _snprintf(msg, sizeof msg, fmt, a, err);
    msg[sizeof msg - 1] = 0;
    box(msg, MB_ICONERROR);
}

static int file_exists(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* Settings survive updates: releases ship nba2001fix.ini.default, never nba2001fix.ini.
   On the first start (no nba2001fix.ini yet) the user's nba2001fix.ini is made from the
   default; after that it is never replaced, so copying a new release over an
   install keeps the user's settings (including the in-game Enhanced Options).
   Returns 0 kept the existing file, 1 created, 2 neither file exists,
   -1 the copy failed (the game then runs on built-in defaults). */
static int make_ini(const char *ini)
{
    char def[MAX_PATH];
    if (file_exists(ini)) return 0;
    _snprintf(def, sizeof def, "%s.default", ini);
    def[sizeof def - 1] = 0;
    if (!file_exists(def)) return 2;
    return CopyFileA(def, ini, TRUE) ? 1 : -1;   /* TRUE: never overwrite */
}

/* the part of our command line after the program name */
static const char *passthrough_args(void)
{
    const char *c = GetCommandLineA();
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
    else while (*c && *c != ' ' && *c != '\t') c++;
    while (*c == ' ' || *c == '\t') c++;
    return c;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char ini[MAX_PATH], exe[MAX_PATH], exe_name[MAX_PATH], args[256], cmdline[2048], dll[MAX_PATH], evname[64];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    LPVOID remote;
    SIZE_T wrote;
    HANDLE ready;
    FARPROC loadlib;
    char *s;
    DWORD wr;
    int ini_made;
    (void)inst; (void)prev; (void)cmd; (void)show;

    GetModuleFileNameA(NULL, g_dir, sizeof g_dir);
    s = strrchr(g_dir, '\\');
    if (s) s[1] = 0;
    _snprintf(ini, sizeof ini, "%snba2001fix.ini", g_dir);
    ini_made = make_ini(ini);
    if (GetPrivateProfileIntA("launcher", "Log", NBA2001_LOG_DEFAULT, ini)) {
        char lp[MAX_PATH];
        nba2001_log_path(g_dir, "launcher.log", lp, sizeof lp);
        g_log = CreateFileA(lp, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    lg("NBA Live 2001 launcher %s, folder %s", NBA2001_VERSION_LINE, g_dir);
    lg("settings: %s", ini_made == 1 ? "nba2001fix.ini created from nba2001fix.ini.default (first start)" :
                       ini_made < 0 ? "no nba2001fix.ini and it could not be created from nba2001fix.ini.default (built-in defaults)" :
                       ini_made == 2 ? "no nba2001fix.ini or nba2001fix.ini.default (built-in defaults)" : "using the existing nba2001fix.ini");
    g_quiet = (int)GetPrivateProfileIntA("launcher", "Quiet", 0, ini);

    GetPrivateProfileStringA("launcher", "Exe", "", exe_name, sizeof exe_name, ini);
    if (exe_name[0]) {
        _snprintf(exe, sizeof exe, "%s%s", g_dir, exe_name);
    } else {
        _snprintf(exe, sizeof exe, "%snbawin.exe", g_dir);
    }
    if (!file_exists(exe)) {
        fail("Could not find the game exe (nbawin.exe) in\n%s\n\nCopy NBALive2001.exe and the other release files into "
             "the game folder, next to nbawin.exe.", g_dir, 0);
        return 1;
    }
    if (!check_versions()) { lg("stopped: file versions do not match"); if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log); return 3; }
    if (!check_exe(exe)) { lg("stopped: exe refused"); if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log); return 2; }
    _snprintf(dll, sizeof dll, "%snba2001core.dll", g_dir);
    if (!file_exists(dll)) {
        fail("nba2001core.dll is missing from\n%s", g_dir, 0);
        return 1;
    }
    GetPrivateProfileStringA("launcher", "Args", "", args, sizeof args, ini);
    _snprintf(cmdline, sizeof cmdline, "\"%s\" %s %s", exe, args, passthrough_args());
    cmdline[sizeof cmdline - 1] = 0;

    {
        DWORD code = 0;
        {   /* each game start logs to its own folder (logs\<date>_<time>_<version>_<build>_<PC>) */
            char ses[128];
            nba2001_log_session(ses, sizeof ses);
            lg("logs for this start: logs\\%s", ses);
        }
        lg("starting: %s", cmdline);
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        if (!CreateProcessA(exe, cmdline, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, g_dir, &si, &pi)) {
            fail("Could not start %s (error %lu)", exe, GetLastError());
            return 1;
        }

        /* the core DLL signals this event once it has finished its setup */
        _snprintf(evname, sizeof evname, "NBA2001CORE_READY_%lu", pi.dwProcessId);
        ready = CreateEventA(NULL, TRUE, FALSE, evname);

        remote = VirtualAllocEx(pi.hProcess, NULL, strlen(dll) + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        loadlib = GetProcAddress(GetModuleHandleA("kernel32.dll"), "LoadLibraryA");
        if (!remote || !WriteProcessMemory(pi.hProcess, remote, dll, strlen(dll) + 1, &wrote) ||
            !QueueUserAPC((PAPCFUNC)loadlib, pi.hThread, (ULONG_PTR)remote)) {
            DWORD e = GetLastError();
            TerminateProcess(pi.hProcess, 1);
            fail("Could not load nba2001core.dll into the game%s (error %lu)", "", e);
            return 1;
        }
        ResumeThread(pi.hThread);

        wr = ready ? WaitForSingleObject(ready, 15000) : WAIT_FAILED;
        if (wr != WAIT_OBJECT_0) {
            GetExitCodeProcess(pi.hProcess, &code);
            if (code == STILL_ACTIVE)
                box("The game started but nba2001core.dll did not report in.\n"
                    "The registry and install folder answers may not be active.\n"
                    "Set Log=1 under [core] in nba2001fix.ini and see core.log in the logs folder.", MB_ICONWARNING);
        }
        lg("game started (process %lu), core %s", pi.dwProcessId, wr == WAIT_OBJECT_0 ? "ready" : "did not report in");

        /* both builds wait for the game (no window, no CPU use) and log how it closed */
        {
#if NBA2001_DEBUG
            FILETIME start;
            SYSTEMTIME now;
            GetSystemTime(&now);
            SystemTimeToFileTime(&now, &start);
            {   /* reports are stamped to the second: allow for that */
                ULARGE_INTEGER u; u.LowPart = start.dwLowDateTime; u.HighPart = start.dwHighDateTime;
                u.QuadPart -= 10000000ULL * 120; start.dwLowDateTime = u.LowPart; start.dwHighDateTime = u.HighPart;
            }
#endif
            WaitForSingleObject(pi.hProcess, INFINITE);
            code = 0;
            GetExitCodeProcess(pi.hProcess, &code);
            lg("game closed, exit code 0x%08lx", code);
#if NBA2001_DEBUG
            if (code >= 0xC0000000u && GetPrivateProfileIntA("launcher", "WatchGame", 1, ini)) {
                char rep[MAX_PATH], msg[1200];
                newest_crash_report(&start, rep, sizeof rep);
                lg("crash report: %s", rep[0] ? rep : "none written");
                _snprintf(msg, sizeof msg, "NBA Live 2001 crashed (exception 0x%08lX).\n\n%s%s%s"
                          "The logs folder has the details of this session.", code,
                          rep[0] ? "Crash report: " : "No crash report was written.\n", rep[0] ? rep : "",
                          rep[0] ? " (and the .dmp file with the same name)\n" : "");
                msg[sizeof msg - 1] = 0;
                box(msg, MB_ICONERROR);
            }
#endif
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (ready) CloseHandle(ready);
        ready = NULL;
    }
    if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log);
    return 0;
}
NBA2001_C_END
