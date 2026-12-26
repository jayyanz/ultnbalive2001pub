/*
 * ddraw.dll: our own DirectDraw 7 / Direct3D 7 on Direct3D 11, for NBA Live 2001's THRASH driver
 * dx7z.dll. Release 2 proof of concept, stage A: set-up, the flipping chain, Lock, Unlock and Flip,
 * shown through Direct3D 11. That is what the movies and the menus use.
 *
 * How it is built:
 *  - Every interface dx7z.dll asks for is handed out with a complete vtable. A method is a generated
 *    stub (tools/gen_ddraw_stubs.py) until it is implemented here: the stub logs its first call and
 *    returns E_NOTIMPL. The log therefore lists what is still missing, as glide2x did in 99.
 *  - One DirectDraw object answers IDirectDraw, 2, 4 and 7 and IDirect3D3 and 7 (dx7z.dll uses the
 *    older ones while it looks at the display).
 *  - Surfaces are plain memory in the format dx7z.dll asked for (the display is 640x480, 16 bits,
 *    565). Flip swaps the memory of the primary and the back buffer and shows the primary.
 *  - Showing a frame: the 565 picture is widened to 32 bits and copied into the back buffer of a
 *    Direct3D 11 swap chain on the game's window (no shaders yet; scaling, borderless full screen and
 *    the 3D picture at full resolution come with the Direct3D 11 renderer proper).
 *  - Direct3D 7 device: caps, formats and state calls are answered; drawing (DrawIndexedPrimitive,
 *    textures by SetSurfaceDesc and Blt) is stage B.
 *
 * Direct3D 11 is loaded at run time (d3d11.dll is not a Windows 98 import).
 * Log: logs\<session>\ddraw.log ([ddraw] Log=0/1 in ultnbalive2001.ini; default on in the Debug build).
 * Restricted C++ (README "C++ rules"), style level 1 (Release 3): namespace nba2001::wrapper; the
 * renderer is class Renderer (d3d11_render.inc), with Picture for the sizes; Stopwatch, LineLog,
 * IniSection and ImportTable come from common/nba2001_runtime.h; CallTimer times our entry points.
 * The COM objects stay in their C form (level 2 was not chosen): an interface pointer is a "face",
 * and every method is a plain WINAPI function in a vtable we fill in. extern "C" only at the
 * generated stubs and the name their assembly calls (dw_unimplemented), the eight exports of
 * ddraw.def, and DllMain.
 */
#include "nba2001_cxx.h"
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ddraw.h>
#include <d3d.h>
#define D3DCOLORVALUE_DEFINED      /* d3d.h has it already */
#include <d3d11.h>
#include <dxgi1_5.h>
#include "nba2001_build.h"
#include "nba2001_types.h"
#include "nba2001_runtime.h"
#include "nba2001_link.h"
#include "crt_fit.h"
#include <dwmapi.h>

extern "C" {
void dw_unimplemented(int f, int s, uint32_t ret);      /* called by the stubs' assembly */
#include "ddraw_stubs.inc"
HRESULT WINAPI DW_DirectDrawCreate(GUID *guid, void **out, IUnknown *outer);
HRESULT WINAPI DW_DirectDrawCreateEx(GUID *guid, void **out, REFIID iid, IUnknown *outer);
HRESULT WINAPI DW_DirectDrawEnumerateExA(LPDDENUMCALLBACKEXA cb, LPVOID ctx, DWORD flags);
HRESULT WINAPI DW_DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx);
HRESULT WINAPI FW_DirectDrawCreate(GUID *guid, void **out, IUnknown *outer);
HRESULT WINAPI FW_DirectDrawCreateEx(GUID *guid, void **out, REFIID iid, IUnknown *outer);
HRESULT WINAPI FW_DirectDrawEnumerateExA(LPDDENUMCALLBACKEXA cb, LPVOID ctx, DWORD flags);
HRESULT WINAPI FW_DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx);
}

