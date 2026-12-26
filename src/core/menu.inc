/*
 * The Enhancements screen, the start-up and exit skips, closing the window (Release 6). Reference exe only.
 * Included by nba2001core.cpp, inside namespace nba2001::core, after the code whose settings it changes.
 *
 * The screen is one of the game's own: screen number 0x37, the one place free in its screen factory (0x4FF9E0,
 * table 0x50077C), built on its screen base class (0x51B720, method table 0x6F4044). Its layout is the game's own
 * kind of text file, written in memory when the screen opens and given to the layout loader (0x51D2B0) in place
 * of a file; a row is added to the list of the bottom bar's settings icon (Rules, Options, Details, Configure
 * Controller), on the pause menus too. Only if that list is not as expected, a button goes on the two pause menus'
 * layouts the same way. Nothing on disc is changed but ultnbalive2001.ini.
 * The loader numbers controls by the order of their names, so ours are called C000, C001, ... and a button
 * added to one of the game's layouts has a name that sorts after all of its own.
 *
 * As on the game's own Options screen, the right arrow of the bottom bar keeps the changes and the left arrow
 * leaves without them. What is kept goes to ultnbalive2001.ini (only the lines that changed; comments and every other
 * line stay) and takes effect at once, but for the settings marked kRestart, which ask "restart now?".
 * During a match only what can change there is offered (kLive).
 */
enum MenuWhen { kLive, kRestart, kNextStart };       /* at once; after a restart (asked for); start-up only (nothing to ask) */
struct MenuChoice { const char *value, *text; };
struct MenuOption {
    int page;
    const char *section, *key, *def, *label;
    MenuWhen when;
    int step;                                        /* 0 = a picker; otherwise a slider of 20 places of this many each */
    MenuChoice choice[7];
};
#define MENU_ONOFF { { "0", "Off" }, { "1", "On" } }
static const char *const kMenuPage[] = { "Picture", "3D Graphics", "Sound and Pads", "Start and Exit" };
constexpr int kMenuPages = 4;
static const MenuOption kMenu[] = {
    { 0, "ddraw", "FullScreen", "1", "Display", kLive, 0, { { "1", "Full Screen" }, { "0", "Window" } } },
    { 0, "core", "Widescreen", "1", "Widescreen Matches", kRestart, 0, MENU_ONOFF },
    { 0, "core", "WideOverlays", "screen", "Widescreen Score and Clocks", kLive, 0, { { "screen", "Screen Edges" }, { "4:3", "Original 4:3 Area" } } },
    { 0, "ddraw", "HudScale", "100", "Score and Clock Size", kLive, 0, { { "75", "75%" }, { "100", "100% (Original)" }, { "125", "125%" }, { "150", "150%" }, { "175", "175%" }, { "200", "200%" } } },
    { 0, "ddraw", "VSync", "0", "VSync", kLive, 0, { { "0", "Off (Original)" }, { "1", "On" }, { "2", "Adaptive" } } },
    { 0, "ddraw", "VariableRefresh", "1", "Variable Refresh", kRestart, 0, MENU_ONOFF },
    { 0, "ddraw", "Scaling", "standard", "Menu and 2D Scaling", kLive, 0, { { "standard", "Standard" }, { "sharp", "Sharp" }, { "integer", "Integer" } } },
    { 0, "ddraw", "CRT", "off", "CRT Filter", kLive, 0, { { "off", "Off" }, { "standard", "Standard" }, { "sharp", "Sharp" }, { "soft", "Soft" } } },
    { 0, "ddraw", "CRTResolution", "sd", "CRT Resolution", kLive, 0, { { "ld", "Low Definition" }, { "sd", "Standard Definition" }, { "hd", "High Definition" }, { "fullhd", "Full HD" } } },
    { 0, "ddraw", "MaxFps", "60", "Frame Rate Limit", kLive, 0, { { "60", "60" }, { "120", "120" } } },
    { 0, "core", "StepLock", "1", "Smooth Motion (Step Lock)", kLive, 0, MENU_ONOFF },
    { 0, "ddraw", "ShowFps", "0", "Show Frame Rate", kLive, 0, MENU_ONOFF },
    { 1, "ddraw", "RenderScale", "100", "Render Scale", kLive, 0, { { "50", "50%" }, { "75", "75%" }, { "100", "100%" }, { "150", "150%" }, { "200", "200%" } } },
    { 1, "ddraw", "Msaa", "4", "Anti-Aliasing (MSAA)", kLive, 0, { { "0", "Off" }, { "2", "2x" }, { "4", "4x" }, { "8", "8x" } } },
    { 1, "ddraw", "Anisotropy", "16", "Anisotropic Filtering", kLive, 0, { { "0", "Off" }, { "2", "2x" }, { "4", "4x" }, { "8", "8x" }, { "16", "16x" } } },
    { 1, "ddraw", "Trilinear", "1", "Trilinear Filtering", kLive, 0, MENU_ONOFF },
    { 1, "ddraw", "MipMaps", "1", "Mip Maps", kRestart, 0, MENU_ONOFF },
    { 1, "ddraw", "DepthBits", "16", "Depth Buffer", kLive, 0, { { "16", "16-Bit" }, { "32", "32-Bit" } } },
    { 1, "core", "DistanceDetail", "full", "Player Distance Detail", kLive, 0, { { "full", "Full" }, { "auto", "Auto" }, { "original", "Original" } } },
    { 1, "ddraw", "FullResHeld", "1", "Full Resolution Camera Cuts", kLive, 0, MENU_ONOFF },
    { 1, "ddraw", "Fxaa", "0", "Edge Smoothing (FXAA)", kLive, 0, MENU_ONOFF },
    { 1, "ddraw", "Deband", "0", "Debanding", kLive, 0, MENU_ONOFF },
    { 1, "ddraw", "Sharpen", "0", "Sharpening", kLive, 5, {} },
    { 1, "ddraw", "Look16", "off", "16-Bit Look", kLive, 0, { { "off", "Off (32-Bit)" }, { "v1", "Voodoo 1: Dither" }, { "v2", "Voodoo 2: 4x1 Filter" }, { "v3", "Voodoo 3: 2x2 Filter" } } },
    { 2, "pads", "Rumble", "1", "Rumble", kLive, 0, MENU_ONOFF },
    { 2, "pads", "DeadZone", "0", "Extra Stick Dead Zone", kLive, 0, { { "0", "None" }, { "5", "5%" }, { "10", "10%" }, { "15", "15%" }, { "20", "20%" }, { "25", "25%" } } },
    { 2, "pads", "Extras", "1", "Pad Skips Movies and Replays", kLive, 0, MENU_ONOFF },
    { 2, "pads", "RumbleStrength", "100", "Rumble Strength", kLive, 10, {} },
    { 2, "pads", "ControllerDb", "1", "Controller Database", kRestart, 0, MENU_ONOFF },
    { 2, "sound", "LatencyMs", "40", "Sound Buffer", kRestart, 0, { { "20", "20 ms" }, { "40", "40 ms" }, { "60", "60 ms" }, { "80", "80 ms" }, { "120", "120 ms" } } },
    { 2, "core", "BlockWinKey", "1", "Block Windows Key", kRestart, 0, MENU_ONOFF },
    { 2, "core", "PauseWhenAway", "1", "Pause When in Background", kLive, 0, MENU_ONOFF },
    { 3, "core", "SkipEaMovie", "1", "Skip EA Sports Movie", kNextStart, 0, MENU_ONOFF },
    { 3, "core", "SkipIntroMovie", "1", "Skip Intro Movie", kNextStart, 0, MENU_ONOFF },
    { 3, "movies", "Ps2Movies", "1", "PS2 Movies (Your PS2 Disc)", kNextStart, 0, MENU_ONOFF },
    { 3, "crowd", "Ps2Crowd", "1", "PS2 3D Crowd (Your PS2 Disc)", kLive, 0, MENU_ONOFF },
    { 3, "crowd", "BrightPct", "160", "PS2 Crowd Brightness", kLive, 10, {} },
    { 3, "core", "SkipLegal", "1", "Shorten Legal Screen", kNextStart, 0, MENU_ONOFF },
    { 3, "core", "SkipLogos", "1", "Shorten Team Logos Screen", kNextStart, 0, MENU_ONOFF },
    { 3, "core", "SkipTitle", "1", "Shorten Title Screen", kNextStart, 0, MENU_ONOFF },
    { 3, "core", "SkipQuitQuestion", "0", "Quit Without Asking", kNextStart, 0, MENU_ONOFF },
    { 3, "", "Preset", "", "Settings Preset", kLive, 0, { { "custom", "Custom" }, { "original", "Original" }, { "enhanced", "Enhanced" } } },
};
constexpr int kMenuN = (int)(sizeof kMenu / sizeof kMenu[0]);
constexpr int kScreenId = 0x37, kScreenSlots = 71, kMenuChoices = 8;

