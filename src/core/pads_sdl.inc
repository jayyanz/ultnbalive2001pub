/*
 * Game pads through SDL3 (Release 3, spike S3.2). The game reads joysticks through DirectInput 5:
 * it lists the devices once at start, takes each joystick with the stock 80-byte joystick format,
 * and from then on asks every one, sixty times a second, whether it is attached and for its state
 *. Here four pads of our own are listed in place of DirectInput's
 * joysticks. Each is a stand-in IDirectInputDevice2A (C form) whose answers come from an SDL3
 * gamepad: attached while SDL has a pad in that place, so plugging in and unplugging go through the
 * game's own code. The keyboard and mouse stay on DirectInput.
 * Included by nba2001core.cpp, inside namespace nba2001::core.
 *
 * Layout (the project owner's choice, 5 Dec 2026): the PlayStation 2 version's. The ten buttons are given to the game in
 * the order its own stock joystick script binds them (configs\Generic.jfg, used for any joystick whose
 * name it does not know), and that script's actions in that order are the PS2 pad's: Cross pass or
 * switch, Circle shoot or push, Square crossover or steal, Triangle back down or jump, L1 direct pass
 * or direct switch, R1 turbo, L2 direct shoot or last man back, R2 fake or face up, Select call play,
 * Start pause. A user can still change it on the game's own Configure Controller screen.
 *
 * Rumble: rumble_events.inc tells play() which pad and which effect. The strengths and lengths are our
 * own (kRumble below), not the PS2 version's.
 *
 * Extras (as ultnbalive98's pad_extras.inc): a fresh press of Cross, Circle, Square or Start skips a
 * start-up movie as Escape does, and during play a fresh press of Cross, Circle or Square also presses
 * Enter, the game's own "continue" key, which ends an automatic replay or a cut scene and does nothing
 * in live play. The key goes in with keybd_event, only while the game's window is in front.
 *
 * nba2001fix.ini [pads]: Extras=1/0, Sdl=1/0 (0: DirectInput's own joysticks, as 0.1.0), DeadZone (per cent of
 * the stick's travel, default 0: the game has its own of 12.5), Rumble=1/0, RumbleStrength (per cent,
 * default 100, up to 200), TestPad= (Debug build: a file "<SDL button mask, hex> <left x> <left y>" that drives
 * an SDL virtual pad, for the harness; mask bit 31 unplugs it while set, bit 30 plays the dunk
 * pattern on pad 1).
 */
/* Is one of the two start-up movies playing? The flow calls the movie player 0x614910 from three
   places (0x4F6D41 EA Sports, 0x4F6DA8 the intro, 0x4F6DDD a movie asked for later); each call goes
   through this stub, which counts up before and down after. No name here is global: the DLL has no
   .def file, so a global name would be exported. */
static volatile LONG g_movie_playing __asm__("_nba2001_movie_playing") __attribute__((used));
static void *g_movie_return __asm__("_nba2001_movie_return") __attribute__((used));
/* [core] SkipEaMovie, SkipIntroMovie (Release 6): not played at all. Told by the return address which call this is.
   SkipIntroMovie's default is 0 when the PS2 movies are in use (Release 8.1, question Q1 (b)): a set value wins. */
static const char *skip_default(const char *key);         /* movies.inc */
static int __cdecl movie_skip(uint32_t back) __asm__("_nba2001_movie_skip") __attribute__((used));
static int __cdecl movie_skip(uint32_t back)
{
    const char *key = back == 0x004F6D46 ? "SkipEaMovie" : back == 0x004F6DAD ? "SkipIntroMovie" : NULL;
    int skip = key && g_settings.get_int(key, atoi(skip_default(key)));
    if (key) g_log.line("start-up: %s=%d", key, skip);
    return skip;
}
__asm__(".text\n_nba2001_movie_stub:\n"
        "    pushal\n    pushl 32(%esp)\n    call _nba2001_movie_skip\n    addl $4, %esp\n"
        "    testl %eax, %eax\n    popal\n    jnz 1f\n"
        "    incl _nba2001_movie_playing\n"
        "    popl _nba2001_movie_return\n"
        "    movl $0x00614910, %eax\n"
        "    call *%eax\n"
        "    decl _nba2001_movie_playing\n"
        "    jmp *_nba2001_movie_return\n"
        "1:  ret $4\n");
