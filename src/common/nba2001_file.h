/*
 * Writing a settings file safely, where the kit's settings part cannot be used: the loader (Windows 98) and the first
 * making of ultnbalive2001.ini (loader/settings.inc). The in-game menu saves through the kit (kit::set), which does the
 * same. The new text goes to a file beside it, which takes the old one's place only once it is whole: a write that
 * fails half way (a network share, 9 Dec 2026) must not cost the user's settings. Nothing is ever written into the
 * file itself. As the kit (investigations 10.6): MoveFileEx, six tries 60 ms apart, else the old file stays. Windows 98
 * has no MoveFileEx: there the old file is taken out of the way first, as the new one is already whole.
 */
#ifndef NBA2001_FILE_H
#define NBA2001_FILE_H
#include <windows.h>
#include <stdio.h>

static __inline DWORD file_swap_in(const char *path, const char *text, size_t n)               /* 0 or the Windows error */
{
    char temp[MAX_PATH];
    DWORD err = 0, wrote;
    if (_snprintf(temp, sizeof temp, "%s.new", path) < 0) return ERROR_BUFFER_OVERFLOW;
    HANDLE h = CreateFileA(temp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    if (!WriteFile(h, text, (DWORD)n, &wrote, NULL)) err = GetLastError();
    else if (wrote != n) err = ERROR_HANDLE_DISK_FULL;
    else if (!FlushFileBuffers(h)) err = GetLastError();
    if (!CloseHandle(h) && !err) err = GetLastError();
    for (int i = 0; !err && i < 6; i++) {
        if (i) Sleep(60);
        if (MoveFileExA(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) break;
        DWORD e = GetLastError();
        if (GetVersion() & 0x80000000) {                                       /* Windows 95, 98, ME: no MoveFileEx */
            if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES && !DeleteFileA(path)) e = GetLastError();
            else if (MoveFileA(temp, path)) break;
            else e = GetLastError();
        }
        if (i == 5) err = e;
    }
    if (err) DeleteFileA(temp);
    return err;
}
#endif