/* the game's own routines */
template <class R, class... A> static inline R game_this(uint32_t at, void *self, A... a) { return ((R (__fastcall *)(void *, void *, A...))(uintptr_t)at)(self, NULL, a...); }
template <class R, class... A> static inline R game_method(void *obj, int offset, A... a) { return ((R (__fastcall *)(void *, void *, A...))(*(void ***)obj)[offset / 4])(obj, NULL, a...); }
typedef void *GameText;                              /* the game's wide string: one pointer, counted */
static void text_make(GameText *t, const char *s) { ((void *(__cdecl *)(GameText *, int, int, const char *))0x00520710)(t, -1, -1, s); }
static void text_free(GameText *t) { game_this<void>(0x00469610, t); }
static void text_set(GameText *to, const char *s) { GameText t; text_make(&t, s); game_this<void>(0x00468E70, to, &t); text_free(&t); }
static BYTE *flow_manager(void) { return *(BYTE **)0x007CB294; }
static BYTE *game_mode(void) { return *(BYTE **)0x007CB284; }
static bool match_loaded(void) { BYTE *m = game_mode(); return m && *(void **)(m + 0x130) != NULL; }
static void screen_goto(void *screen, int id) { game_this<void>(0x0051B6E0, screen, id); }
static void show_dialog(int type, void *owner) { game_this<void>(0x004FF910, *(void **)0x007CB290, type, owner); }

/* ---- ultnbalive2001.ini, one setting at a time, every other line left as it is ---- */
/* through the kit: the file is written whole beside the old one, which it then replaces, with retries (investigations 10.6) */
static bool ini_save_one(const char *section, const char *key, const char *value)
{
    IniSection ini;
    ini.init(g_exe_dir, section);
    bool ok = ini.set(key, value);
    g_log.line("settings: [%s] %s=%s %s", section, key, value, ok ? "saved" : "could NOT be saved");
    return ok;
}

static bool ini_save(const char *section, const char *key, const char *value)      /* one at a time: the pad's CRT switch saves from a thread */
{
    static LONG busy;
    while (InterlockedExchange(&busy, 1)) Sleep(1);
    bool ok = ini_save_one(section, key, value);
    InterlockedExchange(&busy, 0);
    return ok;
}

/* Standard 38, presets. Original = every setting as the game was before these fixes changed it (the "original" value
   each setting has); Enhanced = the values we ship (the defaults). Settings the presets leave alone: where the game
   shows its picture (Display), the sound buffer and the Windows key, which are about the PC, not the game. */
