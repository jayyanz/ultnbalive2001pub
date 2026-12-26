/*
 * Sound through SDL3 (Release 3, spike S3.1, the "stand-in DirectSound" way). The game's sound
 * library mixes everything itself into one looping DirectSound buffer.
 * DirectSoundCreate is answered here with our own objects: the game's sound thread goes on locking
 * and filling "the buffer", every Unlock is handed to an SDL3 audio stream in order, and the play
 * position we report is how far SDL has played, moved on so that the game keeps LatencyMs queued.
 * The game's code is not changed. Included by nba2001core.cpp, inside namespace nba2001::core.
 *
 * nba2001fix.ini [sound]: Sdl=1/0 (0: the game's own DirectSound), LatencyMs (default 40),
 * Driver= (an SDL audio driver by name, for tests: dummy, disk), DiskFile= (where "disk" writes).
 */
namespace {

class SdlSound {
public:
    void init() { cs_.init(); }

    /* called for the game's streaming buffer; false: no SDL stream (the game then goes on silently) */
    bool open(const WAVEFORMATEX *f, DWORD ring_bytes)
    {
        SDL_AudioSpec spec, dev;
        char drv[64], disk[MAX_PATH];
        int frames = 0, tries;
        frame_bytes_ = f->nBlockAlign; rate_ = f->nSamplesPerSec; ring_bytes_ = ring_bytes;
        latency_ms_ = g_sound_ini.get_int("LatencyMs", 40);
        if (latency_ms_ < 20) latency_ms_ = 20;
        if (latency_ms_ > 250) latency_ms_ = 250;
        extra_bytes_ = (DWORD)((latency_ms_ - 20) * rate_ / 1000) * frame_bytes_;     /* on top of the game's own 20 ms lead */
        g_sound_ini.get_text("Driver", "", drv, sizeof drv);
        g_sound_ini.get_text("DiskFile", "", disk, sizeof disk);
        spec.format = f->wBitsPerSample == 16 ? kSdlAudioS16 : kSdlAudioU8;
        spec.channels = f->nChannels; spec.freq = (int)rate_;
        for (tries = 0; tries < 2 && !stream_; tries++) {
            if (drv[0]) g_sdl.SetHint("SDL_AUDIO_DRIVER", drv);
            if (disk[0]) g_sdl.SetHint("SDL_AUDIO_DISK_OUTPUT_FILE", disk);
            g_sdl.SetHint("SDL_AUDIO_DEVICE_STREAM_NAME", "NBA Live 2001");
            if (!g_sdl.InitSubSystem(kSdlInitAudio)) {
                g_log.line("sound: SDL audio did not start with driver \"%s\": %s", drv[0] ? drv : "(default)", g_sdl.GetError());
            } else {
                stream_ = g_sdl.OpenAudioDeviceStream(kSdlDefaultPlayback, &spec, NULL, NULL);
                if (!stream_) {
                    g_log.line("sound: no playback device with driver \"%s\": %s", g_sdl.GetCurrentAudioDriver(), g_sdl.GetError());
                    g_sdl.QuitSubSystem(kSdlInitAudio);
                }
            }
            if (!stream_) strcpy(drv, "dummy");          /* no sound device: play into nothing, so the game still runs */
        }
        if (!stream_) return false;
        memset(&dev, 0, sizeof dev);
        g_sdl.GetAudioDeviceFormat(g_sdl.GetAudioStreamDevice(stream_), &dev, &frames);
        g_log.line("sound: SDL3 driver \"%s\", the game's mix %lu Hz, %d channels, %d bits; device %d Hz, %d channels, format 0x%x, %d frames; LatencyMs %d",
                   g_sdl.GetCurrentAudioDriver(), rate_, f->nChannels, f->wBitsPerSample, dev.freq, dev.channels, dev.format, frames, latency_ms_);
        if (NBA2001_DEBUG && g_sound_ini.get_int("MixDump", 0)) {     /* Debug, spike S6.5 and check 35: the game's mix as raw 16-bit PCM */
            char path[MAX_PATH], name[48];
            _snprintf(name, sizeof name, "mix_%lu.raw", rate_);
            nba2001_log_path(g_exe_dir, name, path, sizeof path);
            dump_ = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
            int sec = g_sound_ini.get_int("MixDump", 0); dump_bytes_ = (ULONGLONG)rate_ * frame_bytes_ * (sec > 60 ? sec : 60);   /* MixDump=1: 60 s; more: that many seconds */
            g_log.line("sound: MixDump to %s%s", name, dump_ == INVALID_HANDLE_VALUE ? " FAILED" : "");
        }
        return true;
    }