extern "C" void movie_stub(void) __asm__("_nba2001_movie_stub");

constexpr int kPads = 4;
constexpr int kPadButtons = 10;                 /* the game's own pad scripts bind button0 to button9 */
constexpr int kPadAxes = 2;

/* Rumble effects, our own: the patterns of ultnbalive99's rumble (its own table, tuned by hand
   there), not the PS2 version's. Steps of 0.1 s, each with the big (low) motor and the small (high)
   motor from 0 to 255; a pattern ends at its first step of 0, 0. While an effect plays, one of lower
   rank is not started. */
enum RumbleEffect { kRumbleDunk, kRumbleRimHang, kRumbleBlock, kRumbleBumped, kRumbleRanInto,
                    kRumbleKnockedHard, kRumbleHitGround, kRumbleEffects };
constexpr int kRumbleSteps = 5;
constexpr int kRumbleStepMs = 100;
struct RumbleStep { int low, high; };
struct RumbleShape { const char *name; int rank; RumbleStep step[kRumbleSteps]; };
constexpr RumbleShape kRumble[kRumbleEffects] = {
    { "dunk",         3, { { 255, 170 }, { 235, 120 }, { 160, 0 }, { 90, 0 }, { 40, 0 } } },
    { "rim hang",     2, { { 255, 255 }, { 150,  60 }, {  60, 0 } } },
    { "block",        2, { { 225, 150 }, { 140,   0 }, {  60, 0 } } },
    { "bumped",       1, { { 150,  90 }, {  70,   0 } } },
    { "ran into",     1, { {  90,  50 } } },
    { "knocked hard", 3, { { 230, 130 }, { 170,  60 }, { 100, 0 }, { 40, 0 } } },
    { "hit ground",   2, { { 200,   0 }, {  80,   0 } } },
};

/* SDL gamepad button numbers */
enum { kSdlSouth, kSdlEast, kSdlWest, kSdlNorth, kSdlBack, kSdlGuide, kSdlStart, kSdlLeftStick, kSdlRightStick,
       kSdlLeftShoulder, kSdlRightShoulder, kSdlDpadUp, kSdlDpadDown, kSdlDpadLeft, kSdlDpadRight };