static const struct { const char *key, *orig; } kMenuOrig[] = {
    { "Widescreen", "0" }, { "WideOverlays", "4:3" }, { "HudScale", "100" }, { "VSync", "0" }, { "VariableRefresh", "0" },
    { "Scaling", "standard" }, { "CRT", "off" }, { "CRTResolution", "sd" }, { "MaxFps", "60" }, { "StepLock", "0" }, { "ShowFps", "0" },
    { "RenderScale", "100" }, { "Msaa", "0" }, { "Anisotropy", "0" }, { "Trilinear", "0" }, { "MipMaps", "1" }, { "DepthBits", "16" },
    { "DistanceDetail", "original" }, { "FullResHeld", "0" }, { "Fxaa", "0" }, { "Deband", "0" }, { "Sharpen", "0" }, { "Look16", "off" },
    { "Rumble", "0" }, { "DeadZone", "0" }, { "Extras", "0" }, { "RumbleStrength", "100" }, { "ControllerDb", "0" }, { "PauseWhenAway", "0" },
    { "SkipEaMovie", "0" }, { "SkipIntroMovie", "0" }, { "Ps2Movies", "0" }, { "Ps2Crowd", "0" }, { "SkipLegal", "0" }, { "SkipLogos", "0" }, { "SkipTitle", "0" }, { "SkipQuitQuestion", "0" },
};
static const char *menu_orig(const MenuOption &o)              /* NULL: the presets leave it alone */
{
    for (const auto &m : kMenuOrig) if (!strcmp(m.key, o.key)) return m.orig;
    return NULL;
}
static bool menu_is_preset(const MenuOption &o) { return !o.section[0]; }
static const char *skip_default(const char *key);         /* movies.inc */
static bool crowd_file_there(void);                       /* crowd.inc */
static void crowd_apply(void);                            /* crowd.inc */
/* a setting's default (the Enhanced preset): its table value, except SkipIntroMovie with the PS2 movies (Q1 (b)) */
static const char *menu_def(const MenuOption &o) { return !strcmp(o.key, "SkipIntroMovie") ? skip_default(o.key) : o.def; }
static void menu_value(const MenuOption &o, char *out, int cap);
/* which preset the settings now are: "original", "enhanced" or "custom" */
static const char *menu_preset_now(void)
{
    int orig = 1, enh = 1;
    for (int i = 0; i < kMenuN; i++) {
        char v[24];
        const char *ov = menu_orig(kMenu[i]);
        if (menu_is_preset(kMenu[i]) || !ov) continue;
        menu_value(kMenu[i], v, sizeof v);
        if (_stricmp(v, ov)) orig = 0;
        if (_stricmp(v, menu_def(kMenu[i]))) enh = 0;
    }
    return orig ? "original" : enh ? "enhanced" : "custom";
}

static void menu_value(const MenuOption &o, char *out, int cap)
{
    if (menu_is_preset(o)) { _snprintf(out, cap, "%s", menu_preset_now()); out[cap - 1] = 0; return; }
    IniSection ini;
    ini.init(g_exe_dir, o.section);
    ini.get_text(o.key, menu_def(o), out, cap);
    if (!out[0]) { _snprintf(out, cap, "%s", menu_def(o)); out[cap - 1] = 0; }   /* "Key=" with nothing: the default, as the core reads it */
    if (!strcmp(o.key, "CRT") && !_stricmp(out, "auto")) strcpy(out, "standard");       /* its name until 0.3.0 */
    if (!strcmp(o.key, "CRTResolution") && out[0] >= '0' && out[0] <= '9') strcpy(out, out[0] == '2' ? "ld" : out[0] == '4' ? "sd" : out[0] == '7' ? "hd" : "fullhd");       /* 240p, 480p, 960p: this version's first builds */
}

/* ---- the screen ---- */
struct MenuScreen {                                  /* the game's screen base class is the first 0x44 bytes */
    void **table;
    BYTE *app;
    BYTE base[0x3C];
    void *layout;
    int page, quiet;                                 /* quiet: our own code is setting a control */
    int first_tab, label[kMenuN], control[kMenuN];   /* control numbers, -1 = not offered now */
    int title, choices[kMenuN];
    char value[kMenuN][kMenuChoices][24];            /* what each place of a picker stands for */
    char was[kMenuN][24];
    int seen[kMenuN];                                /* each control's place last frame, for the presets (menu_watch) */
};
static MenuScreen *g_menu_open;                      /* the Enhancements screen while it is up */
static void *g_screen_table[kScreenSlots];
static int g_menu_from;                              /* the pause menu it was opened from; 0 = the bottom bar: the game knows the way back */
static int g_menu_focus_page;
static char *g_menu_text;                            /* the layout being handed to the loader */
static volatile LONG g_close_asked, g_restart_asked;

static void *menu_control(MenuScreen *s, int id) { return game_this<void *>(0x0051CD10, s->layout, id); }

namespace {
struct LayoutText {
    char *p;
    int n, cap, section, names;
    void add(const char *fmt, ...)
    {
        va_list ap;
        va_start(ap, fmt);
        int k = _vsnprintf(p + n, (size_t)(cap - n - 1), fmt, ap);
        va_end(ap);
        if (k > 0) n += k;
        p[n] = 0;
    }
    int control(const char *type, int x, int y, int w, int h)
    {
        add("\r\n[section.%d]\r\nid=STANDARD.%s\r\nname=C%03d\r\ncontrol.pos=%d,%d\r\nsize=%d,%d\r\nupcontrol=\r\ndowncontrol=\r\nleftcontrol=\r\nrightcontrol=\r\n"
            "transitionin=None\r\ntransitionout=None\r\n", ++section, type, names, x, y, w, h);
        return names++;
    }
    int words(const char *type, int x, int y, int w, int h, const char *text, const char *font, const char *just, const char *color)
    {
        int id = control(type, x, y, w, h);
        add("font=%s\r\ntext=%s\r\njustification=%s\r\ncolor=%s\r\ntextfilenameid=-1\r\ntextid=-1\r\n", font, text, just, color);
        return id;
    }
    void box(const char *type, int x, int y, int w, int h, const char *color) { control(type, x, y, w, h); add("color=%s\r\n", color); }
};
}  /* unnamed namespace: no exported names */

