/* ult kit: the log, without personal details. See kit.h. */
#include "kit.h"
#include <dxgi.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace kit {
namespace {
HANDLE g_log = INVALID_HANDLE_VALUE;
bool g_names;
std::wstring g_dir;

std::string utf8(const std::wstring &w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::string ansi(const std::wstring &w)
{
    int n = WideCharToMultiByte(CP_ACP, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    if (n) WideCharToMultiByte(CP_ACP, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::wstring env(const wchar_t *n) { wchar_t b[MAX_PATH]; DWORD k = GetEnvironmentVariableW(n, b, MAX_PATH); return k && k < MAX_PATH ? std::wstring(b) : L""; }
bool word(char c) { return isalnum((unsigned char)c) || (c & 0x80); }
bool slash(char c) { return c == '\\' || c == '/'; }
void replace(std::string &s, const std::string &what, const char *with)
{
    if (what.size() < 2) return;
    for (size_t i = 0; i + what.size() <= s.size(); i++) {
        if (_strnicmp(&s[i], what.c_str(), what.size())) continue;
        size_t e = i + what.size();
        if ((i && word(s[i - 1]) && word(what[0])) || (e < s.size() && word(s[e]) && word(what.back()))) continue;
        s.replace(i, what.size(), with);
        i += strlen(with) - 1;
    }
}
/* any full path left: only the file's name is kept */
void cut_paths(std::string &s)
{
    for (size_t i = 0; i + 2 < s.size(); i++) {
        bool drive = isalpha((unsigned char)s[i]) && s[i + 1] == ':' && slash(s[i + 2]) && !(i && word(s[i - 1]));
        bool server = s[i] == '\\' && s[i + 1] == '\\' && !(i && (slash(s[i - 1]) || s[i - 1] == '>'));
        if (!drive && !server) continue;
        size_t e = i + (drive ? 2 : 0), last = i;
        while (e < s.size() && !strchr("\"<>|*\r\n\t:", s[e])) { if (slash(s[e])) last = e; e++; }
        if (e < s.size() && s[e] == ':' && e > i + 3 && isalpha((unsigned char)s[e - 1]) && !word(s[e - 2])) e--;   /* the next path's drive */
        std::string file = s.substr(last + 1, e - last - 1);
        size_t dot = file.find('.');
        std::string out = dot == std::string::npos || dot + 1 >= file.size() || !isalnum((unsigned char)file[dot + 1]) ? "<path>" : "<path>\\" + file;
        s.replace(i, e - i, out);
        i += out.size() - 1;
    }
}
} // namespace

std::string redact(const std::string &line, const std::wstring &game_dir)
{
    std::string s = line;
    wchar_t pc[MAX_COMPUTERNAME_LENGTH + 1] = L"", host[256] = L"", user[257] = L"";
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1, h = 256;
    GetComputerNameW(pc, &n);
    GetComputerNameExW(ComputerNameDnsHostname, host, &h);
    if (!GetEnvironmentVariableW(L"USERNAME", user, 257)) user[0] = 0;
    for (auto &p : { std::make_pair(game_dir, "<game>"), std::make_pair(env(L"USERPROFILE"), "<user folder>"), std::make_pair(env(L"SystemRoot"), "<windows>") })
        if (p.first.size() > 3) { replace(s, utf8(p.first), p.second); replace(s, ansi(p.first), p.second); }
    cut_paths(s);
    for (auto &p : { std::make_pair(std::wstring(host), "<pc>"), std::make_pair(std::wstring(pc), "<pc>"), std::make_pair(std::wstring(user), "<user>") }) {
        replace(s, utf8(p.first), p.second); replace(s, ansi(p.first), p.second);
    }
    return s;
}

bool log_open(const std::wstring &dir, const std::wstring &name, const char *version)
{
    if (g_log != INVALID_HANDLE_VALUE) { CloseHandle(g_log); g_log = INVALID_HANDLE_VALUE; }
    const bool names = GetFileAttributesW((dir + L"\\ult-test.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    g_dir = dir; g_names = names;
    std::wstring p = dir + L"\\logs";
    CreateDirectoryW(p.c_str(), nullptr);
    p += L"\\" + name;
    MoveFileExW((p + L".log").c_str(), (p + L".old.log").c_str(), MOVEFILE_REPLACE_EXISTING);
    g_log = CreateFileW((p + L".log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_log == INVALID_HANDLE_VALUE) return false;
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t pc[MAX_COMPUTERNAME_LENGTH + 1] = L""; DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    if (names) GetComputerNameW(pc, &n);
    log("%s %s, %04d-%02d-%02d %02d:%02d%s%s", utf8(name).c_str(), version, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, names ? ", " : "", utf8(pc).c_str());
    return true;
}
bool log_test_pc() { return g_names; }
void log_system()
{
    OSVERSIONINFOW v = {}; v.dwOSVersionInfoSize = sizeof v;                /* RtlGetVersion: not changed by compatibility modes */
    auto ver = (LONG (WINAPI *)(OSVERSIONINFOW *))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (ver && !ver(&v)) log("Windows %s (%lu.%lu build %lu)", v.dwBuildNumber >= 22000 ? "11" : "10 or older", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
    HMODULE dx = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);     /* Windows' own, never one in the game folder */
    auto make = dx ? (HRESULT (WINAPI *)(REFIID, void **))(void *)GetProcAddress(dx, "CreateDXGIFactory1") : nullptr;
    IDXGIFactory1 *f = nullptr; IDXGIAdapter1 *a = nullptr;
    if (make && SUCCEEDED(make(__uuidof(IDXGIFactory1), (void **)&f))) {
        for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; i++) {
            DXGI_ADAPTER_DESC1 d; LARGE_INTEGER u;
            if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                std::string drv = "unknown";
                if (SUCCEEDED(a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &u))) {
                    char b[48]; snprintf(b, sizeof b, "%d.%d.%d.%d", HIWORD(u.HighPart), LOWORD(u.HighPart), HIWORD(u.LowPart), LOWORD(u.LowPart)); drv = b;
                }
                log("Graphics card: %s, driver %s", utf8(d.Description).c_str(), drv.c_str());
            }
            a->Release();
        }
        f->Release();
    }
    if (dx) FreeLibrary(dx);
    if (!g_names) return;
    wchar_t cpu[128] = L""; DWORD n = sizeof cpu;
    RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, cpu, &n);
    MEMORYSTATUSEX m; m.dwLength = sizeof m; GlobalMemoryStatusEx(&m);
    log("Processor: %s, %u MB memory", utf8(cpu).c_str(), (unsigned)(m.ullTotalPhys >> 20));
    DISPLAY_DEVICEW s; s.cb = sizeof s;
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &s, 0); i++) {
        DEVMODEW d = {}; d.dmSize = sizeof d;
        if ((s.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && EnumDisplaySettingsW(s.DeviceName, ENUM_CURRENT_SETTINGS, &d))
            log("Screen %lu: %lux%lu at %lu Hz%s", i + 1, d.dmPelsWidth, d.dmPelsHeight, d.dmDisplayFrequency, s.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE ? ", main" : "");
    }
}
void log(const char *format, ...)
{
    if (g_log == INVALID_HANDLE_VALUE) return;
    char b[2048]; va_list a; va_start(a, format);
    __mingw_vsnprintf(b, sizeof b, format, a);
    va_end(a);
    SYSTEMTIME t; GetLocalTime(&t);
    char at[24]; snprintf(at, sizeof at, "%02d:%02d:%02d.%03d ", t.wHour % 100, t.wMinute % 100, t.wSecond % 100, t.wMilliseconds % 1000);
    std::string s = at + (g_names ? std::string(b) : redact(b, g_dir)) + "\r\n";
    DWORD put;
    WriteFile(g_log, s.data(), (DWORD)s.size(), &put, nullptr);             /* one append, so lines from two threads never mix */
}
}
