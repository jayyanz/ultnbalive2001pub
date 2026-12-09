/*
 * ultnbalive2001-<version>-setup.exe: full portable install of NBA Live 2001 from the user's own disc.
 *
 * What it does (project doc nba2001-install-and-registry.md, section 4):
 *  1. Checks the source is the NBA Live 2001 PC disc (a drive, a mounted ISO or a copied
 *     disc folder): it must hold cscripts\xpaths.cfg, dx7z.dll, setup\setup.inx and
 *     db\origdb\PLAYERS.DBF. Both pressings are handled (the later one adds a CD menu,
 *     its data and the manual as PDFs, none of them game files).
 *  2. Copies every game folder and root game file (the original setup's Custom set, all
 *     components), keeping the layout; skips the disc-only files (setup, DirectX, Support,
 *     autorun launcher and its autorun folder, uninstaller, SafeDisc files, the disc's nbawin.exe, and the later
 *     pressing's automenu.*, ndat and eDocs). Read-only
 *     flags from the disc are cleared and file times kept. Every copy is checked by size.
 *  3. Makes the folders that are empty on the disc (media, saves, db and stat folders).
 *  4. Copies the user's NLSC "Windows 10 fix" nbawin.exe, checked by size and SHA-256.
 *     The retail SafeDisc exe and the cracked copy are refused with an explanation.
 *  5. Writes our own fix files, which it carries after its last byte (tools/pack_payload.py: the loader
 *     dinput.dll, the core, the wrapper, ultnbalive2001.ini.default, SDL3 and the licences), each checked by SHA-256.
 *     The player's ultnbalive2001.ini is never written (the loader makes it from the default on the first start).
 *     Files of earlier versions (NBALive2001.exe, nba2001core.dll, nba2001fix.ini) are left where they are.
 *  6. Writes no registry, installs no DirectX, runs no 3DSetup, makes no shortcuts.
 *  Log: <install folder>\logs\install.log.
 *
 * Command line (also for tests): /source=<path> /target=<path> /exe=<path> /quiet
 *   /overwrite. /quiet runs without a window, needs all three paths, and returns
 *   0 done, 1 bad arguments, 2 not the disc, 3 exe refused, 4 target problem,
 *   5 copy failed, 6 not enough space.
 *
 * Restricted C++ (src/README.md): msvcrt only, Windows 98 functions only (newer ones
 * looked up at run time), ANSI file APIs. C++ style level 1 (Release 3): namespace
 * nba2001::setup, classes Log, FileList, Installer and SetupWindow, handles closed by the
 * wrappers of common/nba2001_types.h. WinMain keeps its C name through <windows.h>.
 */
#include "nba2001_cxx.h"
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "nba2001_build.h"
#include "nba2001_types.h"
#include "nba2001_sha256.h"
#include "nba2001_exe.h"