static void menu_layout(MenuScreen *s)
{
    LayoutText t;
    bool match = match_loaded();
    int i, page, place[kMenuPages] = { 0, 0, 0, 0 };
    memset(&t, 0, sizeof t);
    t.cap = 60000;
    t.p = g_menu_text = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)t.cap);
    if (!t.p) return;
    t.add("; NBA Live 2001 fixes: Enhancements\r\n\r\n[section.0]\r\nid=LAYMAN.DEFAULT_SCREEN\r\nname=ID_SCREEN\r\nsize=640,480\r\nnumlayers=1\r\ninitialctrl=\r\n"
          "layer1initialctrl=\r\nlayer2initialctrl=\r\nlayer3initialctrl=\r\nlayer4initialctrl=\r\nfixed=true\r\n");
    s->first_tab = t.names;
    for (page = 0; page < kMenuPages; page++) t.words("NBAOVERLAYBUTTON", 92 + page * 128, 92, 122, 22, kMenuPage[page], "STD SMALL", "Center", "Setup");
    for (i = 0; i < kMenuN; i++) {
        const MenuOption &o = kMenu[i];
        int x, y;
        s->label[i] = s->control[i] = -1;
        if (match && o.when != kLive) continue;
        if (!strcmp(o.section, "crowd") && !crowd_file_there()) continue;   /* the PS2 crowd's rows only with its file */
        x = place[o.page] & 1 ? 357 : 109; y = 122 + (place[o.page] >> 1) * 48;
        place[o.page]++;
        s->label[i] = t.words("NBALABELTEXT", x - 4, y, 235, 19, o.label, "STD SMALL", "", "Background White");
        if (o.step) s->control[i] = t.control("NBAOPTIONSLIDER", x, y + 20, 219, 21);
        else {
            s->control[i] = t.control("NBAOVERLAYMULTIOPTION", x, y + 20, 219, 22);
            t.add("font=STD SMALL\r\njustification=Center\r\ncolor=Setup\r\ntesttext=\r\nlistboxsize=0\r\nlistboxup=%s\r\n", y > 300 ? "Yes" : "No");
        }
    }
    t.box("NBAHORIZLINE", 82, 62, 521, 8, "Light Pastel Blue");
    s->title = t.words("NBALABELTEXT", 119, 66, 447, 18, "Enhancements", "TITLE SKEWED SMALL", "Center", "Background White");
    t.box("NBAVERTLINE", 82, 62, 1, 22, "Light Pastel Blue");
    t.box("NBAVERTLINE", 603, 62, 2, 26, "Dark Navy Blue");
    t.box("NBAHORIZLINE", 82, 84, 521, 3, "Dark Navy Blue");
    t.box("NBAHORIZLINE", 84, 86, 519, 5, "Pastel Blue");
    t.box("NBARECTANGLE", 83, 62, 520, 22, "Pastel Blue");
    t.box("NBAHORIZLINE", 82, 428, 523, 6, "Dark Navy Blue");
    t.box("NBAVERTLINE", 603, 87, 8, 342, "Dark Navy Blue");
    t.box("NBAVERTLINE", 82, 86, 1, 342, "Light Pastel Blue");
    {   /* standard 41: the version, on every page */
        char v[96];
        _snprintf(v, sizeof v, "ultnbalive2001 %s%s", NBA2001_VERSION, NBA2001_DEBUG ? " Debug (" NBA2001_BUILD_STAMP ")" : "");
        t.words("NBALABELTEXT", 357, 405, 235, 19, v, "STD SMALL", "Right", "Background White");
    }
    t.words("NBABANNER", 0, 5, 641, 71, "Enhancements", "Standard", "", "");
    t.box("NBARECTANGLE", 84, 86, 520, 343, "Navy Blue");
}

static void menu_label(MenuScreen *s, int id, const char *text)
{
    GameText t;
    BYTE *l = (BYTE *)menu_control(s, id);
    text_make(&t, text);
    game_this<void>(0x00446390, l + 0xB0, &t);
    l[0x118] = 1;
    text_free(&t);
}
/* a slider's label carries its value: "Sharpening: 35%" */
static void menu_slider_label(MenuScreen *s, int i, int place)
{
    char b[64];
    _snprintf(b, sizeof b, place || kMenu[i].key[0] != 'S' ? "%s: %d%%" : "%s: Off", kMenu[i].label, place * kMenu[i].step);
    menu_label(s, s->label[i], b);
}

static void menu_show_page(MenuScreen *s, int page)
{
    int i;
    s->page = g_menu_focus_page = page;
    menu_label(s, s->title, kMenuPage[page]);
    for (i = 0; i < kMenuN; i++) {
        int slot = kMenu[i].page == page ? 8 : 4;                    /* show, hide */
        if (s->control[i] < 0) continue;
        game_method<void>(menu_control(s, s->label[i]), slot);
        game_method<void>(menu_control(s, s->control[i]), slot);
    }
}

static int menu_place(MenuScreen *s, int i)            /* a slider's place or a picker's choice now; -1 not offered */
{
    if (s->control[i] < 0) return -1;
    BYTE *c = (BYTE *)menu_control(s, s->control[i]);
    return *(int *)(c + (kMenu[i].step ? 0xB8 : 0x18C));
}
static void menu_put(MenuScreen *s, int i, const char *v)  /* shows v on row i, without keeping it */
{
    BYTE *c;
    int k;
    if (s->control[i] < 0) return;
    c = (BYTE *)menu_control(s, s->control[i]);
    if (kMenu[i].step) {
        k = (atoi(v) + kMenu[i].step / 2) / kMenu[i].step;
        k = k < 0 ? 0 : k > 20 ? 20 : k;
        game_method<void>(c, 0xB4, k);
        menu_slider_label(s, i, k);
    } else {
        for (k = 0; k < s->choices[i] && _stricmp(s->value[i][k], v); k++) {}
        if (k < s->choices[i]) game_this<void>(0x005B18F0, c, k);
    }
}
/* 10 Dec 2026 (0.4.1 RC1 test 9): choosing Original or Enhanced shows every row it sets at once, and changing
   a row away from the preset shows Custom, before anything is kept. Once a frame while the screen is up. */
static void menu_watch(MenuScreen *s)
{
    int i, p = -1, moved = -1;
    for (i = 0; i < kMenuN; i++) {
        int now = menu_place(s, i);
        if (now == s->seen[i]) continue;
        s->seen[i] = now;
        if (menu_is_preset(kMenu[i])) p = i; else moved = i;
    }
    if (p >= 0) {                                                    /* a preset chosen: its values on every row */
        int k = s->seen[p];
        const char *v = k >= 0 && k < s->choices[p] ? s->value[p][k] : "";
        int which = !_stricmp(v, "original") ? 1 : !_stricmp(v, "enhanced") ? 2 : 0;
        if (which) {
            s->quiet = 1;
            for (i = 0; i < kMenuN; i++) if (!menu_is_preset(kMenu[i]) && menu_orig(kMenu[i])) {
                menu_put(s, i, which == 1 ? menu_orig(kMenu[i]) : menu_def(kMenu[i]));
                s->seen[i] = menu_place(s, i);
            }
            s->quiet = 0;
            g_log.line("menu: preset %s shown", which == 1 ? "Original" : "Enhanced");
        }
        return;
    }
    if (moved < 0) return;
    int orig = 1, enh = 1;                                           /* a row changed: which preset the rows now show */
    for (i = 0; i < kMenuN; i++) {
        const char *ov = menu_orig(kMenu[i]);
        char v[24];
        if (menu_is_preset(kMenu[i]) || !ov) continue;
        int k = s->seen[i];
        if (k < 0) menu_value(kMenu[i], v, sizeof v);                /* not offered now: as kept */
        else if (kMenu[i].step) _snprintf(v, sizeof v, "%d", k * kMenu[i].step);
        else if (k < s->choices[i]) strcpy(v, s->value[i][k]);
        else continue;
        v[sizeof v - 1] = 0;
        if (kMenu[i].step) { if (atoi(v) != (atoi(ov) + kMenu[i].step / 2) / kMenu[i].step * kMenu[i].step) orig = 0; if (atoi(v) != (atoi(menu_def(kMenu[i])) + kMenu[i].step / 2) / kMenu[i].step * kMenu[i].step) enh = 0; }
        else { if (_stricmp(v, ov)) orig = 0; if (_stricmp(v, menu_def(kMenu[i]))) enh = 0; }
    }
    for (i = 0; i < kMenuN; i++) if (menu_is_preset(kMenu[i]) && s->control[i] >= 0) {
        s->quiet = 1;
        menu_put(s, i, orig ? "original" : enh ? "enhanced" : "custom");
        s->seen[i] = menu_place(s, i);
        s->quiet = 0;
    }
}

