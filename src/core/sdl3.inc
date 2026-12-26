/*
 * SDL3, loaded at run time from the game folder (SDL3.dll is not a Windows 98 import; without it
 * the game keeps its own DirectSound and DirectInput). Only the functions we use are declared, with
 * our own declarations, as ultnbalive98's eacsnd.cpp does. Included by nba2001core.cpp.
 */
typedef uint32_t SDL_AudioDeviceID;
typedef struct { int format; int channels; int freq; } SDL_AudioSpec;
typedef struct SDL_AudioStream SDL_AudioStream;
constexpr uint32_t kSdlInitAudio = 0x00000010u;
constexpr uint32_t kSdlInitGamepad = 0x00002000u;
/* SDL_VirtualJoystickDesc (SDL 3.2), for the test pad */
struct SdlVirtualJoystickDesc {
    uint32_t version; uint16_t type, padding, vendor_id, product_id, naxes, nbuttons, nballs, nhats, ntouchpads, nsensors, padding2[2];
    uint32_t button_mask, axis_mask; const char *name; const void *touchpads, *sensors; void *userdata;
    void *Update, *SetPlayerIndex; bool (__cdecl *Rumble)(void *, uint16_t low, uint16_t high); void *more[5];
};
constexpr SDL_AudioDeviceID kSdlDefaultPlayback = 0xFFFFFFFFu;
constexpr int kSdlAudioS16 = 0x8010, kSdlAudioU8 = 0x0008;

namespace {

class Sdl {
public:
    bool (__cdecl *InitSubSystem)(uint32_t);
    void (__cdecl *QuitSubSystem)(uint32_t);
    bool (__cdecl *SetHint)(const char *, const char *);
    const char *(__cdecl *GetError)(void);
    const char *(__cdecl *GetVersionText)(void);          /* SDL_GetRevision */
    const char *(__cdecl *GetCurrentAudioDriver)(void);
    SDL_AudioStream *(__cdecl *OpenAudioDeviceStream)(SDL_AudioDeviceID, const SDL_AudioSpec *, void *, void *);
    bool (__cdecl *ResumeAudioStreamDevice)(SDL_AudioStream *);
    bool (__cdecl *PauseAudioStreamDevice)(SDL_AudioStream *);
    bool (__cdecl *PutAudioStreamData)(SDL_AudioStream *, const void *, int);
    int (__cdecl *GetAudioStreamQueued)(SDL_AudioStream *);
    void (__cdecl *DestroyAudioStream)(SDL_AudioStream *);
    SDL_AudioDeviceID (__cdecl *GetAudioStreamDevice)(SDL_AudioStream *);
    bool (__cdecl *GetAudioDeviceFormat)(SDL_AudioDeviceID, SDL_AudioSpec *, int *);
    /* a second stream on the same device, for the PS2 movies (Release 8.1); NULL if this SDL3 lacks them */
    SDL_AudioStream *(__cdecl *CreateAudioStream)(const SDL_AudioSpec *, const SDL_AudioSpec *);
    bool (__cdecl *BindAudioStream)(SDL_AudioDeviceID, SDL_AudioStream *);
    void (__cdecl *UnbindAudioStream)(SDL_AudioStream *);
    bool (__cdecl *ClearAudioStream)(SDL_AudioStream *);
    bool (__cdecl *FlushAudioStream)(SDL_AudioStream *);
    SDL_AudioDeviceID (__cdecl *OpenAudioDevice)(SDL_AudioDeviceID, const SDL_AudioSpec *);
    void (__cdecl *CloseAudioDevice)(SDL_AudioDeviceID);
    bool (__cdecl *ResumeAudioDevice)(SDL_AudioDeviceID);

    /* game pads (load_pads) */
    void (__cdecl *UpdateGamepads)(void);
    void (__cdecl *FlushEvents)(uint32_t, uint32_t);
    uint32_t *(__cdecl *GetGamepads)(int *);
    void *(__cdecl *OpenGamepad)(uint32_t);
    void (__cdecl *CloseGamepad)(void *);
    bool (__cdecl *GamepadConnected)(void *);
    bool (__cdecl *GetGamepadButton)(void *, int);
    int16_t (__cdecl *GetGamepadAxis)(void *, int);
    const char *(__cdecl *GetGamepadName)(void *);
    bool (__cdecl *RumbleGamepad)(void *, uint16_t low, uint16_t high, uint32_t ms);
    void (__cdecl *free)(void *);
    int (__cdecl *AddGamepadMappingsFromFile)(const char *);      /* optional: the community database (standard 14) */
    /* the test pad (load_virtual) */
    uint32_t (__cdecl *AttachVirtualJoystick)(const SdlVirtualJoystickDesc *);
    void *(__cdecl *OpenJoystick)(uint32_t);
    bool (__cdecl *SetJoystickVirtualButton)(void *, int, bool);
    bool (__cdecl *SetJoystickVirtualAxis)(void *, int, int16_t);
    bool (__cdecl *DetachVirtualJoystick)(uint32_t);
    void (__cdecl *CloseJoystick)(void *);

