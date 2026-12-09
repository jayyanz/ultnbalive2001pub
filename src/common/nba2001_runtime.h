/*
 * What the core and the wrapper share at run time (C++ style level 1, Release 3): the time since
 * the start, the log file written a line at a time, a section of ultnbalive2001.ini, and a module's
 * import table. Include after nba2001_types.h.
 *
 * Everything is in an unnamed namespace: the core has no .def file, so the linker exports every
 * global name in it, and a class function that is not folded into its callers would join its
 * export table. No constructors: a global object is all zero until init() (DllMain).
 */
#ifndef NBA2001_RUNTIME_H
#define NBA2001_RUNTIME_H

#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "nba2001_types.h"
#ifdef NBA2001_KIT
#include "nba2001_kit.h"
#endif

namespace nba2001 {
namespace {

/* Time since init(). */
class Stopwatch {
public:
    void init() { QueryPerformanceFrequency(&freq_); QueryPerformanceCounter(&start_); }
    LONGLONG ticks_per_second() const { return freq_.QuadPart; }
    double ticks_to_ms(LONGLONG ticks) const { return (double)ticks * 1000.0 / (double)freq_.QuadPart; }
    double now_ms() const
    {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return ticks_to_ms(t.QuadPart - start_.QuadPart);
    }

private:
    LARGE_INTEGER freq_, start_;
};

/* A log file: a time and a line per call, written at once (the game may be ended at any moment). */
class LineLog {
public:
    enum { kLongestLine = 2400 };

    /* line_cap: lines are cut at this length, kLongestLine at most. redact (may be null): takes the PC name, user name and
       folder paths out of a line, in place (standard 10: logs hold no personal details, but on our test PCs) */
    void init(const Stopwatch *time, int line_cap, void (*redact)(char *, int) = NULL)
    { cs_.init(); file_ = INVALID_HANDLE_VALUE; time_ = time; line_cap_ = line_cap; redact_ = redact; }
    void open(const char *path)
    {
        file_ = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    void line(const char *fmt, ...)
    {
        char buf[kLongestLine];
        int n;
        va_list ap;
        DWORD w;
        if (file_ == INVALID_HANDLE_VALUE) return;
        n = _snprintf(buf, 32, "[%9.1f ms] ", time_->now_ms());
        va_start(ap, fmt);
        n += _vsnprintf(buf + n, line_cap_ - n - 3, fmt, ap);
        va_end(ap);
        if (n < 0 || n > line_cap_ - 3) n = line_cap_ - 3;
        if (redact_) { buf[n] = 0; redact_(buf, line_cap_ - 3); n = (int)strlen(buf); }
        buf[n++] = '\r';
        buf[n++] = '\n';
        Lock lock(cs_);
        WriteFile(file_, buf, (DWORD)n, &w, NULL);
    }

private:
    HANDLE file_;
    CriticalSection cs_;
    const Stopwatch *time_;
    int line_cap_;
    void (*redact_)(char *, int);
};

/* One section of ultnbalive2001.ini in the game folder. Through the kit where it is built in (a safe start's values
   included), through Windows' profile functions in the loader. */
class IniSection {
public:
    void init(const char *game_dir, const char *section)
    {
        _snprintf(path_, sizeof path_, "%sultnbalive2001.ini", game_dir);
        section_ = section;
#ifdef NBA2001_KIT
        kit_settings(game_dir);
#endif
    }
#ifdef NBA2001_KIT
    int get_int(const char *key, int def) const { std::string v = kit::get(section_, key, ""); char *e; long n = strtol(v.c_str(), &e, 10); return e == v.c_str() ? (v.empty() ? def : 0) : (int)n; }
    void get_text(const char *key, const char *def, char *out, int cap) const { std::string v = kit::get(section_, key, def); _snprintf(out, (size_t)cap, "%s", v.c_str()); out[cap - 1] = 0; }
    bool set(const char *key, const char *value) const { return kit::set(section_, key, value); }
#else
    int get_int(const char *key, int def) const { return (int)GetPrivateProfileIntA(section_, key, def, path_); }
    void get_text(const char *key, const char *def, char *out, int cap) const { GetPrivateProfileStringA(section_, key, def, out, (DWORD)cap, path_); }
#endif

private:
    char path_[MAX_PATH];
    const char *section_;
};

/* A loaded module's import table. */
class ImportTable {
public:
    explicit ImportTable(HMODULE mod) : base_((BYTE *)mod) {}

    /* point the module's import of dll!fn at repl; returns the function it pointed at, NULL if it has no such import */
    void *hook(const char *dll, const char *fn, void *repl) const
    {
        IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base_;
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base_ + dos->e_lfanew);
        IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        IMAGE_IMPORT_DESCRIPTOR *imp;
        if (!dd->VirtualAddress) return NULL;
        for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(base_ + dd->VirtualAddress); imp->Name; imp++) {
            IMAGE_THUNK_DATA *names, *addrs;
            if (_stricmp((char *)(base_ + imp->Name), dll)) continue;
            names = (IMAGE_THUNK_DATA *)(base_ + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
            addrs = (IMAGE_THUNK_DATA *)(base_ + imp->FirstThunk);
            for (; names->u1.AddressOfData; names++, addrs++) {
                IMAGE_IMPORT_BY_NAME *ibn;
                DWORD old;
                void *orig;
                if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
                ibn = (IMAGE_IMPORT_BY_NAME *)(base_ + names->u1.AddressOfData);
                if (strcmp((char *)ibn->Name, fn)) continue;
                orig = (void *)(uintptr_t)addrs->u1.Function;
                if (orig == repl) return orig;   /* already ours */
                if (!VirtualProtect(&addrs->u1.Function, 4, PAGE_EXECUTE_READWRITE, &old)) return NULL;
                addrs->u1.Function = (DWORD)(uintptr_t)repl;
                VirtualProtect(&addrs->u1.Function, 4, old, &old);
                return orig;
            }
        }
        return NULL;
    }

    /* the same for an import by number; returns the function it pointed at, NULL if not found */
    void *hook_ordinal(const char *dll, WORD ordinal, void *repl) const
    {
        IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base_;
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base_ + dos->e_lfanew);
        IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        IMAGE_IMPORT_DESCRIPTOR *imp;
        if (!dd->VirtualAddress) return NULL;
        for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(base_ + dd->VirtualAddress); imp->Name; imp++) {
            IMAGE_THUNK_DATA *names, *addrs;
            if (_stricmp((char *)(base_ + imp->Name), dll) || !imp->OriginalFirstThunk) continue;
            names = (IMAGE_THUNK_DATA *)(base_ + imp->OriginalFirstThunk);
            addrs = (IMAGE_THUNK_DATA *)(base_ + imp->FirstThunk);
            for (; names->u1.AddressOfData; names++, addrs++) {
                DWORD old;
                void *orig;
                if (!IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) || IMAGE_ORDINAL(names->u1.Ordinal) != ordinal) continue;
                orig = (void *)(uintptr_t)addrs->u1.Function;
                if (!VirtualProtect(&addrs->u1.Function, 4, PAGE_EXECUTE_READWRITE, &old)) return NULL;
                addrs->u1.Function = (DWORD)(uintptr_t)repl;
                VirtualProtect(&addrs->u1.Function, 4, old, &old);
                return orig;
            }
        }
        return NULL;
    }

private:
    BYTE *base_;
};

}  /* unnamed namespace */
}  /* namespace nba2001 */

#endif
