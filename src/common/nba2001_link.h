/*
 * How the wrapper (ddraw.dll) and the core find each other at run time without either gaining an
 * export: the core leaves the address of one CoreLink in the environment variable NBA2001_CORE_LINK
 * (hexadecimal) and the wrapper reads it on its first Flip. Both are in the game's process.
 * Release 4 (frame record, step lock).
 */
#ifndef NBA2001_LINK_H
#define NBA2001_LINK_H

namespace nba2001 {

struct CoreLink {
    DWORD size;                                        /* of this structure, as the core built it */
    void (__cdecl *frame_row)(const LONGLONG *v);      /* frame record: the wrapper's part of a row (NULL = no record) */
    void (__cdecl *pace_key)(void);                    /* Debug: the pacing test key was pressed (NULL = no such key) */
    volatile LONG pace_mode;                           /* 0 original clock, 1 precise clock, 2 step lock (the core sets it) */
    volatile LONG max_fps;                             /* the wrapper's frame rate limit in force, 0 = none (the wrapper sets it) */
    volatile LONG shift_x;                             /* game pixels to move what is drawn now to the right (the core sets it: overlays of a wide match) */
    void (__cdecl *ddraw_text)(const char *key, const char *def, char *out, int cap);   /* a text setting of [ddraw], read by the core (the wrapper keeps its import table as it was) */
    volatile LONG crt_want;                            /* the CRT filter asked for while the game runs (pad button): -1 as the ini says, 0 off, 1 standard, 2 sharp, 3 soft */
    volatile LONG crt_now;                             /* the CRT mode the wrapper is using (0 off, 1 standard, 2 sharp, 3 soft) */
    volatile LONG overlays;                            /* 1 while the game draws its match overlays: the 3D of this frame is finished (the core sets it) */
    volatile LONG screen_w, screen_h;                  /* the screen the picture fills, 0 until the wrapper's display exists or in a window (the wrapper sets them) */
    volatile LONG settings_count;                      /* goes up when the in-game menu has saved settings: the wrapper reads its own again (the core sets it) */
    volatile LONG match_view;                          /* 1 from when the game turns to the match's display (its loading screen still up), 0 for the menus' (the core sets it) */
    volatile LONG match_runs;                          /* 1 once the match itself has run since then (the core sets it) */
    void (__cdecl *closed)(void);                      /* the game's window was closed (the wrapper calls it, on the window's thread) */
    volatile LONG overlay_layer;                       /* which of the overlay routine's seven layers is drawing now, 1 to 7; 0 = none (the core sets it) */
    /* the PS2 movies (Release 8.1), set by the wrapper when the game makes its DirectDraw object; called by the core on the
       game's thread while the game waits in its movie player: three 8-bit planes (4:2:0, BT.601 limited range), shown in the
       4:3 picture with black around it, no CRT filter or Scaling. movie_begin answers 0 when it cannot. */
    int (__cdecl *movie_begin)(DWORD w, DWORD h);
    void (__cdecl *movie_frame)(const BYTE *y, const BYTE *u, const BYTE *v, int ystride, int cstride);
    void (__cdecl *movie_end)(void);
    /* Release 8.3, the PS2 3D crowd (core crowd.inc): pre-transformed triangles (32-byte TL vertices) drawn with depth
       test and write after the arena model's draw; tex < 0 a solid colour, else one of crowd_tex's textures modulated
       twice by the vertex colour (the PS2's own blend), cut out by alpha. Set by the wrapper. */
    void (__cdecl *crowd_tl)(const void *verts, DWORD nverts, const WORD *idx, DWORD nidx, int tex);
    /* a 32-bit BGRA texture for crowd_tl, kept for the run (at most 64); its number, or -1 */
    int (__cdecl *crowd_tex)(const void *bgra, int w, int h);
    /* the last whole frame's mean lit colour of the game's textured 3D (red, green, blue 0..255) and its vertex
       count, to out[4]; the wrapper adds it up only while crowd is set. Set by the wrapper. */
    void (__cdecl *light_meter)(float *out);
    int crowd;                                         /* set by the core: the PS2 crowd is in use */
};

/* the width of a wide game display of h lines on a screen of sw x sh (0 = the screen is not wider than 4:3) */
static __inline DWORD wide_width(DWORD h, DWORD sw, DWORD sh)
{
    if (!sw || !sh || sw * 3 <= sh * 4) return 0;
    return (h * sw / sh + 1) & ~1u;
}

static __inline void core_link_publish(const CoreLink *link)
{
    char hex[20];
    _snprintf(hex, sizeof hex, "%lx", (unsigned long)(uintptr_t)link);
    SetEnvironmentVariableA("NBA2001_CORE_LINK", hex);
}

static __inline CoreLink *core_link_find(void)
{
    char hex[20];
    uintptr_t at = 0;
    DWORD n = GetEnvironmentVariableA("NBA2001_CORE_LINK", hex, sizeof hex), i;
    if (!n || n >= sizeof hex) return NULL;
    for (i = 0; i < n; i++) at = at * 16 + (uintptr_t)(hex[i] <= '9' ? hex[i] - '0' : hex[i] - 'a' + 10);
    return at && ((CoreLink *)at)->size >= sizeof(CoreLink) ? (CoreLink *)at : NULL;
}

}  /* namespace nba2001 */

#endif
