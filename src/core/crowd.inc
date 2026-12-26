/*
 * The PS2 3D crowd (Release 8.3; investigations 13). When the installer has made ps2crowd\ps2crowd.bin from the
 * player's own PS2 disc, the PS2's 3D people sit in the lower stands of the arenas that have crowd rows (the modern,
 * All-Star and historic arenas; the street court has none), on the PS2's own chairs, with the PS2's officials at the
 * scorer's table. The PC's sprite rows where they sit are taken away; the upper stands keep the game's sprite crowd,
 * which the game's own crowd detail setting still drives. Drawn on the CPU after the arena model's own draw, through
 * the wrapper (CoreLink.crowd_tl), so it is in play, replays and cut-scenes alike.
 *
 * ultnbalive2001.ini [crowd]: Ps2Crowd=1 (0 = the game's own crowd even when the file is there); the tuning keys
 * below, read once at start-up, with the values tuned on a test PC as defaults. Without the file, with
 * Ps2Crowd=0, in a safe start, or on any fault in the file or the patches, nothing is changed and the game draws
 * its own crowd. Debug: Verify=1 checks the file's SHA-256 too; Trace=1 logs the arena's parts.
 */
static IniSection g_crowd_ini;
static bool g_crowd_on;                               /* the start-up check passed and the patches are in */
static volatile LONG g_crowd_live;                    /* Ps2Crowd now (Enhancements: at once): 1 drawn, 0 the game's own */
static struct {
    int people, chairs, table, table_top, table_lift10, hide_media, remove_rows, keep_front, sign, lift100, back100;
    int bright, shade_back, shade_step, chair_bright, face, align, inner10, outer10, corner10, speed_pct, mood, mood_steps;
    int follow_light, light_ref, trace, flip_s;
    float seat_k, person_k;
} g_cc;
static void crowd_read_settings(void)
{
    IniSection &i = g_crowd_ini;
    g_cc.people = i.get_int("People", 1);              g_cc.chairs = i.get_int("Chairs", 1);
    g_cc.table = i.get_int("Table", 1);                g_cc.table_top = i.get_int("TableTop", 0);
    g_cc.table_lift10 = i.get_int("TableLiftTenths", 3);
    g_cc.hide_media = i.get_int("HidePcMedia", 1);     g_cc.remove_rows = i.get_int("RemoveRows", 1);
    g_cc.keep_front = i.get_int("KeepFront", 0);       g_cc.sign = i.get_int("SignY", -1) < 0 ? -1 : 1;
    g_cc.lift100 = i.get_int("LiftHundredths", 15);    g_cc.back100 = i.get_int("BackHundredths", 0);
    g_cc.bright = i.get_int("BrightPct", 160);         g_cc.shade_back = i.get_int("ShadeBackPct", 130);
    g_cc.shade_step = i.get_int("ShadeStepPct", 5);    g_cc.chair_bright = i.get_int("ChairBrightPct", 100);
    g_cc.face = i.get_int("FaceCentre", 1);            g_cc.align = i.get_int("AlignSections", 1);
    g_cc.inner10 = i.get_int("InnerShiftTenths", 10);  g_cc.outer10 = i.get_int("OuterShiftTenths", 40);
    g_cc.corner10 = i.get_int("CornerShiftTenths", 70);
    g_cc.speed_pct = i.get_int("AnimSpeedPct", 100);   g_cc.mood = i.get_int("Mood", -1);
    g_cc.mood_steps = i.get_int("MoodSteps", 1);
    g_cc.follow_light = i.get_int("FollowLight", 1);   g_cc.light_ref = i.get_int("LightRef", 100);
    if (g_cc.light_ref < 1) g_cc.light_ref = 100;
    g_cc.seat_k = (float)i.get_int("SeatScalePct", 85) / 100.0f;
    g_cc.person_k = (float)i.get_int("PersonScalePct", 85) / 100.0f;
    g_cc.trace = NBA2001_DEBUG && i.get_int("Trace", 0);
    g_cc.flip_s = NBA2001_DEBUG ? i.get_int("FlipSeconds", 0) : 0;
}
static inline float crowd_abs(float x) { return x < 0 ? -x : x; }
static float crowd_sqrt(float v)                      /* no maths library in the core: Newton steps */
{
    if (v <= 0.0f) return 0.0f;
    float r = v > 1.0f ? v : 1.0f;
    for (int i = 0; i < 24; i++) r = 0.5f * (r + v / r);
    return r;
}
static float crowd_ms(LONGLONG ticks);

/* ---- the file: ps2crowd\ps2crowd.bin, made by the installer (src/installer_game/ps2crowd.cpp) ----
   "PCR2": the people mesh (positions by number, UVs), 12 people textures (64 x 64 BGRA), the 19 clips and their
   frames, 476 seats (PS2 seat units: x 0.85 is the arena's), the PS2 chairs (a triangle list in arena units) and
   each PS2 arena's chair texture; "TBL1": the officials' and media table (its people, its top); "ANM1": the PS2's
   playback rules; "SEX1": the seats of our two extra corner rows. */
static const DWORD kCrowdSize = 1813686;
static const char kCrowdSha256[] = "5ab2e6d6532c4318a4085e287d6737f0c5e1eed628cc2478948a59923b47aed6";
struct CrowdData {
    DWORD nv, nt;
    struct V { WORD pos, part; float u, v; } *vert;
    WORD *tri;
    BYTE *atlas;                        /* 12 x 64 x 64 x 4 */
    const BYTE *clips, *frames;
    struct Seat { float x, y, z; BYTE tex, shade; WORD pad; } *seat;
    DWORD cnv, cnt;
    struct CV { float x, y, z, u, v; DWORD c; } *cvert;
    WORD *ctri;
    DWORD ncourt;
    const BYTE *courts;                 /* ncourt x (2-byte code, 2 zero bytes, 128 x 64 x 4) */
    struct Part { char name[4]; DWORD w, h, nv, nt; const BYTE *bgra; CV *v; WORD *t; int tex; } part[8];
    DWORD npart;
    struct Group { DWORD clip; float dur; DWORD w[8]; };
    float anim_speed, anim_delay; DWORD anim_range, ngroup; const Group *group;
    Seat seats[476 + 64];               /* the PS2's 476, then our extra corner rows */
    DWORD nseat;
    int tex_people[12], tex_chair, textures;   /* textures: 0 not made yet, 1 made, -1 failed */
    int court_tex[64];                  /* each arena's chair texture once made (0: not yet), kept: the wrapper holds 64 */
    BYTE *blob;
};
static CrowdData g_cd;
static char g_crowd_arena[3];