namespace nba2001 {
namespace wrapper {

/* ------------------------------------------------------------------------- */
/* Time, log, settings                                                       */
/* ------------------------------------------------------------------------- */
namespace {
Stopwatch g_time;
LineLog g_log;                 /* logs\<session>\ddraw.log */
IniSection g_settings;         /* ultnbalive2001.ini, section [ddraw] */
}
static CoreLink *g_core;       /* the core, once found (common/nba2001_link.h); NULL without it */
static char g_dir[MAX_PATH];   /* the game folder, with a trailing backslash */

static volatile LONG g_unimpl[DW_IFACES][DW_MAX_SLOTS];

static const char *guid_text(const GUID *g, char *out, int cap)
{
    if (!g) { _snprintf(out, cap, "NULL"); return out; }
    _snprintf(out, cap, "{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", (unsigned long)g->Data1, g->Data2, g->Data3,
              g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
    return out;
}

/* ------------------------------------------------------------------------- */
/* Objects                                                                   */
/* ------------------------------------------------------------------------- */

/* what an interface pointer points at: the vtable, then the object behind it */
typedef struct { void **vt; void *obj; int iface; } face;

static void *g_vt[DW_IFACES][DW_MAX_SLOTS];

static void face_init(face *f, int iface, void *obj) { f->vt = g_vt[iface]; f->obj = obj; f->iface = iface; }
static void *zalloc(size_t n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }

enum { DDF_1, DDF_2, DDF_4, DDF_7, DDF_D3D3, DDF_D3D7, DDF_COUNT };
typedef struct { face f[DDF_COUNT]; LONG ref; } ddobj;

typedef struct surf {
    face f, gamma;
    LONG ref;
    DWORD w, h, caps, caps2, bpp, mips;
    LONG pitch;
    DDPIXELFORMAT pf;
    BYTE *mem;                     /* our memory (NULL when the game supplied its own with SetSurfaceDesc) */
    struct surf *back, *zbuf, *next_mip;
    struct surf *root;             /* a back buffer or mip level belongs to this surface and goes when it goes */
    int primary, locked, client, dirty;
    DWORD fourcc, linear;          /* a DXT texture: its code and size in bytes (4x4 blocks of 8 or 16 bytes) */
    BYTE *shadow;                  /* the back buffer as the renderer last saw it */
    BYTE *laid;                    /* the back buffer: what the game last wrote to each pixel (see readback) */
    ID3D11Texture2D *tex;          /* a texture surface as a Direct3D 11 texture */
    ID3D11ShaderResourceView *srv;
    UINT levels;                   /* how many mip levels that texture has */
    int held;                      /* that texture is our full-resolution copy of a frame the game captured (FullResHeld) */
} surf;

typedef struct { face f; LONG ref; surf *target; D3DVIEWPORT7 vp; } devobj;

/* the display as the game set it */
static struct {
    HWND wnd;
    DWORD w, h, bpp;               /* mode set by SetDisplayMode; before that the desktop */
    surf *primary;
    LONG frames;
} g_disp;

static LONG g_surf_made, g_surf_freed;

/* time spent in our own entry points, for the status line */
enum { T_LOCK, T_UNLOCK, T_FLIP, T_BLT, T_SETDESC, T_CLEAR, T_DRAW, T_N };
static const char *const g_tm_name[T_N] = { "Lock", "Unlock", "Flip", "Blt", "SetSurfaceDesc", "Clear", "DrawIndexedPrimitive" };
static double g_tm_ms[T_N], g_tm_max[T_N];
static LONG g_tm_calls[T_N];
namespace {
/* adds the time from here to the end of the scope to entry point n's totals */
class CallTimer {
public:
    explicit CallTimer(int n) : i_(n) { QueryPerformanceCounter(&t0_); }
    ~CallTimer()
    {
        LARGE_INTEGER t;
        double ms;
        QueryPerformanceCounter(&t);
        ms = g_time.ticks_to_ms(t.QuadPart - t0_.QuadPart);
        g_tm_ms[i_] += ms; g_tm_calls[i_]++;
        if (ms > g_tm_max[i_]) g_tm_max[i_] = ms;
    }
    CallTimer(const CallTimer &) = delete;
    CallTimer &operator=(const CallTimer &) = delete;

private:
    int i_;
    LARGE_INTEGER t0_;
};
}
static int is_back(surf *s) { return g_disp.primary && g_disp.primary->back == s; }

#include "d3d11_render.inc"
/* ------------------------------------------------------------------------- */
/* Pixel formats and descriptions                                            */
/* ------------------------------------------------------------------------- */
static void pf_rgb(DDPIXELFORMAT *p, DWORD bits, DWORD r, DWORD g, DWORD b, DWORD a)
{
    memset(p, 0, sizeof *p);
    p->dwSize = sizeof *p;
    p->dwFlags = DDPF_RGB | (a ? DDPF_ALPHAPIXELS : 0);
    p->dwRGBBitCount = bits; p->dwRBitMask = r; p->dwGBitMask = g; p->dwBBitMask = b; p->dwRGBAlphaBitMask = a;
}

static void pf_display(DDPIXELFORMAT *p, DWORD bits)
{
    if (bits == 16) pf_rgb(p, 16, 0xF800, 0x07E0, 0x001F, 0);
    else pf_rgb(p, 32, 0xFF0000, 0xFF00, 0xFF, 0);
}

static void pf_z16(DDPIXELFORMAT *p)
{
    memset(p, 0, sizeof *p);
    p->dwSize = sizeof *p;
    p->dwFlags = DDPF_ZBUFFER;
    p->dwZBufferBitDepth = 16;
    p->dwZBitMask = 0xFFFF;
}

static void surf_desc(surf *s, DDSURFACEDESC2 *d, int with_memory)
{
    DWORD size = d->dwSize;
    if (size != sizeof(DDSURFACEDESC2) && size != sizeof(DDSURFACEDESC)) size = sizeof(DDSURFACEDESC2);
    memset(d, 0, size);
    d->dwSize = size;
    d->dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT;
    d->dwHeight = s->h; d->dwWidth = s->w; d->lPitch = s->pitch;
    if (s->back) { d->dwFlags |= DDSD_BACKBUFFERCOUNT; d->dwBackBufferCount = 1; }
    if (s->mips > 1) { d->dwFlags |= DDSD_MIPMAPCOUNT; d->dwMipMapCount = s->mips; }
    if (with_memory) { d->dwFlags |= DDSD_LPSURFACE; d->lpSurface = s->mem; }
    if (s->fourcc) { d->dwFlags = (d->dwFlags & ~(DWORD)DDSD_PITCH) | DDSD_LINEARSIZE; d->dwLinearSize = s->linear; }
    if (size == sizeof(DDSURFACEDESC2)) {
        d->ddpfPixelFormat = s->pf;
        d->ddsCaps.dwCaps = s->caps; d->ddsCaps.dwCaps2 = s->caps2;
    } else {
        DDSURFACEDESC *o = (DDSURFACEDESC *)d;
        o->ddpfPixelFormat = s->pf;
        o->ddsCaps.dwCaps = s->caps;
    }
}

/* bytes of a DXT picture: 4x4 blocks, 8 bytes each for DXT1, 16 for the others */
static DWORD dxt_size(DWORD fourcc, DWORD w, DWORD h)
{
    DWORD bw = (w + 3) / 4, bh = (h + 3) / 4;
    return (bw ? bw : 1) * (bh ? bh : 1) * (fourcc == MAKEFOURCC('D', 'X', 'T', '1') ? 8 : 16);
}

static surf *surf_new(DWORD w, DWORD h, DWORD caps, DWORD caps2, const DDPIXELFORMAT *pf)
{
    surf *s = (surf *)zalloc(sizeof *s);
    if (!s) return NULL;
    InterlockedIncrement(&g_surf_made);
    face_init(&s->f, IF_DirectDrawSurface7, s);
    face_init(&s->gamma, IF_DirectDrawGammaControl, s);
    s->ref = 1;
    s->w = w; s->h = h; s->caps = caps; s->caps2 = caps2; s->pf = *pf; s->mips = 1;
    s->bpp = (pf->dwFlags & DDPF_ZBUFFER) ? pf->dwZBufferBitDepth : pf->dwRGBBitCount;
    s->pitch = (LONG)(((w * s->bpp + 31) / 32) * 4);
    if (pf->dwFlags & DDPF_FOURCC) {
        s->fourcc = pf->dwFourCC;
        s->bpp = 0; s->pitch = 0;
        s->linear = dxt_size(s->fourcc, w, h);
        s->mem = (BYTE *)zalloc((size_t)s->linear + 16);
        return s;
    }
    s->mem = (BYTE *)zalloc((size_t)s->pitch * h + 16);
    return s;
}

/* ------------------------------------------------------------------------- */
/* IUnknown for every interface                                              */
/* ------------------------------------------------------------------------- */
static ULONG WINAPI any_AddRef(face *f)
{
    LONG *ref = f->iface == IF_DirectDrawSurface7 || f->iface == IF_DirectDrawGammaControl ? &((surf *)f->obj)->ref :
                f->iface == IF_Direct3DDevice7 ? &((devobj *)f->obj)->ref : &((ddobj *)f->obj)->ref;
    return (ULONG)InterlockedIncrement(ref);
}

/*
 * Release. A surface the game created is freed when its count reaches zero, with everything that belongs to
 * it: its back buffer, its mip levels (as DirectDraw does: they cannot outlive it, whatever their own
 * counts), its Direct3D 11 texture, and its hold on an attached Z buffer. A device is freed at zero. The
 * DirectDraw objects themselves (a few dozen bytes each, a handful per session) are kept: the real ones
 * count per interface and nothing is gained by guessing at that.
 */

static void surf_free(surf *s)
{
    while (s) {
        surf *next = s->next_mip;
        if (s->back) surf_free(s->back);
        if (s->zbuf && InterlockedDecrement(&s->zbuf->ref) <= 0 && !s->zbuf->root) surf_free(s->zbuf);
        if (g_disp.primary == s) g_disp.primary = NULL;
        g_renderer.forget(s);
        if (s->srv) ID3D11ShaderResourceView_Release(s->srv);
        if (s->tex) ID3D11Texture2D_Release(s->tex);
        if (s->mem && !s->client) HeapFree(GetProcessHeap(), 0, s->mem);
        if (s->shadow) HeapFree(GetProcessHeap(), 0, s->shadow);
        if (s->laid) HeapFree(GetProcessHeap(), 0, s->laid);
        s->f.vt = NULL;                                  /* a call on a freed surface faults at once, not later */
        HeapFree(GetProcessHeap(), 0, s);
        InterlockedIncrement(&g_surf_freed);
        s = next;
    }
}

static ULONG WINAPI any_Release(face *f)
{
    LONG *ref = f->iface == IF_DirectDrawSurface7 || f->iface == IF_DirectDrawGammaControl ? &((surf *)f->obj)->ref :
                f->iface == IF_Direct3DDevice7 ? &((devobj *)f->obj)->ref : &((ddobj *)f->obj)->ref;
    LONG r = InterlockedDecrement(ref);
    if (r < 0) { InterlockedExchange(ref, 0); r = 0; }
    if (r == 0) {
        if (f->iface == IF_DirectDrawSurface7 || f->iface == IF_DirectDrawGammaControl) {
            surf *s = (surf *)f->obj;
            if (!s->root) surf_free(s);
        } else if (f->iface == IF_Direct3DDevice7) HeapFree(GetProcessHeap(), 0, f->obj);
    }
    return (ULONG)r;
}

static HRESULT WINAPI any_QueryInterface(face *f, REFIID iid, void **out)
{
    char g[64];
    face *r = NULL;
    if (!out) return E_POINTER;
    *out = NULL;
    if (f->iface == IF_DirectDrawSurface7 || f->iface == IF_DirectDrawGammaControl) {
        surf *s = (surf *)f->obj;
        if (IsEqualGUID(iid, IID_IDirectDrawSurface7) || IsEqualGUID(iid, IID_IUnknown)) r = &s->f;
        else if (IsEqualGUID(iid, IID_IDirectDrawGammaControl)) r = &s->gamma;
    } else if (f->iface == IF_Direct3DDevice7) {
        if (IsEqualGUID(iid, IID_IDirect3DDevice7) || IsEqualGUID(iid, IID_IUnknown)) r = f;
    } else {
        ddobj *d = (ddobj *)f->obj;
        if (IsEqualGUID(iid, IID_IDirectDraw7)) r = &d->f[DDF_7];
        else if (IsEqualGUID(iid, IID_IDirectDraw4)) r = &d->f[DDF_4];
        else if (IsEqualGUID(iid, IID_IDirectDraw2)) r = &d->f[DDF_2];
        else if (IsEqualGUID(iid, IID_IDirectDraw) || IsEqualGUID(iid, IID_IUnknown)) r = &d->f[DDF_1];
        else if (IsEqualGUID(iid, IID_IDirect3D7)) r = &d->f[DDF_D3D7];
        else if (IsEqualGUID(iid, IID_IDirect3D3)) r = &d->f[DDF_D3D3];
    }
    if (!r) { g_log.line("%s::QueryInterface(%s): no such interface here", g_if_name[f->iface], guid_text(&iid, g, sizeof g)); return E_NOINTERFACE; }
    any_AddRef(r);
    *out = r;
    return S_OK;
}

/* ------------------------------------------------------------------------- */
/* IDirectDraw, 2, 4, 7                                                      */
/* ------------------------------------------------------------------------- */
constexpr DWORD kVidMemBytes = 512u << 20;

static HRESULT WINAPI dd_SetCooperativeLevel(face *f, HWND wnd, DWORD flags)
{
    g_log.line("%s::SetCooperativeLevel(window 0x%lx, flags 0x%lx)", g_if_name[f->iface], (unsigned long)(uintptr_t)wnd, flags);
    if (wnd) g_disp.wnd = wnd;
    return DD_OK;
}

static HRESULT WINAPI dd_GetCaps(face *f, DDCAPS *drv, DDCAPS *hel)
{
    DDCAPS c;
    int i;
    (void)f;
    memset(&c, 0, sizeof c);
    c.dwCaps = 0xF5408661; c.dwCaps2 = 0x000A1801;      /* as a current card reports through ddraw */
    c.dwCKeyCaps = 0x00002210; c.dwFXCaps = 0x0003FCE0;
    c.dwVidMemTotal = c.dwVidMemFree = kVidMemBytes;
    c.ddsCaps.dwCaps = c.ddsOldCaps.dwCaps = 0x3C7B63FE;
    c.dwZBufferBitDepths = DDBD_16;
    for (i = 0; i < 2; i++) {
        DDCAPS *o = i ? hel : drv;
        if (o) {
            DWORD size = o->dwSize;
            if (size > sizeof c) size = sizeof c;
            if (size < 16) continue;
            c.dwSize = size;
            memcpy(o, &c, size);
        }
    }
    return DD_OK;
}

static void identifier(DDDEVICEIDENTIFIER2 *d)
{
    static const GUID id = { 0x756c7462, 0x2001, 0x4e42, { 0x41, 0x4c, 0x49, 0x56, 0x45, 0x32, 0x30, 0x30 } };
    memset(d, 0, sizeof *d);
    strcpy(d->szDriver, "ultnbalive2001.dll");
    strcpy(d->szDescription, "ultnbalive2001 Direct3D 11");
    d->liDriverVersion.QuadPart = 0x0007000000000001LL;
    d->dwVendorId = 0; d->dwDeviceId = 0;
    d->guidDeviceIdentifier = id;
}

static HRESULT WINAPI dd4_GetDeviceIdentifier(face *f, DDDEVICEIDENTIFIER *out, DWORD flags)
{
    DDDEVICEIDENTIFIER2 d;
    (void)f; (void)flags;
    if (!out) return DDERR_INVALIDPARAMS;
    identifier(&d);
    memcpy(out, &d, sizeof *out);          /* the version 4 structure is the version 7 one without its last field */
    return DD_OK;
}

static HRESULT WINAPI dd7_GetDeviceIdentifier(face *f, DDDEVICEIDENTIFIER2 *out, DWORD flags)
{
    (void)f; (void)flags;
    if (!out) return DDERR_INVALIDPARAMS;
    identifier(out);
    return DD_OK;
}

static HRESULT WINAPI dd_GetAvailableVidMem(face *f, DDSCAPS2 *caps, DWORD *total, DWORD *free_)
{
    (void)f; (void)caps;
    if (total) *total = kVidMemBytes;
    if (free_) *free_ = kVidMemBytes;
    return DD_OK;
}

static HRESULT WINAPI dd_TestCooperativeLevel(face *f) { (void)f; return DD_OK; }

static HRESULT WINAPI dd7_EnumDisplayModes(face *f, DWORD flags, DDSURFACEDESC2 *want, void *ctx, LPDDENUMMODESCALLBACK2 cb)
{
    static const WORD modes[][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 1024 }, { 1600, 1200 } };
    DWORD sw = (DWORD)GetSystemMetrics(SM_CXSCREEN), sh = (DWORD)GetSystemMetrics(SM_CYSCREEN);
    int i, b, wide;
    (void)f; (void)flags; (void)want;
    if (!cb) return DDERR_INVALIDPARAMS;
    /* each 4:3 size, and the same height in the screen's own shape for widescreen matches (the core asks for it) */
    for (b = 16; b <= 32; b += 16)
        for (wide = 0; wide < 2; wide++)
            for (i = 0; i < 5; i++) {
                DDSURFACEDESC2 d;
                DWORD w = modes[i][0], h = modes[i][1];
                if (wide && (w * 3 != h * 4 || (w = wide_width(h, sw, sh)) == 0)) continue;
                memset(&d, 0, sizeof d);
                d.dwSize = sizeof d;
                d.dwFlags = DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_REFRESHRATE;
                d.dwWidth = w; d.dwHeight = h; d.lPitch = w * b / 8; d.dwRefreshRate = 60;
                pf_display(&d.ddpfPixelFormat, (DWORD)b);
                if (cb(&d, ctx) == DDENUMRET_CANCEL) return DD_OK;
            }
    return DD_OK;
}

static HRESULT WINAPI dd7_SetDisplayMode(face *f, DWORD w, DWORD h, DWORD bpp, DWORD refresh, DWORD flags)
{
    (void)f; (void)refresh; (void)flags;
    g_log.line("SetDisplayMode(%lux%lu, %lu bits): accepted (the desktop mode is not changed)", w, h, bpp);
    g_disp.w = w; g_disp.h = h; g_disp.bpp = bpp == 16 ? 16 : 32;
    return DD_OK;
}

static HRESULT WINAPI dd1_SetDisplayMode(face *f, DWORD w, DWORD h, DWORD bpp) { return dd7_SetDisplayMode(f, w, h, bpp, 0, 0); }
static HRESULT WINAPI dd_RestoreDisplayMode(face *f) { (void)f; return DD_OK; }

static HRESULT WINAPI dd7_CreateSurface(face *f, DDSURFACEDESC2 *d, void **out, IUnknown *outer)
{
    DDPIXELFORMAT pf;
    DWORD caps, w, h;
    surf *s;
    (void)f; (void)outer;
    if (!d || !out) return DDERR_INVALIDPARAMS;
    *out = NULL;
    caps = (d->dwFlags & DDSD_CAPS) ? d->ddsCaps.dwCaps : 0;
    if (!g_disp.w) { g_disp.w = (DWORD)GetSystemMetrics(SM_CXSCREEN); g_disp.h = (DWORD)GetSystemMetrics(SM_CYSCREEN); g_disp.bpp = 32; }
    if (caps & DDSCAPS_PRIMARYSURFACE) {
        pf_display(&pf, g_disp.bpp);
        s = surf_new(g_disp.w, g_disp.h, DDSCAPS_PRIMARYSURFACE | DDSCAPS_VISIBLE | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM | (caps & DDSCAPS_3DDEVICE), 0, &pf);
        if (!s) return DDERR_OUTOFMEMORY;
        s->primary = 1;
        if ((caps & DDSCAPS_FLIP) && (d->dwFlags & DDSD_BACKBUFFERCOUNT) && d->dwBackBufferCount) {
            s->caps |= DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_FRONTBUFFER;
            s->back = surf_new(g_disp.w, g_disp.h, DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_VIDEOMEMORY |
                               DDSCAPS_LOCALVIDMEM | (caps & DDSCAPS_3DDEVICE), 0, &pf);
            if (!s->back) return DDERR_OUTOFMEMORY;
            s->back->root = s; s->back->ref = 0;
            g_disp.primary = s;
        }
        g_log.line("CreateSurface: primary %lux%lu, %lu bits%s; surfaces made so far %ld, freed %ld", s->w, s->h, s->bpp,
           s->back ? ", flipping with one back buffer" : " (no back buffer)", g_surf_made, g_surf_freed);
        *out = &s->f;
        return DD_OK;
    }
    w = (d->dwFlags & DDSD_WIDTH) ? d->dwWidth : g_disp.w;
    h = (d->dwFlags & DDSD_HEIGHT) ? d->dwHeight : g_disp.h;
    if (caps & DDSCAPS_ZBUFFER) {
        pf_z16(&pf);
        s = surf_new(w, h, DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, 0, &pf);
        if (!s) return DDERR_OUTOFMEMORY;
        g_log.line("CreateSurface: Z buffer %lux%lu, 16 bits", w, h);
        *out = &s->f;
        return DD_OK;
    }
    if (d->dwFlags & DDSD_PIXELFORMAT) pf = d->ddpfPixelFormat; else pf_display(&pf, g_disp.bpp);
    if (pf.dwFlags & DDPF_FOURCC) {
        static LONG n;
        const char *c = (const char *)&pf.dwFourCC;
        if (pf.dwFourCC != MAKEFOURCC('D', 'X', 'T', '1') && pf.dwFourCC != MAKEFOURCC('D', 'X', 'T', '2') && pf.dwFourCC != MAKEFOURCC('D', 'X', 'T', '3')) {
            g_log.line("CreateSurface: FourCC %c%c%c%c %lux%lu: not a format we offer", c[0], c[1], c[2], c[3], w, h);
            return DDERR_UNSUPPORTEDFORMAT;
        }
        if (InterlockedIncrement(&n) <= 4) g_log.line("CreateSurface: compressed texture %c%c%c%c %lux%lu, caps 0x%lx", c[0], c[1], c[2], c[3], w, h, caps);
    }
    s = surf_new(w, h, caps | ((caps & DDSCAPS_VIDEOMEMORY) ? DDSCAPS_LOCALVIDMEM : 0), d->ddsCaps.dwCaps2, &pf);
    if (!s) return DDERR_OUTOFMEMORY;
    if ((caps & DDSCAPS_MIPMAP) && (d->dwFlags & DDSD_MIPMAPCOUNT) && d->dwMipMapCount > 1) {
        surf *p = s;
        DWORD i, mw = w, mh = h;
        s->mips = d->dwMipMapCount;
        for (i = 1; i < d->dwMipMapCount; i++) {
            mw = mw > 1 ? mw / 2 : 1; mh = mh > 1 ? mh / 2 : 1;
            p->next_mip = surf_new(mw, mh, s->caps | DDSCAPS_MIPMAP, s->caps2 | DDSCAPS2_MIPMAPSUBLEVEL, &pf);
            if (!p->next_mip) return DDERR_OUTOFMEMORY;
            p = p->next_mip;
            p->root = s; p->ref = 0;
            p->mips = d->dwMipMapCount - i;
        }
    }
    *out = &s->f;
    return DD_OK;
}

/* ------------------------------------------------------------------------- */
/* IDirectDrawSurface7                                                       */
/* ------------------------------------------------------------------------- */
static HRESULT WINAPI sf_GetSurfaceDesc(face *f, DDSURFACEDESC2 *d)
{
    if (!d) return DDERR_INVALIDPARAMS;
    surf_desc((surf *)f->obj, d, 0);
    return DD_OK;
}

static HRESULT WINAPI sf_GetPixelFormat(face *f, DDPIXELFORMAT *p)
{
    if (!p) return DDERR_INVALIDPARAMS;
    *p = ((surf *)f->obj)->pf;
    return DD_OK;
}

static HRESULT WINAPI sf_GetCaps(face *f, DDSCAPS2 *c)
{
    surf *s = (surf *)f->obj;
    if (!c) return DDERR_INVALIDPARAMS;
    memset(c, 0, sizeof *c);
    c->dwCaps = s->caps; c->dwCaps2 = s->caps2;
    return DD_OK;
}

static HRESULT WINAPI sf_GetAttachedSurface(face *f, DDSCAPS2 *c, void **out)
{
    surf *s = (surf *)f->obj, *r = NULL;
    if (!c || !out) return DDERR_INVALIDPARAMS;
    if ((c->dwCaps & DDSCAPS_BACKBUFFER) && s->back) r = s->back;
    else if ((c->dwCaps & DDSCAPS_ZBUFFER) && s->zbuf) r = s->zbuf;
    else if (((c->dwCaps & DDSCAPS_MIPMAP) || (c->dwCaps2 & DDSCAPS2_MIPMAPSUBLEVEL)) && s->next_mip) r = s->next_mip;
    *out = NULL;
    if (!r) return DDERR_NOTFOUND;
    any_AddRef(&r->f);
    *out = &r->f;
    return DD_OK;
}

static HRESULT WINAPI sf_AddAttachedSurface(face *f, face *other)
{
    surf *s = (surf *)f->obj, *o = other ? (surf *)other->obj : NULL;
    if (!o) return DDERR_INVALIDPARAMS;
    if (o->caps & DDSCAPS_ZBUFFER) { s->zbuf = o; any_AddRef(other); return DD_OK; }
    return DDERR_CANNOTATTACHSURFACE;
}

static HRESULT WINAPI sf_IsLost(face *f) { (void)f; return DD_OK; }
static HRESULT WINAPI sf_Restore(face *f) { (void)f; return DD_OK; }

static HRESULT WINAPI sf_Lock(face *f, RECT *r, DDSURFACEDESC2 *d, DWORD flags, HANDLE h)
{
    CallTimer tm_(T_LOCK);
    surf *s = (surf *)f->obj;
    (void)flags; (void)h;
    if (!d) return DDERR_INVALIDPARAMS;
    if (!s->mem) return DDERR_SURFACEBUSY;
    if (is_back(s) && !(flags & DDLOCK_WRITEONLY)) g_renderer.readback(s);
    surf_desc(s, d, 1);
    if (r && !s->fourcc) d->lpSurface = s->mem + (size_t)r->top * s->pitch + (size_t)r->left * (s->bpp / 8);
    s->locked++;
    return DD_OK;
}

static HRESULT WINAPI sf_Unlock(face *f, RECT *r)
{
    CallTimer tm_(T_UNLOCK);
    surf *s = (surf *)f->obj;
    (void)r;
    if (s->locked) s->locked--;
    s->dirty = 1;
    if (!s->locked) {
        if (s->primary) g_renderer.show_surface(s);          /* the game wrote to the picture on screen */
        else if (is_back(s)) g_renderer.layer_sync(s);
    }
    return DD_OK;
}

/*
 * The frame record (Debug, [core] FrameLog=1; Release 4, spike S4.1). The core keeps it (logs\<session>\
 * frames.csv, columns described there) and takes our part of each row through its CoreLink: when the Flip
 * reached us, the wait of the frame rate limit, the time to Present, where the frame fell among the
 * screen's refreshes as the desktop compositor and DXGI report it, and the frame rate limit in force.
 */
typedef HRESULT (WINAPI *dwm_timing_fn)(HWND, DWM_TIMING_INFO *);
static dwm_timing_fn g_dwm_timing;
static LARGE_INTEGER g_frame_freq;

static LONGLONG frame_us(LONGLONG qpc) { return qpc / g_frame_freq.QuadPart * 1000000 + qpc % g_frame_freq.QuadPart * 1000000 / g_frame_freq.QuadPart; }
static LONGLONG frame_now(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return frame_us(t.QuadPart); }

/* on the first Flip: find the core; returns whether a frame record is being kept */
static int frame_record(void)
{
    static int state = -1;
    if (state < 0) {
        HMODULE dwm;
        if (!g_core) g_core = core_link_find();
        state = g_core && g_core->frame_row;
        if (!state) return 0;
        QueryPerformanceFrequency(&g_frame_freq);
        dwm = LoadLibraryA("dwmapi.dll");
        g_dwm_timing = dwm ? (dwm_timing_fn)GetProcAddress(dwm, "DwmGetCompositionTimingInfo") : NULL;
        g_log.line("FrameLog: on; compositor timing %s", g_dwm_timing ? "available" : "not available");
    }
    return state;
}

/* v[0..7]: vblank_us, refresh, period_ns, pc, prc, src, sync_us, flags */
static void frame_display(LONGLONG *v)
{
    DWM_TIMING_INFO ti;
    DXGI_FRAME_STATISTICS st;
    static int said;
    int i;
    for (i = 0; i < 8; i++) v[i] = 0;
    memset(&ti, 0, sizeof ti); ti.cbSize = sizeof ti;
    if (g_dwm_timing && SUCCEEDED(g_dwm_timing(NULL, &ti))) {
        v[0] = frame_us((LONGLONG)ti.qpcVBlank);
        v[1] = (LONGLONG)ti.cRefresh;
        v[2] = frame_us((LONGLONG)ti.qpcRefreshPeriod * 1000);
        v[7] |= 1;
        if (!said) { said = 1; g_log.line("FrameLog: the compositor reports %lu/%lu Hz", (DWORD)ti.rateRefresh.uiNumerator, (DWORD)ti.rateRefresh.uiDenominator); }
    }
    memset(&st, 0, sizeof st);
    if (g_renderer.swap_ && SUCCEEDED(IDXGISwapChain_GetFrameStatistics(g_renderer.swap_, &st))) {
        v[3] = st.PresentCount; v[4] = st.PresentRefreshCount; v[5] = st.SyncRefreshCount;
        v[6] = frame_us(st.SyncQPCTime.QuadPart);
        v[7] |= 2;
    }
}

/* Release 8.3, the PS2 crowd: adding up the diffuse colour of the game's textured 3D vertices, frame by frame */
static double g_meter_sum[3], g_meter_n;
static float g_frame_light[4];              /* the last whole frame's mean lit colour (textured 3D draws) and vertices */
static void meter_frame(void)              /* at each Flip */
{
    for (int k = 0; k < 3; k++) g_frame_light[k] = g_meter_n > 0 ? (float)(g_meter_sum[k] / g_meter_n) : 0.0f;
    g_frame_light[3] = (float)g_meter_n;
    g_meter_sum[0] = g_meter_sum[1] = g_meter_sum[2] = g_meter_n = 0;
}
static HRESULT WINAPI sf_Flip(face *f, face *target, DWORD flags)
{
    CallTimer tm_(T_FLIP);
    if (g_core && g_core->crowd) meter_frame();
    surf *s = (surf *)f->obj;
    BYTE *m;
    (void)target; (void)flags;
    if (!s->back) return DDERR_NOTFLIPPABLE;
    (void)m;
    if (frame_record() && NBA2001_DEBUG) {
        LONGLONG v[12];
        v[0] = frame_now();
        g_renderer.pace();
        v[1] = frame_now() - v[0];
        g_renderer.present(s->back);
        v[2] = frame_now() - v[0] - v[1];
        frame_display(v + 3);
        v[11] = g_renderer.max_fps_;
        g_core->frame_row(v);
        return DD_OK;
    }
    g_renderer.pace();                                   /* as the original Flip waited for the display */
    g_renderer.present(s->back);
    return DD_OK;
}

/* The game points a system-memory texture at its own pixels */
static HRESULT WINAPI sf_SetSurfaceDesc(face *f, DDSURFACEDESC2 *d, DWORD flags)
{
    CallTimer tm_(T_SETDESC);
    surf *s = (surf *)f->obj;
    (void)flags;
    if (!d) return DDERR_INVALIDPARAMS;
    if (d->dwFlags & DDSD_WIDTH) s->w = d->dwWidth;
    if (d->dwFlags & DDSD_HEIGHT) s->h = d->dwHeight;
    if (d->dwFlags & DDSD_PIXELFORMAT) {
        s->pf = d->ddpfPixelFormat; s->bpp = s->pf.dwRGBBitCount;
        s->fourcc = (s->pf.dwFlags & DDPF_FOURCC) ? s->pf.dwFourCC : 0;
    }
    if (s->fourcc) { s->bpp = 0; s->pitch = 0; s->linear = dxt_size(s->fourcc, s->w, s->h); }
    else s->pitch = (d->dwFlags & DDSD_PITCH) ? d->lPitch : (LONG)(((s->w * s->bpp + 31) / 32) * 4);
    if (d->dwFlags & DDSD_LPSURFACE) {
        if (s->mem && !s->client) HeapFree(GetProcessHeap(), 0, s->mem);
        s->mem = (BYTE *)d->lpSurface;
        s->client = 1;
    }
    return DD_OK;
}

/* Blt as dx7z.dll uses it: colour fill, and copying a system-memory texture level to its video-memory
   twin (same format; nearest-point stretch when the sizes differ) */
static HRESULT WINAPI sf_Blt(face *f, RECT *dr, face *srcf, RECT *sr, DWORD flags, DDBLTFX *fx)
{
    CallTimer tm_(T_BLT);
    surf *d = (surf *)f->obj, *s = srcf ? (surf *)srcf->obj : NULL;
    LONG dx0 = dr ? dr->left : 0, dy0 = dr ? dr->top : 0, dx1 = dr ? dr->right : (LONG)d->w, dy1 = dr ? dr->bottom : (LONG)d->h;
    LONG x, y, bytes = (LONG)d->bpp / 8;
    if (d->fourcc || (s && s->fourcc)) {            /* compressed textures are copied whole */
        if (!s || !s->mem || !d->mem || s->fourcc != d->fourcc || s->linear != d->linear) {
            static LONG once;
            if (!InterlockedExchange(&once, 1)) g_log.line("Blt: compressed surfaces that do not match (0x%lx %lu bytes to 0x%lx %lu bytes)", s ? s->fourcc : 0, s ? s->linear : 0, d->fourcc, d->linear);
            return DDERR_UNSUPPORTED;
        }
        memcpy(d->mem, s->mem, d->linear);
        d->dirty = 1;
        return DD_OK;
    }
    if (!d->mem || bytes < 1 || bytes > 4) return DDERR_UNSUPPORTED;
    if (dx0 < 0) dx0 = 0;
    if (dy0 < 0) dy0 = 0;
    if (dx1 > (LONG)d->w) dx1 = (LONG)d->w;
    if (dy1 > (LONG)d->h) dy1 = (LONG)d->h;
    if (flags & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)) {
        DWORD c = fx ? fx->dwFillColor : 0;
        for (y = dy0; y < dy1; y++) {
            BYTE *p = d->mem + (size_t)y * d->pitch + (size_t)dx0 * bytes;
            for (x = dx0; x < dx1; x++, p += bytes) memcpy(p, &c, (size_t)bytes);
        }
    } else if (s && s->mem && s->bpp == d->bpp) {
        LONG sx0 = sr ? sr->left : 0, sy0 = sr ? sr->top : 0, sw = (sr ? sr->right : (LONG)s->w) - sx0, sh = (sr ? sr->bottom : (LONG)s->h) - sy0;
        LONG dw = dx1 - dx0, dh = dy1 - dy0;
        if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return DD_OK;
        for (y = 0; y < dh; y++) {
            const BYTE *in = s->mem + (size_t)(sy0 + y * sh / dh) * s->pitch + (size_t)sx0 * bytes;
            BYTE *out = d->mem + (size_t)(dy0 + y) * d->pitch + (size_t)dx0 * bytes;
            if (sw == dw) memcpy(out, in, (size_t)dw * bytes);
            else for (x = 0; x < dw; x++) memcpy(out + (size_t)x * bytes, in + (size_t)(x * sw / dw) * bytes, (size_t)bytes);
        }
    } else {
        static LONG once;
        if (!InterlockedExchange(&once, 1)) g_log.line("Blt: a case not handled yet (flags 0x%lx, source %s, %lu to %lu bits)", flags, s ? "given" : "none", s ? s->bpp : 0, d->bpp);
        return DDERR_UNSUPPORTED;
    }
    d->dirty = 1;
    if (d->primary) g_renderer.show_surface(d); else if (is_back(d)) g_renderer.layer_sync(d);
    return DD_OK;
}

static HRESULT WINAPI gm_GetGammaRamp(face *f, DWORD flags, DDGAMMARAMP *ramp)
{
    (void)f; (void)flags;
    if (!ramp) return DDERR_INVALIDPARAMS;
    g_renderer.get_ramp(ramp);
    return DD_OK;
}

/* the game's Gamma slider ends here: the renderer applies the ramp to the whole picture (d3d11_render.inc) */
static HRESULT WINAPI gm_SetGammaRamp(face *f, DWORD flags, DDGAMMARAMP *ramp)
{
    (void)f; (void)flags;
    if (!ramp) return DDERR_INVALIDPARAMS;
    g_renderer.set_ramp(ramp);
    return DD_OK;
}

/* ------------------------------------------------------------------------- */
/* IDirect3D7, IDirect3D3, IDirect3DDevice7                                  */
/* ------------------------------------------------------------------------- */
static void device_desc(D3DDEVICEDESC7 *d)
{
    D3DPRIMCAPS p;
    memset(d, 0, sizeof *d);
    memset(&p, 0, sizeof p);
    p.dwSize = sizeof p;
    p.dwMiscCaps = 0x00000072;
    p.dwRasterCaps = 0x003363B9;
    p.dwZCmpCaps = 0xFF; p.dwAlphaCmpCaps = 0xFF;
    p.dwSrcBlendCaps = 0x1FFF; p.dwDestBlendCaps = 0x1FFF;
    p.dwShadeCaps = 0x000C4288;
    p.dwTextureCaps = 0x00000D9F;            /* power of two, alpha, no square-only limit */
    p.dwTextureFilterCaps = 0x030F3F3F;
    p.dwTextureBlendCaps = 0xFF;
    p.dwTextureAddressCaps = 0x1F;
    d->dwDevCaps = 0x0009AFF1;
    d->dpcLineCaps = p; d->dpcTriCaps = p;
    d->dwDeviceRenderBitDepth = DDBD_16 | DDBD_32;
    d->dwDeviceZBufferBitDepth = DDBD_16;
    d->dwMinTextureWidth = d->dwMinTextureHeight = 1;
    d->dwMaxTextureWidth = d->dwMaxTextureHeight = 4096;
    d->dwMaxTextureRepeat = 32768; d->dwMaxTextureAspectRatio = 4096; d->dwMaxAnisotropy = 16;
    d->dvGuardBandLeft = d->dvGuardBandTop = -32768.0f; d->dvGuardBandRight = d->dvGuardBandBottom = 32768.0f;
    d->dwStencilCaps = 0x1FF;
    d->dwFVFCaps = 8 | D3DFVFCAPS_DONOTSTRIPELEMENTS;
    d->dwTextureOpCaps = 0x00FFFFFF;
    d->wMaxTextureBlendStages = 8; d->wMaxSimultaneousTextures = 8;
    d->dwMaxActiveLights = 8; d->dvMaxVertexW = 1e10f;
    d->deviceGUID = IID_IDirect3DHALDevice;
    d->wMaxUserClipPlanes = 6; d->wMaxVertexBlendMatrices = 4;
    d->dwVertexProcessingCaps = 0x3F;
}

static HRESULT WINAPI d3_EnumDevices(face *f, LPD3DENUMDEVICESCALLBACK7 cb, void *ctx)
{
    D3DDEVICEDESC7 d;
    char desc[] = "ultnbalive2001 Direct3D 11", name[] = "Direct3D HAL";
    (void)f;
    if (!cb) return DDERR_INVALIDPARAMS;
    device_desc(&d);
    cb(desc, name, &d, ctx);
    return D3D_OK;
}

static HRESULT WINAPI d3_EnumZBufferFormats(face *f, REFCLSID dev, LPD3DENUMPIXELFORMATSCALLBACK cb, void *ctx)
{
    DDPIXELFORMAT p;
    (void)f; (void)dev;
    if (!cb) return DDERR_INVALIDPARAMS;
    pf_z16(&p);
    cb(&p, ctx);
    return D3D_OK;
}

static HRESULT WINAPI d3_CreateDevice(face *f, REFCLSID cls, face *target, void **out)
{
    devobj *d;
    char g[64];
    (void)f;
    if (!out || !target) return DDERR_INVALIDPARAMS;
    d = (devobj *)zalloc(sizeof *d);
    if (!d) return DDERR_OUTOFMEMORY;
    face_init(&d->f, IF_Direct3DDevice7, d);
    d->ref = 1;
    d->target = (surf *)target->obj;
    g_log.line("CreateDevice(%s) on a %lux%lu surface", guid_text(&cls, g, sizeof g), d->target->w, d->target->h);
    *out = &d->f;
    return D3D_OK;
}

static HRESULT WINAPI dv_GetCaps(face *f, D3DDEVICEDESC7 *d) { (void)f; if (!d) return DDERR_INVALIDPARAMS; device_desc(d); return D3D_OK; }

static HRESULT WINAPI dv_EnumTextureFormats(face *f, LPD3DENUMPIXELFORMATSCALLBACK cb, void *ctx)
{
    DDPIXELFORMAT p;
    (void)f;
    if (!cb) return DDERR_INVALIDPARAMS;
    pf_rgb(&p, 16, 0xF800, 0x07E0, 0x001F, 0); if (cb(&p, ctx) == D3DENUMRET_CANCEL) return D3D_OK;
    pf_rgb(&p, 16, 0x7C00, 0x03E0, 0x001F, 0x8000); if (cb(&p, ctx) == D3DENUMRET_CANCEL) return D3D_OK;
    pf_rgb(&p, 16, 0x0F00, 0x00F0, 0x000F, 0xF000); if (cb(&p, ctx) == D3DENUMRET_CANCEL) return D3D_OK;
    pf_rgb(&p, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000); if (cb(&p, ctx) == D3DENUMRET_CANCEL) return D3D_OK;
    if (g_settings.get_int("CompressedTextures", 1)) {      /* DXT1 and DXT3 go to the GPU as they are (BC1, BC2) */
        memset(&p, 0, sizeof p); p.dwSize = sizeof p; p.dwFlags = DDPF_FOURCC;
        p.dwFourCC = MAKEFOURCC('D', 'X', 'T', '1'); if (cb(&p, ctx) == D3DENUMRET_CANCEL) return D3D_OK;
        p.dwFourCC = MAKEFOURCC('D', 'X', 'T', '3'); cb(&p, ctx);
    }
    return D3D_OK;
}

static HRESULT WINAPI dv_ok0(face *f) { (void)f; return D3D_OK; }
static HRESULT WINAPI dv_ok1(face *f, void *a) { (void)f; (void)a; return D3D_OK; }
static HRESULT WINAPI dv_ok2(face *f, DWORD a, DWORD b) { (void)f; (void)a; (void)b; return D3D_OK; }

static HRESULT WINAPI dv_SetViewport(face *f, D3DVIEWPORT7 *v)
{
    if (!v) return DDERR_INVALIDPARAMS;
    ((devobj *)f->obj)->vp = *v;
    g_renderer.clip((int)v->dwX, (int)v->dwY, (int)v->dwWidth, (int)v->dwHeight);   /* nothing is drawn outside it */
    return D3D_OK;
}
static HRESULT WINAPI dv_ValidateDevice(face *f, DWORD *passes) { (void)f; if (passes) *passes = 1; return D3D_OK; }

static HRESULT WINAPI dv_Clear(face *f, DWORD count, D3DRECT *rects, DWORD flags, D3DCOLOR color, D3DVALUE z, DWORD stencil)
{
    CallTimer tm_(T_CLEAR);
    surf *s = ((devobj *)f->obj)->target;
    (void)count; (void)rects; (void)stencil;
    if (!is_back(s)) return D3D_OK;                      /* a device whose surface has gone */
    if ((flags & D3DCLEAR_TARGET) && s && s->mem) {      /* the game's own copy of the picture follows */
        size_t i, n;
        if (s->bpp == 16) {
            WORD v = (WORD)(((color >> 19) & 31) << 11 | ((color >> 10) & 63) << 5 | ((color >> 3) & 31)), *p = (WORD *)s->mem;
            for (i = 0, n = (size_t)s->pitch / 2 * s->h; i < n; i++) p[i] = v;
        } else {
            DWORD *p = (DWORD *)s->mem;
            for (i = 0, n = (size_t)s->pitch / 4 * s->h; i < n; i++) p[i] = color;
        }
        if (s->shadow) memcpy(s->shadow, s->mem, (size_t)s->pitch * s->h);
    }
    g_renderer.clear(s, flags, color, z);
    if (flags & D3DCLEAR_TARGET) g_renderer.rt_changed_ = 0;        /* memory and render target agree again */
    return D3D_OK;
}

static HRESULT WINAPI dv_SetRenderState(face *f, DWORD state, DWORD value)
{
    (void)f;
#if NBA2001_DEBUG
    if (state == D3DRENDERSTATE_ZBIAS || state == D3DRENDERSTATE_ZFUNC || state == D3DRENDERSTATE_ZENABLE || state == D3DRENDERSTATE_ZWRITEENABLE) {
        static DWORD seen[64][2]; static int n;                  /* each value once: which depth states the game uses */
        int k = 0;
        while (k < n && (seen[k][0] != state || seen[k][1] != value)) k++;
        if (k == n && n < 64) { seen[n][0] = state; seen[n][1] = value; n++; g_log.line("depth: the game sets state %lu to %lu", (unsigned long)state, (unsigned long)value); }
    }
#endif
    if (state < 256 && g_renderer.st_.rs[state] != value) {
        g_renderer.st_.rs[state] = value;
        if (state == D3DRENDERSTATE_ALPHABLENDENABLE || state == D3DRENDERSTATE_SRCBLEND || state == D3DRENDERSTATE_DESTBLEND) g_renderer.st_.blend_dirty = 1;
        if (state == D3DRENDERSTATE_ZENABLE || state == D3DRENDERSTATE_ZWRITEENABLE || state == D3DRENDERSTATE_ZFUNC) g_renderer.st_.depth_dirty = 1;
    }
    return D3D_OK;
}

static HRESULT WINAPI dv_SetTextureStageState(face *f, DWORD stage, DWORD type, DWORD value)
{
    (void)f;
    if (stage < 8 && type < 32) {
        if (type == D3DTSS_ADDRESS) { g_renderer.st_.tss[stage][D3DTSS_ADDRESSU] = g_renderer.st_.tss[stage][D3DTSS_ADDRESSV] = value; g_renderer.st_.samp_dirty = 1; }
        if (g_renderer.st_.tss[stage][type] != value && stage == 0 && (type == D3DTSS_ADDRESSU || type == D3DTSS_ADDRESSV || type == D3DTSS_MAGFILTER || type == D3DTSS_MINFILTER ||
            type == D3DTSS_MIPFILTER || type == D3DTSS_MIPMAPLODBIAS)) g_renderer.st_.samp_dirty = 1;
        g_renderer.st_.tss[stage][type] = value;
    }
    return D3D_OK;
}

static HRESULT WINAPI dv_SetTexture(face *f, DWORD stage, face *tex)
{
    (void)f;
    if (stage < 8) g_renderer.st_.tex[stage] = tex ? (surf *)tex->obj : NULL;
    return D3D_OK;
}

static surf *g_crowd_back;                 /* Release 8.3, the PS2 crowd: the back buffer the game draws to */
static HRESULT WINAPI dv_DrawIndexedPrimitive(face *f, DWORD type, DWORD fvf, void *verts, DWORD nverts, WORD *idx, DWORD nidx, DWORD flags)
{
    CallTimer tm_(T_DRAW);
    (void)flags;
    if (type != D3DPT_TRIANGLELIST || fvf != 0x1C4 || !verts || !idx) {
        static LONG once;
        if (!InterlockedExchange(&once, 1)) g_log.line("DrawIndexedPrimitive: shape not handled yet (type %lu, FVF 0x%lx)", type, fvf);
        return D3D_OK;
    }
    if (!is_back(((devobj *)f->obj)->target)) return D3D_OK;
    g_crowd_back = ((devobj *)f->obj)->target;
    if (g_core && g_core->crowd && g_renderer.st_.tex[0] && g_renderer.st_.rs[D3DRENDERSTATE_ZENABLE]) {   /* textured 3D draws, every frame */
        const BYTE *v = (const BYTE *)verts;
        for (DWORD i = 0; i < nverts; i++) {
            DWORD c = *(const DWORD *)(v + i * 32 + 16);
            g_meter_sum[0] += (c >> 16) & 255; g_meter_sum[1] += (c >> 8) & 255; g_meter_sum[2] += c & 255;
        }
        g_meter_n += nverts;
    }
    g_renderer.draw(((devobj *)f->obj)->target, verts, nverts, idx, nidx);
    return D3D_OK;
}

/* ------------------------------------------------------------------------- */
/* Vtables                                                                   */
/* ------------------------------------------------------------------------- */
static void vt_build(void)
{
    int f, s;
    for (f = 0; f < DW_IFACES; f++) {
        for (s = 0; s < g_if_slots[f]; s++) g_vt[f][s] = g_stub[f][s];
        g_vt[f][0] = (void *)any_QueryInterface; g_vt[f][1] = (void *)any_AddRef; g_vt[f][2] = (void *)any_Release;
    }
    {   /* the four DirectDraw versions share their first methods */
        static const int dd[] = { IF_DirectDraw, IF_DirectDraw2, IF_DirectDraw4, IF_DirectDraw7 };
        int i;
        for (i = 0; i < 4; i++) {
            void **v = g_vt[dd[i]];
            v[DirectDraw7_GetCaps] = (void *)dd_GetCaps;
            v[DirectDraw7_SetCooperativeLevel] = (void *)dd_SetCooperativeLevel;
            v[DirectDraw7_RestoreDisplayMode] = (void *)dd_RestoreDisplayMode;
            v[DirectDraw7_SetDisplayMode] = dd[i] == IF_DirectDraw ? (void *)dd1_SetDisplayMode : (void *)dd7_SetDisplayMode;
            if (dd[i] != IF_DirectDraw) v[DirectDraw7_GetAvailableVidMem] = (void *)dd_GetAvailableVidMem;
        }
    }
    g_vt[IF_DirectDraw4][DirectDraw4_GetDeviceIdentifier] = (void *)dd4_GetDeviceIdentifier;
    g_vt[IF_DirectDraw4][DirectDraw4_TestCooperativeLevel] = (void *)dd_TestCooperativeLevel;
    g_vt[IF_DirectDraw7][DirectDraw7_GetDeviceIdentifier] = (void *)dd7_GetDeviceIdentifier;
    g_vt[IF_DirectDraw7][DirectDraw7_TestCooperativeLevel] = (void *)dd_TestCooperativeLevel;
    g_vt[IF_DirectDraw7][DirectDraw7_EnumDisplayModes] = (void *)dd7_EnumDisplayModes;
    g_vt[IF_DirectDraw7][DirectDraw7_CreateSurface] = (void *)dd7_CreateSurface;
    {
        void **v = g_vt[IF_DirectDrawSurface7];
        v[DirectDrawSurface7_GetSurfaceDesc] = (void *)sf_GetSurfaceDesc;
        v[DirectDrawSurface7_GetPixelFormat] = (void *)sf_GetPixelFormat;
        v[DirectDrawSurface7_GetCaps] = (void *)sf_GetCaps;
        v[DirectDrawSurface7_GetAttachedSurface] = (void *)sf_GetAttachedSurface;
        v[DirectDrawSurface7_AddAttachedSurface] = (void *)sf_AddAttachedSurface;
        v[DirectDrawSurface7_IsLost] = (void *)sf_IsLost;
        v[DirectDrawSurface7_Restore] = (void *)sf_Restore;
        v[DirectDrawSurface7_Lock] = (void *)sf_Lock;
        v[DirectDrawSurface7_Unlock] = (void *)sf_Unlock;
        v[DirectDrawSurface7_Flip] = (void *)sf_Flip;
        v[DirectDrawSurface7_Blt] = (void *)sf_Blt;
        v[DirectDrawSurface7_SetSurfaceDesc] = (void *)sf_SetSurfaceDesc;
    }
    g_vt[IF_DirectDrawGammaControl][DirectDrawGammaControl_GetGammaRamp] = (void *)gm_GetGammaRamp;
    g_vt[IF_DirectDrawGammaControl][DirectDrawGammaControl_SetGammaRamp] = (void *)gm_SetGammaRamp;
    g_vt[IF_Direct3D7][Direct3D7_EnumDevices] = (void *)d3_EnumDevices;
    g_vt[IF_Direct3D7][Direct3D7_CreateDevice] = (void *)d3_CreateDevice;
    g_vt[IF_Direct3D7][Direct3D7_EnumZBufferFormats] = (void *)d3_EnumZBufferFormats;
    g_vt[IF_Direct3D3][Direct3D3_EnumZBufferFormats] = (void *)d3_EnumZBufferFormats;
    {
        void **v = g_vt[IF_Direct3DDevice7];
        v[Direct3DDevice7_GetCaps] = (void *)dv_GetCaps;
        v[Direct3DDevice7_EnumTextureFormats] = (void *)dv_EnumTextureFormats;
        v[Direct3DDevice7_BeginScene] = (void *)dv_ok0;
        v[Direct3DDevice7_EndScene] = (void *)dv_ok0;
        v[Direct3DDevice7_Clear] = (void *)dv_Clear;
        v[Direct3DDevice7_SetTransform] = (void *)dv_ok2;
        v[Direct3DDevice7_SetViewport] = (void *)dv_SetViewport;
        v[Direct3DDevice7_SetMaterial] = (void *)dv_ok1;
        v[Direct3DDevice7_SetRenderState] = (void *)dv_SetRenderState;
        v[Direct3DDevice7_SetTexture] = (void *)dv_SetTexture;
        v[Direct3DDevice7_SetTextureStageState] = (void *)dv_SetTextureStageState;
        v[Direct3DDevice7_ValidateDevice] = (void *)dv_ValidateDevice;
        v[Direct3DDevice7_DrawIndexedPrimitive] = (void *)dv_DrawIndexedPrimitive;
    }
}

}  /* namespace wrapper */
}  /* namespace nba2001 */

