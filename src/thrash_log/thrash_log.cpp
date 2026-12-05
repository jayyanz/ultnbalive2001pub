/*
 * thrash_log (thrashlog.dll): Debug tool. Sits between nbawin.exe and EA's THRASH 3D
 * driver (dx7z.dll) and forwards every call unchanged. From ultnbalive99's thrash_log.
 *
 * NBA Live 2001 draws through EA's THRASH layer: the exe loads dx7z.dll by name and
 * gets 40 of its 45 stdcall exports with GetProcAddress. This proxy exports the same
 * 45 names, loads the real driver and logs:
 *   - every call to the setup functions (about, init, is, restore, selectdisplay,
 *     setvideomode, window, clip, createwindow, destroywindow, getstate, treset), with
 *     arguments, result and the exe address that made the call;
 *   - the first 40 calls of every other function (lockwindow, unlockwindow, readrect
 *     and writerect: the first 200), the same way;
 *   - one TICK line for every second with calls in it: calls per function, with the time
 *     spent inside the driver and its longest call where that is 0.5 ms or more, and the
 *     pageflip interval (min avg max ms);
 *   - call counts per function at exit.
 * Game exe addresses are plain virtual addresses; other modules are name+offset.
 *
 * How it is put in the way: the exe asks for "dx7z.dll" by name. The core (later)
 * answers that with thrashlog.dll when ThrashLog=1. Until the core exists, the Wine
 * harness (tests/harness.sh) does it in its own copy of the game: the real driver is
 * kept as dx7zreal.dll and this file takes the name dx7z.dll. The game folder on the
 * user's PC is never changed that way.
 * The real driver: environment variable NBA2001_THRASH_REAL (a file name in the game
 * folder), else dx7z.dll, or dx7zreal.dll when this file itself is called dx7z.dll.
 * NBA2001_THRASH_FIRST: detailed calls per function (default 40; 0 = setup calls only).
 * The log is logs\thrash_log.txt in the game folder.
 *
 * C++ in the restricted subset (README "C++ rules"), style level 1 (Release 3): namespace
 * nba2001::thrashlog, class CallLog; the log file is common/nba2001_log.h.
 * extern "C" only where a name is used from outside: the generated thunks (the exports) and
 * the three names their assembly calls (g_real, tl_enter, tl_leave), and DllMain.
 */
#include "nba2001_cxx.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "nba2001_build.h"
#include "nba2001_types.h"
#include "nba2001_log.h"

extern "C" {
#include "thrash_thunks.inc"         /* the 45 exports, g_fn_name and g_fn_argbytes */
void *g_real[THRASH_FN_COUNT];       /* read by the thunks */
void tl_enter(int i, uint32_t *stack);
uint32_t tl_leave(int i, uint32_t result);
}