/* every section in order, every count within what the draw code holds, every reference inside its array */
static const char *crowd_parse(BYTE *b, DWORD n)
{
    BYTE *p = b, *e = b + n;
    auto room = [&](size_t k) { return (size_t)(e - p) >= k; };
    if (!room(12) || memcmp(p, "PCR2", 4)) return "it does not start as the crowd file";
    g_cd.nv = *(DWORD *)(p + 4); g_cd.nt = *(DWORD *)(p + 8); p += 12;
    if (g_cd.nv == 0 || g_cd.nv > 160 || g_cd.nt == 0 || g_cd.nt > 108) return "its people mesh is not the expected size";
    if (!room(g_cd.nv * 12 + g_cd.nt * 6)) return "it is cut short";
    g_cd.vert = (CrowdData::V *)p; p += g_cd.nv * 12;
    g_cd.tri = (WORD *)p; p += g_cd.nt * 6;
    for (DWORD i = 0; i < g_cd.nv; i++) if (g_cd.vert[i].pos >= 73) return "its people mesh is damaged";
    for (DWORD i = 0; i < g_cd.nt * 3; i++) if (g_cd.tri[i] >= g_cd.nv) return "its people mesh is damaged";
    if (!room(12 * 64 * 64 * 4 + 19 * 900 + 876 * 219 + 476 * 16 + 8)) return "it is cut short";
    g_cd.atlas = p; p += 12 * 64 * 64 * 4;
    g_cd.clips = p; p += 19 * 900;
    g_cd.frames = p; p += 876 * 219;
    for (int c = 0; c < 19; c++) {
        DWORD frames = *(const DWORD *)(g_cd.clips + c * 900 + 4), first = *(const DWORD *)(g_cd.clips + c * 900 + 20);
        if (!frames || first > 876 || frames > 876 - first) return "its clips are damaged";
    }
    memcpy(g_cd.seats, p, 476 * 16); p += 476 * 16;
    g_cd.nseat = 476;
    g_cd.cnv = *(DWORD *)p; g_cd.cnt = *(DWORD *)(p + 4); p += 8;
    if (!g_cd.cnv || g_cd.cnv > 4096 || g_cd.cnt > 4096) return "its chairs are not the expected size";
    if (!room(g_cd.cnv * 24 + g_cd.cnt * 6 + 4)) return "it is cut short";
    g_cd.cvert = (CrowdData::CV *)p; p += g_cd.cnv * 24;
    g_cd.ctri = (WORD *)p; p += g_cd.cnt * 6;
    for (DWORD i = 0; i < g_cd.cnt * 3; i++) if (g_cd.ctri[i] >= g_cd.cnv) return "its chairs are damaged";
    g_cd.ncourt = *(DWORD *)p; p += 4;
    if (!g_cd.ncourt || g_cd.ncourt > 64 || !room(g_cd.ncourt * (4 + 128 * 64 * 4))) return "its chair textures are damaged";
    g_cd.courts = p; p += g_cd.ncourt * (4 + 128 * 64 * 4);
    if (!room(8) || memcmp(p, "TBL1", 4)) return "it has no officials' table";
    DWORD np = *(DWORD *)(p + 4); p += 8;
    if (!np || np > 8) return "its officials' table is damaged";
    for (DWORD i = 0; i < np; i++) {
        CrowdData::Part &t = g_cd.part[i];
        if (!room(20)) return "it is cut short";
        memcpy(t.name, p, 4); t.w = *(DWORD *)(p + 4); t.h = *(DWORD *)(p + 8); t.nv = *(DWORD *)(p + 12); t.nt = *(DWORD *)(p + 16); p += 20;
        if (!t.w || t.w > 256 || !t.h || t.h > 256 || t.nv > 1024 || t.nt > 1024) return "its officials' table is damaged";
        if (!room((size_t)t.w * t.h * 4 + t.nv * 24 + t.nt * 6)) return "it is cut short";
        t.bgra = p; p += t.w * t.h * 4;
        t.v = (CrowdData::CV *)p; p += t.nv * 24;
        t.t = (WORD *)p; p += t.nt * 6;
        for (DWORD k = 0; k < t.nt * 3; k++) if (t.t[k] >= t.nv) return "its officials' table is damaged";
        t.tex = -1;
    }
    g_cd.npart = np;
    if (!room(20) || memcmp(p, "ANM1", 4)) return "it has no playback rules";
    g_cd.anim_speed = *(float *)(p + 4); g_cd.anim_delay = *(float *)(p + 8); g_cd.anim_range = *(DWORD *)(p + 12);
    g_cd.ngroup = *(DWORD *)(p + 16); p += 20;
    if (g_cd.ngroup != 17 || !room(g_cd.ngroup * sizeof(CrowdData::Group)) || !(g_cd.anim_speed > 0.0f && g_cd.anim_speed < 4.0f)) return "its playback rules are damaged";
    g_cd.group = (const CrowdData::Group *)p; p += g_cd.ngroup * sizeof(CrowdData::Group);
    for (DWORD g = 0; g < g_cd.ngroup; g++) if (g_cd.group[g].clip >= 19 || !(g_cd.group[g].dur > 0.0f)) return "its playback rules are damaged";
    if (!room(8) || memcmp(p, "SEX1", 4)) return "it has no extra seats";
    DWORD ne = *(DWORD *)(p + 4); p += 8;
    if (ne > 64 || !room(ne * 16)) return "its extra seats are damaged";
    memcpy(g_cd.seats + 476, p, ne * 16); p += ne * 16;
    g_cd.nseat = 476 + ne;
    if (p != e) return "it has more in it than expected";
    return NULL;
}
static const char *crowd_check(void)
{
    static char why[200];
    char path[MAX_PATH];
    size_t n = 0;
    _snprintf(path, sizeof path, "%sps2crowd\\ps2crowd.bin", g_exe_dir);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return "no ps2crowd\\ps2crowd.bin (the installer's PS2 step makes it)";
    BYTE *b = load_file(path, &n);
    if (!b) return "ps2crowd\\ps2crowd.bin cannot be read";
    if (n != kCrowdSize) { free(b); _snprintf(why, sizeof why, "ps2crowd\\ps2crowd.bin is %lu bytes, not %lu", (unsigned long)n, (unsigned long)kCrowdSize); return why; }
    if (NBA2001_DEBUG && g_crowd_ini.get_int("Verify", 0)) {
        char hex[65];
        Sha256 sh;
        sh.update(b, n); sh.final(hex);
        if (strcmp(hex, kCrowdSha256)) { free(b); return "ps2crowd\\ps2crowd.bin does not match its SHA-256 (Verify=1)"; }
    }
    const char *bad = crowd_parse(b, (DWORD)n);
    if (bad) { free(b); _snprintf(why, sizeof why, "ps2crowd\\ps2crowd.bin: %s", bad); return why; }
    g_cd.blob = b;                                        /* kept for the rest of the run */
    return NULL;
}
/* the colour of the 3D people against the PC's sprite crowd behind them (screenshots from the tuning, 17 Dec 2026): ours
   measured greyer and warmer; on the PS2 the two match. So once, at load: SaturationPct (120), Tint=R,G,B (96,100,104) */