using namespace nba2001::wrapper;

/* called by a stub: a method the wrapper does not have yet */
void dw_unimplemented(int f, int s, uint32_t ret)
{
    if (InterlockedIncrement(&g_unimpl[f][s]) == 1) {
        HMODULE m = NULL;
        char path[MAX_PATH] = "?", *b;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)ret, &m) && m)
            GetModuleFileNameA(m, path, sizeof path);
        b = strrchr(path, '\\');
        g_log.line("NOT IMPLEMENTED: %s::%s, first called from %s+0x%lx", g_if_name[f], g_m_name[f][s], b ? b + 1 : path,
           (unsigned long)(ret - (uint32_t)(uintptr_t)m));
    }
}


/* ------------------------------------------------------------------------- */
/* Exports                                                                   */
/* ------------------------------------------------------------------------- */
namespace nba2001 {
namespace wrapper {
static ddobj *dd_new(void)
{
    static const int ifs[DDF_COUNT] = { IF_DirectDraw, IF_DirectDraw2, IF_DirectDraw4, IF_DirectDraw7, IF_Direct3D3, IF_Direct3D7 };
    ddobj *d = (ddobj *)zalloc(sizeof *d);
    int i;
    if (!d) return NULL;
    for (i = 0; i < DDF_COUNT; i++) face_init(&d->f[i], ifs[i], d);
    d->ref = 1;
    return d;
}
}
}

