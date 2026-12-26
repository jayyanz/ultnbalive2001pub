/*
 * PS2 intro movies (Release 8.1, items 3 to 5). Included by nba2001core.cpp; addresses of the NLSC reference exe only.
 *
 * When the installer has made ps2movies\ from the player's own PS2 disc (intro.m2v, intro.wav, ealogo.m2v,
 * ealogo.wav, then ps2movies.ini last), the EA Sports logo and the intro play from those files: the pictures through
 * our MPEG-2 decoder (mpeg2dec.cpp) and the wrapper's movie entry (nba2001_link.h), the sound at 48 kHz through SDL3,
 * the pictures following the sound's clock. Everything else is the game's own: the game plays its start-up movies
 * through 0x614910 (set-up, madcow.ini, the EA logo flag [player+0x18], its sound paused, input on), which calls the
 * MAD player 0x6140D0 (thiscall, five stack arguments, ret 0x14) and tidies up afterwards; we replace only 0x6140D0
 * (investigations 12.2), so the skip rules are the game's too (0x613F10: the logo cannot be skipped, the intro ends on
 * a key or the pad's, or when the game leaves the front). The pad extras' movie marker (pads_sdl.inc) wraps the calls
 * to 0x614910 and is not touched.
 *
 * ultnbalive2001.ini [movies]: Ps2Movies=1 (0 = the game's own movies even when the PS2 files are there),
 * Verify=0 (Debug: check the files' SHA-256 at start-up too). Without the files, with Ps2Movies=0, with [sound] Sdl=0
 * (decision M10) or on any fault before the first picture, the game's own movie plays, and the log says why.
 */

static IniSection g_movies_ini;

typedef void (__fastcall *MadPlay_fn)(void *player, void *edx, const char *path, int *noextra, int thrash, int mode,
                                      int software);
static MadPlay_fn o_mad_play;                     /* the trampoline: the game's own player */

/* the four files the installer makes (prework 4.1): numbers, not EA data */
static const struct MovieFile { const char *name; DWORD size; const char *sha256; } kMovieFiles[4] = {
    { "intro.m2v", 34032496, "2bfdcd92a5cba31a9b03fd401ddb57144e0dcf7c38ad341099af51ef39d856a0" },
    { "intro.wav", 10233644, "dbd072d2466efd8243ca3e37e342cd5d8f359d379afad92f64bc44d8a6c40ff7" },
    { "ealogo.m2v", 2069840, "d668f477cda6df55ef24b1658fa744b8d648afe29b87310999b80457fe535994" },
    { "ealogo.wav", 921644, "39a3c8d09b2d26a5d83c31e4d85f7d3181e57a045cc84c18a14dc75a220ac958" },
};
static bool g_ps2_movies;                          /* the start-up check passed and Ps2Movies=1 */

/* write "jmp target" over the first len (>= 5) bytes at addr, after checking them; returns a trampoline that runs
   those bytes and jumps back, or NULL. The moved bytes must not be relative (checked by the caller's expect). */
static void *patch_entry(uint32_t addr, const BYTE *expect, int len, void *target, const char *what)
{
    DWORD old;
    BYTE *tramp;
    if (memcmp((void *)(uintptr_t)addr, expect, len)) {
        g_log.line("fix: %s: the code at 0x%08lx is not what was expected, left alone", what, (unsigned long)addr);
        return NULL;
    }
    tramp = (BYTE *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) { g_log.line("fix: %s: no memory for the trampoline", what); return NULL; }
    memcpy(tramp, expect, len);
    tramp[len] = 0xE9;
    int32_t back = (int32_t)((addr + len) - ((uint32_t)(uintptr_t)tramp + len + 5));
    memcpy(tramp + len + 1, &back, 4);
    FlushInstructionCache(GetCurrentProcess(), tramp, 64);
    if (!VirtualProtect((void *)(uintptr_t)addr, len, PAGE_EXECUTE_READWRITE, &old)) {
        g_log.line("fix: %s: could not write at 0x%08lx", what, (unsigned long)addr);
        VirtualFree(tramp, 0, MEM_RELEASE);
        return NULL;
    }
    BYTE code[16];
    memset(code, 0x90, sizeof code);
    code[0] = 0xE9;
    int32_t rel = (int32_t)((uint32_t)(uintptr_t)target - (addr + 5));
    memcpy(code + 1, &rel, 4);
    memcpy((void *)(uintptr_t)addr, code, len);
    VirtualProtect((void *)(uintptr_t)addr, len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)addr, len);
    g_log.line("fix: %s: on", what);
    return tramp;
}