static void crowd_grade(void)
{
    int sat = g_crowd_ini.get_int("SaturationPct", 120);
    char t[32]; g_crowd_ini.get_text("Tint", "96,100,104", t, sizeof t);
    int tint[3] = { 100, 100, 100 };
    char *c = t;
    for (int k = 0; k < 3 && *c; k++) { char *e; long v = strtol(c, &e, 10); if (e == c) break; tint[k] = (int)v; c = *e == ',' ? e + 1 : e; }
    int tr = tint[0], tg = tint[1], tb = tint[2];
    BYTE *px = g_cd.atlas;
    for (int i = 0; i < 12 * 64 * 64; i++, px += 4) {     /* BGRA */
        float b0 = px[0], g0 = px[1], r0 = px[2], l = 0.299f * r0 + 0.587f * g0 + 0.114f * b0;
        float c[3] = { (l + (b0 - l) * sat / 100.0f) * tb / 100.0f, (l + (g0 - l) * sat / 100.0f) * tg / 100.0f, (l + (r0 - l) * sat / 100.0f) * tr / 100.0f };
        for (int k = 0; k < 3; k++) px[k] = (BYTE)(c[k] < 0.0f ? 0 : c[k] > 255.0f ? 255 : (int)(c[k] + 0.5f));
    }
    g_log.line("crowd: people colour: saturation %d%%, tint %d,%d,%d", sat, tr, tg, tb);
}
/* the textures, once the wrapper's device is up (the first draw) */
static bool crowd_textures(void)
{
    if (g_cd.textures) return g_cd.textures > 0;
    g_cd.textures = -1;
    if (!g_link.crowd_tex) return false;
    for (int i = 0; i < 12; i++) if ((g_cd.tex_people[i] = g_link.crowd_tex(g_cd.atlas + i * 64 * 64 * 4, 64, 64)) < 0) { g_log.line("crowd: textures could not be made: the game's own crowd"); return false; }
    for (DWORD i = 0; i < g_cd.npart; i++) g_cd.part[i].tex = g_link.crowd_tex(g_cd.part[i].bgra, (int)g_cd.part[i].w, (int)g_cd.part[i].h);
    g_cd.tex_chair = -2;
    g_cd.textures = 1;
    return true;
}

/* ---- the game's side ---- */
static bool crowd_text(const void *p, char *out, int cap)   /* printable text at p, or false */
{
    out[0] = 0;
    if (!p || IsBadReadPtr(p, 4)) return false;
    const char *s = (const char *)p;
    int i = 0;
    for (; i < cap - 1; i++) {
        if (IsBadReadPtr(s + i, 1)) return false;
        char ch = s[i];
        if (!ch) break;
        if (ch < 32 || ch > 126) return false;
        out[i] = ch;
    }
    out[i] = 0;
    return i > 1;
}
typedef void *(__fastcall *CrowdLoad_fn)(void *, void *, void *, void *);
static CrowdLoad_fn o_crowd_load;
/* the arena: the court texture the game loads, "<code>court.fsh" (0x471100) */
static void *__fastcall h_crowd_load(void *self, void *, void *a, void *b)
{
    void *r = o_crowd_load(self, NULL, a, b);
    char s[160];
    if (crowd_text(b, s, sizeof s) || (b && !IsBadReadPtr(b, 4) && crowd_text(*(void *const *)b, s, sizeof s))) {   /* a name, or a pointer to one */
        const char *c = strstr(s, "court.fsh");
        if (c && c - s >= 2 && (c - s == 2 || c[-3] == '\\' || c[-3] == '/' || c[-3] == '|')) {
            if (g_crowd_arena[0] != c[-2] || g_crowd_arena[1] != c[-1]) {
                g_crowd_arena[0] = c[-2]; g_crowd_arena[1] = c[-1];
                if (g_cd.textures > 0) g_cd.tex_chair = -2;
                g_log.line("crowd: arena %s", g_crowd_arena);
            }
        }
    }
    return r;
}
/* the stadium model, as the game's crowd code asks it for its parts by name (0x436840). Only an arena with the PC's
   own crowd rows (nwcrowdlow_*) gets the PS2 crowd: the modern and historic arenas have them, the street court none */
typedef void(__fastcall *CrowdParts_fn)(void *, void *, void *, void *);
static CrowdParts_fn o_crowd_parts;
static BYTE *volatile g_crowd_stadium;
static int crowd_has_rows(BYTE *m)
{
    BYTE **p = *(BYTE ***)(m + 0x78), **e = *(BYTE ***)(m + 0x7C);
    if (!p || IsBadReadPtr(p, (size_t)((BYTE *)e - (BYTE *)p))) return 0;
    for (; p < e; p++) {
        const char *n = *p && !IsBadReadPtr(*p, 0x30) ? *(const char **)(*p + 0x2C) : NULL;
        if (n && !IsBadReadPtr(n, 16) && !strncmp(n, "nwcrowdlow", 10)) return 1;
    }
    return 0;
}
static void __fastcall h_crowd_parts(void *model, void *, void *sub, void *out)
{
    static BYTE *seen;
    static int ok;
    if ((BYTE *)model != seen || !ok) {                        /* again while it has none: its parts may still be coming */
        int was = (BYTE *)model == seen ? ok : -1;
        seen = (BYTE *)model; ok = crowd_has_rows(seen);
        if (ok != was)                                         /* whether this arena can take the crowd, and whether it is switched on now */
            g_log.line("crowd: arena model %s", !ok ? "has no crowd rows: PS2 crowd off" : g_crowd_live ? "has crowd rows: PS2 crowd on" : "has crowd rows: PS2 crowd switched off (Ps2Crowd=0)");
    }
    g_crowd_stadium = ok ? (BYTE *)model : NULL;
    o_crowd_parts(model, NULL, sub, out);
}

/* the game's projection (0x5DC9E0), rebuilt: M = [rv+0x198] x [rv+0x158], row vectors; the third result is the
   distance in front of the camera and the divide is by it */