HRESULT WINAPI DW_DirectDrawCreate(GUID *guid, void **out, IUnknown *outer)
{
    ddobj *d = dd_new();
    (void)guid; (void)outer;
    if (!out) return DDERR_INVALIDPARAMS;
    if (!d) return DDERR_OUTOFMEMORY;
    *out = &d->f[DDF_1];
    return DD_OK;
}

static void __cdecl link_crowd_tl(const void *v, DWORD n, const WORD *idx, DWORD ni, int tex) { if (g_crowd_back) g_renderer.crowd_tl(g_crowd_back, v, n, idx, ni, tex); }
static int __cdecl link_crowd_tex(const void *bgra, int w, int h) { return g_renderer.crowd_tex(bgra, w, h); }
static void __cdecl link_light_meter(float *out) { if (out) for (int k = 0; k < 4; k++) out[k] = g_frame_light[k]; }
static int __cdecl link_movie_begin(DWORD w, DWORD h) { return g_renderer.movie_begin(w, h); }
static void __cdecl link_movie_frame(const BYTE *y, const BYTE *u, const BYTE *v, int ys, int cs) { g_renderer.movie_frame(y, u, v, ys, cs); }
static void __cdecl link_movie_end(void) { g_renderer.movie_end(); }

HRESULT WINAPI DW_DirectDrawCreateEx(GUID *guid, void **out, REFIID iid, IUnknown *outer)
{
    ddobj *d = dd_new();
    if (!g_core) g_core = nba2001::core_link_find();
    if (g_core && g_core->size >= sizeof(nba2001::CoreLink) && !g_core->movie_begin) {   /* the PS2 movies (Release 8.1) */
        g_core->movie_frame = link_movie_frame;
        g_core->movie_end = link_movie_end;
        g_core->movie_begin = link_movie_begin;
        g_core->crowd_tl = link_crowd_tl;
        g_core->crowd_tex = link_crowd_tex;
        g_core->light_meter = link_light_meter;
    }
    (void)guid; (void)iid; (void)outer;
    if (!out) return DDERR_INVALIDPARAMS;
    if (!d) return DDERR_OUTOFMEMORY;
    *out = &d->f[DDF_7];
    return DD_OK;
}

