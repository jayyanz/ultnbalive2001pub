/*
 * NBALive2001Setup.exe: full portable install of NBA Live 2001 from the user's own disc.
 *
 * What it does (project doc nba2001-install-and-registry.md, section 4):
 *  1. Checks the source is the NBA Live 2001 PC disc (a drive, a mounted ISO or a copied
 *     disc folder): it must hold cscripts\xpaths.cfg, dx7z.dll, setup\setup.inx and
 *     db\origdb\PLAYERS.DBF. Both pressings are handled (the later one adds a CD menu,
 *     its data and the manual as PDFs, none of them game files).
 *  2. Copies every game folder and root game file (the original setup's Custom set, all
 *     components), keeping the layout; skips the disc-only files (setup, DirectX, Support,
 *     autorun launcher, uninstaller, SafeDisc files, the disc's nbawin.exe, and the later
 *     pressing's automenu.*, ndat and eDocs). Read-only
 *     flags from the disc are cleared and file times kept. Every copy is checked by size.
 *  3. Makes the folders that are empty on the disc (media, saves, db and stat folders).
 *  4. Copies the user's NLSC "Windows 10 fix" nbawin.exe, checked by size and SHA-256.
 *     The retail SafeDisc exe and the cracked copy are refused with an explanation.
 *  5. Writes no registry, installs no DirectX, runs no 3DSetup, makes no shortcuts.
 *  Log: <install folder>\logs\install.log.
 *
 * Command line (also for tests): /source=<path> /target=<path> /exe=<path> /quiet
 *   /overwrite. /quiet runs without a window, needs all three paths, and returns
 *   0 done, 1 bad arguments, 2 not the disc, 3 exe refused, 4 target problem,
 *   5 copy failed, 6 not enough space.
 *
 * Restricted C++ (src/README.md): msvcrt only, Windows 98 functions only (newer ones
 * looked up at run time), ANSI file APIs.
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

NBA2001_C_BEGIN

#include "nba2001_sha256.h"
#include "nba2001_exe.h"

#define APP_TITLE "NBA Live 2001 fix: install from disc"

/* ------------------------------------------------------------------------- */
/* Disc layout knowledge (our own lists: names only, no EA content)          */
/* ------------------------------------------------------------------------- */

/* the disc must have all of these (relative to the disc's game root) */
static const char *const k_disc_marks[] = {
    "cscripts\\xpaths.cfg", "dx7z.dll", "setup\\setup.inx", "db\\origdb\\PLAYERS.DBF", NULL };

/* top-level folders on the disc that are never installed */
static const char *const k_skip_dirs[] = {
    "setup", "directx", "support",
    "ndat", "edocs",    /* later pressing only: the CD menu's data, the manual as PDFs and Acrobat Reader */
    NULL };

/* top-level files on the disc that are never installed (lower case) */
static const char *const k_skip_files[] = {
    "nbawin.exe",       /* SafeDisc exe; the user's NLSC exe is installed instead */
    "autorun.exe", "autorun.inf", "nba_uninst.exe", "nbawin.ico",
    "secdrv.sys", "drvmgt.dll",                        /* SafeDisc */
    "automenu.exe", "automenu.apm", "automenu.ico",    /* later pressing only: the CD menu program */
    NULL };

/* folders that must exist after the install (empty on the disc, or used by the game) */
static const char *const k_make_dirs[] = {
    "media", "saves", "userfaces", "db", "db\\curdb", "db\\dbtemp", "db\\temp", "db\\profiles",
    "db\\workdb", "stat", "stat\\player", "stat\\team", "stat\\user", "logs", NULL };

