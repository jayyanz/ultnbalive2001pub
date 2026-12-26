#include <game.h>
#include "rip.h"
#include "../kit/kit.h"
/* A first install that fails or is stopped is removed again, kOnly, kNeeded and kMade: from ultnfs2se (9 Dec 2026) */
#include <bcrypt.h>
#include <string.h>
#include <algorithm>
#include <set>

#ifndef ULT_PROJECT
#define ULT_PROJECT "ultproject"
#endif
#ifndef ULT_VERSION
#define ULT_VERSION "0.0.0"
#endif
#define WIDE2(x) L##x
#define WIDE(x) WIDE2(x)

static const std::wstring kProject = WIDE(ULT_PROJECT);
static const std::wstring kMarker = kProject + L"-install.txt";
std::wstring app_version() { return WIDE(ULT_VERSION); }

namespace {

class Sha256 {
public:
    Sha256() { BCryptOpenAlgorithmProvider(&a_, BCRYPT_SHA256_ALGORITHM, nullptr, 0); BCryptCreateHash(a_, &h_, nullptr, 0, nullptr, 0, 0); }
    ~Sha256() { if (h_) BCryptDestroyHash(h_); if (a_) BCryptCloseAlgorithmProvider(a_, 0); }
    void add(const void *p, size_t n) { BCryptHashData(h_, (PUCHAR)p, (ULONG)n, 0); }
    std::string hex()
    {
        UCHAR d[32] = {};
        BCryptFinishHash(h_, d, 32, 0);
        std::string s;
        for (UCHAR c : d) { s += "0123456789abcdef"[c >> 4]; s += "0123456789abcdef"[c & 15]; }
        return s;
    }
private:
    BCRYPT_ALG_HANDLE a_ = nullptr;
    BCRYPT_HASH_HANDLE h_ = nullptr;
};

std::string hash_file(const std::wstring &p)
{
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    std::vector<uint8_t> b(1 << 20);
    Sha256 s;
    DWORD got = 0;
    bool ok;
    while ((ok = ReadFile(h, b.data(), (DWORD)b.size(), &got, nullptr)) && got) s.add(b.data(), got);
    CloseHandle(h);
    return ok ? s.hex() : "";
}
bool file_size(const std::wstring &p, uint64_t &n)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
    n = (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow;
    return true;
}
bool make_dirs(const std::wstring &d)
{
    if (is_dir(d)) return true;
    size_t cut = d.find_last_of(L'\\');
    if (cut == std::wstring::npos || cut < 2) return false;
    if (d[cut - 1] != L':' && d[cut - 1] != L'\\' && !make_dirs(d.substr(0, cut))) return false;
    return CreateDirectoryW(d.c_str(), nullptr) || is_dir(d);
}
/* written to <file>.part, then moved over the old one: a stopped install never leaves half a file */
class OutFile {
public:
    explicit OutFile(const std::wstring &p) : path_(p), tmp_(p + L".part")
    { h_ = CreateFileW(tmp_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); }
    ~OutFile() { if (h_ != INVALID_HANDLE_VALUE) { CloseHandle(h_); DeleteFileW(tmp_.c_str()); } }
    bool write(const void *p, size_t n) { DWORD put = 0; return h_ != INVALID_HANDLE_VALUE && WriteFile(h_, p, (DWORD)n, &put, nullptr) && put == n; }
    bool commit(const std::string &sha)
    {
        if (h_ == INVALID_HANDLE_VALUE) return false;
        CloseHandle(h_); h_ = INVALID_HANDLE_VALUE;
        bool ok = hash_file(tmp_) == sha;                                   /* read back and compared */
        if (ok) { SetFileAttributesW(path_.c_str(), FILE_ATTRIBUTE_NORMAL); ok = MoveFileExW(tmp_.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING); }
        if (!ok) DeleteFileW(tmp_.c_str());
        return ok;
    }
private:
    std::wstring path_, tmp_;
    HANDLE h_;
};
bool put_file(const std::wstring &p, const void *d, size_t n)
{
    Sha256 s; s.add(d, n);
    OutFile f(p);
    return f.write(d, n) && f.commit(s.hex());
}
std::string utf8(const std::wstring &w)
{
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], (int)s.size(), nullptr, nullptr);
    return s;
}
bool matches(const std::wstring &path, const std::vector<const wchar_t *> &list)
{
    std::wstring p = lower(path);
    for (auto i : list) {
        std::wstring k = lower(i);
        if (k.back() == L'\\' ? p.compare(0, k.size(), k) == 0 : p == k) return true;
    }
    return false;
}