HRESULT WINAPI DW_DirectDrawEnumerateExA(LPDDENUMCALLBACKEXA cb, LPVOID ctx, DWORD flags)
{
    char desc[] = "Primary Display Driver", name[] = "display";
    (void)flags;
    if (!cb) return DDERR_INVALIDPARAMS;
    cb(NULL, desc, name, ctx, NULL);
    return DD_OK;
}

HRESULT WINAPI DW_DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx)
{
    char desc[] = "Primary Display Driver", name[] = "display";
    if (!cb) return DDERR_INVALIDPARAMS;
    cb(NULL, desc, name, ctx);
    return DD_OK;
}

namespace nba2001 {
namespace wrapper {
/*
 * The standard entry points. Debug build with [ddraw] CallLog=1: they go through ultnbalive2001_ddrawlog.dll (ddraw_log, the
 * DirectX 7 call logger of the Release 2 spikes), which logs every call dx7z.dll makes and passes it on to
 * this wrapper through the NBA2001_ entry points (the same functions, exported a second time). Otherwise
 * they are those functions directly. The logger writes logs\ddraw_log.txt and logs\ddraw_log_summary.txt.
 */
static FARPROC calllog(const char *name)
{
    static int state;
    static HMODULE mod;
    if (!state) {
        state = -1;
        if (NBA2001_DEBUG && g_settings.get_int("CallLog", 0)) {
            char path[MAX_PATH];
            _snprintf(path, sizeof path, "%sddraw.dll", g_dir);
            SetEnvironmentVariableA("NBA2001_DDRAW_REAL", path);          /* the logger's "real" ddraw is this one */
            _snprintf(path, sizeof path, "%sultnbalive2001_ddrawlog.dll", g_dir);
            mod = LoadLibraryA(path);
            g_log.line("CallLog=1: %s %s", path, mod ? "loaded" : "could not be loaded; calls are not logged");
            if (mod) state = 1;
        }
    }
    return state == 1 ? GetProcAddress(mod, name) : NULL;
}
}
}

