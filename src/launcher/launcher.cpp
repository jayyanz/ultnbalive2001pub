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
 *
 * C++ style level 1 (Release 3): namespace nba2001::launcher, classes Log, Game (the started
 * process, its handles closed on their own) and Launcher. WinMain keeps its C name through
 * <windows.h>.
 */
#define WIN32_LEAN_AND_MEAN
#include "nba2001_cxx.h"   /* C++ build settings, first (0.7.15) */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "nba2001_build.h"
#include "nba2001_types.h"
#include "nba2001_sha256.h"
#include "nba2001_exe.h"

namespace nba2001 {
namespace launcher {

/* exit codes */
enum Result { kStarted = 0, kFailed = 1, kExeRefused = 2, kVersionsDiffer = 3 };

constexpr char kTitle[] = "NBA Live 2001 launcher";
constexpr DWORD kCoreReadyWaitMs = 15000;

/* logs\<session>\launcher.log: a time and a line per call; nothing is written until it is opened */
class Log {
public:
    void open(const char *path)
    {
        file_.reset(CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL));
    }
    void line(const char *fmt, ...)
    {
        char buf[1024];
        int n;
        va_list ap;
        DWORD w;
        SYSTEMTIME st;
        if (!file_.ok()) return;
        GetLocalTime(&st);
        n = _snprintf(buf, 32, "[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
        va_start(ap, fmt);
        n += _vsnprintf(buf + n, sizeof buf - n - 3, fmt, ap);
        va_end(ap);
        if (n < 0 || n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
        buf[n++] = '\r';
        buf[n++] = '\n';
        WriteFile(file_, buf, (DWORD)n, &w, NULL);
    }

private:
    Handle file_;
};

static bool file_exists(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* the part of our command line after the program name */
static const char *passthrough_args()
{
    const char *c = GetCommandLineA();
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
    else while (*c && *c != ' ' && *c != '\t') c++;
    while (*c == ' ' || *c == '\t') c++;
    return c;
}

/* The game process, started suspended; its handles are closed when this goes out of scope. */
class Game {
public:
    Game() : id_(0) {}

    bool start(const char *exe, char *cmdline, const char *dir)
    {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        if (!CreateProcessA(exe, cmdline, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, dir, &si, &pi)) return false;
        process_.reset(pi.hProcess); thread_.reset(pi.hThread); id_ = pi.dwProcessId;
        return true;
    }

    DWORD id() const { return id_; }

    /* queue LoadLibraryA(dll) on the main thread: Windows runs it before the exe's entry point */
    bool load_dll(const char *dll)
    {
        SIZE_T wrote;
        LPVOID remote = VirtualAllocEx(process_, NULL, strlen(dll) + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        FARPROC loadlib = GetProcAddress(GetModuleHandleA("kernel32.dll"), "LoadLibraryA");
        return remote && WriteProcessMemory(process_, remote, dll, strlen(dll) + 1, &wrote) &&
               QueueUserAPC((PAPCFUNC)loadlib, thread_, (ULONG_PTR)remote);
    }

    void resume() { ResumeThread(thread_); }
    void kill() { TerminateProcess(process_, 1); }
    DWORD exit_code() const { DWORD code = 0; GetExitCodeProcess(process_, &code); return code; }
    void wait() { WaitForSingleObject(process_, INFINITE); }

private:
    Handle process_, thread_;
    DWORD id_;
};

class Launcher {
public:
    Launcher() : quiet_(false) { dir_[0] = ini_[0] = 0; }

    Result run()
    {
        char exe[MAX_PATH], exe_name[MAX_PATH], args[256], cmdline[2048], dll[MAX_PATH], evname[64];
        char *s;
        DWORD wr;
        int ini_made;

        GetModuleFileNameA(NULL, dir_, sizeof dir_);
        s = strrchr(dir_, '\\');
        if (s) s[1] = 0;
        _snprintf(ini_, sizeof ini_, "%snba2001fix.ini", dir_);
        ini_made = make_ini();
        if (GetPrivateProfileIntA("launcher", "Log", NBA2001_LOG_DEFAULT, ini_)) {
            char lp[MAX_PATH];
            nba2001_log_path(dir_, "launcher.log", lp, sizeof lp);
            log_.open(lp);
        }
        log_.line("NBA Live 2001 launcher %s, folder %s", NBA2001_VERSION_LINE, dir_);
        log_.line("settings: %s", ini_made == 1 ? "nba2001fix.ini created from nba2001fix.ini.default (first start)" :
                           ini_made < 0 ? "no nba2001fix.ini and it could not be created from nba2001fix.ini.default (built-in defaults)" :
                           ini_made == 2 ? "no nba2001fix.ini or nba2001fix.ini.default (built-in defaults)" : "using the existing nba2001fix.ini");
        quiet_ = GetPrivateProfileIntA("launcher", "Quiet", 0, ini_) != 0;

        GetPrivateProfileStringA("launcher", "Exe", "", exe_name, sizeof exe_name, ini_);
        if (exe_name[0]) {
            _snprintf(exe, sizeof exe, "%s%s", dir_, exe_name);
        } else {
            _snprintf(exe, sizeof exe, "%snbawin.exe", dir_);
        }
        if (!file_exists(exe)) {
            fail("Could not find the game exe (nbawin.exe) in\n%s\n\nCopy NBALive2001.exe and the other release files into "
                 "the game folder, next to nbawin.exe.", dir_, 0);
            return kFailed;
        }
        if (!check_versions()) { log_.line("stopped: file versions do not match"); return kVersionsDiffer; }
        if (!check_exe(exe)) { log_.line("stopped: exe refused"); return kExeRefused; }
        _snprintf(dll, sizeof dll, "%snba2001core.dll", dir_);
        if (!file_exists(dll)) {
            fail("nba2001core.dll is missing from\n%s", dir_, 0);
            return kFailed;
        }
        GetPrivateProfileStringA("launcher", "Args", "", args, sizeof args, ini_);
        _snprintf(cmdline, sizeof cmdline, "\"%s\" %s %s", exe, args, passthrough_args());
        cmdline[sizeof cmdline - 1] = 0;

        {   /* each game start logs to its own folder (logs\<date>_<time>_<version>_<build>_<PC>) */
            char ses[128];
            nba2001_log_session(ses, sizeof ses);
            log_.line("logs for this start: logs\\%s", ses);
        }
        log_.line("starting: %s", cmdline);
        Game game;
        if (!game.start(exe, cmdline, dir_)) {
            fail("Could not start %s (error %lu)", exe, GetLastError());
            return kFailed;
        }

        /* the core DLL signals this event once it has finished its setup */
        _snprintf(evname, sizeof evname, "NBA2001CORE_READY_%lu", game.id());
        Handle ready(CreateEventA(NULL, TRUE, FALSE, evname));

        if (!game.load_dll(dll)) {
            DWORD e = GetLastError();
            game.kill();
            fail("Could not load nba2001core.dll into the game%s (error %lu)", "", e);
            return kFailed;
        }
        game.resume();

        wr = ready.ok() ? WaitForSingleObject(ready, kCoreReadyWaitMs) : WAIT_FAILED;
        if (wr != WAIT_OBJECT_0) {
            if (game.exit_code() == STILL_ACTIVE)
                box("The game started but nba2001core.dll did not report in.\n"
                    "The registry and install folder answers may not be active.\n"
                    "Set Log=1 under [core] in nba2001fix.ini and see core.log in the logs folder.", MB_ICONWARNING);
        }
        log_.line("game started (process %lu), core %s", game.id(), wr == WAIT_OBJECT_0 ? "ready" : "did not report in");

        /* both builds wait for the game (no window, no CPU use) and log how it closed */
        game.wait();
        DWORD code = game.exit_code();
        log_.line("game closed, exit code 0x%08lx", code);
#if NBA2001_DEBUG
        if (code >= 0xC0000000u && GetPrivateProfileIntA("launcher", "WatchGame", 1, ini_)) {
            char rep[MAX_PATH], msg[1200];
            crash_report(rep, sizeof rep);
            log_.line("crash report: %s", rep[0] ? rep : "none written");
            _snprintf(msg, sizeof msg, "NBA Live 2001 crashed (exception 0x%08lX).\n\n%s%s%s"
                      "The logs folder has the details of this session.", code,
                      rep[0] ? "Crash report: " : "No crash report was written.\n", rep[0] ? rep : "",
                      rep[0] ? " (and the .dmp file with the same name)\n" : "");
            msg[sizeof msg - 1] = 0;
            box(msg, MB_ICONERROR);
        }
#endif
        return kStarted;
    }

private:
    int box(const char *text, UINT flags)
    {
        if (quiet_) { log_.line("message not shown (Quiet=1): %s", text); return IDNO; }
        return MessageBoxA(NULL, text, kTitle, flags);
    }

    void fail(const char *fmt, const char *a, DWORD err)
    {
        char msg[1024];
        _snprintf(msg, sizeof msg, fmt, a, err);
        msg[sizeof msg - 1] = 0;
        box(msg, MB_ICONERROR);
    }

#if NBA2001_DEBUG
    /* the core's crash report for this start: logs\<session>\crash.txt, or "" */
    void crash_report(char *out, int cap)
    {
        char ses[128], path[MAX_PATH];
        out[0] = 0;
        nba2001_log_session(ses, sizeof ses);
        _snprintf(path, sizeof path, "%slogs\\%s\\crash.txt", dir_, ses);
        if (file_exists(path)) _snprintf(out, cap, "logs\\%s\\crash.txt\n", ses);
    }
#endif

    /* FileVersion string of one of our files ("" if it has none) */
    void file_version(const char *name, char *out, int cap)
    {
        char path[MAX_PATH];
        DWORD h, n;
        void *buf, *val;
        UINT len;
        out[0] = 0;
        _snprintf(path, sizeof path, "%s%s", dir_, name);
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
     * here as "not one of our files". Returns false to stop.
     */
    bool check_versions()
    {
        struct OurFile { const char *name; bool optional; };
        static constexpr OurFile files[] = {
            { "nba2001core.dll", false }, { "ddraw.dll", false },
            { "thrashlog.dll", true }, { "ddrawlog.dll", true } };      /* the loggers are optional */
        char msg[1500], v[128], want[128];
        int len;
        bool bad = false;
        _snprintf(want, sizeof want, "%s %s (%s)", NBA2001_VERSION, NBA2001_BUILD_NAME, NBA2001_BUILD_STAMP);
        want[sizeof want - 1] = 0;
        len = _snprintf(msg, sizeof msg, "These files do not match this launcher (%s):\n\n", want);
        for (const OurFile &f : files) {
            char path[MAX_PATH];
            bool missing;
            _snprintf(path, sizeof path, "%s%s", dir_, f.name);
            missing = !file_exists(path);
            if (missing && f.optional) continue;
            file_version(f.name, v, sizeof v);
            log_.line("%-16s %s", f.name, missing ? "missing" : v[0] ? v : "no version");
            if (strcmp(v, want) != 0) {
                bad = true;
                len += _snprintf(msg + len, sizeof msg - len, "%s: %s\n", f.name, missing ? "missing" : v[0] ? v : "not one of our files (no version)");
            }
        }
        if (!bad) return true;
        _snprintf(msg + len, sizeof msg - len, "\nCopy all files from one release (Main or Debug) into the game folder.\n"
                  "Start the game anyway?");
        msg[sizeof msg - 1] = 0;
        return box(msg, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
    }

    /* true = start the game, false = stop */
    bool check_exe(const char *exe)
    {
        DWORD size = 0;
        char hex[65], msg[1024];
        exe::Kind kind = exe::identify(exe, &size, hex);
        if (kind == exe::Unreadable) {
            log_.line("exe check: could not read %s (error %lu)", exe, GetLastError());
            return true;   /* CreateProcess will report it */
        }
        log_.line("exe check: %s, %lu bytes, SHA-256 %s", exe, size, hex);
        if (kind == exe::Nlsc) { log_.line("exe check: the NLSC Windows 10 Fix nbawin.exe, the reference exe"); return true; }
        if (kind == exe::Retail) {
            log_.line("exe check: the disc's SafeDisc exe: refused");
            box("This nbawin.exe is the one from the disc. It is protected with SafeDisc, which cannot run on "
                "Windows 10 or 11.\n\nUse the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
                "(for owners of the original disc, from www.nba-live.com).", MB_ICONERROR);
            return false;
        }
        if (kind == exe::Cracked) {
            log_.line("exe check: the disc's exe with a crack loader added: refused");
            box("This nbawin.exe is the disc's exe with a third-party crack loader added. It is not supported.\n\n"
                "Use the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
                "(for owners of the original disc, from www.nba-live.com).", MB_ICONERROR);
            return false;
        }
        log_.line("exe check: unknown exe");
        _snprintf(msg, sizeof msg, "%s is not the nbawin.exe these fixes are made for (%lu bytes; the NBA Live Series "
                  "Center Windows 10 Fix exe is 3,575,808 bytes).\n\nOnly the general fixes would apply. "
                  "Start the game anyway?", exe, size);
        msg[sizeof msg - 1] = 0;
        return box(msg, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
    }

    /* Settings survive updates: releases ship nba2001fix.ini.default, never nba2001fix.ini.
       On the first start (no nba2001fix.ini yet) the user's nba2001fix.ini is made from the
       default; after that it is never replaced, so copying a new release over an
       install keeps the user's settings (including the in-game Enhanced Options).
       Returns 0 kept the existing file, 1 created, 2 neither file exists,
       -1 the copy failed (the game then runs on built-in defaults). */
    int make_ini()
    {
        char def[MAX_PATH];
        if (file_exists(ini_)) return 0;
        _snprintf(def, sizeof def, "%s.default", ini_);
        def[sizeof def - 1] = 0;
        if (!file_exists(def)) return 2;
        return CopyFileA(def, ini_, TRUE) ? 1 : -1;   /* TRUE: never overwrite */
    }

    Log log_;
    char dir_[MAX_PATH];           /* our folder (the game folder), with a trailing backslash */
    char ini_[MAX_PATH];
    bool quiet_;
};

}  /* namespace launcher */
}  /* namespace nba2001 */

/* Called by the C runtime; <windows.h> declares it with C linkage. */
int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)inst; (void)prev; (void)cmd; (void)show;
    nba2001::launcher::Launcher launcher;
    return launcher.run();
}
