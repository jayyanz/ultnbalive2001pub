/* ult kit: backing up the player's files before an update. See kit.h. Also used by the installer. */
#include "kit.h"
#include <stdio.h>
#include <string.h>

namespace kit {
namespace {
bool dir_there(const std::wstring &p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
bool make(const std::wstring &p)
{
    if (dir_there(p)) return true;
    size_t cut = p.find_last_of(L'\\');
    return cut != std::wstring::npos && make(p.substr(0, cut)) && (CreateDirectoryW(p.c_str(), nullptr) || dir_there(p));
}
/* rel: a name that may have *, below from. deep: everything inside it too */
bool copy(const std::wstring &from, const std::wstring &to, const std::wstring &rel, bool deep, int &count, std::wstring &err)
{
    size_t cut = rel.find_last_of(L'\\');
    std::wstring sub = cut == std::wstring::npos ? L"" : rel.substr(0, cut + 1);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((from + L"\\" + rel).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;                             /* none yet: nothing to keep */
    bool ok = true;
    do {
        std::wstring f = sub + fd.cFileName;
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (deep && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) ok = copy(from, to, f + L"\\*", true, count, err);
            continue;
        }
        ok = make((to + L"\\" + f).substr(0, (to + L"\\" + f).find_last_of(L'\\'))) && CopyFileW((from + L"\\" + f).c_str(), (to + L"\\" + f).c_str(), FALSE);
        if (ok) count++; else err = f;
    } while (ok && FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}
}

bool backup_saves(const std::wstring &dir, const std::wstring &version, const std::vector<std::wstring> &files, std::wstring &err)
{
    const std::wstring base = dir + L"\\backup", mark = base + L"\\version.txt";
    std::string now(version.begin(), version.end());                        /* a version is plain digits and dots */
    char was[64] = ""; DWORD n = 0;
    HANDLE h = CreateFileW(mark.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) { if (!ReadFile(h, was, sizeof was - 1, &n, nullptr)) n = 0; was[n] = 0; CloseHandle(h); }
    if (now == was) return true;
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t d[64]; swprintf(d, 64, L"\\%04d-%02d-%02d %02d-%02d-%02d before ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const std::wstring to = base + d + version;
    int count = 0;
    for (auto f : files) {
        bool deep = !f.empty() && f.back() == L'\\';
        if (!copy(dir, to, deep ? f + L"*" : f, deep, count, err)) return false;
    }
    if (!make(base)) { err = L"backup"; return false; }
    h = CreateFileW(mark.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, now.data(), (DWORD)now.size(), &n, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok) err = L"backup\\version.txt";
    return ok;
}
}