/* A movie's sound: 48 kHz, 2 channels, 16 bits, on a second SDL3 stream (decision M10: PS2 movies need [sound]
   Sdl=1, and only play while the game's own SDL sound does). SDL3 does not let a second stream onto a device opened
   with SDL_OpenAudioDeviceStream, as the game's is (investigations 12.4), so the movie opens its own logical device on
   the same default playback device: SDL converts it to the device's rate and mixes it with the game's stream
   (paused by 0x614910 while a movie plays). The audio clock is what has been played: put in, minus what SDL
   still holds, minus the device's own buffer. */
namespace {                                        /* no name here is global: the core has no .def file */
class MovieAudio {
public:
    bool start(const BYTE *pcm, size_t bytes)
    {
        SDL_AudioSpec src = { kSdlAudioS16, 2, 48000 };
        int frames = 0;
        stop(true);
        if (!g_sdl.CreateAudioStream) { why_ = "this SDL3.dll has no second stream"; return false; }
        if (!g_sound.device(&dev_freq_, &frames)) { why_ = "the game's SDL sound is not playing"; return false; }
        dev_ = g_sdl.OpenAudioDevice(kSdlDefaultPlayback, &src);
        if (!dev_) { why_ = g_sdl.GetError(); return false; }
        {
            SDL_AudioSpec d = {};
            if (g_sdl.GetAudioDeviceFormat(dev_, &d, &frames)) dev_freq_ = d.freq;
        }
        s_ = g_sdl.CreateAudioStream(&src, &src);
        if (!s_ || !g_sdl.BindAudioStream(dev_, s_)) {
            why_ = g_sdl.GetError();
            if (s_) g_sdl.DestroyAudioStream(s_);
            s_ = NULL;
            g_sdl.CloseAudioDevice(dev_); dev_ = 0;
            return false;
        }
        g_sdl.ResumeAudioDevice(dev_);
        pcm_ = pcm; bytes_ = bytes & ~(size_t)3; put_ = 0; dry_ = 0;
        dev_lat_ = dev_freq_ ? (double)frames / dev_freq_ : 0.0;
        feed();
        return true;
    }
    /* keep about 120 ms queued, in pieces of 20 ms */
    void feed()
    {
        if (!s_) return;
        int queued = g_sdl.GetAudioStreamQueued(s_);
        if (queued < 0) queued = 0;
        if (put_ && put_ < bytes_ && !queued) ++dry_;
        while (queued < 48000 * 4 * 120 / 1000 && put_ < bytes_) {
            size_t n = bytes_ - put_ < 48000 * 4 / 50 ? bytes_ - put_ : 48000 * 4 / 50;
            g_sdl.PutAudioStreamData(s_, pcm_ + put_, (int)n);
            put_ += n; queued += (int)n;
            if (put_ >= bytes_) g_sdl.FlushAudioStream(s_);   /* the converter's last few samples go out too */
        }
    }
    /* seconds of the movie's sound heard so far (negative before the first sample reaches the speakers) */
    double clock() const
    {
        if (!s_) return 0.0;
        int queued = g_sdl.GetAudioStreamQueued(s_);
        if (queued < 0) queued = 0;
        return (double)(put_ - (size_t)queued) / (48000.0 * 4) - dev_lat_;
    }
    bool done() const { return !s_ || (put_ >= bytes_ && g_sdl.GetAudioStreamQueued(s_) <= 0); }
    void stop(bool at_once)
    {
        if (!s_) return;
        if (at_once) g_sdl.ClearAudioStream(s_);
        g_sdl.UnbindAudioStream(s_);
        g_sdl.DestroyAudioStream(s_);
        s_ = NULL;
        if (dev_) g_sdl.CloseAudioDevice(dev_);
        dev_ = 0;
    }
    const char *why() const { return why_; }
    int dev_freq() const { return dev_freq_; }
    unsigned dry() const { return dry_; }
private:
    SDL_AudioStream *s_ = NULL;
    SDL_AudioDeviceID dev_ = 0;
    const BYTE *pcm_ = NULL;
    size_t bytes_ = 0, put_ = 0;
    int dev_freq_ = 0;
    double dev_lat_ = 0.0;
    unsigned dry_ = 0;
    const char *why_ = "";
};
}  /* unnamed namespace */
static MovieAudio g_movie_audio;