    void play()
    {
        Lock lock(cs_);
        if (playing_ || !stream_) return;
        playing_ = true;
        if (!muted_) g_sdl.ResumeAudioStreamDevice(stream_);
    }

    /* standard 39: quiet while another program is in front. The device stops taking sound, so the play position stops
       too and the game's mixing waits, as its picture does; it carries on where it was. */
    void mute(bool quiet)
    {
        Lock lock(cs_);
        if (muted_ == quiet) return;
        muted_ = quiet;
        if (!stream_ || !playing_) return;
        if (quiet) g_sdl.PauseAudioStreamDevice(stream_); else g_sdl.ResumeAudioStreamDevice(stream_);
    }

    /* the game has filled n bytes of its buffer */
    void put(const void *p, DWORD n)
    {
        Lock lock(cs_);
        if (!playing_ || !stream_ || !n) return;        /* before Play the game only clears the buffer */
        g_sdl.PutAudioStreamData(stream_, p, (int)n);
        if (dump_ != INVALID_HANDLE_VALUE && dump_ && written_ < dump_bytes_) { DWORD w; WriteFile(dump_, p, n, &w, NULL); }
        written_ += n;
        puts_++;
    }

    /* the play position the game sees, in bytes from the start of its buffer */
    DWORD position()
    {
        Lock lock(cs_);
        ULONGLONG played, pos;
        int queued;
        if (!stream_) return 0;
        queued = g_sdl.GetAudioStreamQueued(stream_);
        if (queued < 0) queued = 0;
        if ((ULONGLONG)queued > written_) queued = (int)written_;
        played = written_ - (ULONGLONG)queued;
        if (written_ && !queued) underruns_++;           /* SDL had nothing left to play */
        if ((DWORD)queued > max_queued_) max_queued_ = (DWORD)queued;
        pos = played + extra_bytes_;
        pos -= pos % frame_bytes_;
        report();
        return (DWORD)(pos % ring_bytes_);
    }

    /* the device the game's sound plays on, for a second stream (the PS2 movies); 0 when there is none. Also its
       rate and buffer size, for the audio clock. */
    SDL_AudioDeviceID device(int *freq, int *frames)
    {
        Lock lock(cs_);
        SDL_AudioSpec d;
        SDL_AudioDeviceID id;
        *freq = *frames = 0;
        if (!stream_ || !playing_) return 0;
        id = g_sdl.GetAudioStreamDevice(stream_);
        memset(&d, 0, sizeof d);
        if (id && g_sdl.GetAudioDeviceFormat(id, &d, frames)) *freq = d.freq;
        return id;
    }

    void close()
    {
        Lock lock(cs_);
        if (stream_) {
            g_log.line("sound: closed after %.1f s of sound in %lu pieces; SDL ran dry %lu times", (double)written_ / frame_bytes_ / rate_, puts_, underruns_);
            g_sdl.DestroyAudioStream(stream_);
        }
        stream_ = NULL; playing_ = false; written_ = 0; dev_freq_ = 0;
    }

private:
    /* a line a minute, and one after the first ten seconds */
    void report()
    {
        double now = g_time.now_ms();
        /* Standard 32: the stream is on SDL's default playback device, which SDL3 moves to whatever Windows makes the
           default (a headset plugged in, the speakers chosen, a USB device pulled out), with no restart and no part
           of ours. What the device is now is logged when it changes, once a second at most. */
        if (now >= next_device_check_) {
            SDL_AudioSpec d;
            int frames = 0;
            next_device_check_ = now + 1000;
            memset(&d, 0, sizeof d);
            if (g_sdl.GetAudioDeviceFormat(g_sdl.GetAudioStreamDevice(stream_), &d, &frames)) {
                if (dev_freq_ && (d.freq != dev_freq_ || d.channels != dev_channels_ || frames != dev_frames_))
                    g_log.line("sound: the output device changed: now %d Hz, %d channels, %d frames; SDL moved the game's sound to it", d.freq, d.channels, frames);
                dev_freq_ = d.freq; dev_channels_ = d.channels; dev_frames_ = frames;
            }
        }
        if (!next_report_) next_report_ = now + 10000;
        if (now < next_report_) return;
        next_report_ = now + 60000;
        g_log.line("sound: %.1f s handed to SDL in %lu pieces, most queued %lu ms, SDL ran dry %lu times",
                   (double)written_ / frame_bytes_ / rate_, puts_, (unsigned long)(max_queued_ / frame_bytes_ * 1000 / rate_), underruns_);
        max_queued_ = 0;
    }