HRESULT WINAPI FW_DirectDrawCreate(GUID *guid, void **out, IUnknown *outer)
{
    FARPROC p = calllog("DirectDrawCreate");
    return p ? ((HRESULT (WINAPI *)(GUID *, void **, IUnknown *))p)(guid, out, outer) : DW_DirectDrawCreate(guid, out, outer);
}

HRESULT WINAPI FW_DirectDrawCreateEx(GUID *guid, void **out, REFIID iid, IUnknown *outer)
{
    FARPROC p = calllog("DirectDrawCreateEx");
    return p ? ((HRESULT (WINAPI *)(GUID *, void **, REFIID, IUnknown *))p)(guid, out, iid, outer) : DW_DirectDrawCreateEx(guid, out, iid, outer);
}

HRESULT WINAPI FW_DirectDrawEnumerateExA(LPDDENUMCALLBACKEXA cb, LPVOID ctx, DWORD flags)
{
    FARPROC p = calllog("DirectDrawEnumerateExA");
    return p ? ((HRESULT (WINAPI *)(LPDDENUMCALLBACKEXA, LPVOID, DWORD))p)(cb, ctx, flags) : DW_DirectDrawEnumerateExA(cb, ctx, flags);
}

HRESULT WINAPI FW_DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx)
{
    FARPROC p = calllog("DirectDrawEnumerateA");
    return p ? ((HRESULT (WINAPI *)(LPDDENUMCALLBACKA, LPVOID))p)(cb, ctx) : DW_DirectDrawEnumerateA(cb, ctx);
}

