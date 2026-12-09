/* ult kit: settings. See kit.h. After ultdaytonausa's settings upgrade. */
#include "kit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace kit {
namespace {
std::wstring g_ini;
bool g_safe;
struct Own { std::string section, key, value; };
std::vector<Own> g_over;
CRITICAL_SECTION *lock() { static CRITICAL_SECTION c; static bool made = (InitializeCriticalSection(&c), true); (void)made; return &c; }
struct Hold { Hold() { EnterCriticalSection(lock()); } ~Hold() { LeaveCriticalSection(lock()); } };

bool same(const std::string &a, const std::string &b) { return !_stricmp(a.c_str(), b.c_str()); }
std::string trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
bool read_all(const std::wstring &p, std::string &out)
{
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = GetFileSize(h, nullptr), got = 0;
    bool ok = n < (4u << 20);
    if (ok) { out.resize(n); ok = !n || (ReadFile(h, &out[0], n, &got, nullptr) && got == n); }
    CloseHandle(h);
    return ok;
}
/* there is plainly no file. Any other failure (a network share slow to answer, a file held open) is not "none":
   a settings file is never made fresh over one that is only out of reach for a moment */
bool missing(const std::wstring &p)
{
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    DWORD e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}
/* written whole to <name>.new, closed, then moved over: a save that stops half way (ultnbalive2001: 4096 bytes left on a
   network share) never replaces the old file. Six tries 60 ms apart, else the old file is kept */
bool write_all(const std::wstring &p, const std::string &s)
{
    std::wstring tmp = p + L".new";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(h, s.data(), (DWORD)s.size(), &put, nullptr) && put == s.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (ok) {
        ok = false;
        for (int i = 0; i < 6 && !ok; i++) {
            if (i) Sleep(60);
            ok = MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        }
    }
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}
std::vector<std::string> lines_of(const std::string &s)
{
    std::vector<std::string> v;
    for (size_t i = 0; i < s.size();) {
        size_t e = s.find('\n', i);
        std::string l = s.substr(i, e == std::string::npos ? e : e - i);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        v.push_back(l);
        if (e == std::string::npos) break;
        i = e + 1;
    }
    return v;
}
bool section_line(const std::string &line, std::string &name)
{
    std::string t = trim(line.compare(0, 3, "\xEF\xBB\xBF") ? line : line.substr(3));
    if (t.size() < 2 || t[0] != '[' || t.find(']') == std::string::npos) return false;
    name = trim(t.substr(1, t.find(']') - 1));
    return true;
}
bool key_line(const std::string &line, std::string &key)
{
    std::string t = trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#' || t[0] == '[' || t.find('=') == std::string::npos) return false;
    key = trim(t.substr(0, t.find('=')));
    return true;
}
bool has_key(const std::vector<std::string> &v, const std::string &section, const std::string &key)
{
    std::string cur, k;
    for (auto &l : v) if (!section_line(l, cur) && key_line(l, k) && same(cur, section) && same(k, key)) return true;
    return false;
}
/* after the last setting of the section, or at the end of the file with a new heading */
void add_key(std::vector<std::string> &v, const std::string &section, const std::vector<std::string> &add)
{
    std::string cur, k;
    size_t at = 0;
    for (size_t i = 0; i < v.size(); i++)
        if (section_line(v[i], cur) ? same(cur, section) : key_line(v[i], k) && same(cur, section)) at = i + 1;
    if (!at) {
        if (!v.empty() && !trim(v.back()).empty()) v.push_back("");
        v.push_back("[" + section + "]");
        at = v.size();
    }
    v.insert(v.begin() + at, add.begin(), add.end());
}
std::string join(const std::vector<std::string> &v)
{
    std::string out;
    for (auto &l : v) out += l + "\r\n";
    return out;
}
void set_key(std::vector<std::string> &v, const std::string &section, const std::string &key, const std::string &value)
{
    std::string cur, k;
    for (auto &l : v)
        if (!section_line(l, cur) && key_line(l, k) && same(cur, section) && same(k, key)) { l = l.substr(0, l.find('=') + 1) + value; return; }
    add_key(v, section, { key + "=" + value });
}
bool upgrade(const std::wstring &ini)
{
    std::string def, mine;
    if (!read_all(ini + L".default", def)) return true;                     /* nothing to add from */
    if (missing(ini)) return write_all(ini, def);
    if (!read_all(ini, mine)) return false;
    if (mine.size() > 1 && ((unsigned char)mine[0] == 0xFF || (unsigned char)mine[0] == 0xFE)) return false;   /* UTF-16: left alone */
    std::vector<std::string> v = lines_of(mine), notes;
    std::string cur, k;
    bool changed = false;
    for (auto &l : lines_of(def)) {
        std::string t = trim(l);
        if (section_line(l, cur) || t.empty()) { notes.clear(); continue; }
        if (!key_line(l, k)) { notes.push_back(l); continue; }
        notes.push_back(l);
        if (!has_key(v, cur, k)) { add_key(v, cur, notes); changed = true; }
        notes.clear();
    }
    return !changed || write_all(ini, join(v));
}
} // namespace

bool shift_held() { return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0; }
bool safe_start() { return g_safe; }

bool settings_move(const std::wstring &dir, const std::wstring &name, const std::wstring &old_file, const std::vector<Moved> &list)
{
    Hold h;
    std::string old, def, cur, k;
    g_ini = dir + L"\\" + name + L".ini";
    g_over.clear();
    if (!missing(g_ini) || !read_all(dir + L"\\" + old_file, old)) return true;
    if (!read_all(g_ini + L".default", def)) return false;
    std::vector<std::string> v = lines_of(def);
    for (auto &l : lines_of(old)) {
        if (section_line(l, cur) || !key_line(l, k)) continue;
        std::string value = trim(l.substr(l.find('=') + 1));
        for (auto &m : list) {
            if (!same(cur, m.old_section) || !same(k, m.old_key) || same(value, m.old_default)) continue;
            set_key(v, m.section, m.key, value);
        }
    }
    return write_all(g_ini, join(v));                               /* in one go: stopped half way, it runs again next time */
}
bool settings_open(const std::wstring &dir, const std::wstring &name, bool safe, const std::vector<Value> &safe_values)
{
    Hold h;
    g_ini = dir + L"\\" + name + L".ini";
    g_safe = safe;
    g_over.clear();
    if (safe) for (auto &s : safe_values) g_over.push_back({ s.section, s.key, s.value });
    return upgrade(g_ini);
}
std::string get(const char *section, const char *key, const char *otherwise)
{
    Hold h;
    for (auto &o : g_over) if (same(o.section, section) && same(o.key, key)) return o.value;
    /* read here, not by GetPrivateProfileString, which drops the first section of a file with a UTF-8 mark */
    std::string all, cur, k;
    if (read_all(g_ini, all))
        for (auto &l : lines_of(all))
            if (!section_line(l, cur) && key_line(l, k) && same(cur, section) && same(k, key)) return trim(l.substr(l.find('=') + 1));
    return otherwise;
}
int get_int(const char *section, const char *key, int otherwise)
{
    std::string s = get(section, key, "");
    char *end;
    long v = strtol(s.c_str(), &end, 0);
    return end == s.c_str() ? otherwise : (int)v;
}
bool set(const char *section, const char *key, const char *value)
{
    Hold h;
    for (auto &o : g_over) if (same(o.section, section) && same(o.key, key)) o.value = value;
    std::string all;
    if (!read_all(g_ini, all) && !missing(g_ini)) return false;
    std::vector<std::string> v = lines_of(all);
    set_key(v, section, key, value);
    return write_all(g_ini, join(v));
}
}