struct CrowdTL { float x, y, z, rhw; DWORD c, s; float u, v; };
static int crowd_project(const BYTE *rv, const float *p, float *o)
{
    const float *a = (const float *)(rv + 0x198), *b = (const float *)(rv + 0x158);
    static float m[16], ka[16], kb[16];
    if (memcmp(ka, a, 64) || memcmp(kb, b, 64)) {
        memcpy(ka, a, 64); memcpy(kb, b, 64);
        for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++)
            m[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
    }
    float X = p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12];
    float Y = p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13];
    float Z = p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14];
    if (Z <= 1e-3f) return 0;
    float r = 1.0f / Z;
    o[0] = X * r * *(const float *)(rv + 0x1F8) + *(const float *)(rv + 0x200) + 0.01f;
    o[1] = Y * r * *(const float *)(rv + 0x1FC) + *(const float *)(rv + 0x204) + 0.01f;
    o[2] = *(const DWORD *)(rv + 0x230) ? Z * *(const float *)(rv + 0xE0) + *(const float *)(rv + 0xE4)
                                         : (Z * *(const float *)(rv + 0xCC) + *(const float *)(rv + 0xD0)) * r;
    o[3] = r;
    return 1;
}
/* a seat of the PS2's 476 in arena units: x, the PC's y (far side positive with SignY=-1), height */
static void crowd_seat_point(int i, float *w)
{
    const CrowdData::Seat &s = g_cd.seats[i];
    w[0] = s.x * g_cc.seat_k; w[1] = g_cc.sign * s.z * g_cc.seat_k; w[2] = s.y * g_cc.seat_k;
}
/* The PC sprite rows where the 3D rows sit, and the PC's flat media cards, collapsed in the loaded stadium model
   (each row is four vertices of its own; the game transforms them from these positions every frame). Rule: every
   row from the front of a stand back to the last 3D row on that side (+0.5). Once per stadium model. */
static float *g_crowd_watch;                          /* the first vertex of a row taken away */
/* What was taken away, kept so that it can be put back when the crowd is turned off (Enhancements, at once): up to
   four vertices a record, as they were */
struct CrowdKept { float *p; int n; float d[12]; };
static CrowdKept g_kept[4096];
static int g_nkept;
static BYTE *g_rows_done;                                 /* the arena model the rows were taken from */
static void crowd_keep(float *p, int n)
{
    if (g_nkept >= 4096) return;
    CrowdKept &k = g_kept[g_nkept++];
    k.p = p; k.n = n; memcpy(k.d, p, (size_t)n * 12);
}
/* the PC's rows and cards back as they were, in the model they came from; or only forgotten, if that model has gone
   or been loaded again (its rows are back by themselves) */
static void crowd_restore_rows(bool write)
{
    int back = 0;
    if (write && g_rows_done && g_crowd_stadium == g_rows_done)
        for (int i = 0; i < g_nkept; i++)
            if (!IsBadWritePtr(g_kept[i].p, (size_t)g_kept[i].n * 12)) { memcpy(g_kept[i].p, g_kept[i].d, (size_t)g_kept[i].n * 12); back++; }
    if (back) g_log.line("crowd: off: the PC's sprite rows and cards put back (%d)", back);
    g_nkept = 0; g_rows_done = NULL; g_crowd_watch = NULL;
}
static void crowd_remove_rows(void)
{
    BYTE *m = g_crowd_stadium;
    BYTE *&done = g_rows_done;
    if (!m) return;
    /* once per arena as loaded: a new match may load it again at the same address, with its rows back, so one of
       the rows taken away is watched, and the rows go again when it is whole again */
    if (m == done && (!g_crowd_watch || IsBadReadPtr(g_crowd_watch, 24) || !memcmp(g_crowd_watch, g_crowd_watch + 3, 12))) return;
    if (m == done) g_log.line("crowd: the arena's rows are back (loaded again): taken away again");
    crowd_restore_rows(false);
    done = m;
    BYTE **p0 = *(BYTE ***)(m + 0x78), **e = *(BYTE ***)(m + 0x7C);
    if (g_cc.trace)
        for (BYTE **p = p0; p < e; p++) {
            const char *n = *(const char **)(*p + 0x2C);
            if (n && !IsBadReadPtr(n, 0x98)) g_log.line("crowd: part %s, %lu vertices", n, (unsigned long)*(const DWORD *)(n + 0x30));
        }
    if (g_cc.table && g_cc.hide_media)                       /* the PC's flat media cards: every vertex to the first */
        for (BYTE **p = p0; p < e; p++) {
            const char *n = *(const char **)(*p + 0x2C);
            if (!n || IsBadReadPtr(n, 0x98) || strncmp(n, "media_lod", 9)) continue;
            DWORD nv = *(const DWORD *)(n + 0x30);
            float *v = *(float **)(n + 0x4C);
            if (!v || IsBadWritePtr(v, nv * 12)) continue;
            for (DWORD q = 1; q < nv; q += 4) crowd_keep(v + q * 3, (int)(nv - q < 4 ? nv - q : 4));
            for (DWORD q = 1; q < nv; q++) memcpy(v + q * 3, v, 12);
        }
    if (!g_cc.remove_rows || !g_cc.people) return;
    float lim_pos = 0, lim_neg = 0, lim_end = 0, lo_pos = 1e9f, lo_neg = 1e9f, lo_end = 1e9f;
    for (int i = 0; i < 476; i++) {
        float w[3];
        crowd_seat_point(i, w);
        float ax = crowd_abs(w[0]);
        if (ax > 70.0f * g_cc.seat_k) { if (ax > lim_end) lim_end = ax; if (ax < lo_end) lo_end = ax; }
        else if (w[1] > 0) { if (w[1] > lim_pos) lim_pos = w[1]; if (ax < 60.0f * g_cc.seat_k && w[1] < lo_pos) lo_pos = w[1]; }
        else { if (-w[1] > lim_neg) lim_neg = -w[1]; if (ax < 60.0f * g_cc.seat_k && -w[1] < lo_neg) lo_neg = -w[1]; }
    }
    lim_pos += 0.5f; lim_neg += 0.5f; lim_end += 0.5f;
    int total = 0;
    for (BYTE **p = p0; p < e; p++) {
        const char *n = *(const char **)(*p + 0x2C);
        if (!n || IsBadReadPtr(n, 0x98)) continue;
        /* the sprite crowd rows (quads, 4 vertices each) and the chair sprites (triangles, 3 vertices each, about 1.5
           behind the front of their row): sidelines by |y|, the ends' floor seats by |x| */
        int side = strstr(n, "crowdlow") ? 1 : strstr(n, "flseats") ? 2 : strstr(n, "lowarmrest") ? 1 : strstr(n, "flarms") ? 2 : 0;
        if (!side) continue;
        int per = strstr(n, "armrest") || strstr(n, "flarms") ? 3 : 4;
        float back = per == 3 ? 1.5f : 0.0f;
        DWORD nv = *(const DWORD *)(n + 0x30);
        float *v = *(float **)(n + 0x4C);
        if (!v || IsBadWritePtr(v, nv * 12) || nv % per) continue;
        for (DWORD q = 0; q < nv; q += per) {
            float front = 1e9f, sgn = 0;
            for (int k = 0; k < per; k++) {
                float d = side == 1 ? crowd_abs(v[(q + k) * 3 + 1]) : crowd_abs(v[(q + k) * 3]);
                if (d < front) front = d;
                sgn = v[(q + k) * 3 + 1];
            }
            front -= back;
            float lim = side == 2 ? lim_end : sgn > 0 ? lim_pos : lim_neg;
            float lo = !g_cc.keep_front ? 0.0f : (side == 2 ? lo_end : sgn > 0 ? lo_pos : lo_neg) - 1.5f;
            if (front <= lim && front >= lo && memcmp(v + q * 3, v + (q + 1) * 3, 12)) {
                crowd_keep(v + q * 3, per);
                for (int k = 1; k < per; k++) memcpy(v + (q + k) * 3, v + q * 3, 12);
                if (!g_crowd_watch) g_crowd_watch = v + q * 3;
                total++;
            }
        }
    }
    g_log.line("crowd: %d of the PC's sprite rows and chairs taken away where the 3D rows sit", total);
}

