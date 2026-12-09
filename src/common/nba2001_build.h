/*
 * Build settings shared by every part: version and build name, set by build.sh
 * (-DNBA2001_DEBUG, -DNBA2001_VERSION_MAJOR/MINOR/PATCH, -DNBA2001_BUILD_STAMP).
 */
#ifndef NBA2001_BUILD_H
#define NBA2001_BUILD_H

#ifndef NBA2001_DEBUG
#define NBA2001_DEBUG 0
#endif
#ifndef NBA2001_VERSION_MAJOR
#define NBA2001_VERSION_MAJOR 0
#define NBA2001_VERSION_MINOR 0
#define NBA2001_VERSION_PATCH 0
#endif
#ifndef NBA2001_BUILD_STAMP
#define NBA2001_BUILD_STAMP "dev"
#endif

#define NBA2001_STR2(x) #x
#define NBA2001_STR(x) NBA2001_STR2(x)
#define NBA2001_BUILD_NAME (NBA2001_DEBUG ? "Debug" : "Main")
#if NBA2001_DEBUG
#define NBA2001_DEBUG_WORD " Debug"
#else
#define NBA2001_DEBUG_WORD ""
#endif
#define NBA2001_VERSION NBA2001_STR(NBA2001_VERSION_MAJOR) "." NBA2001_STR(NBA2001_VERSION_MINOR) "." NBA2001_STR(NBA2001_VERSION_PATCH)
#define NBA2001_VERSION_LINE NBA2001_VERSION " (" NBA2001_BUILD_STAMP ")"

/* logs default to on in Debug, off in Main ([section] Log=0/1 overrides) */
#define NBA2001_LOG_DEFAULT NBA2001_DEBUG

#ifndef RC_INVOKED
#include <windows.h>
#include <stdio.h>
#include <string.h>

/*
 * Log sessions (0.7.10): every game start writes its logs to its own folder,
 *   <dir>logs\<YYYY-MM-DD_HHMMSS>_<version>_<Main|Debug>[_<computer name>, on our test PCs only]\<name>
 * so logs from earlier starts and builds are never overwritten. The folder name travels in
 * the environment variable NBA2001_LOG_SESSION: the first of our modules
 * that logs sets it (the others find it there); a restart from the game's menu clears it. logs\latest.txt names the newest session folder.
 */
static __inline void nba2001_log_session_new(char *out, size_t size)
{
    SYSTEMTIME t;
    char pc[64] = "_", test[MAX_PATH], *c;
    DWORD n = sizeof pc - 1;
    GetLocalTime(&t);
    /* the PC's name only on our test PCs (ult-test.txt in the game folder): public logs hold no names (standard 10) */
    GetModuleFileNameA(NULL, test, sizeof test - 16);
    if ((c = strrchr(test, '\\'))) strcpy(c + 1, "ult-test.txt");
    if (GetFileAttributesA(test) == INVALID_FILE_ATTRIBUTES || !GetComputerNameA(pc + 1, &n)) pc[0] = 0;
    for (c = pc + 1; *c; c++) if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) *c = '-';
    _snprintf(out, size, "%04u-%02u-%02u_%02u%02u%02u_%s_%s%s", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
              NBA2001_VERSION, NBA2001_BUILD_NAME, pc);
    out[size - 1] = 0;
    SetEnvironmentVariableA("NBA2001_LOG_SESSION", out);
}

static __inline void nba2001_log_session(char *out, size_t size)
{
    DWORD n = GetEnvironmentVariableA("NBA2001_LOG_SESSION", out, (DWORD)size);
    if (!n || n >= size) nba2001_log_session_new(out, size);
}

/* "<dir>logs\<session>\<name>", creating the folders; dir ends with a backslash */
static __inline void nba2001_log_path(const char *dir, const char *name, char *out, size_t size)
{
    char ses[128];
    nba2001_log_session(ses, sizeof ses);
    _snprintf(out, size, "%slogs", dir);
    out[size - 1] = 0;
    CreateDirectoryA(out, NULL);
    _snprintf(out, size, "%slogs\\%s", dir, ses);
    out[size - 1] = 0;
    if (CreateDirectoryA(out, NULL)) {   /* a new session: note it in logs\latest.txt */
        char lt[MAX_PATH];
        HANDLE h;
        DWORD w;
        _snprintf(lt, sizeof lt, "%slogs\\latest.txt", dir);
        lt[sizeof lt - 1] = 0;
        h = CreateFileA(lt, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) { WriteFile(h, ses, (DWORD)strlen(ses), &w, NULL); WriteFile(h, "\r\n", 2, &w, NULL); CloseHandle(h); }
    }
    _snprintf(out, size, "%slogs\\%s\\%s", dir, ses, name);
    out[size - 1] = 0;
}
#endif


#endif