namespace {

class SdlPads {
public:
    /* false: SDL3 or its pad part is not there */
    bool start()
    {
        if (started_) return ok_;
        started_ = true;
        g_pads_ini.init(g_exe_dir, "pads");
        if (!g_pads_ini.get_int("Sdl", 1)) { g_log.line("pads: Sdl=0, DirectInput's own joysticks"); return false; }
        if (!g_sdl.load(g_exe_dir) || !g_sdl.load_pads()) { g_log.line("pads: no SDL3, DirectInput's own joysticks"); return false; }
        g_sdl.SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
        if (!g_sdl.InitSubSystem(kSdlInitGamepad)) { g_log.line("pads: SDL's game pad part did not start: %s", g_sdl.GetError()); return false; }
        /* Standard 14: the community controller database (SDL_GameControllerDB, pinned, zlib licence), shipped beside
           SDL3.dll, so pads SDL does not know by itself are mapped. [pads] ControllerDb=0: SDL's own mappings only (as
           0.4.0). A pad in neither still works as before: as a plain joystick, through SDL's own guesses. */
        if (g_pads_ini.get_int("ControllerDb", 1)) {
            char db[MAX_PATH];
            _snprintf(db, sizeof db, "%sgamecontrollerdb.txt", g_exe_dir); db[sizeof db - 1] = 0;
            if (!g_sdl.AddGamepadMappingsFromFile) g_log.line("pads: this SDL3 cannot add mappings; gamecontrollerdb.txt not read");
            else if (GetFileAttributesA(db) == INVALID_FILE_ATTRIBUTES) g_log.line("pads: no gamecontrollerdb.txt in the game folder; SDL's own mappings only");
            else {
                int n = g_sdl.AddGamepadMappingsFromFile(db);
                if (n < 0) g_log.line("pads: gamecontrollerdb.txt could not be read: %s", g_sdl.GetError());
                else g_log.line("pads: gamecontrollerdb.txt: %d mappings added (the community controller database)", n);
            }
        } else g_log.line("pads: ControllerDb=0, SDL's own mappings only");
        dead_ = g_pads_ini.get_int("DeadZone", 0) * 32768 / 100;
        extras_ = g_pads_ini.get_int("Extras", 1);
        held_ = 0xFFFFFFFFu;                                /* a button counts once it has been let go */
        rumble_ = g_pads_ini.get_int("Rumble", 1);
        strength_ = g_pads_ini.get_int("RumbleStrength", 100);
        if (strength_ < 0) strength_ = 0;
        if (strength_ > 200) strength_ = 200;
        cs_.init();
#if NBA2001_DEBUG
        test_start();
#endif
        ok_ = true;
        update(true);
        g_log.line("pads: SDL3 game pads in place of DirectInput's joysticks (%d places, dead zone %d%%, rumble %s, strength %d%%)", kPads,
                   g_pads_ini.get_int("DeadZone", 0), rumble_ ? "on" : "off", strength_);
        return true;
    }

    /* the settings the in-game menu can change, read again */
    void reload()
    {
        if (!ok_) return;
        Lock lock(cs_);
        dead_ = g_pads_ini.get_int("DeadZone", 0) * 32768 / 100;
        extras_ = g_pads_ini.get_int("Extras", 1);
        rumble_ = g_pads_ini.get_int("Rumble", 1);
        strength_ = g_pads_ini.get_int("RumbleStrength", 100);
        strength_ = strength_ < 0 ? 0 : strength_ > 200 ? 200 : strength_;
    }

    /* keep the four places in step with what SDL has; at most once every 4 ms unless forced */
    void update(bool force)
    {
        double now = g_time.now_ms();
        int i, j, n = 0;
        uint32_t *ids;
        Lock lock(cs_);
        if (!ok_ || (!force && now - last_ < 4.0)) return;
        last_ = now;
#if NBA2001_DEBUG
        test_poll();
#endif
        g_sdl.UpdateGamepads();
        g_sdl.FlushEvents(0, 0xFFFFFFFFu);                  /* nobody reads SDL's event queue */
        for (i = 0; i < kPads; i++)
            if (pad_[i].gp && !g_sdl.GamepadConnected(pad_[i].gp)) {
                g_sdl.CloseGamepad(pad_[i].gp);
                pad_[i].gp = NULL; pad_[i].id = 0; pad_[i].playing = -1; pad_[i].next_at = 0;
                if (in_play()) {
                    /* Told in the middle of play that a joystick has gone, the game leaves the match for
                       Controller Select and can hang from there. So the
                       place stays "attached", its Start button is pressed once, which pauses the game,
                       and the next pad plugged in takes the place over. */
                    pad_[i].kept = true; pad_[i].pause_from = now; pad_[i].pause_tries = 0;
                    g_log.line("pads: pad %d unplugged during play: its Start is pressed until the game pauses, the place is kept for the next pad", i + 1);
                } else
                    g_log.line("pads: pad %d unplugged", i + 1);
            }
        ids = g_sdl.GetGamepads(&n);
        for (j = 0; ids && j < n; j++) {
            for (i = 0; i < kPads; i++) if (pad_[i].gp && pad_[i].id == ids[j]) break;
            if (i < kPads) continue;                        /* already in a place */
            for (i = 0; i < kPads; i++) if (!pad_[i].gp) break;
            if (i == kPads) break;                          /* all four places taken */
            pad_[i].gp = g_sdl.OpenGamepad(ids[j]);
            if (pad_[i].gp) {
                const char *name = g_sdl.GetGamepadName(pad_[i].gp);
                pad_[i].id = ids[j]; pad_[i].playing = -1; pad_[i].next_at = 0; pad_[i].kept = false;
                g_log.line("pads: \"%s\" is pad %d", name ? name : "?", i + 1);
            }
        }
        if (ids) g_sdl.free(ids);
        extras(now);
        for (i = 0; i < kPads; i++) {                       /* the second step of an effect, and its end */
            Place &p = pad_[i];
            if (!p.gp || p.playing < 0 || now < p.next_at) continue;
            if (p.step + 1 < kRumbleSteps && (kRumble[p.playing].step[p.step + 1].low || kRumble[p.playing].step[p.step + 1].high)) {
                p.step++; rumble_step(p, now);
            } else p.playing = -1;
        }
    }