static void menu_fill(MenuScreen *s)
{
    int i, k;
    s->quiet = 1;
    for (i = 0; i < kMenuN; i++) {
        const MenuOption &o = kMenu[i];
        BYTE *c;
        int now = -1;
        if (s->control[i] < 0) continue;
        c = (BYTE *)menu_control(s, s->control[i]);
        menu_value(o, s->was[i], sizeof s->was[i]);
        if (o.step) {
            now = (atoi(s->was[i]) + o.step / 2) / o.step;
            now = now < 0 ? 0 : now > 20 ? 20 : now;
            *(int *)(c + 0xB0) = 0; *(int *)(c + 0xB4) = 20;         /* lowest, highest */
            game_this<void>(0x005AF170, c);
            c[0x0B] = 1;
            *(int *)(c + 0xBC) = 4;                                  /* a click beside the knob */
            game_method<void>(c, 0xB4, now);
            menu_slider_label(s, i, now);
            continue;
        }
        for (k = 0; k < 7 && o.choice[k].value; k++) {
            GameText t;
            strcpy(s->value[i][k], o.choice[k].value);
            if (!_stricmp(o.choice[k].value, s->was[i])) now = k;
            text_make(&t, o.choice[k].text);
            game_this<void>(0x005B1E20, c, &t, k, 1);                /* add a choice */
            text_free(&t);
        }
        if (now < 0) {                                               /* a value of the ini's own: offered as it is, so it is not lost */
            GameText t;
            strcpy(s->value[i][k], s->was[i]);
            text_make(&t, s->was[i]);
            game_this<void>(0x005B1E20, c, &t, k, 1);
            text_free(&t);
            now = k++;
        }
        s->choices[i] = k;
        game_this<void>(0x005A4700, c, (void *)0x0076E274);          /* as the Options screen does with its pickers */
        game_this<void>(0x005B18F0, c, now);                         /* select */
    }
    for (i = 0; i < kMenuN; i++) s->seen[i] = menu_place(s, i);
    s->quiet = 0;
}

/* the settings take effect: the core's own here, the wrapper's when it sees the count change */
static void settings_apply(void)
{
    char t[16];
    g_step_lock = g_settings.get_int("StepLock", 1);
    g_link.pace_mode = g_step_lock ? 2 : g_precise ? 1 : 0;
    g_settings.get_text("WideOverlays", "screen", t, sizeof t);
    g_wide_edges = (t[0] | 0x20) == 's' || (t[0] | 0x20) == 'e';
    g_settings.get_text("DistanceDetail", "full", t, sizeof t);
    g_lod_mode = !_stricmp(t, "original") ? 0 : !_stricmp(t, "auto") ? 1 : 2;
    g_pads.reload();
    crowd_apply();
    InterlockedIncrement(&g_link.settings_count);
}

/* keeps what was changed; what to do next: 0 nothing, 1 ask for a restart, 2 say that it could not be saved */
static int menu_keep(MenuScreen *s)
{
    int i, changed = 0, restart = 0, failed = 0, preset = 0;          /* 1 Original, 2 Enhanced: chosen now */
    for (i = 0; i < kMenuN; i++) if (menu_is_preset(kMenu[i]) && s->control[i] >= 0) {
        int k = *(int *)((BYTE *)menu_control(s, s->control[i]) + 0x18C);
        if (k >= 0 && k < s->choices[i] && _stricmp(s->value[i][k], s->was[i]))
            preset = !_stricmp(s->value[i][k], "original") ? 1 : !_stricmp(s->value[i][k], "enhanced") ? 2 : 0;
    }
    if (preset) g_log.line("menu: preset %s chosen", preset == 1 ? "Original" : "Enhanced");
    for (i = 0; i < kMenuN; i++) {
        const MenuOption &o = kMenu[i];
        char v[24];
        BYTE *c;
        if (menu_is_preset(o)) continue;
        if (preset && menu_orig(o)) {                                  /* the preset sets it, whatever its picker shows */
            menu_value(o, s->was[i], sizeof s->was[i]);
            strcpy(v, preset == 1 ? menu_orig(o) : menu_def(o));
            if (!_stricmp(v, s->was[i])) continue;
            if (!ini_save(o.section, o.key, v)) { failed = 1; continue; }
            strcpy(s->was[i], v);
            changed = 1;
            if (o.when == kRestart) restart = 1;
            continue;
        }
        if (s->control[i] < 0) continue;
        c = (BYTE *)menu_control(s, s->control[i]);
        if (o.step) {
            int place = *(int *)(c + 0xB8);
            if (place == (atoi(s->was[i]) + o.step / 2) / o.step) continue;     /* a value between two places stays as it was */
            _snprintf(v, sizeof v, "%d", place * o.step);
        } else {
            int k = *(int *)(c + 0x18C);
            if (k < 0 || k >= s->choices[i]) continue;
            strcpy(v, s->value[i][k]);
        }
        if (!_stricmp(v, s->was[i])) continue;
        if (!ini_save(o.section, o.key, v)) { failed = 1; continue; }
        strcpy(s->was[i], v);
        changed = 1;
        if (o.when == kRestart) restart = 1;
    }
    if (changed) settings_apply();
    return failed ? 2 : restart;
}