    CriticalSection cs_;
    SDL_AudioStream *stream_;
    bool playing_;
    DWORD frame_bytes_, rate_, ring_bytes_, extra_bytes_, max_queued_;
    int latency_ms_;
    bool muted_;
    ULONGLONG written_, dump_bytes_;
    HANDLE dump_;
    unsigned long puts_, underruns_;
    double next_report_, next_device_check_;
    int dev_freq_, dev_channels_, dev_frames_;
};
SdlSound g_sound;

}  /* unnamed namespace */

/* ---- the stand-in COM objects (C form, as the wrapper's): only what the game's library calls does anything ---- */

struct FakeBuffer { IDirectSoundBufferVtbl *lpVtbl; LONG ref; bool primary; BYTE *mem; DWORD bytes; bool playing; };
struct FakeSound { IDirectSoundVtbl *lpVtbl; LONG ref; };

static HRESULT WINAPI fb_QueryInterface(IDirectSoundBuffer *, REFIID, void **out) { if (out) *out = NULL; return E_NOINTERFACE; }
static ULONG WINAPI fb_AddRef(IDirectSoundBuffer *b) { return (ULONG)InterlockedIncrement(&((FakeBuffer *)b)->ref); }
static ULONG WINAPI fb_Release(IDirectSoundBuffer *b)
{
    FakeBuffer *f = (FakeBuffer *)b;
    LONG r = InterlockedDecrement(&f->ref);
    if (r > 0) return (ULONG)r;
    if (!f->primary) g_sound.close();
    if (f->mem) HeapFree(GetProcessHeap(), 0, f->mem);
    HeapFree(GetProcessHeap(), 0, f);
    return 0;
}
static HRESULT WINAPI fb_GetCaps(IDirectSoundBuffer *, LPDSBCAPS) { return DSERR_UNSUPPORTED; }
static HRESULT WINAPI fb_GetCurrentPosition(IDirectSoundBuffer *b, LPDWORD play, LPDWORD write)
{
    DWORD p = ((FakeBuffer *)b)->primary ? 0 : g_sound.position();
    if (play) *play = p;
    if (write) *write = p;
    return DS_OK;
}
static HRESULT WINAPI fb_GetFormat(IDirectSoundBuffer *, LPWAVEFORMATEX, DWORD, LPDWORD) { return DSERR_UNSUPPORTED; }
static HRESULT WINAPI fb_GetVolume(IDirectSoundBuffer *, LPLONG v) { if (v) *v = 0; return DS_OK; }
static HRESULT WINAPI fb_GetPan(IDirectSoundBuffer *, LPLONG v) { if (v) *v = 0; return DS_OK; }
static HRESULT WINAPI fb_GetFrequency(IDirectSoundBuffer *, LPDWORD) { return DSERR_UNSUPPORTED; }
static HRESULT WINAPI fb_GetStatus(IDirectSoundBuffer *b, LPDWORD st)
{
    if (st) *st = ((FakeBuffer *)b)->playing ? DSBSTATUS_PLAYING | DSBSTATUS_LOOPING : 0;
    return DS_OK;
}
static HRESULT WINAPI fb_Initialize(IDirectSoundBuffer *, LPDIRECTSOUND, LPCDSBUFFERDESC) { return DS_OK; }
static HRESULT WINAPI fb_Lock(IDirectSoundBuffer *b, DWORD off, DWORD n, LPVOID *p1, LPDWORD n1, LPVOID *p2, LPDWORD n2, DWORD flags)
{
    FakeBuffer *f = (FakeBuffer *)b;
    if (!f->mem || !p1 || !n1) return DSERR_INVALIDPARAM;
    if (flags & DSBLOCK_ENTIREBUFFER) { off = 0; n = f->bytes; }
    off %= f->bytes;
    if (n > f->bytes) n = f->bytes;
    *p1 = f->mem + off;
    *n1 = off + n > f->bytes ? f->bytes - off : n;
    if (p2) *p2 = n > *n1 ? f->mem : NULL;
    if (n2) *n2 = n - *n1;
    return DS_OK;                                       /* must never fail: the game does not check (0x5FED15) */
}
static HRESULT WINAPI fb_Play(IDirectSoundBuffer *b, DWORD, DWORD, DWORD)
{
    FakeBuffer *f = (FakeBuffer *)b;
    f->playing = true;
    if (!f->primary) g_sound.play();
    return DS_OK;
}
static HRESULT WINAPI fb_SetCurrentPosition(IDirectSoundBuffer *, DWORD) { return DS_OK; }
static HRESULT WINAPI fb_SetFormat(IDirectSoundBuffer *, LPCWAVEFORMATEX) { return DS_OK; }
static HRESULT WINAPI fb_SetVolume(IDirectSoundBuffer *, LONG) { return DS_OK; }
static HRESULT WINAPI fb_SetPan(IDirectSoundBuffer *, LONG) { return DS_OK; }
static HRESULT WINAPI fb_SetFrequency(IDirectSoundBuffer *, DWORD) { return DS_OK; }
static HRESULT WINAPI fb_Stop(IDirectSoundBuffer *b) { ((FakeBuffer *)b)->playing = false; return DS_OK; }
static HRESULT WINAPI fb_Unlock(IDirectSoundBuffer *b, LPVOID p1, DWORD n1, LPVOID p2, DWORD n2)
{
    if (!((FakeBuffer *)b)->primary) {
        if (p1) g_sound.put(p1, n1);
        if (p2) g_sound.put(p2, n2);
    }
    return DS_OK;
}
static HRESULT WINAPI fb_Restore(IDirectSoundBuffer *) { return DS_OK; }

