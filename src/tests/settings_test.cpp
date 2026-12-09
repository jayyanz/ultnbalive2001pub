// The settings file made, carried over and added to (loader/settings.inc). Run in Wine, in an empty folder:
//   i686-w64-mingw32-g++ -static -fno-exceptions -fno-rtti -I../common -o settings_test.exe settings_test.cpp
//   wine settings_test.exe <path of ultnbalive2001.ini.default>
#define WIN32_LEAN_AND_MEAN
#include "nba2001_cxx.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nba2001_types.h"
#include "nba2001_file.h"
using namespace nba2001;
#include "../loader/settings.inc"
static int bad;
static char said[200];
static void put(const char *name, const char *text) { FILE *f = fopen(name, "wb"); fwrite(text, 1, strlen(text), f); fclose(f); }
static char *all(const char *name) { static char b[200000]; FILE *f = fopen(name, "rb"); size_t n = f ? fread(b, 1, sizeof b - 1, f) : 0; if (f) fclose(f); b[n] = 0; return b; }
static void check(const char *what, bool ok) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); bad += !ok; }
static bool is(const char *section, const char *key, const char *want) { char v[200], p[MAX_PATH]; GetFullPathNameA("ultnbalive2001.ini", MAX_PATH, p, NULL); GetPrivateProfileStringA(section, key, "(none)", v, sizeof v, p); if (strcmp(v, want)) printf("      [%s] %s=%s, not %s\n", section, key, v, want); return !strcmp(v, want); }
static int sets(const char *text) { int n = 0; for (const char *p = text; *p; ) { if (*p != ';' && *p != '[' && *p != '\r' && *p != '\n') n++; while (*p && *p != '\n') p++; if (*p) p++; } return n; }
static void make() { static char dir[4] = ".\\"; settings_make(dir, said, sizeof said); printf("      %s\n", said); }
int main(int, char **v)
{
    // each case in a process of its own (the code keeps its lists): settings_test <default> <case>
    if (!v[2]) { char c[600]; int r = 0; for (int i = 1; i <= 6; i++) { _snprintf(c, sizeof c, "%s \"%s\" %d", v[0], v[1], i); r |= system(c); } puts(r ? "FAILED" : "ALL PASS"); return r; }
    CopyFileA(v[1], "ultnbalive2001.ini.default", FALSE);
    char def[200000]; strcpy(def, all("ultnbalive2001.ini.default"));
    DeleteFileA("ultnbalive2001.ini"); DeleteFileA("nba2001fix.ini");
    switch (atoi(v[2])) {
    case 1: make(); check("first start: the default, as it is", !strcmp(all("ultnbalive2001.ini"), def)); break;
    case 2: {
        static const char o[] = "; old text\r\n[launcher]\r\nExe=other.exe\r\nArgs=-window -x 1\r\nLog=1\r\n[core]\r\nWidescreen=0\r\nStepLock=1\r\nMinGapMs=3\r\n; Log=0   text\r\nSkipLegal = 1 \r\nSkipTitle=0\r\n"
                                "[ddraw]\r\nCRT=auto\r\nCRTResolution=480p\r\nMsaa=0\r\nMsaa=8\r\nSharpen=50";
        put("nba2001fix.ini", o); make();
        check("carried over: changed settings", is("core", "Widescreen", "0") && is("ddraw", "Msaa", "0") && is("ddraw", "Sharpen", "50") && is("loader", "Args", "-window -x 1") && is("core", "MinGapMs", "3"));
        check("carried over: old names", is("ddraw", "CRT", "standard"));
        check("not carried: today's defaults, the old default of a changed one (skips), the launcher's own", is("core", "StepLock", "(none)") && is("core", "SkipLegal", "(none)") && is("core", "SkipTitle", "(none)") && is("ddraw", "CRTResolution", "(none)") && is("loader", "Log", "(none)") && is("loader", "Exe", "(none)"));
        check("six lines set, all the default's text kept", sets(all("ultnbalive2001.ini")) == 6 && strstr(all("ultnbalive2001.ini"), "; RumbleStrength=100"));
        check("nba2001fix.ini as it was", !strcmp(all("nba2001fix.ini"), o)); break; }
    case 3: put("nba2001fix.ini", "[core]\r\nWidescreen=0\r\n"); put("ultnbalive2001.ini", def); make(); check("an ultnbalive2001.ini is there: nothing carried, not rewritten", !strcmp(all("ultnbalive2001.ini"), def)); break;
    case 4: {
        static char m[200000]; strcpy(m, def);
        char *a = strstr(m, "; CRTResolution="), *b = strstr(m, "; Scaling="); memmove(a, b, strlen(b) + 1);
        strcat(m, "Msaa=2\r\nMine=7\r\n"); put("ultnbalive2001.ini", m); make();
        char *t = all("ultnbalive2001.ini");
        check("an older file: the new setting and its text added, the rest kept", strstr(t, "; CRTResolution=") && strstr(t, "below that only the mask shows") && is("ddraw", "Msaa", "2") && is("ddraw", "Mine", "7") && strlen(t) == strlen(def) + strlen("Msaa=2\r\nMine=7\r\n"));
        strcpy(m, t); DeleteFileA("ultnbalive2001.ini.default"); break; }
    case 5: put("ultnbalive2001.ini", "[core]\r\nWidescreen=0\r\n"); make(); check("a cleared-out file is left alone", !strcmp(all("ultnbalive2001.ini"), "[core]\r\nWidescreen=0\r\n")); break;
    case 6: DeleteFileA("ultnbalive2001.ini.default"); make(); check("no default: nothing made", GetFileAttributesA("ultnbalive2001.ini") == INVALID_FILE_ATTRIBUTES); break;
    }
    check("no .new file left", GetFileAttributesA("ultnbalive2001.ini.new") == INVALID_FILE_ATTRIBUTES);
    return bad;
}