namespace nba2001 {
namespace thrashlog {

constexpr int kFnCount = THRASH_FN_COUNT;
constexpr int kMaxDepth = 32;        /* nested driver calls per thread */

/* functions logged on every call (set-up), and those with five times the detailed limit */
constexpr const char *kAlways[] = {
    "THRASH_about", "THRASH_init", "THRASH_is", "THRASH_restore", "THRASH_selectdisplay", "THRASH_setvideomode",
    "THRASH_window", "THRASH_clip", "THRASH_createwindow", "THRASH_destroywindow", "THRASH_getstate", "THRASH_treset" };
constexpr const char *kEveryFrame[] = { "THRASH_window", "THRASH_clip", "THRASH_getstate" };   /* not in "times" mode */
constexpr const char *kLongLimit[] = { "THRASH_lockwindow", "THRASH_unlockwindow", "THRASH_readrect", "THRASH_writerect" };

template <int N> static bool one_of(const char *name, const char *const (&list)[N])
{
    for (const char *n : list) if (!strcmp(name, n)) return true;
    return false;
}

/* our buffer for the log file: at namespace scope so it stays out of the file */
static char g_log_buf[1 << 16];

/* "EXE!0x004a1234" for the game exe, "name.dll+0x1234" for other modules */
static void where(uint32_t a, char *out, int cap)
{
    HMODULE m = NULL;
    char path[MAX_PATH], *b;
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

/* a function's name without the leading underscore and the @bytes */
static void name_of(int i, char *out, int cap)
{
    const char *n = g_fn_name[i] + 1;
    int k = 0;
    while (n[k] && n[k] != '@' && k < cap - 1) { out[k] = n[k]; k++; }
    out[k] = 0;
}

/*
 * The call log. One global object, all zero until start() (no constructor: nothing here may
 * depend on the C runtime having run constructors before DllMain).
 */
class CallLog {
public:
    void start(HINSTANCE self)
    {
        char dir[MAX_PATH], real[MAX_PATH], name[64], path[MAX_PATH], me[MAX_PATH], env[64], *s, *b;
        const char *base;
        int i, missing = 0;
        log_.init(g_log_buf, sizeof g_log_buf, 1024);
        tls_ = TlsAlloc();
        first_ = 40; pageflip_ = -1; pf_min_ = 1e9;
        GetModuleFileNameA(NULL, dir, sizeof dir);           /* game folder */
        s = strrchr(dir, '\\');
        if (s) s[1] = 0;
        _snprintf(path, sizeof path, "%slogs", dir);
        CreateDirectoryA(path, NULL);
        _snprintf(path, sizeof path, "%slogs\\thrash_log.txt", dir);
        log_.open(path);
        if (GetEnvironmentVariableA("NBA2001_THRASH_FIRST", env, sizeof env)) first_ = atoi(env);
        /* "times": only the per-second TICK lines and the set-up calls made once; nothing per frame.
           (window, clip and getstate are called every frame: logged in full they made a 600 MB file in half an hour.) */
        if (GetEnvironmentVariableA("NBA2001_THRASH_MODE", env, sizeof env) && !strcmp(env, "times")) { times_only_ = true; first_ = 0; }
        {   /* never unloaded: the game frees the driver at exit while our ticker thread may still be running */
            HMODULE pin;
            GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCSTR)(uintptr_t)tl_enter, &pin);
        }
        GetModuleFileNameA(self, me, sizeof me);
        b = strrchr(me, '\\');
        base = b ? b + 1 : me;
        if (!GetEnvironmentVariableA("NBA2001_THRASH_REAL", name, sizeof name))
            _snprintf(name, sizeof name, "%s", lstrcmpiA(base, "dx7z.dll") ? "dx7z.dll" : "dx7zreal.dll");
        _snprintf(real, sizeof real, "%s%s", dir, name);
        log_.line("thrash_log %s (THRASH call log), game folder %s", NBA2001_VERSION_LINE, dir);
        log_.line("this proxy: %s; command line: %s", me, GetCommandLineA());
        for (i = 0; i < kFnCount; i++) {
            char nm[40];
            name_of(i, nm, sizeof nm);
            always_[i] = one_of(nm, kAlways) && !(times_only_ && one_of(nm, kEveryFrame));
            limit_[i] = one_of(nm, kLongLimit) ? first_ * 5 : first_;
            if (!strcmp(nm, "THRASH_pageflip")) pageflip_ = i;
        }
        real_mod_ = LoadLibraryA(real);
        if (!real_mod_) {
            log_.line("FATAL: could not load the real driver %s (error %lu)", real, GetLastError());
            log_.flush();
            MessageBoxA(NULL, "thrash_log could not load the real THRASH driver (dx7z.dll).\n"
                              "See logs\\thrash_log.txt.", "NBA Live 2001 thrash_log", MB_ICONERROR);
            ExitProcess(2);
        }
        log_.line("real driver: %s loaded at 0x%08lx", real, (unsigned long)(uintptr_t)real_mod_);
        for (i = 0; i < kFnCount; i++) {
            g_real[i] = (void *)GetProcAddress(real_mod_, g_fn_name[i]);
            if (!g_real[i]) { log_.line("WARNING: real driver has no %s", g_fn_name[i]); missing++; }
        }
        log_.line("%d of %d functions found in the real driver", kFnCount - missing, kFnCount);
        log_.flush();
        ticker_ = CreateThread(NULL, 0, ticker_thread, this, 0, NULL);
    }

    void stop()
    {
        int i;
        char line[1600];
        int n = _snprintf(line, sizeof line, "call counts at exit:");
        stop_ = 1;
        for (i = 0; i < kFnCount; i++)
            if (count_[i] && n < (int)sizeof line - 48) {
                char nm[40];
                name_of(i, nm, sizeof nm);
                n += _snprintf(line + n, sizeof line - n, " %s=%ld", nm + 7, (long)count_[i]);
            }
        log_.line("%s", line);
        log_.close();
    }

    /* before the real call; stack[0] = return address, stack[1..] = args */
    void enter(int i, uint32_t *stack)
    {
        ThreadStack *t = thread_stack();
        LONG c = InterlockedIncrement(&count_[i]);
        bool logit;
        InterlockedIncrement(&sec_count_[i]);
        if (i == pageflip_) {
            double now = log_.now_ms();
            if (pf_last_ > 0) {
                double d = now - pf_last_;
                if (d < pf_min_) pf_min_ = d;
                if (d > pf_max_) pf_max_ = d;
                pf_sum_ += d;
                pf_n_++;
            }
            pf_last_ = now;
        }
        logit = always_[i] || c <= limit_[i];
        if (logit) {
            char nm[40], at[96], args[200];
            int k, n = 0, na = g_fn_argbytes[i] / 4;
            name_of(i, nm, sizeof nm);
            where(stack[0], at, sizeof at);
            args[0] = 0;
            for (k = 0; k < na && n < (int)sizeof args - 24; k++) {
                uint32_t v = stack[1 + k];
                n += _snprintf(args + n, sizeof args - n, v < 0x10000 ? "%s%lu" : "%s0x%08lx", k ? ", " : "", (unsigned long)v);
            }
            log_.line("%-20s #%-5ld (%s)  from %s  tid %lu", nm, (long)c, args, at, GetCurrentThreadId());
        }
        if (t && t->depth < kMaxDepth) {
            t->ret[t->depth] = stack[0];
            t->logged[t->depth] = (char)logit;
            t->t0[t->depth] = log_.now_ms();                 /* last, so that our own logging is not counted */
        }
        if (t) t->depth++;
    }