    /* start an effect on a pad (0 to 3); nothing if rumble is off, the place is empty, or a stronger one is playing */
    void play(int i, int effect)
    {
        double now = g_time.now_ms();
        Lock lock(cs_);
        if (!ok_ || !rumble_ || i < 0 || i >= kPads || !pad_[i].gp) return;
        Place &p = pad_[i];
        if (p.playing >= 0 && kRumble[p.playing].rank > kRumble[effect].rank) {
            g_log.line("pads: rumble \"%s\" on pad %d not started, \"%s\" is playing", kRumble[effect].name, i + 1, kRumble[p.playing].name);
            return;
        }
        p.playing = effect; p.step = 0;
        rumble_step(p, now);
        g_log.line("pads: rumble \"%s\" on pad %d", kRumble[effect].name, i + 1);
    }

    bool attached(int i) { update(false); return ok_ && (pad_[i].gp != NULL || pad_[i].kept); }

    /* the pad's state as the game's DirectInput joystick: axes 0 to 65535, buttons 0x80 when down */
    void state(int i, DIJOYSTATE *s)
    {
        static constexpr int order[kPadButtons] = { kSdlSouth, kSdlEast, kSdlWest, kSdlNorth, kSdlLeftShoulder,
                                                    kSdlRightShoulder, -4, -5, kSdlBack, kSdlStart };   /* -4, -5: the two triggers */
        int b, x, y;
        update(false);
        memset(s, 0, sizeof *s);
        s->lX = s->lY = s->lZ = s->lRx = s->lRy = s->lRz = s->rglSlider[0] = s->rglSlider[1] = 0x8000;
        s->rgdwPOV[0] = s->rgdwPOV[1] = s->rgdwPOV[2] = s->rgdwPOV[3] = 0xFFFFFFFFu;
        Lock lock(cs_);
        void *gp = ok_ ? pad_[i].gp : NULL;
        if (!gp) {
            /* Start goes down for 200 ms in every second for as long as play goes on: the game does not
               take a pause at every moment (seen on a PC: one press alone did not pause) */
            Place &p = pad_[i];
            if (ok_ && p.kept && in_play()) {
                double t = g_time.now_ms() - p.pause_from;
                int n = (int)(t / 1000.0);
                if (t - n * 1000.0 < 200.0) {
                    s->rgbButtons[kPadButtons - 1] = 0x80;
                    if (n >= p.pause_tries) { p.pause_tries = n + 1; g_log.line("pads: pad %d is gone: Start pressed for it (try %d)", i + 1, n + 1); }
                }
            }
            return;
        }
        {   /* the right stick button is not one of the game's ten: it switches the CRT filter (once a press) */
            static bool was[8];
            bool r3 = g_sdl.GetGamepadButton(gp, kSdlRightStick) != 0;
            if (i >= 0 && i < 8) { if (r3 && !was[i]) link_crt_toggle(); was[i] = r3; }
        }
        for (b = 0; b < kPadButtons; b++) {
            bool down = order[b] >= 0 ? g_sdl.GetGamepadButton(gp, order[b]) : g_sdl.GetGamepadAxis(gp, -order[b]) > 12000;
            if (down) s->rgbButtons[b] = 0x80;
        }
        x = g_sdl.GetGamepadAxis(gp, 0); y = g_sdl.GetGamepadAxis(gp, 1);
        if ((long long)x * x + (long long)y * y < (long long)dead_ * dead_) x = y = 0;
        s->lX = x + 32768; s->lY = y + 32768;
        if (g_sdl.GetGamepadButton(gp, kSdlDpadLeft)) s->lX = 0;
        if (g_sdl.GetGamepadButton(gp, kSdlDpadRight)) s->lX = 65535;
        if (g_sdl.GetGamepadButton(gp, kSdlDpadUp)) s->lY = 0;
        if (g_sdl.GetGamepadButton(gp, kSdlDpadDown)) s->lY = 65535;
    }

private:
    struct Place { uint32_t id; void *gp; int playing, step; double next_at; bool kept; double pause_from; int pause_tries; };