struct Res { const uint8_t *p; DWORD n; };
Res resource(int id)
{
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    return { g ? (const uint8_t *)LockResource(g) : nullptr, r ? SizeofResource(nullptr, r) : 0 };
}
/* our files: resource 100 lists their names, one a line; 101, 102 ... are the files */
std::vector<std::wstring> payload()
{
    std::vector<std::wstring> v;
    Res r = resource(100);
    std::wstring cur;
    for (DWORD i = 0; r.p && i < r.n; i++) {
        if (r.p[i] == '\n' || r.p[i] == '\r') { if (!cur.empty()) v.push_back(cur); cur.clear(); } else cur += (wchar_t)r.p[i];
    }
    if (!cur.empty()) v.push_back(cur);
    return v;
}

class Run {
public:
    explicit Run(Context &c) : c_(c), o_(c.o) {}
    /* a first install that fails or is stopped leaves nothing behind */
    int go()
    {
        int e = install();
        if (e != kDone && fresh_ && log_ready_) undo();
        return e;
    }

private:
    int install()
    {
        SYSTEMTIME t; GetLocalTime(&t);
        wchar_t head[200];
        swprintf(head, 200, L"---- %ls %ls setup, %04d-%02d-%02d %02d:%02d ----", kProject.c_str(), app_version().c_str(), t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
        say(head);

        /* everything is checked before anything is written */
        Target st = folder_state(o_.dest);
        if (st == Target::Protected) return fail(kBadFolder, L"Windows protects " + o_.dest + L", so the game could not save there. Choose another folder, for example C:\\Games\\" + game::kTitle + L".");
        if (st == Target::Invalid) return fail(kBadFolder, L"Give the folder as a full path, for example C:\\Games\\" + std::wstring(game::kTitle) + L" or \\\\server\\share\\folder.");
        if (st == Target::Other) return fail(kBadFolder, o_.dest + L" holds other files. Choose another folder.");
        if (o_.mode == Mode::Update && st != Target::Installed) return fail(kBadFolder, L"There is no install in " + o_.dest + L" to update.");
        if (payload().empty()) return fail(kCopyFailed, L"This installer is damaged (its own files are missing).");
        fresh_ = st == Target::Free;
        had_dir_ = is_dir(o_.dest);
        std::unique_ptr<Disc> disc;
        std::vector<DiscFile> &todo = todo_;
        std::wstring root, err;
        if (o_.mode != Mode::Update) {
            if (!(disc = open_source(o_.source, err))) return fail(kWrongDisc, L"Source: " + err + L".");
            if (!find_game(*disc, root)) return fail(kWrongDisc, std::wstring(game::kTitle) + L" was not found on " + disc->describe() + L".");
            say(L"Source: " + disc->describe());
            if (int e = check_version(*disc, root)) return e;
            if (int e = check_extras()) return e;
            if (o_.music && game::kCdMusic && !disc->audio_tracks())
                return fail(kMusicFailed, L"This source has no CD music (an .iso, a folder or a mounted image never has). Use the disc or its .cue and .bin, or untick the CD music.");
            std::vector<DiscFile> all;
            if (!disc->files(all, err)) return fail(kCopyFailed, err);
            for (auto &f : all) {
                if (!root.empty() && lower(f.path).compare(0, root.size(), lower(root))) continue;
                std::wstring rel = f.path.substr(root.size());
                if ((game::kOnly.empty() || matches(rel, game::kOnly)) && !matches(rel, game::kSkip)) todo.push_back({ rel, f.size });
            }
            for (auto n : game::kNeeded)
                if (std::none_of(todo.begin(), todo.end(), [&](const DiscFile &f) { return matches(f.path, { n }); }))
                    return fail(kWrongDisc, std::wstring(L"This is not a whole copy of the game: ") + n + L" is missing from " + disc->describe() + L".");
            if (int e = check_space(*disc, todo)) return e;
        }

#ifdef ULT_SECOND_SOURCE
        std::unique_ptr<Disc> disc2;                       /* checked now, used after our files are in (an update too) */
        if (!o_.source2.empty()) {
            if (!(disc2 = open_source(o_.source2, err))) return fail(kExtraRefused, std::wstring(game::kSecondName) + L": " + err + L". Nothing was changed.");
            say(std::wstring(game::kSecondName) + L": " + disc2->describe());
            GameLog gl(*this);
            if (!game::second_check(*disc2, c_, err)) return fail(kExtraRefused, std::wstring(game::kSecondName) + L": " + err + L" Nothing was changed.");
        }
#endif
        if (!make_dirs(o_.dest)) return fail(kBadFolder, L"Cannot create " + o_.dest + L".");
        make_dirs(o_.dest + L"\\logs");
        log_ready_ = true;
        flush();
        if (st != Target::Installed || !is_file(o_.dest + L"\\" + kMarker)) {       /* so a stopped install can be finished later */
            std::string m = "; " ULT_PROJECT ": install not finished. Run the installer on this folder again.\r\n";
            if (!put_file(o_.dest + L"\\" + kMarker, m.data(), m.size())) return fail(kBadFolder, L"Cannot write to " + o_.dest + L".");
        }
        std::vector<std::wstring> keep(game::kKeep.begin(), game::kKeep.end());     /* the player's files, before anything changes */
        keep.push_back(kProject + L".ini");
        if (!kit::backup_saves(o_.dest, app_version(), keep, err)) return fail(kCopyFailed, L"Cannot back up " + err + L" (is the game running?). Nothing was changed.");
        if (disc) {
            if (int e = copy_game(*disc, root, todo)) return e;
            for (auto d : game::kMakeDirs) make_dirs(o_.dest + L"\\" + d);
            if (int e = copy_extras()) return e;
            { GameLog gl(*this); if (!game::after_copy(c_, err)) return fail(kCopyFailed, err); }
        }
        if (int e = our_files()) return e;
#ifdef ULT_SECOND_SOURCE
        if (disc2) {
            if (c_.cancel) return fail(kCancelled, fresh_ ? L"stopped." : L"stopped. Run the installer on this folder again to finish.");
            GameLog gl(*this);
            if (!game::second_make(*disc2, c_, err)) return c_.cancel ? fail(kCancelled, L"stopped.") : fail(kCopyFailed, std::wstring(game::kSecondName) + L": " + err);
        }
#endif
        if (disc && game::kCdMusic && o_.music) {
            RipCallbacks cb;
            say(std::wstring(L"CD music: ripping to FLAC") + (disc->needs_double_read() ? L"; every track is read twice and compared" : L""));
            cb.log = [&](const std::wstring &l) { say(l); };
            cb.progress = [&](double d) { c_.progress(0.5 + 0.49 * d); };
            cb.cancelled = [&] { return c_.cancel.load(); };
            if (!rip_audio(*disc, o_.dest + L"\\" + game::kMusicDir, cb, err)) return c_.cancel ? fail(kCancelled, L"stopped.") : fail(kMusicFailed, L"CD music: " + err);
        }
        std::wstring m = L"; " + kProject + L" " + app_version() + L". Everything is in this folder: to remove the game, delete it.\r\n";
        for (auto &f : ours_) m += f + L"\r\n";
        std::string u = utf8(m);
        if (!put_file(o_.dest + L"\\" + kMarker, u.data(), u.size())) return fail(kCopyFailed, L"Cannot write " + kMarker + L".");
        c_.progress(1);
        say(std::wstring(L"Done. ") + game::kTitle + L" is in " + o_.dest);
        return kDone;
    }
    /* only files this install put there are deleted, then the folders that are empty */
    void undo()
    {
        log_ready_ = false;
        auto del = [&](const std::wstring &f) { std::wstring p = o_.dest + L"\\" + f; SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(p.c_str()); };
        for (auto &f : todo_) del(f.path);
        for (auto &f : payload()) { del(f); del(f + L".default"); }
        for (auto &x : game::kExtras) del(x.dest);
        for (auto f : game::kMade) del(f);
#ifdef ULT_SECOND_SOURCE
        for (auto f : game::kSecondMade) del(f);
#endif
        for (auto f : { L"logs\\install.log", L"backup\\version.txt", L"ult-test.txt" }) del(f);
        del(kMarker);
        remove_empty(o_.dest);
        if (!had_dir_) RemoveDirectoryW(o_.dest.c_str());
        c_.progress(0);
        c_.log(L"The files copied so far were removed.");
    }
    static void remove_empty(const std::wstring &dir)           /* the folders inside dir */
    {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        std::vector<std::wstring> in;
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L".."))
                in.push_back(dir + L"\\" + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        for (auto &d : in) { remove_empty(d); RemoveDirectoryW(d.c_str()); }
    }
    int check_version(Disc &d, const std::wstring &root)
    {
        Sha256 s; uint64_t n = 0; std::wstring err;
        if (!d.read_file(root + game::kExe, [&](const uint8_t *p, size_t k) { s.add(p, k); n += k; return true; }, err)) return fail(kWrongDisc, L"Source: " + err + L".");
        std::string h = s.hex();
        for (auto &k : game::kVersions) if (k.size == n && h == k.sha256) { say(std::wstring(game::kExe) + L": " + k.label); return 0; }
        return fail(kWrongDisc, game::kWrongVersion);
    }
    std::wstring extra(size_t i) const { return i < o_.extras.size() ? o_.extras[i] : L""; }
    int check_extras()
    {
        size_t i = 0;
        for (auto &x : game::kExtras) {
            std::wstring p = extra(i++);
            if (p.empty()) { if (x.required && !is_file(o_.dest + L"\\" + x.dest)) return fail(kExtraRefused, std::wstring(x.file) + L" is needed."); continue; }
            uint64_t n;
            if (!file_size(p, n)) return fail(kExtraRefused, p + L" cannot be read.");
            if (x.known.sha256[0] && (n != x.known.size || hash_file(p) != x.known.sha256)) return fail(kExtraRefused, p + L" is not " + x.known.label + L".");
        }
        return 0;
    }
    int check_space(Disc &d, const std::vector<DiscFile> &todo)
    {
        uint64_t need = 32u << 20, n = 0;
        for (auto &f : todo) if (!file_size(o_.dest + L"\\" + f.path, n) || n != f.size) need += f.size + 4096;
        if (game::kCdMusic && o_.music && !is_file(o_.dest + L"\\" + game::kMusicDir + L"\\cdaudio.toc"))
            for (auto &t : d.tracks()) if (t.audio) need += (uint64_t)t.length * kRawSector * 3 / 4;
        std::wstring p = o_.dest;
        while (!is_dir(p) && p.find_last_of(L'\\') != std::wstring::npos && p.size() > 3) p.resize(p.find_last_of(L'\\'));
        ULARGE_INTEGER have;
        if (GetDiskFreeSpaceExW((p + L"\\").c_str(), &have, nullptr, nullptr) && have.QuadPart < need)
            return fail(kNoSpace, L"Not enough space: " + std::to_wstring(need >> 20) + L" MB needed, " + std::to_wstring(have.QuadPart >> 20) + L" MB free.");
        return 0;
    }
    int copy_game(Disc &d, const std::wstring &root, const std::vector<DiscFile> &todo)
    {
        uint64_t total = 1, done = 0, n = 0;
        int copied = 0, right = 0, kept = 0;
        for (auto &f : todo) total += f.size;
        const double share = game::kCdMusic && o_.music ? 0.45 : 0.95;
        for (auto &f : todo) {
            if (c_.cancel) return fail(kCancelled, fresh_ ? L"stopped." : L"stopped. Run the installer on this folder again to finish.");
            std::wstring dst = o_.dest + L"\\" + f.path, err;
            bool there = file_size(dst, n);
            if (there && matches(f.path, game::kKeep)) { SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL); kept++; done += f.size; continue; }
            if (!make_dirs(dst.substr(0, dst.find_last_of(L'\\')))) return fail(kCopyFailed, L"Cannot create the folder for " + dst + L".");
            bool ok = false;
            for (int attempt = 0; attempt < 2 && !ok; attempt++) {
                Sha256 s; uint64_t got = 0;
                std::string old = there && n == f.size ? hash_file(dst) : "";
                if (!old.empty()) {                                     /* already there: the same as the disc? */
                    if (d.read_file(root + f.path, [&](const uint8_t *p, size_t k) { s.add(p, k); return !c_.cancel; }, err) && s.hex() == old) {
                        SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL);
                        right++; ok = true; break;
                    }
                    there = false;
                    if (c_.cancel) break;
                }
                Sha256 w;
                OutFile out(dst);
                bool wrote = true;
                if (d.read_file(root + f.path, [&](const uint8_t *p, size_t k) {
                        w.add(p, k); got += k; wrote = out.write(p, k);
                        c_.progress(share * (double)(done + got) / (double)total);
                        return wrote && !c_.cancel; }, err) && got == f.size && out.commit(w.hex())) { copied++; ok = true; }
                else if (!wrote) err = L"cannot write " + dst;
                else if (err.empty()) err = f.path + L" did not copy correctly";
            }
            if (c_.cancel) return fail(kCancelled, fresh_ ? L"stopped." : L"stopped. Run the installer on this folder again to finish.");
            if (!ok) return fail(kCopyFailed, err + L" (is the game running?)");
            done += f.size;
            c_.progress(share * (double)done / (double)total);
        }
        say(L"Game files: " + std::to_wstring(copied) + L" copied and checked, " + std::to_wstring(right) + L" already right, " + std::to_wstring(kept) + L" of your own kept");
        return 0;
    }
    int copy_extras()
    {
        size_t i = 0;
        for (auto &x : game::kExtras) {
            std::wstring p = extra(i++), dst = o_.dest + L"\\" + x.dest, err;
            if (p.empty()) continue;
            size_t cut = p.find_last_of(L"\\/");
            auto src = open_source(p.substr(0, cut == std::wstring::npos ? 0 : cut), err);
            Sha256 s; OutFile out(dst);
            if (!src || !src->read_file(p.substr(cut + 1), [&](const uint8_t *b, size_t k) { s.add(b, k); return out.write(b, k); }, err) || !out.commit(s.hex()))
                return fail(kCopyFailed, L"Cannot copy " + p + L".");
            say(std::wstring(x.file) + L": copied");
        }
        return 0;
    }
    int our_files()
    {
        for (auto f : game::kRetired) {
            std::wstring p = o_.dest + L"\\" + f;
            if (!is_file(p)) continue;
            SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
            if (!DeleteFileW(p.c_str())) return fail(kCopyFailed, std::wstring(L"Cannot remove the old ") + f + L" (is the game running?).");
            say(std::wstring(f) + L": removed, no longer needed. Start " + game::kStart + L" instead");
        }
        int id = 101;
        const std::wstring ini = kProject + L".ini";
        for (auto &f : payload()) {
            Res r = resource(id++);
            std::wstring dst = o_.dest + L"\\" + f;
            if (!r.p) return fail(kCopyFailed, L"This installer is damaged (" + f + L" is missing).");
            size_t cut = f.find_last_of(L'\\');
            if (cut != std::wstring::npos) make_dirs(dst.substr(0, dst.find_last_of(L'\\')));
            if (!_wcsicmp(f.c_str(), ini.c_str())) {                    /* the player's settings are never replaced */
                if (!put_file(dst + L".default", r.p, r.n)) return fail(kCopyFailed, L"Cannot write " + f + L".default.");
                ours_.push_back(f + L".default");
                if (is_file(dst)) say(L"Your " + f + L" is kept");       /* the game makes it from the default, or from an older file (kit settings_move) */
                ours_.push_back(f);
                continue;
            }
            if (!put_file(dst, r.p, r.n)) return fail(kCopyFailed, L"Cannot write " + f + L" (is the game running?).");
            ours_.push_back(f);
        }
        wchar_t me[MAX_PATH];                                           /* a test package: its logs say which PC they came from */
        if (GetModuleFileNameW(nullptr, me, MAX_PATH)) {
            std::wstring t = me;
            t = t.substr(0, t.find_last_of(L'\\') + 1) + L"ult-test.txt";
            if (is_file(t)) CopyFileW(t.c_str(), (o_.dest + L"\\ult-test.txt").c_str(), FALSE);
        }
        say(kProject + L" " + app_version() + L": " + std::to_wstring(ours_.size()) + L" files in place");
        return 0;
    }
    void say(const std::wstring &l) { c_.log(l); note(l); }
    void note(const std::wstring &l) { text_ += kit::redact(utf8(l), o_.dest) + "\r\n"; if (log_ready_) flush(); }
    /* while the game's own code runs, its c.log lines go to install.log as well as the window */
    struct GameLog {
        Run &r; std::function<void(const std::wstring &)> keep;
        explicit GameLog(Run &run) : r(run), keep(run.c_.log) { r.c_.log = [this](const std::wstring &l) { keep(l); r.note(l); }; }
        ~GameLog() { r.c_.log = keep; }
    };
    void flush()
    {
        HANDLE h = CreateFileW((o_.dest + L"\\logs\\install.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD put;
        if (h == INVALID_HANDLE_VALUE) return;
        if (WriteFile(h, text_.data(), (DWORD)text_.size(), &put, nullptr)) text_.clear();
        CloseHandle(h);
    }
    int fail(int code, const std::wstring &why) { say(L"Not installed: " + why); return code; }

    Context &c_;
    Options &o_;
    std::vector<std::wstring> ours_;
    std::string text_;
    bool log_ready_ = false, fresh_ = false, had_dir_ = false;
    std::vector<DiscFile> todo_;
};

} // namespace