static void *__fastcall ms_delete(MenuScreen *s, void *, int how)
{
    if (g_menu_open == s) g_menu_open = NULL;
    game_this<void>(0x0051B7C0, s);
    if (how & 1) ((void (__cdecl *)(void *))0x00411BB0)(s);
    return s;
}
static void __fastcall ms_event(MenuScreen *s, void *, int id)
{
    if (!s->quiet && id >= s->first_tab && id < s->first_tab + kMenuPages) menu_show_page(s, id - s->first_tab);
}
static void __fastcall ms_slider(MenuScreen *s, void *, int id, int place)
{
    int i;
    if (s->quiet) return;
    for (i = 0; i < kMenuN; i++) if (kMenu[i].step && s->control[i] == id) menu_slider_label(s, i, place);
}
static int g_menu_ask;                               /* the question on screen: 1 restart, 2 not saved */
static int g_menu_to;                                /* where to go once the question is answered */
static void __fastcall ms_navigate(MenuScreen *s, void *, int to)
{
    int ask = 0;
    if (to != 0x56) ask = menu_keep(s);              /* 0x56 = the left arrow: leave without the changes */
    if (to == 0x56 || to == 0x57) {
        to = g_menu_from ? g_menu_from : game_method<int>(game_mode(), 0x0C, kScreenId);     /* the game's own "back" for Rules, Options and Details */
        if (to <= 0 || to >= 0x54 || to == kScreenId) to = match_loaded() ? 0x49 : 0x41;
    }
    g_menu_to = to;
    g_menu_ask = ask;
    if (ask) show_dialog(0, s);                      /* type 0: the words come from ms_question */
    else screen_goto(s, g_menu_to);
}
static void __fastcall ms_answer(MenuScreen *s, void *, int, int answer)
{
    if (g_menu_ask == 1 && answer == 2) {
        g_log.line("menu: restart asked for");
        InterlockedExchange(&g_restart_asked, 1);
        screen_goto(s, 0x62);                        /* the game's own way out; game_over starts it again */
    } else screen_goto(s, g_menu_to);
}
static void __fastcall ms_question(MenuScreen *, void *, int, GameText *a, GameText *b, GameText *, GameText *)
{
    text_set(a, g_menu_ask == 1 ? "Some changes need a restart." : "The settings could not be saved.");
    text_set(b, g_menu_ask == 1 ? "Restart the game now?" : "Is ultnbalive2001.ini read-only?");
}
static BYTE __fastcall ms_has_no(MenuScreen *, void *) { return g_menu_ask == 1; }
static GameText *__fastcall ms_yes(MenuScreen *, void *, GameText *out) { text_make(out, g_menu_ask == 1 ? "Yes" : "OK"); return out; }
static GameText *__fastcall ms_no(MenuScreen *, void *, GameText *out) { text_make(out, "Later"); return out; }

static void *__cdecl menu_create(void *app) __asm__("_nba2001_menu_create") __attribute__((used));
static void *__cdecl menu_create(void *app)
{
    MenuScreen *s = (MenuScreen *)((void *(__cdecl *)(size_t))0x00411BA0)(sizeof(MenuScreen));
    if (!s) return NULL;
    memset(s, 0, sizeof *s);
    game_this<void>(0x0051B720, s, app);
    s->table = g_screen_table;
    menu_layout(s);
    s->quiet = 1;
    s->layout = game_this<void *>(0x0051B900, s, "enhanced.l");
    menu_fill(s);
    g_menu_open = s;
    menu_show_page(s, match_loaded() && g_menu_focus_page == 3 ? 0 : g_menu_focus_page);
    if (match_loaded()) {                            /* nothing on the last page can change during a match */
        BYTE *tab = (BYTE *)menu_control(s, s->first_tab + 3);
        game_method<void>(tab, 4);
    } else                                           /* the bar's six icons away, as on the Options screen */
        for (int i = 0; i < 6; i++) game_this<void>(0x00502920, *(void **)(*(BYTE **)0x007CB290 + 0x10), i);
    g_log.line("menu: Enhancements opened from %s%s", g_menu_from ? "the pause menu" : "the bottom bar", match_loaded() ? " during a match" : "");
    return s;
}
/* the factory's place for screen 0x37 comes here: edi = the screen manager (+4 the game's front-end object); it goes
   on where every place ends, with the new screen in esi. No global names: they would be exported. */
__asm__(".text\n_nba2001_menu_stub:\n    pushl 4(%edi)\n    call _nba2001_menu_create\n    addl $4, %esp\n    movl %eax, %esi\n    movl $0x00500773, %eax\n    jmp *%eax\n"
        ".data\n.align 4\n_nba2001_menu_stub_at: .long _nba2001_menu_stub\n.text\n");
extern void *menu_stub_at __asm__("_nba2001_menu_stub_at");

/* ---- the way in: a row in the list of the bottom bar's settings icon, and a button on the two pause menus ---- */
/* The lists are tables of label (the game's text number) and screen: 0x738118, and 0x738138 without Configure Controller. */
struct BarRow { const void *label; int screen; };
static const char kBarLabel[] = "Enhancements";
static BarRow g_bar_row[2][5];
static GameText *__cdecl bar_label(GameText *out, const void *label)                /* in place of 0x46D1E0 at 0x502E44 */
{
    if (label == kBarLabel) { text_make(out, kBarLabel); return out; }
    return ((GameText *(__cdecl *)(GameText *, const void *))0x0046D1E0)(out, label);
}
static void __fastcall bar_chosen(void *bar, void *, int screen)                    /* in place of 0x503A00 at 0x503404 */
{
    if (screen == kScreenId) g_menu_from = 0;
    game_this<void>(0x00503A00, bar, screen);
}
static bool bar_setup(void)
{
    static const struct { uint32_t count, table, was; int rows; } l[2] = { { 0x005032AD, 0x005032B7, 0x00738118, 4 }, { 0x00503293, 0x0050329D, 0x00738138, 3 } };
    DWORD old;
    int i;
    for (i = 0; i < 2; i++) if (*(BYTE *)(uintptr_t)l[i].count != l[i].rows || memcmp((void *)(uintptr_t)l[i].table, &l[i].was, 4)) return false;
    if (!VirtualProtect((void *)0x00503290, 0x30, PAGE_EXECUTE_READWRITE, &old)) return false;
    for (i = 0; i < 2; i++) {
        BarRow *t = g_bar_row[i];
        memcpy(t, (void *)(uintptr_t)l[i].was, l[i].rows * sizeof *t);
        t[l[i].rows].label = kBarLabel; t[l[i].rows].screen = kScreenId;
        memcpy((void *)(uintptr_t)l[i].table, &t, 4);
        *(BYTE *)(uintptr_t)l[i].count = (BYTE)(l[i].rows + 1);
    }
    VirtualProtect((void *)0x00503290, 0x30, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x00503290, 0x30);
    return true;
}