    bool load_pads()
    {
        return dll_ && get(&UpdateGamepads, "SDL_UpdateGamepads") && get(&FlushEvents, "SDL_FlushEvents") && get(&GetGamepads, "SDL_GetGamepads") &&
               get(&OpenGamepad, "SDL_OpenGamepad") && get(&CloseGamepad, "SDL_CloseGamepad") && get(&GamepadConnected, "SDL_GamepadConnected") &&
               get(&GetGamepadButton, "SDL_GetGamepadButton") && get(&GetGamepadAxis, "SDL_GetGamepadAxis") &&
               get(&GetGamepadName, "SDL_GetGamepadName") && get(&RumbleGamepad, "SDL_RumbleGamepad") && get(&free, "SDL_free") &&
               (get(&AddGamepadMappingsFromFile, "SDL_AddGamepadMappingsFromFile") || true);
    }
    bool load_virtual()
    {
        return dll_ && get(&AttachVirtualJoystick, "SDL_AttachVirtualJoystick") && get(&OpenJoystick, "SDL_OpenJoystick") &&
               get(&SetJoystickVirtualButton, "SDL_SetJoystickVirtualButton") && get(&DetachVirtualJoystick, "SDL_DetachVirtualJoystick") &&
               get(&CloseJoystick, "SDL_CloseJoystick") && get(&SetJoystickVirtualAxis, "SDL_SetJoystickVirtualAxis");
    }

    /* loads SDL3.dll once; false (logged) if it is missing or lacks a function */
    bool load(const char *game_dir)
    {
        char path[MAX_PATH];
        if (tried_) return dll_ != NULL;
        tried_ = true;
        _snprintf(path, sizeof path, "%sSDL3.dll", game_dir);
        dll_ = LoadLibraryA(path);
        if (!dll_) { g_log.line("SDL3: %s not found (error %lu)", path, GetLastError()); return false; }
        if (!get(&InitSubSystem, "SDL_InitSubSystem") || !get(&QuitSubSystem, "SDL_QuitSubSystem") || !get(&SetHint, "SDL_SetHint") ||
            !get(&GetError, "SDL_GetError") || !get(&GetVersionText, "SDL_GetRevision") ||
            !get(&GetCurrentAudioDriver, "SDL_GetCurrentAudioDriver") ||
            !get(&OpenAudioDeviceStream, "SDL_OpenAudioDeviceStream") || !get(&ResumeAudioStreamDevice, "SDL_ResumeAudioStreamDevice") ||
            !get(&PauseAudioStreamDevice, "SDL_PauseAudioStreamDevice") ||
            !get(&PutAudioStreamData, "SDL_PutAudioStreamData") || !get(&GetAudioStreamQueued, "SDL_GetAudioStreamQueued") ||
            !get(&DestroyAudioStream, "SDL_DestroyAudioStream") || !get(&GetAudioStreamDevice, "SDL_GetAudioStreamDevice") ||
            !get(&GetAudioDeviceFormat, "SDL_GetAudioDeviceFormat")) { dll_ = NULL; return false; }
        if (!get(&CreateAudioStream, "SDL_CreateAudioStream") || !get(&BindAudioStream, "SDL_BindAudioStream") ||
            !get(&UnbindAudioStream, "SDL_UnbindAudioStream") || !get(&ClearAudioStream, "SDL_ClearAudioStream") ||
            !get(&FlushAudioStream, "SDL_FlushAudioStream") ||
            !get(&OpenAudioDevice, "SDL_OpenAudioDevice") || !get(&CloseAudioDevice, "SDL_CloseAudioDevice") ||
            !get(&ResumeAudioDevice, "SDL_ResumeAudioDevice"))
            CreateAudioStream = NULL;                     /* no second stream: the PS2 movies give way to the game's own */
        SetHint("SDL_APP_NAME", "NBA Live 2001");
        g_log.line("SDL3: %s loaded (%s)", path, GetVersionText());
        return true;
    }

private:
    template <class F> bool get(F *f, const char *name)
    {
        *f = (F)(void *)GetProcAddress(dll_, name);
        if (!*f) g_log.line("SDL3: SDL3.dll has no %s", name);
        return *f != NULL;
    }

    HMODULE dll_;
    bool tried_;
};
Sdl g_sdl;

}  /* unnamed namespace */