/* The arena's lights: in the starting line-ups the game dims and tints the arena (scripted lights, XINTREG*.tes),
   on the CPU. The wrapper adds up the lit colour of each frame's textured 3D (CoreLink.light_meter); each channel of
   our people, chairs and officials is scaled by mean / LightRef (100), at most 1, so play is unchanged; smoothed over
   a few frames; frames with under 2,000 vertices are ignored. FollowLight=0 turns it off. */
static float g_crowd_light[3] = { 1.0f, 1.0f, 1.0f }, g_arena_light[4];
static void crowd_follow_light(void)
{
    if (!g_cc.follow_light || !g_link.light_meter) return;
    g_link.light_meter(g_arena_light);
    if (g_arena_light[3] < 2000.0f) return;
    for (int k = 0; k < 3; k++) {
        float t = g_arena_light[k] / (float)g_cc.light_ref; if (t > 1.0f) t = 1.0f;
        g_crowd_light[k] += (t - g_crowd_light[k]) * 0.2f;
    }
}
static DWORD crowd_lit(DWORD c)                           /* an ARGB colour under the arena's light */
{
    DWORD r = (DWORD)((float)((c >> 16) & 255) * g_crowd_light[0]), g = (DWORD)((float)((c >> 8) & 255) * g_crowd_light[1]), b = (DWORD)((float)(c & 255) * g_crowd_light[2]);
    return (c & 0xFF000000u) | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
}
static DWORD crowd_scaled(DWORD c, float f)
{
    DWORD r = (DWORD)((float)((c >> 16) & 255) * f), g = (DWORD)((float)((c >> 8) & 255) * f), b = (DWORD)((float)(c & 255) * f);
    return (c & 0xFF000000u) | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
}
/* row shading (13.12): the PC sprite crowd darkens row by row away from the court; the back 3D row at the PS2's back
   shade x ShadeBackPct, each row nearer the court ShadeStepPct brighter. Rows 3 apart; back rows at 52.1 (far side),
   36.0 (near side) and 67.8 (end columns) */
static float crowd_rows_in(float x, float y, bool end)
{
    float d, dref;
    if (end) { d = crowd_abs(x); dref = 67.8f; }
    else if (y > 0.0f) { d = y; dref = 52.1f; }
    else { d = -y; dref = 36.0f; }
    float rows = (dref - d) / 3.0f;
    return rows < 0.0f ? 0.0f : rows;
}

static LONGLONG g_crowd_tl_ticks;
static void crowd_draw(const void *v, DWORD n, const WORD *i, DWORD ni, int tex)
{
    LARGE_INTEGER a, b;
    if (NBA2001_DEBUG) QueryPerformanceCounter(&a);
    g_link.crowd_tl(v, n, i, ni, tex);
    if (NBA2001_DEBUG) { QueryPerformanceCounter(&b); g_crowd_tl_ticks += b.QuadPart - a.QuadPart; }
}

/* The sideline sections. The PC's are 19.8 wide between 8-wide stairs (x 4.1 to 23.9 and 32.1 to 51.9 each side);
   the PS2's 20 wide between 5-wide aisles. Each PS2 section moves onto its PC section (InnerShiftTenths=10,
   OuterShiftTenths=40). The far side's corner blocks move out onto the PC's corner wedge (CornerShiftTenths=70) and
   keep facing across. The end columns (|x| over 58 below y 38) stay and face along the court. x in arena units,
   y the PC's y. Returns 0 to drop, 1 sideline, 2 end column, 3 corner. */
static int crowd_align(float &x, float y)
{
    float a = crowd_abs(x), d;
    if (a > 48.4f && a < 65.0f && y > 38.0f) {
        if (!g_cc.align) return a >= 58.0f ? 2 : 1;
        d = (float)g_cc.corner10 / 10.0f; x += x > 0 ? d : -d;
        return 3;
    }
    if (a >= 58.0f) return 2;
    if (!g_cc.align) return 1;
    if (a > 48.4f) return 0;                                         /* on the PC's stairs */
    d = (float)(a < 25.5f ? g_cc.inner10 : g_cc.outer10) / 10.0f;
    x += x > 0 ? d : -d;
    return 1;
}

/* the PS2 officials' and media table: its seated people (and its top, TableTop=1) in place of the PC's flat media
   cards, lifted TableLiftTenths (3) to the PC's desk */
