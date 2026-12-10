#include "disc.h"
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <set>

std::wstring lower(std::wstring s) { for (auto &c : s) c = towlower(c); return s; }
static DWORD attrs(const std::wstring &p)
{
    UINT old = SetErrorMode(SEM_FAILCRITICALERRORS);   /* an empty drive: no "insert a disc" box */
    DWORD a = GetFileAttributesW(p.c_str());
    SetErrorMode(old);
    return a;
}
bool is_dir(const std::wstring &p) { DWORD a = attrs(p); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
bool is_file(const std::wstring &p) { DWORD a = attrs(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }

namespace {

std::wstring widen(const std::string &s)
{
    std::wstring w(s.size(), 0);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), &w[0], (int)w.size());
    if (n <= 0) n = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), &w[0], (int)w.size());
    w.resize(n > 0 ? n : 0);
    return w;
}
bool ends_with(const std::wstring &s, const wchar_t *e)
{
    size_t n = wcslen(e);
    return s.size() >= n && !_wcsicmp(s.c_str() + s.size() - n, e);
}
/* a name from a disc image that is safe to use as a file name */
bool safe_name(const std::wstring &n)
{
    if (n.empty() || n == L"." || n == L"..") return false;
    for (wchar_t c : n) if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) return false;
    return true;
}

/* ---------- folders ---------- */