    /* The game's input manager (0x7D0B20) has a byte at +0x44: 1 while the menus have the input (the
       pause menu too), 0 during play. Only read on the reference exe. */
    static bool in_play() { return g_reference_exe && *(const BYTE *)0x007D0B64 == 0; }

    static bool game_in_front()
    {
        DWORD pid = 0;
        HWND w = GetForegroundWindow();
        if (w) GetWindowThreadProcessId(w, &pid);
        return pid == GetCurrentProcessId();
    }
    static void key(int vk, bool down) { keybd_event((BYTE)vk, (BYTE)MapVirtualKeyA((UINT)vk, 0), down ? 0 : KEYEVENTF_KEYUP, 0); }

    /* skipping movies, automatic replays and cut scenes from the pad; called with the lock held */
    void extras(double now)
    {
        constexpr uint32_t skip = (1u << kSdlSouth) | (1u << kSdlEast) | (1u << kSdlWest);
        uint32_t down = 0, fresh;
        int i, b;
        if (key_down_ && now >= key_up_at_) { key(key_down_, false); key_down_ = 0; }
        if (!extras_) return;
        for (i = 0; i < kPads; i++)
            if (pad_[i].gp) for (b = 0; b <= kSdlStart; b++) if (g_sdl.GetGamepadButton(pad_[i].gp, b)) down |= 1u << b;
        fresh = down & ~held_;
        held_ = down;
        if (!fresh || key_down_ || !game_in_front()) return;
        if (g_movie_playing > 0 && (fresh & (skip | (1u << kSdlStart)))) {
            key_down_ = VK_ESCAPE; key_up_at_ = now + 300.0;
            g_log.line("pads: a button during a movie: Escape pressed for it");
        } else if (g_movie_playing <= 0 && in_play() && (fresh & skip)) {
            key_down_ = VK_RETURN; key_up_at_ = now + 150.0;
        } else return;
        key(key_down_, true);
    }