static void crowd_table(const BYTE *rv)
{
    static CrowdTL tv[1024];
    static WORD ti[1024 * 3];
    for (DWORD i = 0; i < g_cd.npart; i++) {
        const CrowdData::Part &p = g_cd.part[i];
        int is_top = !memcmp(p.name, "otbl", 4);
        if ((is_top && !g_cc.table_top) || p.tex < 0) continue;
        float lift = is_top ? 0.0f : (float)g_cc.table_lift10 / 10.0f;
        for (DWORD k = 0; k < p.nv; k++) {
            const CrowdData::CV &c = p.v[k];
            float w[3] = { c.x, g_cc.sign * c.z, c.y + lift }, o[4];
            if (is_top) w[2] = 3.0f + 0.02f;                        /* on the PC table's top */
            if (!crowd_project(rv, w, o)) { o[0] = o[1] = o[2] = 0; o[3] = -1; }
            CrowdTL &t = tv[k];
            t.x = o[0]; t.y = o[1]; t.z = o[2]; t.rhw = o[3]; t.c = crowd_lit(c.c); t.s = 0; t.u = c.u; t.v = c.v;
        }
        int n = 0;
        for (DWORD t = 0; t < p.nt; t++) {
            const WORD *q = p.t + t * 3;
            if (tv[q[0]].rhw <= 0 || tv[q[1]].rhw <= 0 || tv[q[2]].rhw <= 0) continue;
            ti[n++] = q[0]; ti[n++] = q[1]; ti[n++] = q[2];
        }
        if (n) crowd_draw(tv, p.nv, ti, (DWORD)n, p.tex);
    }
}

/* The PS2's crowd playback (SLUS_201.02 0x128978 setup, 0x1294A0 update), rules from the file: 64 animation
   players; each seat tied to one by a random shuffle, so neighbours differ. Every game-logic tick (30 a second, as
   the PS2's) a player's timer drops by the speed; at zero it gains the frame's duration and the player steps one
   frame. At a clip's end it picks the next behaviour group at random by the mood's weights, less one for each player
   already in that group (raw weights if that leaves under 5). Players start by the mood after a random delay, then
   10 warming steps. Mood: from the PC crowd's intensity (0..128, [[0x7CA6F4]+0x58], read only) with the PC sprite
   crowd's steps 38, 64, 90 (MoodSteps=1) or the PS2's 56, 81, 106 (MoodSteps=0) to moods 1, 2, 5; or fixed by
   Mood=0..7. AnimSpeedPct scales the speed. */
struct CrowdPlayer { int group, frame, hold; float timer; };
static CrowdPlayer g_pl[64];
static BYTE g_seat_pl[476 + 64];
static DWORD g_crowd_rng = 0x2001u;
static int crowd_rand(int n) { g_crowd_rng = g_crowd_rng * 1103515245u + 12345u; return n > 0 ? (int)((g_crowd_rng >> 8) % (DWORD)n) : 0; }
static int g_in_group[32];
static int g_int_max;
static int crowd_mood(void)
{
    if (g_cc.mood >= 0 && g_cc.mood < 8) return g_cc.mood;
    BYTE *o = *(BYTE **)0x7CA6F4;
    if (!o || IsBadReadPtr(o + 0x58, 4)) return 0;
    int i = *(int *)(o + 0x58);
    if (i > g_int_max) g_int_max = i;
    if (g_cc.mood_steps == 1) return i >= 90 ? 5 : i >= 64 ? 2 : i >= 38 ? 1 : 0;
    return i >= 106 ? 5 : i >= 81 ? 2 : i >= 56 ? 1 : 0;
}
static void crowd_start(CrowdPlayer &p, int g)
{
    p.group = g; g_in_group[g]++;
    p.frame = 0; p.hold = (int)*(const DWORD *)(g_cd.clips + g_cd.group[g].clip * 900 + 4) - 1;
}
static void crowd_pick(CrowdPlayer &p, int mood)
{
    int w[32], sum = 0, ng = (int)g_cd.ngroup;
    g_in_group[p.group]--;
    for (int g = 0; g < ng; g++) { int x = (int)g_cd.group[g].w[mood] - g_in_group[g]; w[g] = x > 0 ? x : 0; sum += w[g]; }
    if (sum < 5) { sum = 0; for (int g = 0; g < ng; g++) { w[g] = (int)g_cd.group[g].w[mood]; sum += w[g]; } }
    int r = crowd_rand(sum), g = 0;
    while (g < ng - 1 && r >= w[g]) r -= w[g++];
    crowd_start(p, g);
}
static void crowd_tick(float speed, int mood)
{
    for (int i = 0; i < 64; i++) {
        CrowdPlayer &p = g_pl[i];
        p.timer -= speed;
        if (p.timer > 0.0f) continue;
        p.timer += g_cd.group[p.group].dur;
        if (p.hold > 0) { p.hold--; p.frame++; }
        else crowd_pick(p, mood);
    }
}
static void crowd_players(void)
{
    static int ready;
    static DWORD last;
    static float acc;
    if (!ready) {
        ready = 1;
        int ns = (int)g_cd.nseat;
        for (int s = 0; s < ns; s++) g_seat_pl[s] = (BYTE)(s % 64);
        for (int k = 0; k < 10000; k++) { int a = crowd_rand(ns), b = crowd_rand(ns); BYTE t = g_seat_pl[a]; g_seat_pl[a] = g_seat_pl[b]; g_seat_pl[b] = t; }
        int mood0 = crowd_mood();
        for (int i = 0; i < 64; i++) {
            g_pl[i].group = 0; g_in_group[0]++;               /* crowd_pick leaves group 0, then picks by the mood */
            crowd_pick(g_pl[i], mood0);
            g_pl[i].timer = (float)crowd_rand((int)g_cd.anim_range) * g_cd.anim_delay;
        }
        for (int k = 0; k < 10; k++) crowd_tick(g_cd.anim_speed, crowd_mood());
        last = GetTickCount();
    }
    DWORD now = GetTickCount();
    acc += (float)(now - last) * 30.0f / 1000.0f; last = now;
    int steps = (int)acc;
    acc -= (float)steps;
    if (steps > 10) steps = 10;                       /* a long stall (loading, a pause) does not race the crowd */
    int mood = crowd_mood();
    for (int k = 0; k < steps; k++) crowd_tick(g_cd.anim_speed * (float)g_cc.speed_pct / 100.0f, mood);
    if (NBA2001_DEBUG) {
        static DWORD logged;
        if (now - logged > 5000) {
            logged = now;
            char b[200]; int k = 0;
            for (int g = 0; g < (int)g_cd.ngroup; g++) k += sprintf(b + k, " %d", g_in_group[g]);
            g_log.line("crowd: mood %d (intensity up to %d), light x %.2f %.2f %.2f, players per group:%s", mood, g_int_max,
                       g_crowd_light[0], g_crowd_light[1], g_crowd_light[2], b);
            g_int_max = 0;
        }
    }
}
static void crowd_pose(int c, int f, float (*out)[3])
{
    const BYTE *cl = g_cd.clips + c * 900;
    DWORD frames = *(const DWORD *)(cl + 4), first = *(const DWORD *)(cl + 20);
    const float *sc = (const float *)(cl + 8), *base = (const float *)(cl + 24);
    const BYTE *fr = g_cd.frames + (size_t)(first + (DWORD)f % frames) * 219;
    for (int i = 0; i < 73; i++) for (int a = 0; a < 3; a++) out[i][a] = (base[i * 3 + a] + sc[a] * fr[i * 3 + a]) * g_cc.person_k;
}