    /* after the real call; returns the game's return address */
    uint32_t leave(int i, uint32_t result)
    {
        ThreadStack *t = thread_stack();
        uint32_t ret = 0;
        bool logged = false;
        if (t && t->depth > 0) {
            t->depth--;
            if (t->depth < kMaxDepth) {
                double d = log_.now_ms() - t->t0[t->depth];
                ret = t->ret[t->depth]; logged = t->logged[t->depth] != 0;
                sec_ms_[i] += d;
                if (d > sec_max_[i]) sec_max_[i] = d;
            }
        }
        if (logged && g_fn_argbytes[i] >= 0) {
            char nm[40];
            name_of(i, nm, sizeof nm);
            log_.line("%-20s   -> 0x%08lx (%ld)", nm, (unsigned long)result, (long)result);
        }
        if (!ret) {   /* deeper than 32 nested calls: cannot happen with this driver */
            log_.line("FATAL: return address lost in %s", g_fn_name[i]);
            log_.flush();
            ExitProcess(3);
        }
        return ret;
    }

private:
    /* per-thread stack of the game's return addresses while the real driver runs */
    struct ThreadStack { int depth; uint32_t ret[kMaxDepth]; char logged[kMaxDepth]; double t0[kMaxDepth]; };

    ThreadStack *thread_stack()
    {
        ThreadStack *t = (ThreadStack *)TlsGetValue(tls_);
        if (!t) {
            t = (ThreadStack *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *t);
            TlsSetValue(tls_, t);
        }
        return t;
    }

    static DWORD WINAPI ticker_thread(LPVOID self) { ((CallLog *)self)->ticker(); return 0; }

    /* one TICK line for every second with calls in it */
    void ticker()
    {
        while (!stop_) {
            int i, n = 0;
            bool any = false;
            char line[1400];
            Sleep(1000);
            n = _snprintf(line, sizeof line, "TICK");
            for (i = 0; i < kFnCount; i++) {
                LONG c = InterlockedExchange(&sec_count_[i], 0);
                if (c && n < (int)sizeof line - 48) {
                    char nm[40];
                    name_of(i, nm, sizeof nm);
                    /* name=calls, and where the time is worth showing: /ms in the driver in this second/longest call */
                    if (sec_ms_[i] >= 0.5) n += _snprintf(line + n, sizeof line - n, " %s=%ld/%.0fms/%.1f", nm + 7, (long)c, sec_ms_[i], sec_max_[i]);
                    else n += _snprintf(line + n, sizeof line - n, " %s=%ld", nm + 7, (long)c);   /* without "THRASH_" */
                    sec_ms_[i] = 0; sec_max_[i] = 0;
                    any = true;
                }
            }
            if (pf_n_ && n < (int)sizeof line - 80) {
                n += _snprintf(line + n, sizeof line - n, "  | pageflip ms %.1f %.1f %.1f", pf_min_, pf_sum_ / pf_n_, pf_max_);
                pf_min_ = 1e9; pf_max_ = 0; pf_sum_ = 0; pf_n_ = 0;
            }
            if (any) log_.line("%s", line);
            log_.flush();
        }
    }

    BufferedLog log_;
    HMODULE real_mod_;
    DWORD tls_;
    int first_;                      /* detailed calls per function (NBA2001_THRASH_FIRST) */
    bool times_only_;
    volatile LONG count_[kFnCount], sec_count_[kFnCount];
    bool always_[kFnCount];
    int limit_[kFnCount];
    double sec_ms_[kFnCount], sec_max_[kFnCount];    /* time inside the driver, per function */
    int pageflip_;
    double pf_last_, pf_min_, pf_max_, pf_sum_;
    long pf_n_;
    volatile LONG stop_;
    HANDLE ticker_;
};

static CallLog g_calls;

}  /* namespace thrashlog */
}  /* namespace nba2001 */

/* the two entry points the thunks' assembly calls (C names) */
void tl_enter(int i, uint32_t *stack) { nba2001::thrashlog::g_calls.enter(i, stack); }
uint32_t tl_leave(int i, uint32_t result) { return nba2001::thrashlog::g_calls.leave(i, result); }

extern "C" BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        nba2001::thrashlog::g_calls.start(inst);
    } else if (reason == DLL_PROCESS_DETACH) {
        nba2001::thrashlog::g_calls.stop();
    }
    return TRUE;
}