static IDirectSoundBufferVtbl g_fb_vtbl = {
    fb_QueryInterface, fb_AddRef, fb_Release, fb_GetCaps, fb_GetCurrentPosition, fb_GetFormat, fb_GetVolume, fb_GetPan,
    fb_GetFrequency, fb_GetStatus, fb_Initialize, fb_Lock, fb_Play, fb_SetCurrentPosition, fb_SetFormat, fb_SetVolume,
    fb_SetPan, fb_SetFrequency, fb_Stop, fb_Unlock, fb_Restore };

static HRESULT WINAPI fs_QueryInterface(IDirectSound *, REFIID, void **out) { if (out) *out = NULL; return E_NOINTERFACE; }
static ULONG WINAPI fs_AddRef(IDirectSound *s) { return (ULONG)InterlockedIncrement(&((FakeSound *)s)->ref); }
static ULONG WINAPI fs_Release(IDirectSound *s)
{
    LONG r = InterlockedDecrement(&((FakeSound *)s)->ref);
    if (r <= 0) HeapFree(GetProcessHeap(), 0, s);
    return r > 0 ? (ULONG)r : 0;
}
static HRESULT WINAPI fs_CreateSoundBuffer(IDirectSound *, LPCDSBUFFERDESC d, LPDIRECTSOUNDBUFFER *out, LPUNKNOWN)
{
    FakeBuffer *f;
    if (!d || !out) return DSERR_INVALIDPARAM;
    *out = NULL;
    if (d->dwFlags & (DSBCAPS_CTRL3D | DSBCAPS_LOCHARDWARE)) return DSERR_CONTROLUNAVAIL;   /* the library's hardware and EAX probe ends here */
    f = (FakeBuffer *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *f);
    if (!f) return DSERR_OUTOFMEMORY;
    f->lpVtbl = &g_fb_vtbl; f->ref = 1;
    f->primary = (d->dwFlags & DSBCAPS_PRIMARYBUFFER) != 0;
    if (!f->primary) {
        if (!d->lpwfxFormat || !d->dwBufferBytes || !(f->mem = (BYTE *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, d->dwBufferBytes))) {
            HeapFree(GetProcessHeap(), 0, f);
            return DSERR_INVALIDPARAM;
        }
        f->bytes = d->dwBufferBytes;
        g_log.line("sound: the game's buffer: %lu bytes, flags 0x%lx", d->dwBufferBytes, d->dwFlags);
        g_sound.open(d->lpwfxFormat, d->dwBufferBytes);
    }
    *out = (IDirectSoundBuffer *)f;
    return DS_OK;
}
static HRESULT WINAPI fs_GetCaps(IDirectSound *, LPDSCAPS c)
{
    if (!c || c->dwSize < 8) return DSERR_INVALIDPARAM;
    memset((BYTE *)c + 4, 0, c->dwSize - 4);            /* no hardware buffers, not an emulated driver */
    return DS_OK;
}
static HRESULT WINAPI fs_DuplicateSoundBuffer(IDirectSound *, LPDIRECTSOUNDBUFFER, LPDIRECTSOUNDBUFFER *) { return DSERR_UNSUPPORTED; }
static HRESULT WINAPI fs_SetCooperativeLevel(IDirectSound *, HWND, DWORD) { return DS_OK; }
static HRESULT WINAPI fs_Compact(IDirectSound *) { return DS_OK; }
static HRESULT WINAPI fs_GetSpeakerConfig(IDirectSound *, LPDWORD c) { if (c) *c = DSSPEAKER_STEREO; return DS_OK; }
static HRESULT WINAPI fs_SetSpeakerConfig(IDirectSound *, DWORD) { return DS_OK; }
static HRESULT WINAPI fs_Initialize(IDirectSound *, LPCGUID) { return DS_OK; }

