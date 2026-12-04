/*
 * The nbawin.exe files we know, by size and SHA-256 (project doc nba2001-reference-exe.md).
 * Shared by the installer and (later) the launcher. Only hashes and sizes: never EA bytes.
 */
#ifndef NBA2001_EXE_H
#define NBA2001_EXE_H

/* The reference: the NBA Live Series Center "Windows 10 fix" nbawin.exe (retail build,
   SafeDisc removed, PE timestamp 0x3A748CD2). */
#define EXE_NLSC_SIZE    3575808u
#define EXE_NLSC_SHA     "9ed40d69e9a75576f69c968714096fdcca81cd0ad4afe5d74bfc8dbfd175f7b9"

/* The retail disc exe: SafeDisc 2.05.030, cannot run on Windows 10 or 11. */
#define EXE_RETAIL_SIZE  4332730u
#define EXE_RETAIL_SHA   "d3a5e92ca86d3ce3119f603647d5eae16f4d46382be494d2792df4c06be8ce9e"

/* The retail exe with a third-party SafeDisc crack loader added (seen in an extracted disc copy). */
#define EXE_CRACKED_SIZE 4338328u
#define EXE_CRACKED_SHA  "681bfb070bffb206090d7bd0895df5791eafab880d833e162ff369993fb0b4da"

enum { EXE_UNREADABLE = 0, EXE_NLSC, EXE_RETAIL, EXE_CRACKED, EXE_OTHER };

static int exe_identify(const char *path, DWORD *size, char hex[65])
{
    if (!file_sha256(path, size, hex)) return EXE_UNREADABLE;
    if (*size == EXE_NLSC_SIZE && !strcmp(hex, EXE_NLSC_SHA)) return EXE_NLSC;
    if (*size == EXE_RETAIL_SIZE && !strcmp(hex, EXE_RETAIL_SHA)) return EXE_RETAIL;
    if (*size == EXE_CRACKED_SIZE && !strcmp(hex, EXE_CRACKED_SHA)) return EXE_CRACKED;
    return EXE_OTHER;
}

#endif