static bool crowd_chair_texture(void)                   /* the arena's chair texture, made once per arena */
{
    if (g_cd.tex_chair == -2) {
        DWORD at = 0;                                         /* no PS2 arena of that code: the first */
        for (DWORD i = 0; i < g_cd.ncourt; i++) {
            const BYTE *c = g_cd.courts + i * (4 + 128 * 64 * 4);
            if (c[0] == (BYTE)g_crowd_arena[0] && c[1] == (BYTE)g_crowd_arena[1]) { at = i; break; }
        }
        if (!g_cd.court_tex[at]) {
            int t = g_link.crowd_tex(g_cd.courts + at * (4 + 128 * 64 * 4) + 4, 128, 64);
            g_cd.court_tex[at] = t < 0 ? -1 : t + 1;
        }
        g_cd.tex_chair = g_cd.court_tex[at] > 0 ? g_cd.court_tex[at] - 1 : -1;
        g_log.line("crowd: chairs for arena %s%s", g_crowd_arena, g_cd.tex_chair < 0 ? ": no texture" : "");
    }
    return g_cd.tex_chair >= 0;
}
static void crowd_chairs(const BYTE *rv)
{
    static CrowdTL cv[4096];
    static WORD ci[4096 * 3];
    if (g_cd.tex_chair < 0) return;
    int n = 0;
    for (DWORD i = 0; i < g_cd.cnv; i++) {
        const CrowdData::CV &c = g_cd.cvert[i];
        float w[3] = { c.x, g_cc.sign * c.z, c.y }, o[4];
        int keep = crowd_align(w[0], w[1]);
        if (!keep || !crowd_project(rv, w, o)) { o[0] = o[1] = o[2] = 0; o[3] = -1; }   /* rhw -1: the triangle goes */
        float f = (float)g_cc.chair_bright / 100.0f;
        if (g_cc.shade_back > 0)
            f *= (float)g_cc.shade_back / 100.0f * (1.0f + (float)g_cc.shade_step / 100.0f * crowd_rows_in(w[0], w[1], crowd_abs(w[0]) >= 58.0f && crowd_abs(w[1]) < 38.0f));
        CrowdTL &t = cv[i];
        t.x = o[0]; t.y = o[1]; t.z = o[2]; t.rhw = o[3]; t.c = crowd_lit(f != 1.0f ? crowd_scaled(c.c, f) : c.c); t.s = 0; t.u = c.u; t.v = c.v;
    }
    for (DWORD t = 0; t < g_cd.cnt; t++) {
        const WORD *q = g_cd.ctri + t * 3;
        if (cv[q[0]].rhw <= 0 || cv[q[1]].rhw <= 0 || cv[q[2]].rhw <= 0) continue;      /* behind the camera, or dropped */
        ci[n++] = q[0]; ci[n++] = q[1]; ci[n++] = q[2];
    }
    if (n) crowd_draw(cv, g_cd.cnv, ci, (DWORD)n, g_cd.tex_chair);
}

static void crowd_people(const BYTE *rv)
{
    static CrowdTL v[64 * 160];
    static WORD idx[64 * 108 * 3];
    static float pose[64][73][3];
    crowd_players();
    for (int i = 0; i < 64; i++) crowd_pose((int)g_cd.group[g_pl[i].group].clip, g_pl[i].frame, pose[i]);
    const float k = 0.85f;
    for (int atlas = 0; atlas < 12; atlas++) {
        int nv = 0, ni = 0;
        for (int s = 0; s < (int)g_cd.nseat; s++) {
            const CrowdData::Seat &st = g_cd.seats[s];
            if (((st.tex >> 4) % 12) != atlas) continue;
            float (*P)[3] = pose[g_seat_pl[s]];
            float sx = st.x * k, sy = st.y * k, sz = st.z * k;
            int kind = crowd_align(sx, g_cc.sign * sz);
            if (!kind) continue;
            int end = kind == 2;
            float fx = end ? (sx > 0 ? -1.0f : 1.0f) : 0.0f, fz = end ? 0.0f : (sz > 0 ? -1.0f : 1.0f);
            if (g_cc.face) {
                /* the PS2 turns each person towards centre court (0x128978): within 60 of it (seat file units) by the
                   angle to a point a third as far along, beyond that fully. From the PS2 seat, before our moves */
                float ax = crowd_abs(st.x) < 60.0f ? st.x / 3.0f : st.x, az = st.z;
                float len = crowd_sqrt(ax * ax + az * az);
                if (len > 0.01f) { fx = -ax / len; fz = -az / len; }
            }
            /* the person's origin is at their feet, on the floor of the row; LiftHundredths=15 sits the hips on the
               chair's seat */
            sx -= fx * (float)g_cc.back100 / 100.0f; sz -= fz * (float)g_cc.back100 / 100.0f;
            float rx = fz, rz = -fx;
            /* the PS2's blend: texture x row shade / 0x80, times BrightPct; with the row shading (ShadeBackPct) */
            float shade = (0x30 + 4 * (st.shade > 5 ? 5 : st.shade) + (st.shade ? 4 : 0)) / 255.0f * (float)g_cc.bright / 100.0f;
            if (g_cc.shade_back > 0)
                shade = 0x48 / 255.0f * (float)g_cc.bright / 100.0f * (float)g_cc.shade_back / 100.0f *
                        (1.0f + (float)g_cc.shade_step / 100.0f * crowd_rows_in(sx, g_cc.sign * sz, end != 0));
            int sh = (int)(shade * 255.0f); if (sh > 255) sh = 255;
            DWORD col = crowd_lit(0xFF000000u | (DWORD)sh << 16 | (DWORD)sh << 8 | (DWORD)sh);
            int ok = 1;
            for (DWORD i = 0; i < g_cd.nv; i++) {
                const float *m = P[g_cd.vert[i].pos];
                float px = sx + rx * m[0] + fx * m[2], pz = sz + rz * m[0] + fz * m[2];
                float w[3] = { px, g_cc.sign * pz, sy + (float)g_cc.lift100 / 100.0f + m[1] }, o[4];
                if (!crowd_project(rv, w, o)) { ok = 0; break; }
                CrowdTL &t = v[nv + i];
                t.x = o[0]; t.y = o[1]; t.z = o[2]; t.rhw = o[3]; t.c = col; t.s = 0; t.u = g_cd.vert[i].u; t.v = g_cd.vert[i].v;
            }
            if (!ok) continue;
            for (DWORD q = 0; q < g_cd.nt; q++) {
                if (g_cd.vert[g_cd.tri[q * 3]].part) continue;                 /* the sign: off (the PS2 never raises it) */
                for (int j = 0; j < 3; j++) idx[ni++] = (WORD)(nv + g_cd.tri[q * 3 + j]);
            }
            nv += (int)g_cd.nv;
            if (nv + (int)g_cd.nv > 64 * 160 || ni + (int)g_cd.nt * 3 > 64 * 108 * 3) { crowd_draw(v, (DWORD)nv, idx, (DWORD)ni, g_cd.tex_people[atlas]); nv = ni = 0; }
        }
        if (nv) crowd_draw(v, (DWORD)nv, idx, (DWORD)ni, g_cd.tex_people[atlas]);
    }
}