static IDirectSoundVtbl g_fs_vtbl = {
    fs_QueryInterface, fs_AddRef, fs_Release, fs_CreateSoundBuffer, fs_GetCaps, fs_DuplicateSoundBuffer,
    fs_SetCooperativeLevel, fs_Compact, fs_GetSpeakerConfig, fs_SetSpeakerConfig, fs_Initialize };

static HRESULT WINAPI h_DirectSoundCreate(LPCGUID, LPDIRECTSOUND *out, LPUNKNOWN)
{
    FakeSound *s = (FakeSound *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *s);
    if (!out) return DSERR_INVALIDPARAM;
    if (!s) { *out = NULL; return DSERR_OUTOFMEMORY; }
    s->lpVtbl = &g_fs_vtbl; s->ref = 1;
    *out = (IDirectSound *)s;
    return DS_OK;
}

/* answer the exe's DirectSoundCreate (DSOUND ordinal 1) with ours */
static void sound_install(HMODULE exe)
{
    g_sound_ini.init(g_exe_dir, "sound");
    if (!g_sound_ini.get_int("Sdl", 1)) { g_log.line("sound: Sdl=0, the game's own DirectSound"); return; }
    if (!g_sdl.load(g_exe_dir)) { g_log.line("sound: no SDL3, the game's own DirectSound"); return; }
    g_sound.init();
    {   /* Spike S6.5 (Debug only for now): the rate the game mixes at, 24000 in the original (0x48B5E7,
           mov word [esp+0x32], 0x5DC0). The library takes 11025 to 48000; every voice is resampled in its mixer, and
           its 100 Hz tick counts rate/100 frames, so timing follows. */
        static const BYTE was[7] = { 0x66, 0xC7, 0x44, 0x24, 0x32, 0xC0, 0x5D };
        int rate = NBA2001_DEBUG ? g_sound_ini.get_int("MixRate", 24000) : 24000;
        DWORD old;
        if (rate != 24000 && rate >= 11025 && rate <= 48000) {
            if (memcmp((void *)0x0048B5E7, was, 7) || !VirtualProtect((void *)0x0048B5E7, 7, PAGE_EXECUTE_READWRITE, &old))
                g_log.line("sound: MixRate %d: the code at 0x0048B5E7 is not what was expected, left at 24000", rate);
            else {
                *(WORD *)0x0048B5EC = (WORD)rate;
                VirtualProtect((void *)0x0048B5E7, 7, old, &old);
                FlushInstructionCache(GetCurrentProcess(), (void *)0x0048B5E7, 7);
                g_log.line("sound: the game mixes at %d Hz (MixRate; the original 24000)", rate);
            }
        }
    }
    if (ImportTable(exe).hook_ordinal("DSOUND.dll", 1, (void *)h_DirectSoundCreate)) g_log.line("sound: DirectSoundCreate answered by SDL3 sound");
    else g_log.line("sound: the exe's DirectSoundCreate import was not found; the game's own DirectSound");
}