struct MenuDoor { const char *layout; int screen, id, x, y, w; uint32_t table; uint32_t was; };
static const MenuDoor kDoor[2] = {
    { "pausemenu.l", 0x49, 20, 236, 268, 200, 0x006F6084, 0x00543510 },
    { "oneononepause.l", 0x48, 15, 238, 413, 200, 0x006F61A0, 0 },
};
static void (__fastcall *o_door[2])(void *, void *, int);
/* The pause menus' button only where the bottom bar's settings list could not take the row: the list is on the
   pause menus too, so a button there was the same thing twice (the owner's call, 9 Dec 2026). */
static bool g_doors;
static void door_event(int n, void *screen, int id)
{
    if (id != kDoor[n].id) { o_door[n](screen, NULL, id); return; }
    g_menu_from = kDoor[n].screen;
    screen_goto(screen, kScreenId);
}
static void __fastcall door0(void *s, void *, int id) { door_event(0, s, id); }
static void __fastcall door1(void *s, void *, int id) { door_event(1, s, id); }

/* One of the game's layouts with our button as its section 1 (what comes first in a layout is drawn on top; at the
   end it would lie under the screen's panel) and the game's own sections numbered one higher. */
static int menu_button(char *out, const char *in, int n, int i)
{
    const char *end = in + n;
    int o = 0;
    while (in < end && *in && *in != 0x1A) {
        if (end - in > 10 && !strncmp(in, "[section.", 9)) {
            int num = 0;
            for (in += 9; in < end && *in >= '0' && *in <= '9'; in++) num = num * 10 + *in - '0';
            if (num == 1)
                o += _snprintf(out + o, 700, "[section.1]\r\nid=STANDARD.NBASTANDARDBUTTON\r\nname=ZENHANCED\r\ncontrol.pos=%d,%d\r\nsize=%d,22\r\nupcontrol=\r\ndowncontrol=\r\nleftcontrol=\r\nrightcontrol=\r\n"
                             "transitionin=Up\r\ntransitionout=Down\r\nfont=STD SMALL\r\ntext=Enhancements\r\njustification=Center\r\ncolor=\r\ntextfilenameid=-1\r\ntextid=-1\r\n\r\n",
                             kDoor[i].x, kDoor[i].y, kDoor[i].w);
            o += _snprintf(out + o, 32, "[section.%d", num ? num + 1 : 0);
        } else out[o++] = *in++;
    }
    out[o] = 0;
    return o;
}

/* in place of the layout loader's file fetch (0x51D34B) and release (0x51E688) */
static char *g_menu_lent[4];
static char *__fastcall layout_fetch(void *res, void *, const char *name, int *size)
{
    char *got, *mine;
    int i, n;
    if (!strcmp(name, "enhanced.l") && g_menu_text) {
        mine = g_menu_text; g_menu_text = NULL;
        *size = (int)strlen(mine);
    } else {
        got = game_this<char *>(0x004F9930, res, name, size);
        for (i = 0; i < 2 && _stricmp(name, kDoor[i].layout); i++) ;
        if (i == 2 || !g_doors || !got || *size <= 0) return got;
        n = *size;
        mine = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n + 1200);
        if (!mine) return got;
        mine[0] = 0;
        n = menu_button(mine, got, n, i);
        *size = n;
        game_this<void>(0x004F9970, res, got);
    }
    for (i = 0; i < 4; i++) if (!g_menu_lent[i]) { g_menu_lent[i] = mine; break; }
    return mine;
}
static void __fastcall layout_release(void *res, void *, char *p)
{
    int i;
    for (i = 0; i < 4; i++) if (p && g_menu_lent[i] == p) { g_menu_lent[i] = NULL; HeapFree(GetProcessHeap(), 0, p); return; }
    game_this<void>(0x004F9970, res, p);
}

/* ---- start-up and exit ---- */
/* The pictures of the start-up (legal, team logos, title) stay up for five seconds, loading time included
   (0x4FBE40(5, 5)). With a skip on they stay only as long as the game loads behind them. */
static DWORD __fastcall startup_hold(void *background, void *, int least, int most)
{
    int state = *(int *)(flow_manager() + 4);
    const char *key = state == 0x5B ? "SkipLegal" : state == 0x5C ? "SkipLogos" : state == 0x60 ? "SkipTitle" : NULL;
    int skip = key && g_settings.get_int(key, 1);
    if (key) g_log.line("start-up: %s=%d", key, skip);
    if (skip || g_close_asked) least = most = 0;
    return game_this<DWORD>(0x004FBE40, background, least, most);
}
/* "Exit to Windows?" on the main menu and on the bottom bar: answered yes without asking */
static void __fastcall quit_question(void *manager, void *, int type, void *owner)
{
    bool bar = __builtin_return_address(0) == (void *)0x00503A80;
    if ((!bar || *(int *)((BYTE *)owner + 0x50) == 0x62) && g_settings.get_int("SkipQuitQuestion", 0)) {
        g_log.line("exit: the quit question skipped (SkipQuitQuestion=1)");
        game_method<void>(owner, 0x78, type, 2);
    } else game_this<void>(0x004FF910, manager, type, owner);
}

/* The window closed (Alt+F4, the taskbar, the title bar's menu): the game has no way out of its own (its handler
   posts a quit message nobody acts on). The wrapper's window procedure reports it here, on the window's
   thread; the main thread then takes the game's own way out from its next frame. During the start-up, or if the
   game has not gone after 15 seconds, the process is ended, with the screen saver settings put back first as the game does. */
static DWORD WINAPI close_thread(LPVOID)
{
    int i;
    for (i = 0; i < 150; i++) {
        BYTE *flow = flow_manager();
        int state = flow ? *(int *)(flow + 4) : 0x5A;
        if (g_movie_playing > 0 || (state >= 0x5A && state <= 0x60 && state != 0x5F)) break;
        *(volatile DWORD *)0x007D6D90 = 0;           /* with another program in front the renderer waits here (0x5D2BD7, 0x5D2D28) to come back */
        Sleep(100);
    }
    g_log.line("exit: closed during the start-up, or the game did not go by itself: process ended, exit code 0x00000000");
    if (*(UINT *)0x0076639C) SystemParametersInfoA(0x11, *(UINT *)0x0076639C, NULL, 2);
    if (*(UINT *)0x007663A0) SystemParametersInfoA(0x56, *(UINT *)0x007663A0, NULL, 2);
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}
static void __cdecl window_closed(void)
{
    if (InterlockedExchange(&g_close_asked, 1)) return;
    g_log.line("exit: the window was closed");
    CloseHandle(CreateThread(NULL, 0, close_thread, NULL, 0, NULL));
}
/* once a frame on the main thread, menus and match alike (fl_flip_leave), and once a pass of the front end's main loop:
   with another program in front no frames are shown */