/* drawn right after the stadium model's own draw (its method table slot 4, 0x436CE0) */
typedef int(__fastcall *CrowdMdraw_fn)(void *, void *);
static CrowdMdraw_fn o_crowd_mdraw;
static int __fastcall h_crowd_mdraw(void *self, void *)
{
    int r = o_crowd_mdraw(self, NULL);
    if (self != g_crowd_stadium || !g_link.crowd_tl) return r;
    if (NBA2001_DEBUG && g_cc.flip_s > 0) {              /* Debug FlipSeconds=n: on and off every n seconds (a test of the live switch) */
        static DWORD t0;
        DWORD now = GetTickCount();
        if (!t0) t0 = now;
        if (now - t0 >= (DWORD)g_cc.flip_s * 1000) { t0 = now; InterlockedExchange(&g_crowd_live, !g_crowd_live); g_log.line("crowd: FlipSeconds: %s", g_crowd_live ? "on" : "off"); }
    }
    if (!g_crowd_live) { if (g_rows_done) crowd_restore_rows(true); return r; }   /* off: the game's own crowd */
    if (!crowd_textures()) return r;
    BYTE ***pp = *(BYTE ****)0x007D10FC;
    if (!pp || !*pp) return r;
    const BYTE *rv = *(const BYTE **)((BYTE *)*pp + 0x14);
    if (!rv) return r;
    LARGE_INTEGER a, b;
    if (NBA2001_DEBUG) QueryPerformanceCounter(&a);
    crowd_follow_light();
    if (g_cc.chairs && !crowd_chair_texture()) return r;   /* no chairs: nothing taken away, the game's own crowd */
    crowd_remove_rows();
    wide_flush();                                     /* the game's own 3D so far, first */
    if (g_cc.chairs) crowd_chairs(rv);
    if (g_cc.table) crowd_table(rv);
    if (g_cc.people) crowd_people(rv);
    wide_flush();
    if (NBA2001_DEBUG) {
        static LONGLONG sum; static int n;
        QueryPerformanceCounter(&b);
        sum += b.QuadPart - a.QuadPart;
        if (++n == 600) {
            g_log.line("crowd: %.2f ms a frame, of which %.2f ms in the wrapper's draws (600 frames)", crowd_ms(sum) / n, crowd_ms(g_crowd_tl_ticks) / n);
            n = 0; sum = 0; g_crowd_tl_ticks = 0;
        }
    }
    return r;
}
static float crowd_ms(LONGLONG ticks)
{
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    return (float)((double)ticks * 1000.0 / (double)f.QuadPart);
}

static bool crowd_file_there(void)                       /* for the Enhancements screen: the installer made it */
{
    char path[MAX_PATH];
    _snprintf(path, sizeof path, "%sps2crowd\\ps2crowd.bin", g_exe_dir);
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}
/* Ps2Crowd and BrightPct again, after the Enhancements screen (settings_apply) and at start-up */
static void crowd_apply(void)
{
    if (!g_crowd_on) return;
    LONG live = g_crowd_ini.get_int("Ps2Crowd", 1) ? 1 : 0;
    g_cc.bright = g_crowd_ini.get_int("BrightPct", 160);
    if (InterlockedExchange(&g_crowd_live, live) != live) g_log.line("crowd: PS2 crowd %s", live ? "on" : "off");
    g_link.crowd = (int)live;                            /* the wrapper meters the arena's light only while on */
}
static void crowd_setup(void)
{
    const char *why = NULL;
    g_crowd_ini.init(g_exe_dir, "crowd");
    /* with the file there, the patches go in even with Ps2Crowd=0, so that it can be turned on at once from the
       Enhancements screen; they change nothing while it is off. A safe start: nothing at all */
    if (kit_safe_start()) why = "safe start";
    else why = crowd_check();
    if (why) { g_log.line("crowd: PS2 crowd not used: %s; the game's own crowd", why); return; }
    crowd_read_settings();
    crowd_grade();
    static const BYTE e_load[] = { 0x8B, 0x44, 0x24, 0x08, 0x8B, 0x54, 0x24, 0x04, 0x6A, 0x02 };
    static const BYTE e_parts[] = { 0x83, 0xEC, 0x14, 0x56, 0x57, 0x8B, 0xF9 };
    static const BYTE e_draw[] = { 0x83, 0xEC, 0x4C, 0x53, 0x55, 0x8B, 0xE9 };
    /* the draw patch goes in last: until it is in, nothing is drawn or changed */
    o_crowd_load = (CrowdLoad_fn)patch_entry(0x00471100, e_load, 10, (void *)h_crowd_load, "PS2 crowd: the arena's court name (0x471100)");
    if (o_crowd_load) o_crowd_parts = (CrowdParts_fn)patch_entry(0x00436840, e_parts, 7, (void *)h_crowd_parts, "PS2 crowd: the arena's parts (0x436840)");
    if (o_crowd_parts) o_crowd_mdraw = (CrowdMdraw_fn)patch_entry(0x00436CE0, e_draw, 7, (void *)h_crowd_mdraw, "PS2 crowd: after the arena model's draw (0x436CE0)");
    g_crowd_on = o_crowd_mdraw != NULL;
    crowd_apply();
    if (!g_crowd_on) { g_log.line("crowd: PS2 crowd not used: the game's code is not as expected; the game's own crowd"); return; }
    g_log.line("crowd: PS2 crowd found (%lu people, %lu chair triangles, %lu arenas' chairs, checked%s): %s",
               (unsigned long)g_cd.nseat, (unsigned long)g_cd.cnt, (unsigned long)g_cd.ncourt, NBA2001_DEBUG && g_crowd_ini.get_int("Verify", 0) ? " with SHA-256" : "",
               g_crowd_live ? "on" : "off (Ps2Crowd=0; on at once from the Enhancements screen)");
}