/* a whole file into memory (the caller frees it); NULL if it is not there */
static BYTE *load_file(const char *path, size_t *size)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n = 0, got = 0;
    BYTE *p;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    n = GetFileSize(h, NULL);
    p = (BYTE *)malloc(n ? n : 1);
    if (p && !ReadFile(h, p, n, &got, NULL)) got = 0;
    CloseHandle(h);
    if (!p || got != n) { free(p); return NULL; }
    *size = n;
    return p;
}

/* the game's message pump, as its own player calls it each pass: false when the game is to quit */
static bool movie_pump(void)
{
    void *obj = ((void *(__cdecl *)(void))0x00471380)();
    return ((int (__fastcall *)(void *, void *, int))0x00471400)(obj, NULL, 0) != -1;
}

/* the game's own skip test; true when the movie is to end (a skip key, or the game no longer in front) */
static bool movie_skip_test(BYTE *player)
{
    ((void (__fastcall *)(void *, void *))0x00613F10)(player, NULL);
    return *(volatile int *)(player + 0x20) != 0;
}

static const char *base_name_of(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; ++p)
        if (*p == '\\' || *p == '/' || *p == ':') b = p + 1;
    return b;
}

/* plays ps2movies\<stem>.m2v and .wav; false if it could not start (the caller then runs the game's own player) */
static bool play_ps2(BYTE *player, const char *mad, const char *stem)
{
    char path[MAX_PATH];
    size_t vn = 0, an = 0;
    _snprintf(path, sizeof path, "%sps2movies\\%s.m2v", g_exe_dir, stem);
    BYTE *video = load_file(path, &vn);
    _snprintf(path, sizeof path, "%sps2movies\\%s.wav", g_exe_dir, stem);
    BYTE *sound = load_file(path, &an);
    mpeg2::Decoder dec;
    mpeg2::Frame f;
    const char *why = NULL;
    if (!video || !sound || an <= 44) why = "a file could not be read";
    else if (!dec.Open(video, vn)) why = dec.Error();
    else if (!dec.Next(&f)) why = dec.Error() ? dec.Error() : "no picture in the stream";
    else if (!g_link.movie_begin || !g_link.movie_begin((DWORD)f.width, (DWORD)f.height)) why = "the wrapper cannot show it (is ddraw.dll ours?)";
    else if (!g_movie_audio.start(sound + 44, an - 44)) { why = g_movie_audio.why(); g_link.movie_end(); }
    if (why) {
        g_log.line("movies: %s: PS2 movie not played: %s; the game's own movie plays", mad, why);
        free(video); free(sound);
        return false;
    }

    const double rate = (double)dec.FrameRateNum() / dec.FrameRateDen();
    const double t0 = g_time.now_ms();
    double t = 0.0, audio_end_wall = -1.0, audio_end_clock = 0.0;
    int shown = -1, decoded = 0;                   /* the picture index on screen, and the one held in f */
    bool more = true;
    const char *how = "played to the end";
    *(volatile int *)(player + 0x20) = 0;          /* as the game's player does before its loop (0x6144B6) */
    for (;;) {
        if (!movie_pump()) { how = "ended: the game is quitting"; break; }
        if (movie_skip_test(player)) { how = *(volatile BYTE *)0x0072B500 ? "ended by a key" : "ended: the game left the front"; break; }
        g_movie_audio.feed();
        double wall = (g_time.now_ms() - t0) / 1000.0;
        if (!g_movie_audio.done()) t = g_movie_audio.clock();
        else {                                     /* the sound is 0.15 s (intro) or 0.2 s (logo) shorter: go on by the wall clock */
            if (audio_end_wall < 0.0) { audio_end_wall = wall; audio_end_clock = t > 0.0 ? t : wall; }
            t = audio_end_clock + (wall - audio_end_wall);
        }
        int want = t <= 0.0 ? 0 : (int)(t * rate);
        while (more && decoded < want) {           /* behind: decode on (every picture is needed for the next) */
            if (dec.Next(&f)) ++decoded;
            else {
                more = false;
                if (dec.Error()) { g_log.line("movies: %s: decoder fault at picture %d: %s", mad, decoded + 1, dec.Error()); how = "ended: decoder fault"; }
            }
        }
        if (decoded != shown) { g_link.movie_frame(f.y, f.u, f.v, f.ystride, f.cstride); shown = decoded; }
        if (!more && t >= (decoded + 1) / rate) break;
        Sleep(2);
    }
    g_movie_audio.stop(true);
    g_link.movie_end();
    g_log.line("movies: %s: PS2 %s %s at %.1f s, %d of %d pictures at %.3f fps", mad, stem, how,
               (g_time.now_ms() - t0) / 1000.0, decoded + 1, dec.PictureCount(), rate);
    free(video); free(sound);
    return true;
}

