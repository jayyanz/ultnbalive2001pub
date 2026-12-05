/*
 * The nbawin.exe files we know, by size and SHA-256 (project doc nba2001-reference-exe.md).
 * Shared by the installer, the launcher and the core. Only hashes and sizes: never EA bytes.
 */
#ifndef NBA2001_EXE_H
#define NBA2001_EXE_H

namespace nba2001 {
namespace exe {

/* The reference: the NBA Live Series Center "Windows 10 fix" nbawin.exe (retail build,
   SafeDisc removed, PE timestamp 0x3A748CD2). */
constexpr DWORD kNlscSize = 3575808u;
constexpr char kNlscSha[] = "9ed40d69e9a75576f69c968714096fdcca81cd0ad4afe5d74bfc8dbfd175f7b9";

/* The retail disc exe: SafeDisc 2.05.030, cannot run on Windows 10 or 11. */
constexpr DWORD kRetailSize = 4332730u;
constexpr char kRetailSha[] = "d3a5e92ca86d3ce3119f603647d5eae16f4d46382be494d2792df4c06be8ce9e";

/* The retail exe with a third-party SafeDisc crack loader added (seen in an extracted disc copy). */
constexpr DWORD kCrackedSize = 4338328u;
constexpr char kCrackedSha[] = "681bfb070bffb206090d7bd0895df5791eafab880d833e162ff369993fb0b4da";

/* the numbers are written to logs ("kind %d"): keep them */
enum Kind { Unreadable = 0, Nlsc, Retail, Cracked, Other };

static inline Kind identify(const char *path, DWORD *size, char hex[65])
{
    if (!Sha256::of_file(path, size, hex)) return Unreadable;
    if (*size == kNlscSize && !strcmp(hex, kNlscSha)) return Nlsc;
    if (*size == kRetailSize && !strcmp(hex, kRetailSha)) return Retail;
    if (*size == kCrackedSize && !strcmp(hex, kCrackedSha)) return Cracked;
    return Other;
}

}  /* namespace exe */
}  /* namespace nba2001 */

#endif