class FolderDisc : public Disc {
public:
    explicit FolderDisc(const std::wstring &root) : root_(root) { while (!root_.empty() && root_.back() == L'\\') root_.pop_back(); }
    std::wstring describe() const override { return L"the folder " + root_; }
    bool exists(const std::wstring &p) override { return is_file(root_ + L"\\" + p); }
    bool files(std::vector<DiscFile> &out, std::wstring &err) override { return walk(L"", out, err, 0); }
    bool read_file(const std::wstring &path, const ChunkFn &fn, std::wstring &err) override
    {
        HANDLE h = CreateFileW((root_ + L"\\" + path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h == INVALID_HANDLE_VALUE) { err = L"cannot open " + path; return false; }
        std::vector<uint8_t> b(1 << 20);
        bool ok = true;
        for (;;) {
            DWORD got = 0;
            if (!ReadFile(h, b.data(), (DWORD)b.size(), &got, nullptr)) { err = L"read error in " + path; ok = false; break; }
            if (!got) break;
            if (!fn(b.data(), got)) { ok = false; break; }
        }
        CloseHandle(h);
        return ok;
    }
protected:
    bool walk(const std::wstring &dir, std::vector<DiscFile> &out, std::wstring &err, int depth)
    {
        WIN32_FIND_DATAW fd;
        if (depth > 32) { err = L"folders too deep"; return false; }
        HANDLE h = FindFirstFileW((root_ + L"\\" + dir + L"*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) { err = L"cannot list " + root_ + L"\\" + dir; return false; }
        bool ok = true;
        do {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L".." || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ok = walk(dir + n + L"\\", out, err, depth + 1);
            else out.push_back({ dir + n, (uint64_t)fd.nFileSizeHigh << 32 | fd.nFileSizeLow });
        } while (ok && FindNextFileW(h, &fd));
        FindClose(h);
        return ok;
    }
    std::wstring root_;
};

/* ---------- a CD in a drive: its files through Windows, its audio raw ---------- */

#pragma pack(push, 1)
struct TocTrack { UCHAR reserved, control_adr, number, reserved1, address[4]; };
struct Toc { UCHAR length[2], first, last; TocTrack track[100]; };
struct RawReadInfo { LARGE_INTEGER disk_offset; ULONG sector_count, track_mode; };
#pragma pack(pop)
constexpr DWORD kIoctlReadToc = 0x00024000, kIoctlRawRead = 0x0002403E;
constexpr uint32_t kMaxRawSectors = 20;   /* within every drive's transfer limit */

class DriveDisc final : public FolderDisc {
public:
    explicit DriveDisc(wchar_t letter) : FolderDisc(std::wstring(1, letter) + L":"), letter_(letter)
    {
        std::wstring dev = std::wstring(L"\\\\.\\") + letter + L":";
        h_ = CreateFileW(dev.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        Toc toc{};
        DWORD got = 0;
        if (h_ == INVALID_HANDLE_VALUE || !DeviceIoControl(h_, kIoctlReadToc, nullptr, 0, &toc, sizeof toc, &got, nullptr)) return;
        int n = toc.last - toc.first + 1;       /* no table of contents (some virtual drives): data only */
        if (n < 1 || n > 99) return;
        auto lba = [](const TocTrack &t) { return (uint32_t)((t.address[1] * 60 + t.address[2]) * 75 + t.address[3]) - 150; };
        for (int i = 0; i < n; i++) {
            uint32_t s = lba(toc.track[i]), e = lba(toc.track[i + 1]);   /* entry n is the lead-out */
            tracks_.push_back({ toc.track[i].number, !(toc.track[i].control_adr & 4), s, e > s ? e - s : 0 });
        }
        buf_ = (uint8_t *)VirtualAlloc(nullptr, kMaxRawSectors * kRawSector, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    }
    ~DriveDisc() override { if (buf_) VirtualFree(buf_, 0, MEM_RELEASE); if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_); }
    std::wstring describe() const override { return std::wstring(L"the disc in drive ") + letter_ + L":"; }
    bool needs_double_read() const override { return true; }
    bool read_audio(uint32_t sector, uint32_t count, uint8_t *out, std::wstring &err) override
    {
        while (count) {
            uint32_t n = std::min(count, kMaxRawSectors);
            RawReadInfo ri{};
            ri.disk_offset.QuadPart = (LONGLONG)sector * 2048;
            ri.sector_count = n;
            ri.track_mode = 2;   /* CDDA */
            DWORD got = 0;
            bool ok = false;
            for (int i = 0; buf_ && i < 5 && !ok; i++)
                ok = DeviceIoControl(h_, kIoctlRawRead, &ri, sizeof ri, buf_, n * kRawSector, &got, nullptr) && got == n * kRawSector;
            if (!ok) { err = L"the drive could not read audio sector " + std::to_wstring(sector); return false; }
            memcpy(out, buf_, (size_t)n * kRawSector);
            sector += n; count -= n; out += (size_t)n * kRawSector;
        }
        return true;
    }
private:
    wchar_t letter_;
    HANDLE h_ = INVALID_HANDLE_VALUE;
    uint8_t *buf_ = nullptr;
};

/* ---------- image files ---------- */

class ImageDisc final : public Disc {
public:
    ~ImageDisc() override { if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_); }
    std::wstring describe() const override { return L"the disc image " + name_; }

    bool load_cue(const std::wstring &cue, std::wstring &err)
    {
        name_ = cue;
        std::string all;
        HANDLE h = CreateFileW(cue.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        DWORD got = 0;
        if (h == INVALID_HANDLE_VALUE) { err = L"cannot open " + cue; return false; }
        all.resize(1 << 18);
        bool rd = ReadFile(h, &all[0], (DWORD)all.size(), &got, nullptr);
        CloseHandle(h);
        all.resize(rd ? got : 0);
        if (all.compare(0, 3, "\xEF\xBB\xBF") == 0) all.erase(0, 3);
        std::wstring dir = cue.substr(0, cue.find_last_of(L"\\/") + 1);
        struct Pending { int number; bool audio; int file; uint32_t index1; bool has; };
        std::vector<Pending> pend;
        for (size_t pos = 0; pos < all.size();) {
            size_t e = all.find('\n', pos);
            std::string line = all.substr(pos, e == std::string::npos ? e : e - pos);
            pos = e == std::string::npos ? all.size() : e + 1;
            while (!line.empty() && strchr("\r \t", line.back())) line.pop_back();
            line.erase(0, std::min(line.find_first_not_of(" \t"), line.size()));
            if (!_strnicmp(line.c_str(), "FILE ", 5)) {
                std::string name, kind;
                size_t q1 = line.find('"'), q2 = q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
                if (q2 != std::string::npos) { name = line.substr(q1 + 1, q2 - q1 - 1); kind = line.substr(q2 + 1); }
                else { size_t sp = line.find_last_of(' '); name = line.substr(5, sp > 5 ? sp - 5 : 0); kind = line.substr(sp); }
                kind.erase(0, std::min(kind.find_first_not_of(' '), kind.size()));
                if (_stricmp(kind.c_str(), "BINARY") && _stricmp(kind.c_str(), "MOTOROLA")) { err = L"the .cue uses " + widen(kind) + L" files; only .bin (BINARY) images can be read"; return false; }
                std::wstring p = widen(name);
                size_t cut = p.find_last_of(L"\\/");
                if (!is_file(dir + p) && cut != std::wstring::npos) p = p.substr(cut + 1);      /* an old full path: look beside the .cue */
                if (!add_file(dir + p, !_stricmp(kind.c_str(), "MOTOROLA"), err)) return false;
            } else if (!_strnicmp(line.c_str(), "TRACK ", 6)) {
                int n = 0; char mode[32] = "";
                sscanf(line.c_str() + 6, "%d %31s", &n, mode);
                if (files_.empty()) { err = L"the .cue has a TRACK before any FILE"; return false; }
                bool audio = !_stricmp(mode, "AUDIO");
                if (!audio) {
                    Bin &f = files_.back();
                    if (!_stricmp(mode, "MODE1/2048")) { f.stride = 2048; f.offset = 0; }
                    else if (!_stricmp(mode, "MODE1/2352")) f.offset = 16;
                    else if (!_stricmp(mode, "MODE2/2352")) f.offset = 24;
                    else { err = L"track mode " + widen(mode) + L" is not supported"; return false; }
                    if (data_ < 0) data_ = (int)files_.size() - 1;
                }
                pend.push_back({ n, audio, (int)files_.size() - 1, 0, false });
            } else if (!_strnicmp(line.c_str(), "INDEX 01 ", 9) && !pend.empty()) {
                int m = 0, s = 0, f = 0;
                sscanf(line.c_str() + 9, "%d:%d:%d", &m, &s, &f);
                pend.back().index1 = (uint32_t)((m * 60 + s) * 75 + f);
                pend.back().has = true;
            }
        }
        if (pend.empty()) { err = L"no tracks in the .cue"; return false; }
        uint32_t base = 0;
        for (auto &f : files_) { f.base = base; f.sectors = (uint32_t)(f.bytes / f.stride); base += f.sectors; }
        for (size_t i = 0; i < pend.size(); i++) {
            uint32_t start = files_[pend[i].file].base + pend[i].index1;
            uint32_t end = i + 1 < pend.size() ? files_[pend[i + 1].file].base + pend[i + 1].index1 : base;
            if (!pend[i].has || end < start) { err = L"the .cue's track positions are not valid"; return false; }
            tracks_.push_back({ pend[i].number, pend[i].audio, start, end - start });
            if (!pend[i].audio && !have_start_) { data_start_ = start - files_[pend[i].file].base; have_start_ = true; }
        }
        if (data_ < 0) { err = L"the .cue has no data track"; return false; }
        return index(err);
    }

    /* .iso, .bin, .img: the sector form is found from the volume descriptor, not the extension */
    bool load_raw(const std::wstring &path, std::wstring &err)
    {
        static const int forms[5][2] = { { 2048, 0 }, { 2352, 16 }, { 2352, 24 }, { 2448, 16 }, { 2448, 24 } };
        name_ = path;
        if (!add_file(path, false, err)) return false;
        data_ = 0;
        for (auto &f : forms) {
            uint8_t s[2048];
            files_[0].stride = f[0]; files_[0].offset = f[1];
            if (!sector(16, s) || s[0] != 1 || memcmp(s + 1, "CD001", 5)) continue;
            files_[0].sectors = (uint32_t)(files_[0].bytes / f[0]);
            tracks_.push_back({ 1, false, 0, files_[0].sectors });
            return index(err);
        }
        err = path + L" is not a CD image this installer can read";
        return false;
    }

    bool exists(const std::wstring &p) override { return map_.count(lower(p)) != 0; }
    bool files(std::vector<DiscFile> &out, std::wstring &) override { out = list_; return true; }
    bool read_file(const std::wstring &path, const ChunkFn &fn, std::wstring &err) override
    {
        auto it = map_.find(lower(path));
        if (it == map_.end()) { err = path + L" is not on the disc image"; return false; }
        std::vector<uint8_t> b(2048 * 256);
        for (uint32_t off = 0; off < it->second.size;) {
            size_t n = 0;
            for (; n < b.size() && off + n < it->second.size; n += 2048)
                if (!sector(it->second.lba + (uint32_t)((off + n) / 2048), b.data() + n)) { err = L"read error in " + path; return false; }
            size_t use = std::min<size_t>(n, it->second.size - off);
            if (!fn(b.data(), use)) return false;
            off += (uint32_t)use;
        }
        return true;
    }
    bool read_audio(uint32_t s, uint32_t count, uint8_t *out, std::wstring &err) override
    {
        while (count) {
            const Bin *f = nullptr;
            for (auto &b : files_) if (s >= b.base && s < b.base + b.sectors) { f = &b; break; }
            if (!f || f->stride != kRawSector) { err = L"sector outside the image's audio"; return false; }
            uint32_t n = std::min(count, f->base + f->sectors - s);
            if (!read_at(*f, (uint64_t)(s - f->base) * kRawSector, out, (size_t)n * kRawSector)) { err = L"read error in " + f->path; return false; }
            if (f->big_endian) for (size_t i = 0; i + 1 < (size_t)n * kRawSector; i += 2) std::swap(out[i], out[i + 1]);
            s += n; count -= n; out += (size_t)n * kRawSector;
        }
        return true;
    }

private:
    struct Bin { std::wstring path; uint64_t bytes; int stride, offset; bool big_endian; uint32_t base, sectors; };
    struct Entry { uint32_t lba, size; };

    bool add_file(const std::wstring &p, bool big_endian, std::wstring &err)
    {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) { err = L"the image's file " + p + L" was not found"; return false; }
        files_.push_back({ p, (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow, kRawSector, 0, big_endian, 0, 0 });
        return true;
    }
    bool read_at(const Bin &f, uint64_t off, uint8_t *out, size_t n)
    {
        if (off + n > f.bytes) return false;
        if (f.path != open_) {
            if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
            h_ = CreateFileW(f.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            open_ = h_ == INVALID_HANDLE_VALUE ? L"" : f.path;
            if (h_ == INVALID_HANDLE_VALUE) return false;
            cache_len_ = 0;
        }
        while (n) {          /* a 1 MB window: image files are often on a network drive */
            if (off < cache_at_ || off >= cache_at_ + cache_len_) {
                LARGE_INTEGER li; li.QuadPart = (LONGLONG)off;
                DWORD got = 0;
                cache_.resize(1 << 20);
                cache_len_ = 0;
                if (!SetFilePointerEx(h_, li, nullptr, FILE_BEGIN) || !ReadFile(h_, cache_.data(), (DWORD)cache_.size(), &got, nullptr) || !got) return false;
                cache_at_ = off; cache_len_ = got;
            }
            size_t k = std::min<size_t>(n, (size_t)(cache_at_ + cache_len_ - off));
            memcpy(out, cache_.data() + (off - cache_at_), k);
            out += k; off += k; n -= k;
        }
        return true;
    }
    bool sector(uint32_t lba, uint8_t *out)
    {
        const Bin &f = files_[data_];
        return read_at(f, (uint64_t)(data_start_ + (uint64_t)lba) * f.stride + f.offset, out, 2048);
    }
    static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

    /* the Joliet tree (the long names Windows shows) if the disc has one, else the ISO 9660 one */
    bool index(std::wstring &err)
    {
        uint8_t s[2048], root[34];
        bool found = false;
        joliet_ = false;
        for (uint32_t i = 16; i < 48 && sector(i, s) && !memcmp(s + 1, "CD001", 5) && s[0] != 255; i++) {
            if (s[0] == 1 && !found) { memcpy(root, s + 156, 34); found = true; }
            if (s[0] == 2 && s[88] == 0x25 && s[89] == 0x2F && (s[90] == 0x40 || s[90] == 0x43 || s[90] == 0x45)) { memcpy(root, s + 156, 34); joliet_ = found = true; break; }
        }
        if (!found) { err = L"no readable data track in " + name_; return false; }
        std::set<uint32_t> seen;
        return walk(L"", rd32(root + 2), rd32(root + 10), seen, err);
    }
    bool walk(const std::wstring &dir, uint32_t lba, uint32_t size, std::set<uint32_t> &seen, std::wstring &err)
    {
        uint8_t s[2048];
        if (!seen.insert(lba).second || size > (16u << 20)) { err = L"the image's folders are damaged"; return false; }
        for (uint32_t off = 0; off < size; off += 2048) {
            if (!sector(lba + off / 2048, s)) { err = L"read error in the image's folders"; return false; }
            for (int i = 0; i < 2048 && s[i];) {
                int len = s[i], nl = len > 33 ? s[i + 32] : 0;
                if (len < 34 || i + len > 2048 || 33 + nl > len) { err = L"the image's folders are damaged"; return false; }
                const uint8_t *r = s + i, *n = r + 33;
                i += len;
                if (nl == 1 && n[0] <= 1) continue;                  /* "." and ".." */
                std::wstring name;
                if (joliet_) for (int k = 0; k + 1 < nl; k += 2) name += (wchar_t)(n[k] << 8 | n[k + 1]);
                else name = widen(std::string((const char *)n, nl));
                size_t semi = name.find(L';');
                if (semi != std::wstring::npos) name.resize(semi);
                if (!name.empty() && name.back() == L'.') name.pop_back();
                if (!safe_name(name)) { err = L"the image has a file name Windows cannot use"; return false; }
                if (r[25] & 0x80) { err = name + L" is stored in several parts; mount the image and choose its drive instead"; return false; }
                if (r[25] & 2) { if (!walk(dir + name + L"\\", rd32(r + 2), rd32(r + 10), seen, err)) return false; }
                else { list_.push_back({ dir + name, rd32(r + 10) }); map_[lower(dir + name)] = { rd32(r + 2), rd32(r + 10) }; }
            }
        }
        return true;
    }

    std::wstring name_, open_;
    std::vector<Bin> files_;
    std::vector<DiscFile> list_;
    std::map<std::wstring, Entry> map_;
    std::vector<uint8_t> cache_;
    uint64_t cache_at_ = 0, cache_len_ = 0;
    int data_ = -1;
    uint32_t data_start_ = 0;
    bool have_start_ = false, joliet_ = false;
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

} // namespace

std::unique_ptr<Disc> open_source(const std::wstring &source, std::wstring &err)
{
    std::wstring s = source;
    if (s.size() >= 2 && s.size() <= 3 && s[1] == L':') {
        std::wstring root = s.substr(0, 2) + L"\\";
        if (!is_dir(root)) { err = L"no disc can be read in drive " + s.substr(0, 2); return nullptr; }
        if (GetDriveTypeW(root.c_str()) == DRIVE_CDROM) return std::unique_ptr<Disc>(new DriveDisc((wchar_t)towupper(s[0])));
        return std::unique_ptr<Disc>(new FolderDisc(root));
    }
    if (is_dir(s)) return std::unique_ptr<Disc>(new FolderDisc(s));
    if (!is_file(s)) { err = s + L" was not found"; return nullptr; }
    if (ends_with(s, L".bin") || ends_with(s, L".img")) {            /* its .cue has the music's positions */
        std::wstring a = s.substr(0, s.size() - 4) + L".cue", b = s + L".cue";
        if (is_file(a)) s = a; else if (is_file(b)) s = b;
    }
    std::unique_ptr<ImageDisc> d(new ImageDisc);
    if (ends_with(s, L".cue") ? d->load_cue(s, err) : d->load_raw(s, err)) return std::unique_ptr<Disc>(d.release());
    return nullptr;
}

std::vector<wchar_t> cd_drives()
{
    std::vector<wchar_t> r;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        wchar_t root[] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        if ((mask & (1u << i)) && GetDriveTypeW(root) == DRIVE_CDROM) r.push_back(root[0]);
    }
    return r;
}