Target folder_state(const std::wstring &dir)
{
    bool drive = dir.size() > 3 && iswalpha(dir[0]) && dir[1] == L':' && dir[2] == L'\\';
    bool unc = dir.size() > 5 && dir[0] == L'\\' && dir[1] == L'\\' && dir[2] != L'\\' && dir.find(L'\\', 3) != std::wstring::npos;
    if (!drive && !unc) return Target::Invalid;
    std::wstring d = lower(dir) + L"\\";
    for (auto v : { L"ProgramFiles", L"ProgramFiles(x86)", L"ProgramW6432", L"SystemRoot" }) {
        wchar_t b[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(v, b, MAX_PATH);
        if (n && n < MAX_PATH) { std::wstring p = lower(b) + L"\\"; if (d.compare(0, p.size(), p) == 0) return Target::Protected; }
    }
    if (is_file(dir)) return Target::Other;
    if (!is_dir(dir)) return Target::Free;
    if (is_file(dir + L"\\" + kMarker) || is_file(dir + L"\\" + game::kExe)) return Target::Installed;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    bool any = false;
    if (h != INVALID_HANDLE_VALUE) {
        do any = wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L".."); while (!any && FindNextFileW(h, &fd));
        FindClose(h);
    }
    return any ? Target::Other : Target::Free;
}

std::wstring resolve_dest(const std::wstring &chosen)
{
    std::wstring d = chosen;
    for (auto &c : d) if (c == L'/') c = L'\\';
    while (!d.empty() && (d.back() == L'\\' || d.back() == L' ')) d.pop_back();
    bool top = d.size() == 2 && d[1] == L':';                                   /* a drive: never the top of it */
    if (top || (is_dir(d) && folder_state(d) == Target::Other)) d += std::wstring(L"\\") + game::kTitle;
    return d;
}

bool find_game(Disc &d, std::wstring &root)
{
    for (auto r : game::kRoots) {
        root = r;
        if (!root.empty()) root += L'\\';
        if (d.exists(root + game::kExe)) return true;
    }
    return false;
}

int run_install(Context &c) { c.o.dest = resolve_dest(c.o.dest); return Run(c).go(); }