static void menu_frame(void)
{
    static DWORD last;
    if (g_menu_open) menu_watch(g_menu_open);
    struct { DWORD type, v[4]; } ev = { 0x90, { 0, 0, 0, 0 } };      /* the game's own "quit" event */
    if (!g_close_asked || GetTickCount() - last < 500) return;
    last = GetTickCount();
    g_log.line("exit: asked the game to go (screen 0x%x, next 0x%x, active %d)", *(int *)(flow_manager() + 4), *(int *)(flow_manager() + 8), *(volatile BYTE *)0x0072B500);
    *(volatile BYTE *)0x0072B500 = 1;                                /* the front end does nothing while another program is in front */
    ((void (__fastcall *)(void *, void *, decltype(ev)))0x005BB640)(((void *(__cdecl *)(void))0x005BB540)(), NULL, ev);
}

/* in place of 0x45AEC0 at the top of the front end's main loop (0x4EA6FD) */
static void __cdecl front_end_pass(void)
{
    menu_frame();
    ((void (__cdecl *)(void))0x0045AEC0)();
}

/* Start the game again as this one closes: the same command line; our loader (dinput.dll) in the new copy waits until this
   process has gone. */
static void start_again(void)
{
    char exe[MAX_PATH], me[16], cmd[2048];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    static const char *const ours[] = { "NBA2001_LOG_SESSION", "NBA2001_CORE_LINK", "NBA2001_THRASH_MODE", "NBA2001_DDRAW_REAL", "NBA2001_SAFE" };
    for (const char *name : ours) SetEnvironmentVariableA(name, NULL);          /* the new game makes its own */
    _snprintf(me, sizeof me, "%lu", GetCurrentProcessId());
    SetEnvironmentVariableA("NBA2001_RESTART", me);
    GetModuleFileNameA(NULL, exe, sizeof exe);
    _snprintf(cmd, sizeof cmd, "%s", GetCommandLineA()); cmd[sizeof cmd - 1] = 0;
    memset(&si, 0, sizeof si); si.cb = sizeof si;
    if (CreateProcessA(exe, cmd, NULL, NULL, FALSE, 0, NULL, g_exe_dir, &si, &pi)) {
        g_log.line("exit: restart, the new game is process %lu", pi.dwProcessId);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    } else g_log.line("exit: restart FAILED (error %lu)", GetLastError());
}

/* in place of the shutdown's first call after the main loop has ended (0x40FB68) */
static void __cdecl game_over(void)
{
    ((void (__cdecl *)(void))0x0040FC30)();
    g_log.line("exit: the game's shutdown is done");
    if (g_restart_asked) start_again();
}

static void menu_setup(void)
{
    static const struct { uint32_t at, was; void *to; const char *what; } c[] = {
        { 0x0051D34B, 0x004F9930, (void *)layout_fetch, "menu: layouts fetched through the core" },
        { 0x0051E688, 0x004F9970, (void *)layout_release, "menu: layouts released through the core" },
        { 0x004F6CD9, 0x004FBE40, (void *)startup_hold, "start-up: legal and logos pictures" },
        { 0x004F6E3A, 0x004FBE40, (void *)startup_hold, "start-up: title picture" },
        { 0x00551244, 0x004FF910, (void *)quit_question, "exit: the main menu's quit question" },
        { 0x00503A7B, 0x004FF910, (void *)quit_question, "exit: the bottom bar's quit question" },
        { 0x004EA6FD, 0x0045AEC0, (void *)front_end_pass, "exit: the main loop" },
        { 0x00502E44, 0x0046D1E0, (void *)bar_label, "menu: the bottom bar's labels" },
        { 0x00503404, 0x00503A00, (void *)bar_chosen, "menu: the bottom bar's choice" },
        { 0x0040FB68, 0x0040FC30, (void *)game_over, "exit: the game's shutdown" } };
    void **place = (void **)0x00500858;
    int i, ok = 1;
    DWORD old;
    for (i = 0; i < (int)(sizeof c / sizeof c[0]); i++) {
        BYTE code[5] = { 0xE8 };
        int32_t rel = (int32_t)(c[i].was - (c[i].at + 5));
        memcpy(code + 1, &rel, 4);
        ok &= patch_call(c[i].at, code, c[i].to, c[i].what);
    }
    g_link.closed = window_closed;
    if (!ok || *place != (void *)0x00500773 || !VirtualProtect(place, 4, PAGE_READWRITE, &old)) { g_log.line("menu: the game's code is not what was expected, no Enhancements screen"); return; }
    *place = menu_stub_at;
    VirtualProtect(place, 4, old, &old);
    memcpy(g_screen_table, (void *)0x006F4044, sizeof g_screen_table);
    g_screen_table[0] = (void *)ms_delete; g_screen_table[1] = (void *)ms_event; g_screen_table[13] = (void *)ms_slider;
    g_screen_table[14] = (void *)ms_navigate; g_screen_table[30] = (void *)ms_answer; g_screen_table[31] = (void *)ms_question;
    /* the dialog's left button (layout name CANCEL) is the one that answers 2, "go on", as on the main menu */
    g_screen_table[32] = (void *)ms_has_no; g_screen_table[35] = (void *)ms_no; g_screen_table[36] = (void *)ms_yes;
    for (i = 0; i < 2; i++) {
        void **slot = (void **)(uintptr_t)(kDoor[i].table + 4);
        *(void **)&o_door[i] = *slot;
        if (kDoor[i].was && *slot != (void *)(uintptr_t)kDoor[i].was) continue;
        if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) continue;
        *slot = i == 0 ? (void *)door0 : (void *)door1;
        VirtualProtect(slot, 4, old, &old);
    }
    g_doors = !bar_setup();
    g_log.line("menu: Enhancements %s", g_doors ? "on the pause menus only: the bottom bar is not what was expected" : "in the bottom bar's settings list");
}