    void rumble_step(Place &p, double now)
    {
        const RumbleStep &s = kRumble[p.playing].step[p.step];
        long low = (long)s.low * 257 * strength_ / 100, high = (long)s.high * 257 * strength_ / 100;
        g_sdl.RumbleGamepad(p.gp, (uint16_t)(low > 65535 ? 65535 : low), (uint16_t)(high > 65535 ? 65535 : high), (uint32_t)kRumbleStepMs + 50);
        p.next_at = now + kRumbleStepMs;
    }

#if NBA2001_DEBUG
    /* [pads] TestPad=<file>: an SDL virtual pad whose state is read from the file whenever it changes */
    static bool __cdecl test_rumble(void *, uint16_t low, uint16_t high)
    {
        g_log.line("pads: test pad motors: big %d%%, small %d%%", low * 100 / 65535, high * 100 / 65535);
        return true;
    }
    void test_attach()
    {
        SdlVirtualJoystickDesc d;
        memset(&d, 0, sizeof d);
        d.version = sizeof d; d.type = 1 /* gamepad */; d.naxes = 6; d.nbuttons = 26; d.name = "Test Pad";
        d.Rumble = test_rumble;
        test_id_ = g_sdl.AttachVirtualJoystick(&d);
        test_joy_ = test_id_ ? g_sdl.OpenJoystick(test_id_) : NULL;
        g_log.line("pads: test pad %s (state from %s)", test_joy_ ? "attached" : "FAILED", test_file_);
    }
    void test_start()
    {
        g_pads_ini.get_text("TestPad", "", test_file_, sizeof test_file_);
        if (!test_file_[0] || !g_sdl.load_virtual()) { test_file_[0] = 0; return; }
        test_attach();
    }
    void test_poll()
    {
        WIN32_FILE_ATTRIBUTE_DATA a;
        char buf[64];
        DWORD got = 0;
        unsigned long mask = 0;
        long x = 0, y = 0;
        int i;
        if (!test_file_[0] || !GetFileAttributesExA(test_file_, GetFileExInfoStandard, &a)) return;
        if (!CompareFileTime(&a.ftLastWriteTime, &test_time_) && a.nFileSizeLow == test_size_) return;
        test_time_ = a.ftLastWriteTime; test_size_ = a.nFileSizeLow;
        Handle f(CreateFileA(test_file_, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL));
        if (!f.ok()) return;
        ReadFile(f, buf, sizeof buf - 1, &got, NULL);
        buf[got] = 0;
        char *end = buf;
        mask = strtoul(buf, &end, 16);
        if (end == buf) return;
        x = strtol(end, &end, 10);
        y = strtol(end, &end, 10);
        if ((mask & 0x80000000u) && test_joy_) {            /* unplugged */
            g_sdl.CloseJoystick(test_joy_); g_sdl.DetachVirtualJoystick(test_id_);
            test_joy_ = NULL; test_id_ = 0;
            g_log.line("pads: test pad unplugged");
        } else if (!(mask & 0x80000000u) && !test_joy_) test_attach();
        if (!test_joy_) return;
        if (mask & 0x40000000u) play(0, kRumbleDunk);       /* try the motors: the dunk pattern on pad 1 */
        for (i = 0; i < 26; i++) g_sdl.SetJoystickVirtualButton(test_joy_, i, (mask >> i) & 1);
        g_sdl.SetJoystickVirtualAxis(test_joy_, 0, (int16_t)x);
        g_sdl.SetJoystickVirtualAxis(test_joy_, 1, (int16_t)y);
        g_log.line("pads: test pad state 0x%lx %ld %ld", mask, x, y);
    }
    char test_file_[MAX_PATH];
    void *test_joy_;
    uint32_t test_id_;
    FILETIME test_time_;
    DWORD test_size_;
#endif

    Place pad_[kPads];
    CriticalSection cs_;
    bool started_, ok_;
    int dead_, rumble_, strength_, extras_, key_down_;
    uint32_t held_;
    double key_up_at_;
    double last_;
};
SdlPads g_pads;

}  /* unnamed namespace */

/* ---- the stand-in device (C form): one per place, never freed ---- */

struct FakePad { void **lpVtbl; int place; };
static FakePad g_fake_pad[kPads];