namespace nba2001 {
namespace setup {

constexpr char kAppTitle[] = "NBA Live 2001 fix: install from disc";

/* the /quiet exit codes */
enum Result { kDone = 0, kBadArguments = 1, kNotTheDisc = 2, kExeRefused = 3, kTargetProblem = 4, kCopyFailed = 5, kNoSpace = 6 };

/* messages from the worker thread to the window */
constexpr UINT kMsgProgress = WM_APP + 1, kMsgStatus = WM_APP + 2, kMsgFinished = WM_APP + 3;

/* ------------------------------------------------------------------------- */
/* Disc layout knowledge (our own lists: names only, no EA content)          */
/* ------------------------------------------------------------------------- */

/* the disc must have all of these (relative to the disc's game root) */
constexpr const char *kDiscMarks[] = {
    "cscripts\\xpaths.cfg", "dx7z.dll", "setup\\setup.inx", "db\\origdb\\PLAYERS.DBF" };

/* top-level folders on the disc that are never installed */
constexpr const char *kSkipDirs[] = {
    "setup", "directx", "support",
    "autorun",          /* the disc's AutoRun menu art (114 files); the game never opens it (the project owner's choice, 4 Dec 2026) */
    "ndat", "edocs" };  /* later pressing only: the CD menu's data, the manual as PDFs and Acrobat Reader */

/* top-level files on the disc that are never installed (lower case) */
constexpr const char *kSkipFiles[] = {
    "nbawin.exe",       /* SafeDisc exe; the user's NLSC exe is installed instead */
    "autorun.exe", "autorun.inf", "nba_uninst.exe", "nbawin.ico",
    "secdrv.sys", "drvmgt.dll",                        /* SafeDisc */
    "automenu.exe", "automenu.apm", "automenu.ico" };  /* later pressing only: the CD menu program */

/* folders that must exist after the install (empty on the disc, or used by the game) */
constexpr const char *kMakeDirs[] = {
    "media", "saves", "userfaces", "db", "db\\curdb", "db\\dbtemp", "db\\temp", "db\\profiles",
    "db\\workdb", "stat", "stat\\player", "stat\\team", "stat\\user", "logs" };

static bool skip_top_file(const char *name)
{
    char low[MAX_PATH];
    size_t n = strlen(name), i;
    if (n >= sizeof low) return false;
    for (i = 0; i <= n; i++) low[i] = (char)tolower((unsigned char)name[i]);
    for (const char *f : kSkipFiles) if (!strcmp(low, f)) return true;
    /* SafeDisc 00000001.TMP / 00000002.TMP, setup bitmaps 00000409.016 / 00001009.256 */
    if (n == 12 && low[8] == '.' && strspn(low, "0123456789") == 8 &&
        (!strcmp(low + 9, "tmp") || !strcmp(low + 9, "016") || !strcmp(low + 9, "256"))) return true;
    return false;
}

static bool skip_top_dir(const char *name)
{
    for (const char *d : kSkipDirs) if (!lstrcmpiA(name, d)) return true;
    return false;
}

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

/* logs\install.log: a time and a line per call; nothing is written until it is opened */
class Log {
public:
    bool open(const char *path) { return file_.open(path, "w"); }
    void close() { file_.close(); }
    void line(const char *fmt, ...)
    {
        va_list ap;
        SYSTEMTIME t;
        if (!file_.ok()) return;
        GetLocalTime(&t);
        fprintf(file_.get(), "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
        va_start(ap, fmt); vfprintf(file_.get(), fmt, ap); va_end(ap);
        fputc('\n', file_.get());
        fflush(file_.get());
    }

private:
    CFile file_;
};

static void path_join(char *out, size_t cap, const char *a, const char *b)
{
    size_t n = strlen(a);
    if (n && (a[n - 1] == '\\' || a[n - 1] == '/')) _snprintf(out, cap, "%s%s", a, b);
    else _snprintf(out, cap, "%s\\%s", a, b);
    out[cap - 1] = 0;
}

static void strip_slash(char *p)
{
    size_t n = strlen(p);
    while (n > 3 && (p[n - 1] == '\\' || p[n - 1] == '/')) p[--n] = 0;
}

static bool is_file(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool is_dir(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

/* create a folder and any missing parents */
static bool make_dirs(const char *path)
{
    char tmp[MAX_PATH];
    size_t i, n;
    _snprintf(tmp, sizeof tmp, "%s", path); tmp[sizeof tmp - 1] = 0;
    n = strlen(tmp);
    i = 3;                                     /* "C:\" */
    if (tmp[0] == '\\' && tmp[1] == '\\') {    /* "\\server\share\": start after the share */
        const char *s = strchr(tmp + 2, '\\');
        s = s ? strchr(s + 1, '\\') : NULL;
        if (!s) return is_dir(path);
        i = (size_t)(s - tmp) + 1;
    }
    for (; i <= n; i++) {
        if (tmp[i] == '\\' || tmp[i] == '/' || tmp[i] == 0) {
            char c = tmp[i];
            tmp[i] = 0;
            if (!is_dir(tmp) && !CreateDirectoryA(tmp, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
            tmp[i] = c;
        }
    }
    return is_dir(path);
}

/* free bytes on the target's drive (GetDiskFreeSpaceExA where it exists: Windows 95 OSR2 and later) */
static unsigned long long free_space(const char *target)
{
    typedef BOOL (WINAPI *ex_t)(LPCSTR, PULARGE_INTEGER, PULARGE_INTEGER, PULARGE_INTEGER);
    ex_t ex = (ex_t)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetDiskFreeSpaceExA");
    char root[4] = { target[0], ':', '\\', 0 };
    ULARGE_INTEGER avail, tot, fre;
    DWORD spc, bps, nfree, ntot;
    if (ex && ex(target, &avail, &tot, &fre)) return avail.QuadPart;
    if (target[1] == ':' && GetDiskFreeSpaceA(root, &spc, &bps, &nfree, &ntot))
        return (unsigned long long)spc * bps * nfree;
    return ~0ull;   /* unknown (network path on old Windows): do not block */
}

#include "disc_image.inc"

/* ------------------------------------------------------------------------- */
/* File list                                                                 */
/* ------------------------------------------------------------------------- */

/* what the disc holds that is to be installed: folders and files, in copy order */
class FileList {
public:
    struct Entry { char rel[MAX_PATH]; DWORD size; int dir; };

    explicit FileList(Log &log) : log_(log), total_(0) {}

    int count() const { return items_.count(); }
    const Entry &operator[](int i) const { return items_[i]; }
    unsigned long long total() const { return total_; }      /* bytes of all files */
    void clear() { items_.clear(); total_ = 0; }

    /* walk src\rel; depth 0 is the disc root, where the skip lists apply */
    bool scan(const char *src, const char *rel = "", int depth = 0)
    {
        char pat[MAX_PATH], base[MAX_PATH], sub[MAX_PATH];
        WIN32_FIND_DATAA fd;
        if (rel[0]) path_join(base, sizeof base, src, rel); else _snprintf(base, sizeof base, "%s", src);
        path_join(pat, sizeof pat, base, "*");
        FindHandle find(pat, &fd);
        if (!find.ok()) { log_.line("scan: cannot list %s (error %lu)", base, GetLastError()); return false; }
        do {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            if (rel[0]) path_join(sub, sizeof sub, rel, fd.cFileName); else _snprintf(sub, sizeof sub, "%s", fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (depth == 0 && skip_top_dir(fd.cFileName)) { log_.line("skip folder (disc only): %s", sub); continue; }
                if (!add(sub, 0, 1) || !scan(src, sub, depth + 1)) return false;
            } else {
                if (depth == 0 && skip_top_file(fd.cFileName)) { log_.line("skip file (disc only): %s", sub); continue; }
                if (fd.nFileSizeHigh) { log_.line("scan: %s is over 4 GB, not a game file", sub); return false; }
                if (!add(sub, fd.nFileSizeLow, 0)) return false;
            }
        } while (find.next(&fd));
        return true;
    }

    /* the same walk inside a disc image; lba and size name the folder rel */
    bool scan_image(const DiscImage &im, DWORD lba, DWORD size, const char *rel = "", int depth = 0)
    {
        Walk w = { this, &im, rel, depth, true };
        if (!im.list(lba, size, walk_fn, &w)) { log_.line("scan: cannot read the image's folder %s", rel[0] ? rel : "(root)"); return false; }
        return w.ok;
    }

private:
    struct Walk { FileList *self; const DiscImage *im; const char *rel; int depth; bool ok; };
    static bool walk_fn(const DiscImage::Entry &e, void *ctx)
    {
        Walk *w = (Walk *)ctx;
        char sub[MAX_PATH];
        if (w->rel[0]) path_join(sub, sizeof sub, w->rel, e.name); else _snprintf(sub, sizeof sub, "%s", e.name);
        if (e.dir) {
            if (w->depth == 0 && skip_top_dir(e.name)) { w->self->log_.line("skip folder (disc only): %s", sub); return true; }
            if (!w->self->add(sub, 0, 1) || !w->self->scan_image(*w->im, e.lba, e.size, sub, w->depth + 1)) { w->ok = false; return false; }
        } else {
            if (w->depth == 0 && skip_top_file(e.name)) { w->self->log_.line("skip file (disc only): %s", sub); return true; }
            if (!w->self->add(sub, e.size, 0)) { w->ok = false; return false; }
        }
        return true;
    }

    bool add(const char *rel, DWORD size, int dir)
    {
        Entry *e = items_.add();
        if (!e) return false;
        _snprintf(e->rel, MAX_PATH, "%s", rel); e->rel[MAX_PATH - 1] = 0;
        e->size = size; e->dir = dir;
        if (!dir) total_ += size;
        return true;
    }

    Log &log_;
    Array<Entry> items_;
    unsigned long long total_;
};

/* ------------------------------------------------------------------------- */
/* The install                                                               */
/* ------------------------------------------------------------------------- */

/* copy buffer: at namespace scope so it stays out of the file (see common/nba2001_sha256.h) */
static unsigned char g_copy_buf[1 << 20];

/* One install: the paths chosen, the work, and the final message for the user. */
class Installer {
public:
    Installer() : overwrite(0), list_(log_), done_(0), wnd_(NULL), cancel_(0)
    {
        source[0] = target[0] = exe[0] = 0; msg_[0] = 0;
    }

    char source[MAX_PATH], target[MAX_PATH], exe[MAX_PATH];
    int overwrite;

    const char *message() const { return msg_; }
    Log &log() { return log_; }
    void set_window(HWND w) { wnd_ = w; }             /* where progress and status are posted */
    void cancel() { InterlockedExchange(&cancel_, 1); }
    void reset_cancel() { cancel_ = 0; }

    /* the disc's game root: the folder itself, or \NBA2001-style subfolders are not used on this disc */
    bool is_disc(const char *src)
    {
        char p[MAX_PATH];
        for (const char *mark : kDiscMarks) {
            path_join(p, sizeof p, src, mark);
            if (!is_file(p)) { log_.line("source check: %s missing", p); return false; }
        }
        return true;
    }

    /* the disc inside an image file (the image is open) */
    bool image_is_disc()
    {
        DiscImage::Entry e;
        for (const char *mark : kDiscMarks) {
            if (!image_.lookup(mark, &e) || e.dir) { log_.line("source check: %s missing in the image", mark); return false; }
        }
        return true;
    }

    /* first CD/DVD drive (a mounted ISO counts) that holds the disc, or "" */
    void find_disc_drive(char *out, size_t cap)
    {
        char drives[256], *d;
        out[0] = 0;
        if (!GetLogicalDriveStringsA(sizeof drives, drives)) return;
        for (d = drives; *d; d += strlen(d) + 1) {
            if (GetDriveTypeA(d) != DRIVE_CDROM) continue;
            if (is_disc(d)) { _snprintf(out, cap, "%s", d); out[cap - 1] = 0; return; }
        }
    }

    /* returns the /quiet exit code: 0 done */
    Result run()
    {
        char from[MAX_PATH], to[MAX_PATH], hex[65], logp[MAX_PATH];
        DWORD size;
        int i;
        exe::Kind kind;
        unsigned long long need, have;

        msg_[0] = 0; list_.clear(); done_ = 0;
        strip_slash(source); strip_slash(target);

        /* target and log first, so every later step is logged there */
        if (strlen(target) <= 3 || !(target[1] == ':' || (target[0] == '\\' && target[1] == '\\'))) {
            say("Choose a full path for the install folder, not a drive root (for example C:\\Games\\NBA Live 2001).");
            return kTargetProblem;
        }
        path_join(to, sizeof to, target, "logs");
        if (!make_dirs(to)) {
            say("The install folder could not be created:\n%s", target);
            return kTargetProblem;
        }
        path_join(logp, sizeof logp, to, "install.log");
        log_.open(logp);
        log_.line("%s %s", kAppTitle, NBA2001_VERSION_LINE);
        log_.line("source %s", source);
        log_.line("target %s", target);
        log_.line("exe    %s", exe);

        {   /* standard 40: an install that is there already: the player's saves and settings first, as the kit does it */
            char was[MAX_PATH];
            path_join(was, sizeof was, target, "nbawin.exe");
            if (is_file(was) && !backup_saves()) {
                say("Your saves could not be backed up, so nothing was changed.\n\nSee logs\\install.log in the install folder.");
                return kCopyFailed;
            }
        }

        status("Checking the disc...");
        from_image_ = is_file(source);
        if (from_image_) {
            if (!image_.open(source)) {
                log_.line("source: %s %s", image_.data_file(), image_.why());
                say("This file %s:\n%s\n\nChoose the NBA Live 2001 disc's image (.iso, or the .cue of a .bin), "
                    "the disc drive, or a folder with a full copy of the disc.", image_.why(), image_.data_file());
                return kNotTheDisc;
            }
            log_.line("source: image %s, %lu-byte sectors (data at +%lu), %s names", image_.data_file(),
                      image_.stride(), image_.data_offset(), image_.joliet() ? "Joliet" : "ISO 9660");
            if (!image_is_disc()) {
                image_.close();
                say("This image is not the NBA Live 2001 PC disc:\n%s", source);
                return kNotTheDisc;
            }
        } else if (!is_disc(source)) {
            say("This is not the NBA Live 2001 PC disc:\n%s\n\nChoose the disc drive, the mounted ISO, "
                "or a folder with a full copy of the disc.", source);
            return kNotTheDisc;
        }

        status("Checking nbawin.exe...");
        kind = exe::identify(exe, &size, hex);
        log_.line("exe check: %lu bytes, SHA-256 %s, kind %d", size, kind ? hex : "-", kind);
        if (exe_refused(kind)) { log_.line("exe refused"); return kExeRefused; }

        status("Listing the disc...");
        if (from_image_ ? !list_.scan_image(image_, image_.root_lba(), image_.root_size()) : !list_.scan(source)) { say("The disc could not be read (see logs\\install.log)."); return kCopyFailed; }
        need = list_.total() + exe::kNlscSize;
        have = free_space(target);
        log_.line("%d folders and files, %llu bytes to copy; %llu bytes free", list_.count(), need, have);
        if (have < need + (16ull << 20)) {
            say("Not enough free space: %llu MB needed, %llu MB free.", (need >> 20) + 16, have >> 20);
            return kNoSpace;
        }

        for (i = 0; i < list_.count(); i++) {
            const FileList::Entry &e = list_[i];
            if (cancel_) return cancelled();
            path_join(from, sizeof from, source, e.rel);
            path_join(to, sizeof to, target, e.rel);
            if (e.dir) {
                if (!make_dirs(to)) { log_.line("cannot create %s (error %lu)", to, GetLastError()); say("Could not create %s", to); return kCopyFailed; }
                continue;
            }
            status("Copying %s", e.rel);
            if (from_image_ ? !copy_from_image(e.rel, to, e.size) : !copy_file(from, to, e.size)) {
                if (cancel_) return cancelled();
                say("Could not copy %s\n\nSee logs\\install.log in the install folder.", e.rel);
                return kCopyFailed;
            }
        }
        log_.line("copied %d entries, %llu bytes", list_.count(), list_.total());
        image_.close();

        for (const char *d : kMakeDirs) {
            path_join(to, sizeof to, target, d);
            if (!make_dirs(to)) { log_.line("cannot create %s", to); say("Could not create %s", to); return kCopyFailed; }
        }

        status("Copying nbawin.exe...");
        path_join(to, sizeof to, target, "nbawin.exe");
        if (lstrcmpiA(exe, to)) {
            if (!copy_file(exe, to, exe::kNlscSize)) { say("Could not copy nbawin.exe."); return kCopyFailed; }
        }
        kind = exe::identify(to, &size, hex);
        if (kind != exe::Nlsc) { log_.line("installed nbawin.exe failed its check"); say("The installed nbawin.exe failed its check."); return kCopyFailed; }

        status("Writing the fix files...");
        {
            int n = write_fix_files();
            if (n < 0) { say("Could not write the fix files.\n\nSee logs\\install.log in the install folder."); return kCopyFailed; }
            log_.line("install complete");
            if (n) say("NBA Live 2001 is installed in:\n%s\n\nStart the game with nbawin.exe in that folder.\n"
                       "Nothing was written to the registry.", target);
            else say("NBA Live 2001 is installed in:\n%s\n\nNothing was written to the registry.", target);
        }
        return kDone;
    }

private:
    /* <target>\backup\<date> before <version>\: the same files as the core's backup (ulttemplate src/kit/saves.cpp, which needs
       Windows 10; this keeps to the installer's Windows 98 functions). Nothing is ever deleted. */
    int backup_copy(const char *from, const char *to, const char *pattern, bool deep)
    {
        char find[MAX_PATH], a[MAX_PATH], b[MAX_PATH];
        WIN32_FIND_DATAA fd;
        int n = 0;
        path_join(find, sizeof find, from, pattern);
        HANDLE h = FindFirstFileA(find, &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            path_join(a, sizeof a, from, fd.cFileName); path_join(b, sizeof b, to, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (deep) { int k = backup_copy(a, b, "*", true); if (k < 0) { n = -1; break; } n += k; }
                continue;
            }
            if (!make_dirs(to) || !CopyFileA(a, b, FALSE)) { log_.line("backup: could not copy %s (error %lu)", a, GetLastError()); n = -1; break; }
            n++;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
        return n;
    }
    bool backup_saves()
    {
        static const struct { const char *dir, *pattern; bool deep; } keep[] = {
            { "saves", "*", true }, { "db\\curdb", "*", true }, { "db\\workdb", "*", true }, { "db\\profiles", "*", true },
            { "configs", "*", true }, { "cscripts", "current.cfg", false }, { "cscripts", "camera.cfg", false },
            { "cscripts", "details.cfg", false }, { "built", "settings.dat", false }, { "", "ultnbalive2001.ini", false },
            { "", "nba2001fix.ini", false } };
        char base[MAX_PATH], to[MAX_PATH], from[MAX_PATH], dest[MAX_PATH], name[64];
        SYSTEMTIME t;
        int n = 0;
        GetLocalTime(&t);
        _snprintf(name, sizeof name, "%04d-%02d-%02d %02d-%02d-%02d before %s", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, NBA2001_VERSION);
        path_join(base, sizeof base, target, "backup");
        path_join(to, sizeof to, base, name);
        status("Backing up your saves...");
        for (const auto &k : keep) {
            int got;
            if (k.dir[0]) { path_join(from, sizeof from, target, k.dir); path_join(dest, sizeof dest, to, k.dir); }
            else { _snprintf(from, sizeof from, "%s", target); _snprintf(dest, sizeof dest, "%s", to); }
            if ((got = backup_copy(from, dest, k.pattern, k.deep)) < 0) return false;
            n += got;
        }
        log_.line("backup: %d files to backup\\%s", n, name);
        return true;
    }

    /* The fix files the installer carries (tools/pack_payload.py), written into the target: how many, 0 when
       this installer carries none, -1 on a failure (logged). Read from the installer's own file with the
       functions it already imports, so its import table does not grow. */
    int write_fix_files()
    {
        static const char kMagic[] = "NBA2001FIXFILES1";
        char self[MAX_PATH], to[MAX_PATH], name[65], want[65], hex[65];
        DWORD size, rd, wr, n, body, at, len, got;
        unsigned char *all;
        int i, done = 0;
        if (!GetModuleFileNameA(NULL, self, sizeof self)) { log_.line("fix files: own path unknown"); return -1; }
        Handle in(CreateFileA(self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL));
        if (!in.ok()) { log_.line("fix files: cannot open %s (error %lu)", self, GetLastError()); return -1; }
        size = GetFileSize(in, NULL);
        if (size == INVALID_FILE_SIZE || size < 32) return -1;
        all = (unsigned char *)malloc(size);
        if (!all) { log_.line("fix files: out of memory (%lu bytes)", size); return -1; }
        if (!ReadFile(in, all, size, &rd, NULL) || rd != size) { log_.line("fix files: cannot read %s", self); free(all); return -1; }
        in.close();
        if (memcmp(all + size - 32, kMagic, 16)) { log_.line("fix files: this installer carries none"); free(all); return 0; }
        memcpy(&n, all + size - 16, 4); memcpy(&body, all + size - 12, 4);
        if (body > size - 32) { log_.line("fix files: damaged (body %lu of %lu)", body, size); free(all); return -1; }
        at = size - 32 - body;
        for (i = 0; i < (int)n; i++) {
            Sha256 c;
            if (at + 64 + 4 + 64 > size - 32) { log_.line("fix files: damaged at entry %d", i); free(all); return -1; }
            memcpy(name, all + at, 64); name[64] = 0;
            memcpy(&len, all + at + 64, 4);
            memcpy(want, all + at + 68, 64); want[64] = 0;
            at += 132;
            if (len > size - 32 - at || strchr(name, '\\') || strchr(name, '/') || !name[0]) { log_.line("fix files: damaged entry %d", i); free(all); return -1; }
            c.update(all + at, len); c.final(hex);
            if (strcmp(hex, want)) { log_.line("fix files: %s does not match its SHA-256 (installer damaged)", name); free(all); return -1; }
            path_join(to, sizeof to, target, name);
            status("Writing %s", name);
            SetFileAttributesA(to, FILE_ATTRIBUTE_NORMAL);
            {
                Handle out(CreateFileA(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL));
                if (!out.ok() || !WriteFile(out, all + at, len, &wr, NULL) || wr != len) {
                    log_.line("fix files: cannot write %s (error %lu)", to, GetLastError()); free(all); return -1; }
            }
            if (!Sha256::of_file(to, &got, hex) || got != len || strcmp(hex, want)) {
                log_.line("fix files: %s failed its check after writing", to); free(all); return -1; }
            log_.line("fix file %s, %lu bytes, SHA-256 %s", name, len, want);
            at += len; done++;
        }
        free(all);
        log_.line("fix files: %d written", done);
        return done;
    }

    /* the final message for the user */
    void say(const char *fmt, ...)
    {
        va_list ap;
        va_start(ap, fmt); _vsnprintf(msg_, sizeof msg_, fmt, ap); va_end(ap);
    }

    Result cancelled()
    {
        say("Cancelled. The folder holds a partial install.");
        log_.line("cancelled");
        return kCopyFailed;
    }

    /* true (with the message set) for every exe but the NLSC one */
    bool exe_refused(exe::Kind kind)
    {
        switch (kind) {
        case exe::Nlsc: return false;
        case exe::Unreadable:
            say("The nbawin.exe you chose could not be read.");
            return true;
        case exe::Retail:
            say("This nbawin.exe is the one from the disc. It is protected with SafeDisc, which cannot run on "
                "Windows 10 or 11.\n\nUse the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
                "(for owners of the original disc, from www.nba-live.com).");
            return true;
        case exe::Cracked:
            say("This nbawin.exe is the disc's exe with a third-party crack loader added. It is not supported.\n\n"
                "Use the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
                "(for owners of the original disc, from www.nba-live.com).");
            return true;
        default:
            say("This nbawin.exe is not one these fixes know (3,575,808 bytes expected).\n\n"
                "Use the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
                "(for owners of the original disc, from www.nba-live.com).");
            return true;
        }
    }

    void progress()
    {
        if (wnd_ && list_.total()) PostMessageA(wnd_, kMsgProgress, (WPARAM)(done_ * 1000 / list_.total()), 0);
    }

    /* a line for the window's status text; the window frees it */
    void status(const char *fmt, ...)
    {
        char *s = (char *)malloc(512);
        va_list ap;
        if (!s) return;
        va_start(ap, fmt); _vsnprintf(s, 512, fmt, ap); va_end(ap);
        s[511] = 0;
        if (wnd_) PostMessageA(wnd_, kMsgStatus, 0, (LPARAM)s); else free(s);
    }

    /* copy one file out of the disc image (its times are the install's: the image's dates are not used) */
    bool copy_from_image(const char *rel, const char *to, DWORD expect)
    {
        DiscImage::Entry e;
        DWORD off = 0, wr;
        bool ok = true;
        if (!image_.lookup(rel, &e) || e.dir || e.size != expect) { log_.line("copy: %s not found in the image", rel); return false; }
        SetFileAttributesA(to, FILE_ATTRIBUTE_NORMAL);
        Handle out(CreateFileA(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL));
        if (!out.ok()) { log_.line("copy: cannot create %s (error %lu)", to, GetLastError()); return false; }
        while (off < e.size) {
            DWORD k = e.size - off < sizeof g_copy_buf ? e.size - off : (DWORD)sizeof g_copy_buf;
            if (cancel_) { ok = false; break; }
            if (!image_.read(e, off, g_copy_buf, k)) { log_.line("copy: read error in the image at %s", rel); ok = false; break; }
            if (!WriteFile(out, g_copy_buf, k, &wr, NULL) || wr != k) { log_.line("copy: write error in %s (error %lu)", to, GetLastError()); ok = false; break; }
            off += k; done_ += k;
            progress();
        }
        out.close();
        if (!ok) DeleteFileA(to);
        return ok;
    }

    /* copy one file; keeps the source's times, clears read-only, checks the size */
    bool copy_file(const char *from, const char *to, DWORD expect)
    {
        unsigned char *const buf = g_copy_buf;
        FILETIME c, a, w;
        DWORD rd, wr, total = 0;
        bool ok = true;
        Handle in(CreateFileA(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL));
        if (!in.ok()) { log_.line("copy: cannot open %s (error %lu)", from, GetLastError()); return false; }
        SetFileAttributesA(to, FILE_ATTRIBUTE_NORMAL);   /* an earlier install may have left it read-only */
        Handle out(CreateFileA(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL));
        if (!out.ok()) { log_.line("copy: cannot create %s (error %lu)", to, GetLastError()); return false; }
        for (;;) {
            if (cancel_) { ok = false; break; }
            if (!ReadFile(in, buf, sizeof g_copy_buf, &rd, NULL)) { log_.line("copy: read error in %s (error %lu)", from, GetLastError()); ok = false; break; }
            if (!rd) break;
            if (!WriteFile(out, buf, rd, &wr, NULL) || wr != rd) { log_.line("copy: write error in %s (error %lu)", to, GetLastError()); ok = false; break; }
            total += rd; done_ += rd;
            progress();
        }
        if (ok && GetFileTime(in, &c, &a, &w)) SetFileTime(out, &c, &a, &w);
        in.close();
        out.close();
        if (ok && total != expect) { log_.line("copy: %s is %lu bytes, expected %lu", to, total, expect); ok = false; }
        if (ok && GetFileAttributesA(to) != INVALID_FILE_ATTRIBUTES) {
            Handle chk(CreateFileA(to, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL));
            if (!chk.ok() || GetFileSize(chk, NULL) != expect) { log_.line("copy: size check failed for %s", to); ok = false; }
        }
        if (!ok) DeleteFileA(to);
        return ok;
    }

    Log log_;
    FileList list_;
    DiscImage image_;
    bool from_image_ = false;
    unsigned long long done_;      /* bytes copied so far */
    HWND wnd_;
    volatile LONG cancel_;
    char msg_[1024];
};

static Installer g_setup;          /* the one install of this run (window and worker thread share it) */

/* ------------------------------------------------------------------------- */
/* Window                                                                    */
/* ------------------------------------------------------------------------- */

class SetupWindow {
public:
    explicit SetupWindow(Installer &job) : job_(job), wnd_(NULL), busy_(false) {}

    /* makes and shows the window; false if it could not be made */
    bool create(HINSTANCE inst, int show)
    {
        WNDCLASSA wc;
        RECT r = { 0, 0, 532, 330 };
        InitCommonControls();
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = "NBA2001Setup";
        wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hIcon = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
        RegisterClassA(&wc);
        AdjustWindowRect(&r, kStyle, FALSE);
        wnd_ = CreateWindowExA(0, wc.lpszClassName, kAppTitle, kStyle,
                               CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, inst, this);
        job_.set_window(wnd_);
        ShowWindow(wnd_, show);
        return wnd_ != NULL;
    }

    void message_loop()
    {
        MSG msg;
        while (GetMessageA(&msg, NULL, 0, 0) > 0) {
            if (IsDialogMessageA(wnd_, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

private:
    static constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    enum { ID_SRC = 100, ID_SRC_B, ID_DST, ID_DST_B, ID_EXE, ID_EXE_B, ID_GO, ID_CANCEL, ID_BAR, ID_STATUS, ID_SRC_I };

    /* the window's own procedure: hands over to the one window object (there is only ever one;
       a pointer kept in the window itself would add GetWindowLongA and SetWindowLongA to the imports) */
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
    {
        SetupWindow *self = the_window(NULL);
        if (m == WM_NCCREATE) self = the_window((SetupWindow *)((CREATESTRUCTA *)lp)->lpCreateParams);
        if (!self) return DefWindowProcA(w, m, wp, lp);
        self->wnd_ = w;
        return self->handle(m, wp, lp);
    }

    /* remembers the window object when given one; returns it */
    static SetupWindow *the_window(SetupWindow *set)
    {
        static SetupWindow *window;
        if (set) window = set;
        return window;
    }

    static DWORD WINAPI worker(LPVOID p)
    {
        SetupWindow *self = (SetupWindow *)p;
        Result rc = self->job_.run();
        self->job_.log().close();
        PostMessageA(self->wnd_, kMsgFinished, (WPARAM)rc, 0);
        return 0;
    }

    HWND add(const char *cls, const char *text, DWORD style, int x, int y, int w, int h, int id)
    {
        HWND c = CreateWindowExA(!strcmp(cls, "EDIT") ? WS_EX_CLIENTEDGE : 0, cls, text, WS_CHILD | WS_VISIBLE | style,
                                 x, y, w, h, wnd_, (HMENU)(INT_PTR)id, GetModuleHandleA(NULL), NULL);
        SendMessageA(c, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
        return c;
    }

    /* The browse boxes are Windows' own Explorer-style ones, as in the NBA Live 99 installer: every drive the
       user sees in Explorer is there, mapped network drives and network places included, and a path can be
       typed or pasted. The folder box is the Vista and later IFileOpenDialog in folder mode; ole32 and its
       functions are found by name, so the import table does not grow. Where it is missing, the older folder
       tree is used, in its newer style with a box to type a path in. */
    static FARPROC ole(const char *fn)
    {
        static HMODULE m;
        static bool tried, inited;
        if (!tried) {
            tried = true;
            m = LoadLibraryA("ole32.dll");
            if (m) {
                typedef HRESULT (WINAPI *init_t)(LPVOID);
                init_t init = (init_t)(void *)GetProcAddress(m, "CoInitialize");
                inited = init && SUCCEEDED(init(NULL));
            }
        }
        return m && inited ? GetProcAddress(m, fn) : NULL;
    }

    /* the folder the edit box names (or the nearest folder above it that exists), as a shell item */
    static IShellItem *start_item(HWND edit)
    {
        typedef HRESULT (WINAPI *mk_t)(PCWSTR, IBindCtx *, REFIID, void **);
        static const GUID iid_item = { 0x43826d1e, 0xe718, 0x42ee, { 0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe } };
        char path[MAX_PATH];
        WCHAR w[MAX_PATH];
        IShellItem *it = NULL;
        HMODULE sh = GetModuleHandleA("shell32.dll");
        mk_t mk = sh ? (mk_t)(void *)GetProcAddress(sh, "SHCreateItemFromParsingName") : NULL;
        DWORD a;
        if (!mk || !GetWindowTextA(edit, path, sizeof path)) return NULL;
        for (;;) {
            size_t n = strlen(path);
            while (n > 3 && (path[n - 1] == '\\' || path[n - 1] == '/')) path[--n] = 0;
            a = GetFileAttributesA(path);
            if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) break;
            char *cut = strrchr(path, '\\');
            if (!cut || cut - path < 2) return NULL;
            *cut = 0;
        }
        if (!MultiByteToWideChar(CP_ACP, 0, path, -1, w, MAX_PATH)) return NULL;
        if (FAILED(mk(w, NULL, iid_item, (void **)&it))) return NULL;
        return it;
    }

    /* true when the Explorer-style folder box was shown (whatever the user chose) */
    bool browse_folder_modern(HWND edit, const char *title)
    {
        typedef HRESULT (WINAPI *cci_t)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
        typedef void (WINAPI *free_t)(LPVOID);
        static const GUID clsid = { 0xdc1c5a9c, 0xe88a, 0x4dde, { 0xa5, 0xa1, 0x60, 0xf8, 0x2a, 0x20, 0xae, 0xf7 } };
        static const GUID iid = { 0xd57c7288, 0xd4ad, 0x4768, { 0xbe, 0x02, 0x9d, 0x96, 0x95, 0x32, 0xd9, 0x60 } };
        cci_t cci = (cci_t)(void *)ole("CoCreateInstance");
        free_t mfree = (free_t)(void *)ole("CoTaskMemFree");
        IFileOpenDialog *d = NULL;
        IShellItem *it, *res = NULL;
        WCHAR wt[256];
        PWSTR got = NULL;
        FILEOPENDIALOGOPTIONS o = 0;
        char path[MAX_PATH];
        if (!cci || !mfree || FAILED(cci(clsid, NULL, CLSCTX_INPROC_SERVER, iid, (void **)&d)) || !d) return false;
        IFileOpenDialog_GetOptions(d, &o);
        IFileOpenDialog_SetOptions(d, o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        if (MultiByteToWideChar(CP_ACP, 0, title, -1, wt, 256)) IFileOpenDialog_SetTitle(d, wt);
        if ((it = start_item(edit)) != NULL) { IFileOpenDialog_SetFolder(d, it); IShellItem_Release(it); }
        if (SUCCEEDED(IFileOpenDialog_Show(d, wnd_)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &res)) && res) {
            if (SUCCEEDED(IShellItem_GetDisplayName(res, SIGDN_FILESYSPATH, &got)) && got) {
                if (WideCharToMultiByte(CP_ACP, 0, got, -1, path, sizeof path, NULL, NULL)) SetWindowTextA(edit, path);
                mfree(got);
            }
            IShellItem_Release(res);
        }
        IFileOpenDialog_Release(d);
        return true;
    }

    void browse_folder(HWND edit, const char *title)
    {
        BROWSEINFOA bi;
        LPITEMIDLIST id;
        char path[MAX_PATH];
        ComRef<IMalloc> m;
        if (browse_folder_modern(edit, title)) return;
        ole("CoInitialize");                         /* the newer style of the tree needs COM */
        memset(&bi, 0, sizeof bi);
        bi.hwndOwner = wnd_; bi.lpszTitle = title;
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_EDITBOX | BIF_NEWDIALOGSTYLE;
        id = SHBrowseForFolderA(&bi);
        if (!id) return;
        if (SHGetPathFromIDListA(id, path)) SetWindowTextA(edit, path);
        if (SHGetMalloc(m.out()) == S_OK) m->lpVtbl->Free(m.get(), id);
    }

    void browse_exe()
    {
        browse_file(exe_, "NBA Live Series Center Windows 10 Fix (nbawin.exe)\0nbawin.exe\0Programs (*.exe)\0*.exe\0",
                    "NBA Live Series Center Windows 10 Fix nbawin.exe", "nbawin.exe");
    }

    /* the Explorer-style open box for one file, starting in the folder of the file already in the box */
    void browse_file(HWND edit, const char *filter, const char *title, const char *name)
    {
        OPENFILENAMEA o;
        char path[MAX_PATH], dir[MAX_PATH] = "";
        char *slash;
        _snprintf(path, sizeof path, "%s", name); path[sizeof path - 1] = 0;
        memset(&o, 0, sizeof o);
        if (GetWindowTextA(edit, dir, sizeof dir) && (slash = strrchr(dir, '\\')) != NULL) {
            DWORD a;
            *slash = 0;
            a = GetFileAttributesA(dir);
            if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) dir[0] = 0;
        } else dir[0] = 0;
        o.lStructSize = sizeof o; o.hwndOwner = wnd_;
        o.lpstrFilter = filter;
        o.lpstrFile = path; o.nMaxFile = sizeof path;
        o.lpstrInitialDir = dir[0] ? dir : NULL;
        o.lpstrTitle = title;
        o.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_ENABLESIZING;
        if (GetOpenFileNameA(&o)) SetWindowTextA(edit, path);
    }

    void set_busy(bool busy)
    {
        busy_ = busy;
        EnableWindow(go_, !busy);
        EnableWindow(src_, !busy); EnableWindow(dst_, !busy); EnableWindow(exe_, !busy);
        SetWindowTextA(cancel_, busy ? "Cancel" : "Close");
    }

    void on_create()
    {
        int y = 12;
        add("STATIC", "NBA Live 2001 disc: a drive or folder, or an image file (.iso, .cue, .bin, .img):", 0, 12, y, 508, 16, 0); y += 18;
        src_ = add("EDIT", job_.source, ES_AUTOHSCROLL, 12, y, 336, 22, ID_SRC);
        add("BUTTON", "Folder...", BS_PUSHBUTTON, 356, y, 80, 22, ID_SRC_B);
        add("BUTTON", "Image...", BS_PUSHBUTTON, 440, y, 80, 22, ID_SRC_I); y += 34;
        add("STATIC", "Install folder:", 0, 12, y, 500, 16, 0); y += 18;
        dst_ = add("EDIT", job_.target, ES_AUTOHSCROLL, 12, y, 420, 22, ID_DST);
        add("BUTTON", "Browse...", BS_PUSHBUTTON, 440, y, 80, 22, ID_DST_B); y += 34;
        add("STATIC", "NBA Live Series Center Windows 10 Fix nbawin.exe:", 0, 12, y, 500, 16, 0); y += 18;
        exe_ = add("EDIT", job_.exe, ES_AUTOHSCROLL, 12, y, 420, 22, ID_EXE);
        add("BUTTON", "Browse...", BS_PUSHBUTTON, 440, y, 80, 22, ID_EXE_B); y += 34;
        add("STATIC", "The full game is copied from the disc. Nothing is written to the registry.", 0, 12, y, 508, 16, 0); y += 24;
        bar_ = add(PROGRESS_CLASSA, "", 0, 12, y, 508, 18, ID_BAR);
        SendMessageA(bar_, PBM_SETRANGE, 0, MAKELPARAM(0, 1000)); y += 24;
        status_ = add("STATIC", "", SS_LEFTNOWORDWRAP, 12, y, 508, 16, ID_STATUS); y += 26;
        go_ = add("BUTTON", "Install", BS_DEFPUSHBUTTON, 340, y, 85, 26, ID_GO);
        cancel_ = add("BUTTON", "Close", BS_PUSHBUTTON, 435, y, 85, 26, ID_CANCEL);
    }

    void on_install()
    {
        char t[MAX_PATH + 64];
        GetWindowTextA(src_, job_.source, MAX_PATH);
        GetWindowTextA(dst_, job_.target, MAX_PATH);
        GetWindowTextA(exe_, job_.exe, MAX_PATH);
        if (!job_.source[0] || !job_.target[0] || !job_.exe[0]) {
            MessageBoxA(wnd_, "Fill in all three: the disc, the install folder and nbawin.exe.", kAppTitle, MB_ICONINFORMATION);
            return;
        }
        path_join(t, sizeof t, job_.target, "nbawin.exe");
        if (is_file(t) && MessageBoxA(wnd_, "The install folder already holds a game install. Copy the disc over it?\n\n"
                                      "Saves and settings are not on the disc and are kept.", kAppTitle, MB_YESNO | MB_ICONQUESTION) != IDYES)
            return;
        job_.reset_cancel();
        set_busy(true);
        SendMessageA(bar_, PBM_SETPOS, 0, 0);
        Handle thread(CreateThread(NULL, 0, worker, this, 0, NULL));   /* runs on; only our handle is closed */
    }

    LRESULT handle(UINT m, WPARAM wp, LPARAM lp)
    {
        switch (m) {
        case WM_CREATE: on_create(); return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
            case ID_SRC_B: browse_folder(src_, "The NBA Live 2001 disc, a mounted ISO, or a folder with a copy of the disc"); break;
            case ID_DST_B: browse_folder(dst_, "Folder to install to"); break;
            case ID_EXE_B: browse_exe(); break;
            case ID_SRC_I: browse_file(src_, "CD images (*.iso, *.cue, *.bin, *.img)\0*.iso;*.cue;*.bin;*.img\0All files\0*.*\0",
                                       "The NBA Live 2001 disc's image", ""); break;
            case ID_GO: on_install(); break;
            case ID_CANCEL:
                if (busy_) { job_.cancel(); SetWindowTextA(status_, "Cancelling..."); }
                else DestroyWindow(wnd_);
                break;
            }
            return 0;
        case kMsgProgress: SendMessageA(bar_, PBM_SETPOS, wp, 0); return 0;
        case kMsgStatus: SetWindowTextA(status_, (const char *)lp); free((void *)lp); return 0;
        case kMsgFinished:
            set_busy(false);
            SetWindowTextA(status_, wp == 0 ? "Done." : "Not installed.");
            if (wp == 0) SendMessageA(bar_, PBM_SETPOS, 1000, 0);
            MessageBoxA(wnd_, job_.message(), kAppTitle, wp == 0 ? MB_ICONINFORMATION : MB_ICONERROR);
            return 0;
        case WM_CLOSE:
            if (busy_) { job_.cancel(); return 0; }
            DestroyWindow(wnd_);
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
        return DefWindowProcA(wnd_, m, wp, lp);
    }

    Installer &job_;
    HWND wnd_, src_, dst_, exe_, go_, cancel_, bar_, status_;
    bool busy_;
};

/* ------------------------------------------------------------------------- */
/* Start                                                                     */
/* ------------------------------------------------------------------------- */

/* The command line: /name=value arguments. */
class Arguments {
public:
    Arguments() : quiet(false) {}
    bool quiet;

    void parse(const char *cmd, Installer &job)
    {
        char arg[MAX_PATH + 32];
        const char *p = next(cmd, arg, sizeof arg);   /* our own exe path */
        while (*p) {
            const char *v;
            size_t k;
            p = next(p, arg, sizeof arg);
            if (arg[0] != '/' && arg[0] != '-') continue;
            v = strchr(arg, '=');
            k = v ? (size_t)(v - arg) : strlen(arg);
            arg[k] = 0;
            v = v ? v + 1 : "";
            if (!lstrcmpiA(arg + 1, "source")) _snprintf(job.source, MAX_PATH, "%s", v);
            else if (!lstrcmpiA(arg + 1, "target")) _snprintf(job.target, MAX_PATH, "%s", v);
            else if (!lstrcmpiA(arg + 1, "exe")) _snprintf(job.exe, MAX_PATH, "%s", v);
            else if (!lstrcmpiA(arg + 1, "quiet")) quiet = true;
            else if (!lstrcmpiA(arg + 1, "overwrite")) job.overwrite = 1;
        }
    }

private:
    /* next whitespace-separated argument, Windows rules: quotes anywhere group spaces and are removed
       ("/target=C:\A B", /target="C:\A B" and "/target=C:\A B" all give /target=C:\A B) */
    static const char *next(const char *p, char *out, size_t cap)
    {
        size_t n = 0;
        bool q = false;
        while (*p == ' ' || *p == '\t') p++;
        while (*p && (q || (*p != ' ' && *p != '\t'))) {
            if (*p == '"') q = !q;
            else if (n < cap - 1) out[n++] = *p;
            p++;
        }
        out[n] = 0;
        return p;
    }
};

static int main_entry(HINSTANCE inst, int show)
{
    Installer &job = g_setup;
    Arguments args;
    char self[MAX_PATH], *slash;

    args.parse(GetCommandLineA(), job);

    if (args.quiet) {
        Result rc;
        char t[MAX_PATH + 16];
        if (!job.source[0] || !job.target[0] || !job.exe[0]) return kBadArguments;
        path_join(t, sizeof t, job.target, "nbawin.exe");
        if (is_file(t) && !job.overwrite) return kTargetProblem;
        rc = job.run();
        job.log().line("result %d: %s", rc, job.message());
        job.log().close();
        return rc;
    }

    /* defaults: the first drive holding the disc, C:\Games\NBA Live 2001, nbawin.exe next to us */
    if (!job.source[0]) job.find_disc_drive(job.source, MAX_PATH);
    if (!job.target[0]) _snprintf(job.target, MAX_PATH, "C:\\Games\\NBA Live 2001");
    if (!job.exe[0] && GetModuleFileNameA(NULL, self, sizeof self) && (slash = strrchr(self, '\\')) != NULL) {
        DWORD size; char hex[65];
        strcpy(slash + 1, "nbawin.exe");
        if (exe::identify(self, &size, hex) == exe::Nlsc) _snprintf(job.exe, MAX_PATH, "%s", self);
    }

    static SetupWindow window(job);
    window.create(inst, show);
    window.message_loop();
    return 0;
}

}  /* namespace setup */
}  /* namespace nba2001 */

/* Called by the C runtime; <windows.h> declares it with C linkage. */
int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    (void)prev; (void)cmdline;
    return nba2001::setup::main_entry(inst, show);
}