static void ddraw_redact(char *line, int cap) { nba2001::kit_redact(g_dir, line, cap); }

extern "C" BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        char path[MAX_PATH], *s;
        DisableThreadLibraryCalls(inst);
        g_time.init();
        GetModuleFileNameA(NULL, g_dir, sizeof g_dir);
        s = strrchr(g_dir, '\\');
        if (s) s[1] = 0;
        g_log.init(&g_time, 1500, nba2001::kit_test_pc(g_dir) ? NULL : ddraw_redact);
        g_settings.init(g_dir, "ddraw");
        if (g_settings.get_int("Log", NBA2001_LOG_DEFAULT)) {
            nba2001_log_path(g_dir, "ddraw.log", path, sizeof path);
            g_log.open(path);
        }
        vt_build();
        g_log.line("ultnbalive2001 ddraw %s %s (DirectDraw 7 and Direct3D 7 on Direct3D 11, stage B)", NBA2001_VERSION_LINE, NBA2001_BUILD_NAME);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_log.line("frames shown: %ld; draw calls: %ld; 2D layer uploads: %ld; read-backs: %ld; compressed texture uploads: %ld", (long)g_disp.frames, (long)g_renderer.draws_, (long)g_renderer.layer_uploads_, (long)g_renderer.readbacks_, (long)g_renderer.dxt_textures_);
    }
    return TRUE;
}