/* {4E424132-3030-3150-4144-00000000000n}: our four instance ids */
static GUID pad_guid(int place)
{
    GUID g = { 0x4E424132, 0x3030, 0x3150, { 0x41, 0x44, 0, 0, 0, 0, 0, (BYTE)(place + 1) } };
    return g;
}
static int pad_of_guid(const GUID *g)
{
    int i;
    for (i = 0; i < kPads; i++) { GUID p = pad_guid(i); if (g && !memcmp(g, &p, sizeof p)) return i; }
    return -1;
}
/* DirectInput's object type ids, written out here so nothing more is linked in */
static const GUID kGuidXAxis  = { 0xA36D02E0, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidYAxis  = { 0xA36D02E1, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kGuidButton = { 0xA36D02F0, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
constexpr DWORD kPadDevType = 0x00000404;       /* DirectInput 5: joystick (4), game pad (4) */

/* what the game is told the device is called. Its pad script is chosen by a word in this name
   (cscripts\xdevcfgs.cfg); this name has none of those words, so the game uses its stock script,
   configs\Generic.jfg: ten buttons and the stick, in the PS2 pad's order (see the top of this file) */
static void pad_name(int place, char *out, int cap) { _snprintf(out, cap, "Controller %d (SDL3)", place + 1); out[cap - 1] = 0; }

#define PAD(p) (((FakePad *)(p))->place)
static HRESULT WINAPI fp_QueryInterface(void *p, REFIID, void **out) { if (!out) return E_POINTER; *out = p; return S_OK; }
static ULONG WINAPI fp_AddRef(void *) { return 2; }
static ULONG WINAPI fp_Release(void *) { return 1; }
static HRESULT WINAPI fp_GetCapabilities(void *p, DIDEVCAPS *c)
{
    DWORD size = c ? c->dwSize : 0;
    if (size < 24) return DIERR_INVALIDPARAM;
    memset(c, 0, size);
    c->dwSize = size;
    c->dwFlags = g_pads.attached(PAD(p)) ? DIDC_ATTACHED : 0;        /* never DIDC_FORCEFEEDBACK: rumble is ours */
    c->dwDevType = kPadDevType;
    c->dwAxes = kPadAxes; c->dwButtons = kPadButtons; c->dwPOVs = 0;
    return DI_OK;
}
static HRESULT WINAPI fp_EnumObjects(void *, void *, void *, DWORD) { return DI_OK; }
static HRESULT WINAPI fp_GetProperty(void *, REFGUID prop, DIPROPHEADER *h)
{
    uintptr_t which = (uintptr_t)&prop;
    if (!h) return DIERR_INVALIDPARAM;
    if (which == 4 && h->dwSize >= sizeof(DIPROPRANGE)) { ((DIPROPRANGE *)h)->lMin = 0; ((DIPROPRANGE *)h)->lMax = 65535; return DI_OK; }
    if (which == 2 && h->dwSize >= sizeof(DIPROPDWORD)) { ((DIPROPDWORD *)h)->dwData = DIPROPAXISMODE_ABS; return DI_OK; }
    if (which == 3 && h->dwSize >= sizeof(DIPROPDWORD)) { ((DIPROPDWORD *)h)->dwData = 1; return DI_OK; }
    return DIERR_UNSUPPORTED;
}
static HRESULT WINAPI fp_SetProperty(void *, REFGUID, const DIPROPHEADER *) { return DI_OK; }
static HRESULT WINAPI fp_Ok(void *) { return DI_OK; }                /* Acquire, Unacquire, Poll */
static HRESULT WINAPI fp_GetDeviceState(void *p, DWORD cb, void *data)
{
    DIJOYSTATE s;
    if (!data || cb < sizeof s) return DIERR_INVALIDPARAM;
    g_pads.state(PAD(p), &s);
    memset(data, 0, cb);
    memcpy(data, &s, sizeof s);
    return DI_OK;
}
static HRESULT WINAPI fp_GetDeviceData(void *, DWORD, void *, DWORD *n, DWORD) { if (n) *n = 0; return DI_OK; }
static HRESULT WINAPI fp_Ok1(void *, void *) { return DI_OK; }       /* SetDataFormat, SetEventNotification */
static HRESULT WINAPI fp_Ok2(void *, void *, DWORD) { return DI_OK; }   /* SetCooperativeLevel, RunControlPanel */
static HRESULT WINAPI fp_GetObjectInfo(void *, DIDEVICEOBJECTINSTANCEA *o, DWORD obj, DWORD how)
{
    DWORD size = o ? o->dwSize : 0;
    if (size < 0x13C || how != DIPH_BYOFFSET) return DIERR_INVALIDPARAM;
    memset(o, 0, size);
    o->dwSize = size; o->dwOfs = obj;
    if (obj < 4u * kPadAxes && !(obj & 3)) {
        o->guidType = obj ? kGuidYAxis : kGuidXAxis;
        o->dwType = DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(obj / 4);
        o->dwFlags = DIDOI_ASPECTPOSITION;
        strcpy(o->tszName, obj ? "Y Axis" : "X Axis");
        return DI_OK;
    }
    if (obj >= 0x30 && obj < 0x30u + kPadButtons) {
        o->guidType = kGuidButton;
        o->dwType = DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(obj - 0x30);
        _snprintf(o->tszName, sizeof o->tszName, "Button %lu", (unsigned long)(obj - 0x30));
        return DI_OK;
    }
    return DIERR_OBJECTNOTFOUND;
}
static HRESULT WINAPI fp_GetDeviceInfo(void *p, DIDEVICEINSTANCEA *d)
{
    DWORD size = d ? d->dwSize : 0;
    if (size < 0x244) return DIERR_INVALIDPARAM;
    memset(d, 0, size);
    d->dwSize = size;
    d->guidInstance = pad_guid(PAD(p)); d->guidProduct = pad_guid(PAD(p));
    d->dwDevType = kPadDevType;
    pad_name(PAD(p), d->tszInstanceName, sizeof d->tszInstanceName);
    pad_name(PAD(p), d->tszProductName, sizeof d->tszProductName);
    return DI_OK;
}
static HRESULT WINAPI fp_Initialize(void *, HINSTANCE, DWORD, REFGUID) { return DI_OK; }
static HRESULT WINAPI fp_CreateEffect(void *, REFGUID, void *, void **out, void *) { if (out) *out = NULL; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI fp_No3(void *, void *, void *, DWORD) { return DIERR_UNSUPPORTED; }      /* EnumEffects, EnumCreatedEffectObjects */
static HRESULT WINAPI fp_GetEffectInfo(void *, void *, REFGUID) { return DIERR_UNSUPPORTED; }
static HRESULT WINAPI fp_GetForceFeedbackState(void *, DWORD *s) { if (s) *s = 0; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI fp_SendForceFeedbackCommand(void *, DWORD) { return DIERR_UNSUPPORTED; }
static HRESULT WINAPI fp_Escape(void *, void *) { return DIERR_UNSUPPORTED; }
static HRESULT WINAPI fp_SendDeviceData(void *, DWORD, void *, DWORD *n, DWORD) { if (n) *n = 0; return DIERR_UNSUPPORTED; }

static void *g_fp_vtbl[27] = {
    (void *)fp_QueryInterface, (void *)fp_AddRef, (void *)fp_Release, (void *)fp_GetCapabilities, (void *)fp_EnumObjects,
    (void *)fp_GetProperty, (void *)fp_SetProperty, (void *)fp_Ok, (void *)fp_Ok, (void *)fp_GetDeviceState,
    (void *)fp_GetDeviceData, (void *)fp_Ok1, (void *)fp_Ok1, (void *)fp_Ok2, (void *)fp_GetObjectInfo,
    (void *)fp_GetDeviceInfo, (void *)fp_Ok2, (void *)fp_Initialize, (void *)fp_CreateEffect, (void *)fp_No3,
    (void *)fp_GetEffectInfo, (void *)fp_GetForceFeedbackState, (void *)fp_SendForceFeedbackCommand, (void *)fp_No3,
    (void *)fp_Escape, (void *)fp_Ok, (void *)fp_SendDeviceData };
#undef PAD

/* the device for one of our four ids, or NULL */
static void *pad_device(const GUID *g)
{
    int i = pad_of_guid(g);
    if (i < 0) return NULL;
    g_fake_pad[i].lpVtbl = g_fp_vtbl; g_fake_pad[i].place = i;
    return &g_fake_pad[i];
}