static void __fastcall h_mad_play(void *player, void *edx, const char *path, int *noextra, int thrash, int mode,
                                  int software)
{
    const char *mad = path ? base_name_of(path) : "";
    const char *stem = !_stricmp(mad, "PCintAV.mad") ? "intro" : !_stricmp(mad, "EAs_bbAV.mad") ? "ealogo" : NULL;
    if (stem && g_ps2_movies && play_ps2((BYTE *)player, mad, stem)) return;
    o_mad_play(player, edx, path, noextra, thrash, mode, software);
}

/* the start-up check (prework 4.2): the manifest, then each file's size and first bytes (and, Verify=1, its SHA-256) */
static const char *movies_check(void)
{
    char path[MAX_PATH];
    _snprintf(path, sizeof path, "%sps2movies\\ps2movies.ini", g_exe_dir);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return "no ps2movies\\ps2movies.ini (the installer's PS2 movies step makes it)";
    if (GetPrivateProfileIntA("ps2movies", "Version", 0, path) != 1) return "ps2movies.ini is not version 1";
    bool verify = NBA2001_DEBUG && g_movies_ini.get_int("Verify", 0);
    for (const MovieFile &m : kMovieFiles) {
        static char why[160];
        BYTE head[44];
        DWORD got = 0, size;
        _snprintf(path, sizeof path, "%sps2movies\\%s", g_exe_dir, m.name);
        HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) { _snprintf(why, sizeof why, "%s is missing", m.name); return why; }
        size = GetFileSize(h, NULL);
        if (!ReadFile(h, head, sizeof head, &got, NULL)) got = 0;
        CloseHandle(h);
        if (size != m.size) { _snprintf(why, sizeof why, "%s is %lu bytes, not %lu", m.name, size, m.size); return why; }
        bool wav = strstr(m.name, ".wav") != NULL;
        if (got < 44 || (!wav && memcmp(head, "\x00\x00\x01\xB3", 4)) ||
            (wav && (memcmp(head, "RIFF", 4) || memcmp(head + 8, "WAVEfmt ", 8) || *(WORD *)(head + 22) != 2 ||
                     *(DWORD *)(head + 24) != 48000 || *(WORD *)(head + 34) != 16))) {
            _snprintf(why, sizeof why, "%s does not start as it should", m.name);
            return why;
        }
        if (verify) {
            char hex[65];
            size_t n = 0;
            BYTE *p = load_file(path, &n);
            Sha256 sh;
            if (p) sh.update(p, n);
            sh.final(hex);
            free(p);
            if (strcmp(hex, m.sha256)) { _snprintf(why, sizeof why, "%s does not match its SHA-256 (Verify=1)", m.name); return why; }
        }
    }
    return NULL;
}

/* SkipEaMovie and SkipIntroMovie's defaults: "1", but the intro's is "0" while the PS2 movies are in use (Q1 (b)) */
static const char *skip_default(const char *key)
{
    return g_ps2_movies && !strcmp(key, "SkipIntroMovie") ? "0" : "1";
}

static void movies_setup(void)
{
    static const BYTE entry[8] = { 0x83, 0xEC, 0x44, 0xA1, 0xFC, 0x7A, 0x72, 0x00 };   /* sub esp,0x44; mov eax,[0x727AFC] */
    IniSection sound;
    const char *why;
    g_movies_ini.init(g_exe_dir, "movies");
    sound.init(g_exe_dir, "sound");
    if (!g_movies_ini.get_int("Ps2Movies", 1)) why = "Ps2Movies=0";
    else if (!sound.get_int("Sdl", 1)) why = "they need SDL sound ([sound] Sdl=1)";
    else why = movies_check();
    if (why) { g_log.line("movies: PS2 movies not used: %s; the game's own movies play", why); return; }
    o_mad_play = (MadPlay_fn)patch_entry(0x006140D0, entry, 8, (void *)h_mad_play, "PS2 movies in place of the game's player (0x6140D0)");
    g_ps2_movies = o_mad_play != NULL;
    if (g_ps2_movies) g_log.line("movies: PS2 movies found (intro and EA logo, checked%s): on", NBA2001_DEBUG && g_movies_ini.get_int("Verify", 0) ? " with SHA-256" : "");
}