static int skip_top_file(const char *name)
{
    char low[MAX_PATH];
    size_t n = strlen(name), i;
    if (n >= sizeof low) return 0;
    for (i = 0; i <= n; i++) low[i] = (char)tolower((unsigned char)name[i]);
    for (i = 0; k_skip_files[i]; i++) if (!strcmp(low, k_skip_files[i])) return 1;
    /* SafeDisc 00000001.TMP / 00000002.TMP, setup bitmaps 00000409.016 / 00001009.256 */
    if (n == 12 && low[8] == '.' && strspn(low, "0123456789") == 8 &&
        (!strcmp(low + 9, "tmp") || !strcmp(low + 9, "016") || !strcmp(low + 9, "256"))) return 1;
    return 0;
}

static int skip_top_dir(const char *name)
{
    int i;
    for (i = 0; k_skip_dirs[i]; i++) if (!lstrcmpiA(name, k_skip_dirs[i])) return 1;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static FILE *g_log;
static int g_quiet;
static HWND g_wnd;
static volatile LONG g_cancel;

static void lg(const char *fmt, ...)
{
    va_list ap;
    SYSTEMTIME t;
    if (!g_log) return;
    GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
    va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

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

static int is_file(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int is_dir(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

/* create a folder and any missing parents */
static int make_dirs(const char *path)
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
            if (!is_dir(tmp) && !CreateDirectoryA(tmp, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return 0;
            tmp[i] = c;
        }
    }
    return is_dir(path);
}

/* the disc's game root: the folder itself, or \NBA2001-style subfolders are not used on this disc */
static int is_disc(const char *src)
{
    char p[MAX_PATH];
    int i;
    for (i = 0; k_disc_marks[i]; i++) {
        path_join(p, sizeof p, src, k_disc_marks[i]);
        if (!is_file(p)) { lg("source check: %s missing", p); return 0; }
    }
    return 1;
}

/* first CD/DVD drive (a mounted ISO counts) that holds the disc, or "" */
static void find_disc_drive(char *out, size_t cap)
{
    char drives[256], *d;
    out[0] = 0;
    if (!GetLogicalDriveStringsA(sizeof drives, drives)) return;
    for (d = drives; *d; d += strlen(d) + 1) {
        if (GetDriveTypeA(d) != DRIVE_CDROM) continue;
        if (is_disc(d)) { _snprintf(out, cap, "%s", d); out[cap - 1] = 0; return; }
    }
}

/* ------------------------------------------------------------------------- */
/* File list                                                                 */
/* ------------------------------------------------------------------------- */

typedef struct { char rel[MAX_PATH]; DWORD size; int dir; } entry_t;
static entry_t *g_list;
static int g_count, g_cap;
static unsigned long long g_total;

static int add_entry(const char *rel, DWORD size, int dir)
{
    if (g_count == g_cap) {
        int nc = g_cap ? g_cap * 2 : 1024;
        entry_t *n = (entry_t *)realloc(g_list, nc * sizeof(entry_t));
        if (!n) return 0;
        g_list = n; g_cap = nc;
    }
    _snprintf(g_list[g_count].rel, MAX_PATH, "%s", rel); g_list[g_count].rel[MAX_PATH - 1] = 0;
    g_list[g_count].size = size; g_list[g_count].dir = dir;
    g_count++;
    if (!dir) g_total += size;
    return 1;
}

/* walk src\rel; depth 0 is the disc root, where the skip lists apply */
static int scan(const char *src, const char *rel, int depth)
{
    char pat[MAX_PATH], base[MAX_PATH], sub[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    if (rel[0]) path_join(base, sizeof base, src, rel); else _snprintf(base, sizeof base, "%s", src);
    path_join(pat, sizeof pat, base, "*");
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) { lg("scan: cannot list %s (error %lu)", base, GetLastError()); return 0; }
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (rel[0]) path_join(sub, sizeof sub, rel, fd.cFileName); else _snprintf(sub, sizeof sub, "%s", fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth == 0 && skip_top_dir(fd.cFileName)) { lg("skip folder (disc only): %s", sub); continue; }
            if (!add_entry(sub, 0, 1) || !scan(src, sub, depth + 1)) { FindClose(h); return 0; }
        } else {
            if (depth == 0 && skip_top_file(fd.cFileName)) { lg("skip file (disc only): %s", sub); continue; }
            if (fd.nFileSizeHigh) { lg("scan: %s is over 4 GB, not a game file", sub); FindClose(h); return 0; }
            if (!add_entry(sub, fd.nFileSizeLow, 0)) { FindClose(h); return 0; }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Copy                                                                      */
/* ------------------------------------------------------------------------- */

static unsigned long long g_done;
static unsigned char g_buf[1 << 20];

static void progress(void)
{
    if (g_wnd && g_total) PostMessageA(g_wnd, WM_APP + 1, (WPARAM)(g_done * 1000 / g_total), 0);
}

static void status(const char *fmt, ...)
{
    char *s = (char *)malloc(512);
    va_list ap;
    if (!s) return;
    va_start(ap, fmt); _vsnprintf(s, 512, fmt, ap); va_end(ap);
    s[511] = 0;
    if (g_wnd) PostMessageA(g_wnd, WM_APP + 2, 0, (LPARAM)s); else free(s);
}

/* copy one file; keeps the source's times, clears read-only, checks the size */
static int copy_file(const char *from, const char *to, DWORD expect)
{
    HANDLE in, out;
    FILETIME c, a, w;
    DWORD rd, wr, total = 0;
    int ok = 1;
    in = CreateFileA(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (in == INVALID_HANDLE_VALUE) { lg("copy: cannot open %s (error %lu)", from, GetLastError()); return 0; }
    SetFileAttributesA(to, FILE_ATTRIBUTE_NORMAL);   /* an earlier install may have left it read-only */
    out = CreateFileA(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (out == INVALID_HANDLE_VALUE) { lg("copy: cannot create %s (error %lu)", to, GetLastError()); CloseHandle(in); return 0; }
    for (;;) {
        if (g_cancel) { ok = 0; break; }
        if (!ReadFile(in, g_buf, sizeof g_buf, &rd, NULL)) { lg("copy: read error in %s (error %lu)", from, GetLastError()); ok = 0; break; }
        if (!rd) break;
        if (!WriteFile(out, g_buf, rd, &wr, NULL) || wr != rd) { lg("copy: write error in %s (error %lu)", to, GetLastError()); ok = 0; break; }
        total += rd; g_done += rd;
        progress();
    }
    if (ok && GetFileTime(in, &c, &a, &w)) SetFileTime(out, &c, &a, &w);
    CloseHandle(in);
    CloseHandle(out);
    if (ok && total != expect) { lg("copy: %s is %lu bytes, expected %lu", to, total, expect); ok = 0; }
    if (ok && GetFileAttributesA(to) != INVALID_FILE_ATTRIBUTES) {
        HANDLE chk = CreateFileA(to, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (chk == INVALID_HANDLE_VALUE || GetFileSize(chk, NULL) != expect) { lg("copy: size check failed for %s", to); ok = 0; }
        if (chk != INVALID_HANDLE_VALUE) CloseHandle(chk);
    }
    if (!ok) DeleteFileA(to);
    return ok;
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

/* ------------------------------------------------------------------------- */
/* The install                                                               */
/* ------------------------------------------------------------------------- */

typedef struct { char source[MAX_PATH], target[MAX_PATH], exe[MAX_PATH]; int overwrite; } job_t;
static job_t g_job;
static char g_msg[1024];   /* final message for the user */

static int exe_message(int kind)
{
    switch (kind) {
    case EXE_NLSC: return 0;
    case EXE_UNREADABLE:
        _snprintf(g_msg, sizeof g_msg, "The nbawin.exe you chose could not be read.");
        return 1;
    case EXE_RETAIL:
        _snprintf(g_msg, sizeof g_msg,
            "This nbawin.exe is the one from the disc. It is protected with SafeDisc, which cannot run on "
            "Windows 10 or 11.\n\nUse the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
            "(for owners of the original disc, from www.nba-live.com).");
        return 1;
    case EXE_CRACKED:
        _snprintf(g_msg, sizeof g_msg,
            "This nbawin.exe is the disc's exe with a third-party crack loader added. It is not supported.\n\n"
            "Use the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
            "(for owners of the original disc, from www.nba-live.com).");
        return 1;
    default:
        _snprintf(g_msg, sizeof g_msg,
            "This nbawin.exe is not one these fixes know (3,575,808 bytes expected).\n\n"
            "Use the NBA Live Series Center \"NBA Live 2001 Windows 10 Fix\" nbawin.exe "
            "(for owners of the original disc, from www.nba-live.com).");
        return 1;
    }
}

/* returns the /quiet exit code: 0 done */
static int run_install(void)
{
    job_t *j = &g_job;
    char from[MAX_PATH], to[MAX_PATH], hex[65], logp[MAX_PATH];
    DWORD size;
    int i, kind;
    unsigned long long need, have;

    g_msg[0] = 0; g_count = 0; g_total = 0; g_done = 0;
    strip_slash(j->source); strip_slash(j->target);

    /* target and log first, so every later step is logged there */
    if (strlen(j->target) <= 3 || !(j->target[1] == ':' || (j->target[0] == '\\' && j->target[1] == '\\'))) {
        _snprintf(g_msg, sizeof g_msg, "Choose a full path for the install folder, not a drive root (for example C:\\Games\\NBA Live 2001).");
        return 4;
    }
    path_join(to, sizeof to, j->target, "logs");
    if (!make_dirs(to)) {
        _snprintf(g_msg, sizeof g_msg, "The install folder could not be created:\n%s", j->target);
        return 4;
    }
    path_join(logp, sizeof logp, to, "install.log");
    g_log = fopen(logp, "w");
    lg("%s %s", APP_TITLE, NBA2001_VERSION_LINE);
    lg("source %s", j->source);
    lg("target %s", j->target);
    lg("exe    %s", j->exe);

    status("Checking the disc...");
    if (!is_disc(j->source)) {
        _snprintf(g_msg, sizeof g_msg, "This is not the NBA Live 2001 PC disc:\n%s\n\nChoose the disc drive, the mounted ISO, "
                  "or a folder with a full copy of the disc.", j->source);
        return 2;
    }

    status("Checking nbawin.exe...");
    kind = exe_identify(j->exe, &size, hex);
    lg("exe check: %lu bytes, SHA-256 %s, kind %d", size, kind ? hex : "-", kind);
    if (exe_message(kind)) { lg("exe refused"); return 3; }

    status("Listing the disc...");
    if (!scan(j->source, "", 0)) { _snprintf(g_msg, sizeof g_msg, "The disc could not be read (see logs\\install.log)."); return 5; }
    need = g_total + EXE_NLSC_SIZE;
    have = free_space(j->target);
    lg("%d folders and files, %llu bytes to copy; %llu bytes free", g_count, need, have);
    if (have < need + (16ull << 20)) {
        _snprintf(g_msg, sizeof g_msg, "Not enough free space: %llu MB needed, %llu MB free.", (need >> 20) + 16, have >> 20);
        return 6;
    }

    for (i = 0; i < g_count; i++) {
        entry_t *e = &g_list[i];
        if (g_cancel) { _snprintf(g_msg, sizeof g_msg, "Cancelled. The folder holds a partial install."); lg("cancelled"); return 5; }
        path_join(from, sizeof from, j->source, e->rel);
        path_join(to, sizeof to, j->target, e->rel);
        if (e->dir) {
            if (!make_dirs(to)) { lg("cannot create %s (error %lu)", to, GetLastError()); _snprintf(g_msg, sizeof g_msg, "Could not create %s", to); return 5; }
            continue;
        }
        status("Copying %s", e->rel);
        if (!copy_file(from, to, e->size)) {
            if (g_cancel) { _snprintf(g_msg, sizeof g_msg, "Cancelled. The folder holds a partial install."); lg("cancelled"); return 5; }
            _snprintf(g_msg, sizeof g_msg, "Could not copy %s\n\nSee logs\\install.log in the install folder.", e->rel);
            return 5;
        }
    }
    lg("copied %d entries, %llu bytes", g_count, g_total);

    for (i = 0; k_make_dirs[i]; i++) {
        path_join(to, sizeof to, j->target, k_make_dirs[i]);
        if (!make_dirs(to)) { lg("cannot create %s", to); _snprintf(g_msg, sizeof g_msg, "Could not create %s", to); return 5; }
    }

    status("Copying nbawin.exe...");
    path_join(to, sizeof to, j->target, "nbawin.exe");
    if (lstrcmpiA(j->exe, to)) {
        if (!copy_file(j->exe, to, EXE_NLSC_SIZE)) { _snprintf(g_msg, sizeof g_msg, "Could not copy nbawin.exe."); return 5; }
    }
    kind = exe_identify(to, &size, hex);
    if (kind != EXE_NLSC) { lg("installed nbawin.exe failed its check"); _snprintf(g_msg, sizeof g_msg, "The installed nbawin.exe failed its check."); return 5; }

    lg("install complete");
    _snprintf(g_msg, sizeof g_msg, "NBA Live 2001 is installed in:\n%s\n\nNothing was written to the registry.", j->target);
    return 0;
}

static DWORD WINAPI worker(LPVOID p)
{
    int rc = run_install();
    (void)p;
    if (g_log) { fclose(g_log); g_log = NULL; }
    PostMessageA(g_wnd, WM_APP + 3, (WPARAM)rc, 0);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Window                                                                    */
/* ------------------------------------------------------------------------- */

enum { ID_SRC = 100, ID_SRC_B, ID_DST, ID_DST_B, ID_EXE, ID_EXE_B, ID_GO, ID_CANCEL, ID_BAR, ID_STATUS };
static HWND h_src, h_dst, h_exe, h_go, h_cancel, h_bar, h_status;
static int g_busy;

static void browse_folder(HWND owner, HWND edit, const char *title)
{
    BROWSEINFOA bi;
    LPITEMIDLIST id;
    char path[MAX_PATH];
    IMalloc *m;
    memset(&bi, 0, sizeof bi);
    bi.hwndOwner = owner; bi.lpszTitle = title; bi.ulFlags = BIF_RETURNONLYFSDIRS;
    id = SHBrowseForFolderA(&bi);
    if (!id) return;
    if (SHGetPathFromIDListA(id, path)) SetWindowTextA(edit, path);
    if (SHGetMalloc(&m) == S_OK) { m->lpVtbl->Free(m, id); m->lpVtbl->Release(m); }
}

static void browse_exe(HWND owner)
{
    OPENFILENAMEA o;
    char path[MAX_PATH] = "nbawin.exe";
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o; o.hwndOwner = owner;
    o.lpstrFilter = "nbawin.exe\0nbawin.exe\0Programs (*.exe)\0*.exe\0";
    o.lpstrFile = path; o.nMaxFile = sizeof path;
    o.lpstrTitle = "Choose the NBA Live Series Center Windows 10 Fix nbawin.exe";
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameA(&o)) SetWindowTextA(h_exe, path);
}

static HWND add(HWND p, const char *cls, const char *text, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExA(!strcmp(cls, "EDIT") ? WS_EX_CLIENTEDGE : 0, cls, text, WS_CHILD | WS_VISIBLE | style,
                             x, y, w, h, p, (HMENU)(INT_PTR)id, GetModuleHandleA(NULL), NULL);
    SendMessageA(c, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    return c;
}

static void set_busy(int busy)
{
    g_busy = busy;
    EnableWindow(h_go, !busy);
    EnableWindow(h_src, !busy); EnableWindow(h_dst, !busy); EnableWindow(h_exe, !busy);
    SetWindowTextA(h_cancel, busy ? "Cancel" : "Close");
}

static LRESULT CALLBACK wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE: {
        int y = 12;
        add(w, "STATIC", "NBA Live 2001 disc (drive, mounted ISO or a copy of the disc):", 0, 12, y, 500, 16, 0); y += 18;
        h_src = add(w, "EDIT", g_job.source, ES_AUTOHSCROLL, 12, y, 420, 22, ID_SRC);
        add(w, "BUTTON", "Browse...", BS_PUSHBUTTON, 440, y, 80, 22, ID_SRC_B); y += 34;
        add(w, "STATIC", "Install folder:", 0, 12, y, 500, 16, 0); y += 18;
        h_dst = add(w, "EDIT", g_job.target, ES_AUTOHSCROLL, 12, y, 420, 22, ID_DST);
        add(w, "BUTTON", "Browse...", BS_PUSHBUTTON, 440, y, 80, 22, ID_DST_B); y += 34;
        add(w, "STATIC", "NBA Live Series Center Windows 10 Fix nbawin.exe:", 0, 12, y, 500, 16, 0); y += 18;
        h_exe = add(w, "EDIT", g_job.exe, ES_AUTOHSCROLL, 12, y, 420, 22, ID_EXE);
        add(w, "BUTTON", "Browse...", BS_PUSHBUTTON, 440, y, 80, 22, ID_EXE_B); y += 34;
        add(w, "STATIC", "The full game is copied from the disc. Nothing is written to the registry.", 0, 12, y, 508, 16, 0); y += 24;
        h_bar = add(w, PROGRESS_CLASSA, "", 0, 12, y, 508, 18, ID_BAR);
        SendMessageA(h_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 1000)); y += 24;
        h_status = add(w, "STATIC", "", SS_LEFTNOWORDWRAP, 12, y, 508, 16, ID_STATUS); y += 26;
        h_go = add(w, "BUTTON", "Install", BS_DEFPUSHBUTTON, 340, y, 85, 26, ID_GO);
        h_cancel = add(w, "BUTTON", "Close", BS_PUSHBUTTON, 435, y, 85, 26, ID_CANCEL);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_SRC_B: browse_folder(w, h_src, "Choose the NBA Live 2001 disc"); break;
        case ID_DST_B: browse_folder(w, h_dst, "Choose the install folder"); break;
        case ID_EXE_B: browse_exe(w); break;
        case ID_GO: {
            char t[MAX_PATH + 64];
            GetWindowTextA(h_src, g_job.source, MAX_PATH);
            GetWindowTextA(h_dst, g_job.target, MAX_PATH);
            GetWindowTextA(h_exe, g_job.exe, MAX_PATH);
            if (!g_job.source[0] || !g_job.target[0] || !g_job.exe[0]) {
                MessageBoxA(w, "Fill in all three: the disc, the install folder and nbawin.exe.", APP_TITLE, MB_ICONINFORMATION);
                break;
            }
            path_join(t, sizeof t, g_job.target, "nbawin.exe");
            if (is_file(t) && MessageBoxA(w, "The install folder already holds a game install. Copy the disc over it?\n\n"
                                          "Saves and settings are not on the disc and are kept.", APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES)
                break;
            g_cancel = 0;
            set_busy(1);
            SendMessageA(h_bar, PBM_SETPOS, 0, 0);
            CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL));
            break;
        }
        case ID_CANCEL:
            if (g_busy) { InterlockedExchange(&g_cancel, 1); SetWindowTextA(h_status, "Cancelling..."); }
            else DestroyWindow(w);
            break;
        }
        return 0;
    case WM_APP + 1: SendMessageA(h_bar, PBM_SETPOS, wp, 0); return 0;
    case WM_APP + 2: SetWindowTextA(h_status, (const char *)lp); free((void *)lp); return 0;
    case WM_APP + 3:
        set_busy(0);
        SetWindowTextA(h_status, wp == 0 ? "Done." : "Not installed.");
        if (wp == 0) SendMessageA(h_bar, PBM_SETPOS, 1000, 0);
        MessageBoxA(w, g_msg, APP_TITLE, wp == 0 ? MB_ICONINFORMATION : MB_ICONERROR);
        return 0;
    case WM_CLOSE:
        if (g_busy) { InterlockedExchange(&g_cancel, 1); return 0; }
        DestroyWindow(w);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

/* ------------------------------------------------------------------------- */
/* Start                                                                     */
/* ------------------------------------------------------------------------- */

/* next whitespace-separated argument, Windows rules: quotes anywhere group spaces and are removed
   ("/target=C:\A B", /target="C:\A B" and "/target=C:\A B" all give /target=C:\A B) */
static const char *next_arg(const char *p, char *out, size_t cap)
{
    size_t n = 0;
    int q = 0;
    while (*p == ' ' || *p == '\t') p++;
    while (*p && (q || (*p != ' ' && *p != '\t'))) {
        if (*p == '"') q = !q;
        else if (n < cap - 1) out[n++] = *p;
        p++;
    }
    out[n] = 0;
    return p;
}

/* /name=value arguments */
static void parse_args(const char *cmd)
{
    char arg[MAX_PATH + 32];
    const char *p = next_arg(cmd, arg, sizeof arg);   /* our own exe path */
    while (*p) {
        const char *v;
        size_t k;
        p = next_arg(p, arg, sizeof arg);
        if (arg[0] != '/' && arg[0] != '-') continue;
        v = strchr(arg, '=');
        k = v ? (size_t)(v - arg) : strlen(arg);
        arg[k] = 0;
        v = v ? v + 1 : "";
        if (!lstrcmpiA(arg + 1, "source")) _snprintf(g_job.source, MAX_PATH, "%s", v);
        else if (!lstrcmpiA(arg + 1, "target")) _snprintf(g_job.target, MAX_PATH, "%s", v);
        else if (!lstrcmpiA(arg + 1, "exe")) _snprintf(g_job.exe, MAX_PATH, "%s", v);
        else if (!lstrcmpiA(arg + 1, "quiet")) g_quiet = 1;
        else if (!lstrcmpiA(arg + 1, "overwrite")) g_job.overwrite = 1;
    }
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    WNDCLASSA wc;
    MSG msg;
    RECT r = { 0, 0, 532, 330 };
    char self[MAX_PATH], *slash;
    (void)prev; (void)cmdline;

    parse_args(GetCommandLineA());

    if (g_quiet) {
        int rc;
        char t[MAX_PATH + 16];
        if (!g_job.source[0] || !g_job.target[0] || !g_job.exe[0]) return 1;
        path_join(t, sizeof t, g_job.target, "nbawin.exe");
        if (is_file(t) && !g_job.overwrite) return 4;
        rc = run_install();
        lg("result %d: %s", rc, g_msg);
        if (g_log) fclose(g_log);
        return rc;
    }

    /* defaults: the first drive holding the disc, C:\Games\NBA Live 2001, nbawin.exe next to us */
    if (!g_job.source[0]) find_disc_drive(g_job.source, MAX_PATH);
    if (!g_job.target[0]) _snprintf(g_job.target, MAX_PATH, "C:\\Games\\NBA Live 2001");
    if (!g_job.exe[0] && GetModuleFileNameA(NULL, self, sizeof self) && (slash = strrchr(self, '\\')) != NULL) {
        DWORD size; char hex[65];
        strcpy(slash + 1, "nbawin.exe");
        if (exe_identify(self, &size, hex) == EXE_NLSC) _snprintf(g_job.exe, MAX_PATH, "%s", self);
    }

    InitCommonControls();
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = "NBA2001Setup";
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    RegisterClassA(&wc);
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_wnd = CreateWindowExA(0, wc.lpszClassName, APP_TITLE, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                            CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    ShowWindow(g_wnd, show);
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (IsDialogMessageA(g_wnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}

NBA2001_C_END
