/*
 * ddraw_log (ddraw.dll): Debug tool and Release 2 spike. A DirectX 7 call logger.
 *
 * NBA Live 2001's THRASH driver dx7z.dll (and the card picker 3DSetup.dll) reach DirectDraw 7 and
 * Direct3D 7 through ddraw.dll. This proxy sits in the game folder under that name, loads the real
 * ddraw.dll (the system's, or dgVoodoo's, or Wine's) and forwards everything unchanged. It follows
 * the COM interfaces the real ddraw hands out by replacing the entries of their vtables with thunks
 * (tools/gen_ddraw_thunks.py), so every method call is seen, whoever makes it.
 *
 * It logs, in logs\ddraw_log.txt in the game folder:
 *   - every call to the set-up methods (create, cooperative level, display mode, surfaces with their
 *     full description, devices, vertex buffers, caps, enumerations), with arguments, result and the
 *     module that made the call;
 *   - the first 40 calls of every other method the same way (AddRef and Release are only counted);
 *   - the first time each render state value, texture stage state value and draw call shape
 *     (method, primitive type, vertex format, flags) is used;
 *   - one TICK line for every second with calls in it: calls per method, and frames (Flip or a Blt
 *     to the primary surface);
 *   - in logs\ddraw_log_summary.txt, rewritten every ten seconds and at exit: call counts for every
 *     method used, and the tables of render states, texture stage states and draw call shapes.
 * Followed: IDirectDraw, 2, 4 and 7, IDirectDrawSurface7, IDirect3D3 and 7, IDirect3DDevice7,
 * IDirect3DVertexBuffer7, clippers and palettes. Older surface and device interfaces are not.
 * This is the list our own DirectX 7 wrapper has to implement (docs/investigations.md).
 *
 * The real ddraw: environment variable NBA2001_DDRAW_REAL (full path), else ddraw.dll in the
 * Windows system folder. NBA2001_DDRAW_FIRST: detailed calls per method (default 40).
 * Calls the real ddraw makes on its own objects are counted separately and not logged in detail.
 *
 * Never part of a Main build. C++ in the restricted subset (README "C++ rules").
 */
#include "nba2001_cxx.h"
#define WIN32_LEAN_AND_MEAN
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ddraw.h>
#include <d3d.h>
#include "nba2001_build.h"

NBA2001_C_BEGIN
#include "ddraw_thunks.inc"

/* ------------------------------------------------------------------------- */
/* Log                                                                       */
/* ------------------------------------------------------------------------- */

static HMODULE g_real_mod, g_self;
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_cs;
static char g_buf[1 << 16];
static int g_buf_n;
static LARGE_INTEGER g_qpf, g_qpc0;
static DWORD g_tls = TLS_OUT_OF_INDEXES;
static int g_first = 40;
static volatile LONG g_count[DL_IFACES][DL_MAX_SLOTS], g_sec[DL_IFACES][DL_MAX_SLOTS], g_inner[DL_IFACES][DL_MAX_SLOTS];
static volatile LONG g_frames, g_sec_frames;
static volatile LONG g_stop;
static HANDLE g_ticker;
static char g_sum_path[MAX_PATH];
static void *g_primary;                 /* the primary surface, to count Blt to it as a frame */

static double now_ms(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

static void flush_locked(void)
{
    DWORD w;
    if (g_buf_n && g_log != INVALID_HANDLE_VALUE) WriteFile(g_log, g_buf, (DWORD)g_buf_n, &w, NULL);
    g_buf_n = 0;
}

static void flush(void) { EnterCriticalSection(&g_cs); flush_locked(); LeaveCriticalSection(&g_cs); }

static void log_line(const char *fmt, ...)
{
    char line[1200];
    int n;
    va_list ap;
    if (g_log == INVALID_HANDLE_VALUE) return;
    n = _snprintf(line, 32, "[%10.1f] ", now_ms());
    va_start(ap, fmt);
    n += _vsnprintf(line + n, sizeof line - n - 3, fmt, ap);
    va_end(ap);
    if (n < 0 || n > (int)sizeof line - 3) n = (int)sizeof line - 3;
    line[n++] = '\r';
    line[n++] = '\n';
    EnterCriticalSection(&g_cs);
    if (g_buf_n + n > (int)sizeof g_buf) flush_locked();
    memcpy(g_buf + g_buf_n, line, n);
    g_buf_n += n;
    LeaveCriticalSection(&g_cs);
}

static HMODULE module_of(uint32_t a)
{
    HMODULE m = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)(uintptr_t)a, &m)) return NULL;
    return m;
}

/* "EXE!0x004a1234" for the game exe, "name.dll+0x1234" for other modules */
static void where(uint32_t a, char *out, int cap)
{
    HMODULE m = module_of(a);
    char path[MAX_PATH], *b;
    if (!m) { _snprintf(out, cap, "0x%08lx", (unsigned long)a); return; }
    if (m == GetModuleHandleA(NULL)) { _snprintf(out, cap, "EXE!0x%08lx", (unsigned long)a); return; }
    GetModuleFileNameA(m, path, sizeof path);
    b = strrchr(path, '\\');
    _snprintf(out, cap, "%s+0x%lx", b ? b + 1 : path, (unsigned long)(a - (uint32_t)(uintptr_t)m));
}

static const char *guid_text(const GUID *g, char *out, int cap)
{
    if (!g) { _snprintf(out, cap, "NULL"); return out; }
    if ((uintptr_t)g < 0x10000) { _snprintf(out, cap, "(%lu)", (unsigned long)(uintptr_t)g); return out; }
    _snprintf(out, cap, "{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", (unsigned long)g->Data1, g->Data2, g->Data3,
              g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
    return out;
}

/* ------------------------------------------------------------------------- */
/* Patched vtables                                                           */
/* ------------------------------------------------------------------------- */

typedef struct { void **vt; int iface; void *orig[DL_MAX_SLOTS]; } vtab_t;
static vtab_t g_vt[64];
static int g_vt_n;

static vtab_t *vt_find(void **vt)
{
    int i;
    for (i = 0; i < g_vt_n; i++) if (g_vt[i].vt == vt) return &g_vt[i];
    return NULL;
}

/* follow an interface pointer the real ddraw returned */
static void hook(void *obj, int iface)
{
    void **vt;
    vtab_t *v;
    DWORD old;
    int i, n;
    if (!obj) return;
    vt = *(void ***)obj;
    EnterCriticalSection(&g_cs);
    if (vt_find(vt) || g_vt_n == 64) { LeaveCriticalSection(&g_cs); return; }
    n = g_if_slots[iface];
    for (i = 0; i < n; i++)                      /* already ours through another table: leave it */
        if (vt[i] == g_thunk[iface][i]) { LeaveCriticalSection(&g_cs); return; }
    v = &g_vt[g_vt_n];
    v->vt = vt; v->iface = iface;
    memcpy(v->orig, vt, n * sizeof(void *));
    if (VirtualProtect(vt, n * sizeof(void *), PAGE_READWRITE, &old)) {
        for (i = 0; i < n; i++) vt[i] = g_thunk[iface][i];
        VirtualProtect(vt, n * sizeof(void *), old, &old);
        g_vt_n++;
        LeaveCriticalSection(&g_cs);
        log_line("following %s: vtable 0x%08lx (%d methods), object 0x%08lx", g_if_name[iface],
                 (unsigned long)(uintptr_t)vt, n, (unsigned long)(uintptr_t)obj);
        return;
    }
    LeaveCriticalSection(&g_cs);
    log_line("WARNING: could not patch the %s vtable at 0x%08lx (error %lu)", g_if_name[iface],
             (unsigned long)(uintptr_t)vt, GetLastError());
}

static int iface_of_iid(const GUID *g)
{
    if (IsEqualGUID(*g, IID_IDirectDraw7)) return IF_DirectDraw7;
    if (IsEqualGUID(*g, IID_IDirectDraw)) return IF_DirectDraw;
    if (IsEqualGUID(*g, IID_IDirectDraw2)) return IF_DirectDraw2;
    if (IsEqualGUID(*g, IID_IDirectDraw4)) return IF_DirectDraw4;
    if (IsEqualGUID(*g, IID_IDirect3D3)) return IF_Direct3D3;
    if (IsEqualGUID(*g, IID_IDirectDrawSurface7)) return IF_DirectDrawSurface7;
    if (IsEqualGUID(*g, IID_IDirect3D7)) return IF_Direct3D7;
    if (IsEqualGUID(*g, IID_IDirectDrawClipper)) return IF_DirectDrawClipper;
    if (IsEqualGUID(*g, IID_IDirectDrawPalette)) return IF_DirectDrawPalette;
    return -1;
}

/* ------------------------------------------------------------------------- */
/* "First time seen" tables: render states, texture stage states, draw shapes */
/* ------------------------------------------------------------------------- */

typedef struct { uint32_t a, b, c, d; LONG count; uint32_t max; } seen_t;
static seen_t g_rs[1024], g_tss[512], g_draw[128];
static int g_rs_n, g_tss_n, g_draw_n;

/* returns 1 the first time (a, b, c, d) is seen in the table */
static int seen(seen_t *t, int *n, int cap, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t size)
{
    int i, first = 0;
    EnterCriticalSection(&g_cs);
    for (i = 0; i < *n; i++) if (t[i].a == a && t[i].b == b && t[i].c == c && t[i].d == d) break;
    if (i == *n) {
        if (*n == cap) { LeaveCriticalSection(&g_cs); return 0; }
        t[i].a = a; t[i].b = b; t[i].c = c; t[i].d = d; t[i].count = 0; t[i].max = 0;
        (*n)++;
        first = 1;
    }
    t[i].count++;
    if (size > t[i].max) t[i].max = size;
    LeaveCriticalSection(&g_cs);
    return first;
}

/* ------------------------------------------------------------------------- */
/* Decoders                                                                  */
/* ------------------------------------------------------------------------- */

static int readable(const void *p, size_t n) { return p && !IsBadReadPtr(p, n); }

static void rect_text(const RECT *r, char *out, int cap)
{
    if (!readable(r, sizeof *r)) _snprintf(out, cap, "all");
    else _snprintf(out, cap, "(%ld,%ld)-(%ld,%ld)", r->left, r->top, r->right, r->bottom);
}

static void pf_text(const DDPIXELFORMAT *p, char *out, int cap)
{
    if (p->dwFlags & DDPF_FOURCC) {
        const char *f = (const char *)&p->dwFourCC;
        _snprintf(out, cap, "FourCC %c%c%c%c", f[0], f[1], f[2], f[3]);
    } else if (p->dwFlags & (DDPF_ZBUFFER | DDPF_STENCILBUFFER)) {
        _snprintf(out, cap, "Z %lu bits (stencil %lu) flags 0x%lx", p->dwZBufferBitDepth, p->dwStencilBitDepth, p->dwFlags);
    } else {
        _snprintf(out, cap, "%lu bits R %lx G %lx B %lx A %lx flags 0x%lx", p->dwRGBBitCount, p->dwRBitMask,
                  p->dwGBitMask, p->dwBBitMask, (p->dwFlags & DDPF_ALPHAPIXELS) ? p->dwRGBAlphaBitMask : 0, p->dwFlags);
    }
}

static void desc_text(const DDSURFACEDESC2 *d, char *out, int cap)
{
    char pf[120] = "-";
    int n;
    if (!readable(d, 108)) { _snprintf(out, cap, "(no description)"); return; }
    if (d->dwSize >= sizeof(DDSURFACEDESC2)) {
        if (d->dwFlags & DDSD_PIXELFORMAT) pf_text(&d->ddpfPixelFormat, pf, sizeof pf);
        n = _snprintf(out, cap, "size %lu flags 0x%lx %lux%lu caps 0x%lx 0x%lx", d->dwSize, d->dwFlags,
                      (d->dwFlags & DDSD_WIDTH) ? d->dwWidth : 0, (d->dwFlags & DDSD_HEIGHT) ? d->dwHeight : 0,
                      d->ddsCaps.dwCaps, d->ddsCaps.dwCaps2);
        if (n > 0 && n < cap && (d->dwFlags & DDSD_BACKBUFFERCOUNT)) n += _snprintf(out + n, cap - n, " back buffers %lu", d->dwBackBufferCount);
        if (n > 0 && n < cap && (d->dwFlags & DDSD_MIPMAPCOUNT)) n += _snprintf(out + n, cap - n, " mip levels %lu", d->dwMipMapCount);
        if (n > 0 && n < cap && (d->dwFlags & DDSD_PITCH)) n += _snprintf(out + n, cap - n, " pitch %ld", d->lPitch);
        if (n > 0 && n < cap && (d->dwFlags & DDSD_TEXTURESTAGE)) n += _snprintf(out + n, cap - n, " stage %lu", d->dwTextureStage);
        if (n > 0 && n < cap) _snprintf(out + n, cap - n, " format: %s", pf);
    } else {
        const DDSURFACEDESC *o = (const DDSURFACEDESC *)d;
        if (o->dwFlags & DDSD_PIXELFORMAT) pf_text(&o->ddpfPixelFormat, pf, sizeof pf);
        _snprintf(out, cap, "size %lu (old) flags 0x%lx %lux%lu caps 0x%lx format: %s", o->dwSize, o->dwFlags,
                  o->dwWidth, o->dwHeight, o->ddsCaps.dwCaps, pf);
    }
    out[cap - 1] = 0;
}

/* IDirectDraw, 2, 4 and 7 share their first 23 methods; 2, 4 and 7 the 24th (GetAvailableVidMem);
   4 and 7 the next four */
static int is_dd(int f) { return f == IF_DirectDraw7 || f == IF_DirectDraw || f == IF_DirectDraw2 || f == IF_DirectDraw4; }

/* extra text for the calls worth reading in full; a = arguments after this */
static void detail(int f, int s, void *self, const uint32_t *a, char *out, int cap)
{
    char r1[64], r2[64], g[64];
    out[0] = 0;
    if (is_dd(f)) {
        if (s == DirectDraw7_CreateSurface) desc_text((const DDSURFACEDESC2 *)(uintptr_t)a[0], out, cap);
        else if (s == DirectDraw7_SetCooperativeLevel) _snprintf(out, cap, "window 0x%lx flags 0x%lx", (unsigned long)a[0], (unsigned long)a[1]);
        else if (s == DirectDraw7_SetDisplayMode) {
            if (f != IF_DirectDraw) _snprintf(out, cap, "%lux%lu %lu bits, refresh %lu, flags 0x%lx", (unsigned long)a[0], (unsigned long)a[1], (unsigned long)a[2], (unsigned long)a[3], (unsigned long)a[4]);
            else _snprintf(out, cap, "%lux%lu %lu bits", (unsigned long)a[0], (unsigned long)a[1], (unsigned long)a[2]);
        } else if (s == DirectDraw7_QueryInterface) guid_text((const GUID *)(uintptr_t)a[0], out, cap);
        else if (f != IF_DirectDraw && s == DirectDraw7_GetAvailableVidMem && readable((void *)(uintptr_t)a[0], 16)) {
            const DDSCAPS2 *c = (const DDSCAPS2 *)(uintptr_t)a[0];
            _snprintf(out, cap, "for caps 0x%lx 0x%lx", c->dwCaps, c->dwCaps2);
        }
    } else if (f == IF_DirectDrawSurface7) {
        if (s == DirectDrawSurface7_Blt) {
            const DDBLTFX *fx = (const DDBLTFX *)(uintptr_t)a[4];
            rect_text((const RECT *)(uintptr_t)a[0], r1, sizeof r1);
            rect_text((const RECT *)(uintptr_t)a[2], r2, sizeof r2);
            _snprintf(out, cap, "to %s from surface 0x%lx %s flags 0x%lx%s fill 0x%lx", r1, (unsigned long)a[1], r2, (unsigned long)a[3],
                      self == g_primary ? " (to the primary)" : "", (a[3] & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)) && readable(fx, sizeof *fx) ? fx->dwFillColor : 0);
        } else if (s == DirectDrawSurface7_BltFast) {
            rect_text((const RECT *)(uintptr_t)a[3], r1, sizeof r1);
            _snprintf(out, cap, "to (%lu,%lu) from surface 0x%lx %s flags 0x%lx", (unsigned long)a[0], (unsigned long)a[1], (unsigned long)a[2], r1, (unsigned long)a[4]);
        } else if (s == DirectDrawSurface7_Lock) {
            rect_text((const RECT *)(uintptr_t)a[0], r1, sizeof r1);
            _snprintf(out, cap, "%s flags 0x%lx", r1, (unsigned long)a[2]);
        } else if (s == DirectDrawSurface7_SetSurfaceDesc) {
            const DDSURFACEDESC2 *d = (const DDSURFACEDESC2 *)(uintptr_t)a[0];
            int n;
            desc_text(d, out, cap);
            n = (int)strlen(out);
            if (readable(d, sizeof *d) && (d->dwFlags & DDSD_LPSURFACE) && n < cap)
                _snprintf(out + n, cap - n, " memory 0x%08lx", (unsigned long)(uintptr_t)d->lpSurface);
        } else if (s == DirectDrawSurface7_QueryInterface) guid_text((const GUID *)(uintptr_t)a[0], out, cap);
        else if (s == DirectDrawSurface7_SetColorKey && readable((void *)(uintptr_t)a[1], 8)) {
            const DDCOLORKEY *k = (const DDCOLORKEY *)(uintptr_t)a[1];
            _snprintf(out, cap, "flags 0x%lx key 0x%lx to 0x%lx", (unsigned long)a[0], k->dwColorSpaceLowValue, k->dwColorSpaceHighValue);
        }
    } else if (f == IF_Direct3D7) {
        if (s == Direct3D7_CreateDevice) _snprintf(out, cap, "device %s on surface 0x%lx", guid_text((const GUID *)(uintptr_t)a[0], g, sizeof g), (unsigned long)a[1]);
        else if (s == Direct3D7_EnumZBufferFormats) guid_text((const GUID *)(uintptr_t)a[0], out, cap);
        else if (s == Direct3D7_CreateVertexBuffer && readable((void *)(uintptr_t)a[0], sizeof(D3DVERTEXBUFFERDESC))) {
            const D3DVERTEXBUFFERDESC *d = (const D3DVERTEXBUFFERDESC *)(uintptr_t)a[0];
            _snprintf(out, cap, "caps 0x%lx FVF 0x%lx vertices %lu flags 0x%lx", d->dwCaps, d->dwFVF, d->dwNumVertices, (unsigned long)a[2]);
        }
    } else if (f == IF_Direct3DDevice7) {
        if (s == Direct3DDevice7_Clear) {
            float z; memcpy(&z, &a[4], 4);
            _snprintf(out, cap, "%lu rects, flags 0x%lx, colour 0x%08lx, z %g, stencil %lu", (unsigned long)a[0], (unsigned long)a[2], (unsigned long)a[3], z, (unsigned long)a[5]);
        } else if (s == Direct3DDevice7_SetViewport && readable((void *)(uintptr_t)a[0], sizeof(D3DVIEWPORT7))) {
            const D3DVIEWPORT7 *v = (const D3DVIEWPORT7 *)(uintptr_t)a[0];
            _snprintf(out, cap, "(%lu,%lu) %lux%lu z %g to %g", v->dwX, v->dwY, v->dwWidth, v->dwHeight, v->dvMinZ, v->dvMaxZ);
        } else if ((s == Direct3DDevice7_SetTransform || s == Direct3DDevice7_MultiplyTransform) && readable((void *)(uintptr_t)a[1], 64)) {
            const float *m = (const float *)(uintptr_t)a[1];
            _snprintf(out, cap, "type %lu [%g %g %g %g | %g %g %g %g | %g %g %g %g | %g %g %g %g]", (unsigned long)a[0],
                      m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
        } else if (s == Direct3DDevice7_SetRenderTarget) _snprintf(out, cap, "surface 0x%lx flags 0x%lx", (unsigned long)a[0], (unsigned long)a[1]);
    } else if (f == IF_Direct3DVertexBuffer7) {
        if (s == Direct3DVertexBuffer7_Lock) _snprintf(out, cap, "flags 0x%lx", (unsigned long)a[0]);
    }
    out[cap - 1] = 0;
}

/* set-up methods: always logged in full */
static int always(int f, int s)
{
    switch (f) {
    case IF_DirectDraw7: case IF_DirectDraw: case IF_DirectDraw2: case IF_DirectDraw4:
        return s != DirectDraw7_AddRef && s != DirectDraw7_Release && s != DirectDraw7_WaitForVerticalBlank &&
               s != DirectDraw7_GetAvailableVidMem && s != DirectDraw7_GetScanLine && s != DirectDraw7_GetVerticalBlankStatus;
    case IF_DirectDrawSurface7:
        return s == DirectDrawSurface7_AddAttachedSurface || s == DirectDrawSurface7_GetAttachedSurface ||
               s == DirectDrawSurface7_SetClipper || s == DirectDrawSurface7_QueryInterface ||
               s == DirectDrawSurface7_SetPalette || s == DirectDrawSurface7_EnumAttachedSurfaces;
    case IF_Direct3D7: case IF_Direct3D3: return s != Direct3D7_AddRef && s != Direct3D7_Release;
    case IF_Direct3DDevice7:
        return s == Direct3DDevice7_GetCaps || s == Direct3DDevice7_EnumTextureFormats || s == Direct3DDevice7_SetRenderTarget ||
               s == Direct3DDevice7_QueryInterface;
    case IF_DirectDrawClipper: return s != DirectDrawClipper_AddRef && s != DirectDrawClipper_Release;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Thunk entry points                                                        */
/* ------------------------------------------------------------------------- */

typedef struct { uint32_t ret, self, a[8]; char logged, inner; } frame_t;
typedef struct { int depth; frame_t f[48]; } tstack;

static tstack *ts_get(void)
{
    tstack *t = (tstack *)TlsGetValue(g_tls);
    if (!t) {
        t = (tstack *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *t);
        TlsSetValue(g_tls, t);
    }
    return t;
}

/* called by every thunk before the real call; stack[0] = return address, [1] = this, [2..] = arguments.
   Returns the real method. */
void *dl_enter(int f, int s, uint32_t *stack)
{
    tstack *t = ts_get();
    void *self = (void *)(uintptr_t)stack[1];
    vtab_t *v = vt_find(*(void ***)self);
    const uint32_t *a = stack + 2;
    int inner = module_of(stack[0]) == g_real_mod, logit = 0, na = g_m_args[f][s], i;
    LONG c;
    if (!v) {            /* cannot happen: the thunk was reached through a table we patched */
        log_line("FATAL: unknown vtable in %s::%s", g_if_name[f], g_m_name[f][s]);
        flush();
        ExitProcess(3);
    }
    if (inner) InterlockedIncrement(&g_inner[f][s]);
    else {
        c = InterlockedIncrement(&g_count[f][s]);
        InterlockedIncrement(&g_sec[f][s]);
        if (f == IF_DirectDrawSurface7 && (s == DirectDrawSurface7_Flip || (s == DirectDrawSurface7_Blt && self == g_primary))) {
            InterlockedIncrement(&g_frames);
            InterlockedIncrement(&g_sec_frames);
        }
        logit = always(f, s) || c <= g_first;
        if (s == 1 || s == 2) logit = 0;                         /* AddRef, Release: counted only */
        if (f == IF_Direct3DDevice7) {
            if (s == Direct3DDevice7_SetRenderState) {
                logit = seen(g_rs, &g_rs_n, 1024, a[0], a[1], 0, 0, 0);
                if (logit) { float fv; memcpy(&fv, &a[1], 4); log_line("  render state %lu = %lu (0x%lx, as float %g): first use", (unsigned long)a[0], (unsigned long)a[1], (unsigned long)a[1], fv); }
                logit = 0;
            } else if (s == Direct3DDevice7_SetTextureStageState) {
                if (seen(g_tss, &g_tss_n, 512, a[0], a[1], a[2], 0, 0))
                    log_line("  texture stage %lu state %lu = %lu (0x%lx): first use", (unsigned long)a[0], (unsigned long)a[1], (unsigned long)a[2], (unsigned long)a[2]);
                logit = 0;
            } else if (s == Direct3DDevice7_DrawPrimitive || s == Direct3DDevice7_DrawIndexedPrimitive) {
                /* (type, fvf, vertices, count, [indices, index count,] flags) */
                uint32_t flags = s == Direct3DDevice7_DrawPrimitive ? a[4] : a[6];
                if (seen(g_draw, &g_draw_n, 128, (uint32_t)s, a[0], a[1], flags, s == Direct3DDevice7_DrawPrimitive ? a[3] : a[5]))
                    log_line("  %s primitive type %lu FVF 0x%lx flags 0x%lx (%lu vertices%s): first use", g_m_name[f][s], (unsigned long)a[0], (unsigned long)a[1],
                             (unsigned long)flags, (unsigned long)a[3], s == Direct3DDevice7_DrawPrimitive ? "" : ", indexed");
            } else if (s == Direct3DDevice7_DrawPrimitiveVB || s == Direct3DDevice7_DrawIndexedPrimitiveVB) {
                /* (type, buffer, start, count, [indices, index count,] flags) */
                uint32_t flags = s == Direct3DDevice7_DrawPrimitiveVB ? a[4] : a[6];
                if (seen(g_draw, &g_draw_n, 128, (uint32_t)s, a[0], 0, flags, s == Direct3DDevice7_DrawPrimitiveVB ? a[3] : a[5]))
                    log_line("  %s primitive type %lu flags 0x%lx (buffer 0x%lx, %lu vertices): first use", g_m_name[f][s], (unsigned long)a[0], (unsigned long)flags, (unsigned long)a[1], (unsigned long)a[3]);
            }
        }
        if (logit) {
            char at[96], args[160], extra[640];
            int n = 0;
            where(stack[0], at, sizeof at);
            args[0] = 0;
            for (i = 0; i < na && n < (int)sizeof args - 24; i++)
                n += _snprintf(args + n, sizeof args - n, a[i] < 0x10000 ? "%s%lu" : "%s0x%08lx", i ? ", " : "", (unsigned long)a[i]);
            detail(f, s, self, a, extra, sizeof extra);
            log_line("%s::%s #%ld [0x%08lx](%s)%s%s  from %s", g_if_name[f] + 1, g_m_name[f][s], (long)c, (unsigned long)stack[1], args,
                     extra[0] ? "  " : "", extra, at);
        }
    }
    if (t->depth < 48) {
        frame_t *fr = &t->f[t->depth];
        fr->ret = stack[0]; fr->self = stack[1];
        for (i = 0; i < 8; i++) fr->a[i] = i < na ? a[i] : 0;
        fr->logged = (char)logit; fr->inner = (char)inner;
    }
    t->depth++;
    return v->orig[s];
}

/* called by every thunk after the real call; returns the caller's return address */
uint32_t dl_leave(int f, int s, uint32_t hr)
{
    tstack *t = ts_get();
    frame_t *fr;
    void **out;
    char more[400];
    if (t->depth <= 0 || t->depth > 48) {
        log_line("FATAL: return address lost in %s::%s", g_if_name[f], g_m_name[f][s]);
        flush();
        ExitProcess(3);
    }
    fr = &t->f[--t->depth];
    more[0] = 0;
    if (!FAILED((HRESULT)hr)) {
        /* follow the interfaces this call returned */
        if (s == 0) {                                   /* QueryInterface(iid, out) */
            const GUID *iid = (const GUID *)(uintptr_t)fr->a[0];
            out = (void **)(uintptr_t)fr->a[1];
            if (hr == S_OK && readable(iid, sizeof *iid) && readable(out, 4) && iface_of_iid(iid) >= 0) hook(*out, iface_of_iid(iid));
        } else if (f == IF_DirectDraw7 || (is_dd(f) && s != DirectDraw7_CreateSurface && s != DirectDraw7_GetGDISurface &&
                                           (s <= DirectDraw7_WaitForVerticalBlank || (f != IF_DirectDraw && s == DirectDraw7_GetAvailableVidMem) ||
                                            f == IF_DirectDraw4))) {
            /* older DirectDraw versions hand out older surface interfaces, which are not followed */
            out = NULL;
            if (s == DirectDraw7_CreateSurface) {
                const DDSURFACEDESC2 *d = (const DDSURFACEDESC2 *)(uintptr_t)fr->a[0];
                out = (void **)(uintptr_t)fr->a[1];
                if (readable(out, 4)) {
                    hook(*out, IF_DirectDrawSurface7);
                    if (readable(d, sizeof *d) && (d->dwFlags & DDSD_CAPS) && (d->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE)) g_primary = *out;
                    _snprintf(more, sizeof more, " surface 0x%08lx", (unsigned long)(uintptr_t)*out);
                }
            } else if (s == DirectDraw7_CreateClipper) { out = (void **)(uintptr_t)fr->a[1]; if (readable(out, 4)) hook(*out, IF_DirectDrawClipper); }
            else if (s == DirectDraw7_CreatePalette) { out = (void **)(uintptr_t)fr->a[2]; if (readable(out, 4)) hook(*out, IF_DirectDrawPalette); }
            else if (s == DirectDraw7_GetGDISurface) { out = (void **)(uintptr_t)fr->a[0]; if (readable(out, 4)) hook(*out, IF_DirectDrawSurface7); }
            else if (s == DirectDraw7_GetAvailableVidMem) {
                const DWORD *tot = (const DWORD *)(uintptr_t)fr->a[1], *fre = (const DWORD *)(uintptr_t)fr->a[2];
                _snprintf(more, sizeof more, " total %lu free %lu", readable(tot, 4) ? *tot : 0, readable(fre, 4) ? *fre : 0);
            } else if (s == DirectDraw7_GetDeviceIdentifier && readable((void *)(uintptr_t)fr->a[0], sizeof(DDDEVICEIDENTIFIER2))) {
                const DDDEVICEIDENTIFIER2 *d = (const DDDEVICEIDENTIFIER2 *)(uintptr_t)fr->a[0];
                _snprintf(more, sizeof more, " driver \"%.60s\" description \"%.80s\" vendor 0x%lx device 0x%lx", d->szDriver, d->szDescription, d->dwVendorId, d->dwDeviceId);
            } else if (s == DirectDraw7_GetCaps && readable((void *)(uintptr_t)fr->a[0], 64)) {
                const DDCAPS *c = (const DDCAPS *)(uintptr_t)fr->a[0];
                _snprintf(more, sizeof more, " caps 0x%lx caps2 0x%lx video memory total %lu free %lu", c->dwCaps, c->dwCaps2, c->dwVidMemTotal, c->dwVidMemFree);
            } else if (s == DirectDraw7_GetDisplayMode) desc_text((const DDSURFACEDESC2 *)(uintptr_t)fr->a[0], more + 1, sizeof more - 1), more[0] = ' ';
        } else if (f == IF_DirectDrawSurface7) {
            if (s == DirectDrawSurface7_GetAttachedSurface) {
                out = (void **)(uintptr_t)fr->a[1];
                if (readable(out, 4)) { hook(*out, IF_DirectDrawSurface7); _snprintf(more, sizeof more, " surface 0x%08lx", (unsigned long)(uintptr_t)*out); }
            } else if (s == DirectDrawSurface7_Lock || s == DirectDrawSurface7_GetSurfaceDesc) {
                const DDSURFACEDESC2 *d = (const DDSURFACEDESC2 *)(uintptr_t)fr->a[s == DirectDrawSurface7_Lock ? 1 : 0];
                if (fr->logged) { more[0] = ' '; desc_text(d, more + 1, sizeof more - 1); }
            } else if (s == DirectDrawSurface7_GetPixelFormat && fr->logged && readable((void *)(uintptr_t)fr->a[0], sizeof(DDPIXELFORMAT))) {
                more[0] = ' '; pf_text((const DDPIXELFORMAT *)(uintptr_t)fr->a[0], more + 1, sizeof more - 1);
            }
        } else if (f == IF_Direct3D7) {
            if (s == Direct3D7_CreateDevice) { out = (void **)(uintptr_t)fr->a[2]; if (readable(out, 4)) hook(*out, IF_Direct3DDevice7); }
            else if (s == Direct3D7_CreateVertexBuffer) { out = (void **)(uintptr_t)fr->a[1]; if (readable(out, 4)) hook(*out, IF_Direct3DVertexBuffer7); }
        } else if (f == IF_Direct3DDevice7) {
            if (s == Direct3DDevice7_GetDirect3D) { out = (void **)(uintptr_t)fr->a[0]; if (readable(out, 4)) hook(*out, IF_Direct3D7); }
            else if (s == Direct3DDevice7_GetRenderTarget) { out = (void **)(uintptr_t)fr->a[0]; if (readable(out, 4)) hook(*out, IF_DirectDrawSurface7); }
            else if (s == Direct3DDevice7_GetCaps && readable((void *)(uintptr_t)fr->a[0], sizeof(D3DDEVICEDESC7))) {
                const D3DDEVICEDESC7 *d = (const D3DDEVICEDESC7 *)(uintptr_t)fr->a[0];
                _snprintf(more, sizeof more, " device caps 0x%lx textures %lux%lu to %lux%lu, stages %u, simultaneous %u, texture caps 0x%lx, raster caps 0x%lx, max aspect %lu",
                          d->dwDevCaps, d->dwMinTextureWidth, d->dwMinTextureHeight, d->dwMaxTextureWidth, d->dwMaxTextureHeight,
                          d->wMaxTextureBlendStages, d->wMaxSimultaneousTextures, d->dpcTriCaps.dwTextureCaps, d->dpcTriCaps.dwRasterCaps, d->dwMaxTextureAspectRatio);
            }
        }
    }
    if (fr->logged && (hr != 0 || more[0])) log_line("    -> 0x%08lx%s", (unsigned long)hr, more);
    return fr->ret;
}

/* ------------------------------------------------------------------------- */
/* Exports                                                                   */
/* ------------------------------------------------------------------------- */

/* Under our own wrapper (as ddrawlog.dll, Debug build, [ddraw] CallLog=1) the wrapper's standard entry
   points lead back here, so its NBA2001_ entry points are used: the same functions without the detour. */
static FARPROC real(const char *name)
{
    char own[64];
    FARPROC p;
    _snprintf(own, sizeof own, "NBA2001_%s", name);
    p = g_real_mod ? GetProcAddress(g_real_mod, own) : NULL;
    if (!p) p = g_real_mod ? GetProcAddress(g_real_mod, name) : NULL;
    if (!p) { log_line("FATAL: the real ddraw has no %s", name); flush(); ExitProcess(2); }
    return p;
}

HRESULT WINAPI DL_DirectDrawCreate(GUID *guid, void **out, IUnknown *outer)
{
    typedef HRESULT (WINAPI *fn_t)(GUID *, void **, IUnknown *);
    char at[96], g[64];
    HRESULT hr;
    where((uint32_t)(uintptr_t)__builtin_return_address(0), at, sizeof at);
    hr = ((fn_t)real("DirectDrawCreate"))(guid, out, outer);
    log_line("DirectDrawCreate(%s) -> 0x%08lx  from %s", guid_text(guid, g, sizeof g), (unsigned long)hr, at);
    if (hr == DD_OK && out) hook(*out, IF_DirectDraw);
    return hr;
}

HRESULT WINAPI DL_DirectDrawCreateEx(GUID *guid, void **out, REFIID iid, IUnknown *outer)
{
    typedef HRESULT (WINAPI *fn_t)(GUID *, void **, REFIID, IUnknown *);
    char at[96], g[64], g2[64];
    HRESULT hr;
    where((uint32_t)(uintptr_t)__builtin_return_address(0), at, sizeof at);
    hr = ((fn_t)real("DirectDrawCreateEx"))(guid, out, iid, outer);
    log_line("DirectDrawCreateEx(%s, %s) -> 0x%08lx  from %s", guid_text(guid, g, sizeof g), guid_text(&iid, g2, sizeof g2), (unsigned long)hr, at);
    if (hr == DD_OK && out) hook(*out, IF_DirectDraw7);
    return hr;
}

typedef struct { LPDDENUMCALLBACKEXA cb; void *ctx; } enum_t;

static BOOL WINAPI enum_cb(GUID *guid, LPSTR desc, LPSTR name, LPVOID ctx, HMONITOR mon)
{
    enum_t *e = (enum_t *)ctx;
    char g[64];
    log_line("  display driver: %s \"%s\" \"%s\" monitor 0x%lx", guid_text(guid, g, sizeof g), desc ? desc : "", name ? name : "", (unsigned long)(uintptr_t)mon);
    return e->cb(guid, desc, name, e->ctx, mon);
}

HRESULT WINAPI DL_DirectDrawEnumerateExA(LPDDENUMCALLBACKEXA cb, LPVOID ctx, DWORD flags)
{
    typedef HRESULT (WINAPI *fn_t)(LPDDENUMCALLBACKEXA, LPVOID, DWORD);
    enum_t e = { cb, ctx };
    char at[96];
    HRESULT hr;
    where((uint32_t)(uintptr_t)__builtin_return_address(0), at, sizeof at);
    log_line("DirectDrawEnumerateExA(flags 0x%lx)  from %s", flags, at);
    hr = ((fn_t)real("DirectDrawEnumerateExA"))(enum_cb, &e, flags);
    log_line("    -> 0x%08lx", (unsigned long)hr);
    return hr;
}

HRESULT WINAPI DL_DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx)
{
    typedef HRESULT (WINAPI *fn_t)(LPDDENUMCALLBACKA, LPVOID);
    log_line("DirectDrawEnumerateA");
    return ((fn_t)real("DirectDrawEnumerateA"))(cb, ctx);
}

HRESULT WINAPI DL_DirectDrawCreateClipper(DWORD flags, void **out, IUnknown *outer)
{
    typedef HRESULT (WINAPI *fn_t)(DWORD, void **, IUnknown *);
    HRESULT hr = ((fn_t)real("DirectDrawCreateClipper"))(flags, out, outer);
    log_line("DirectDrawCreateClipper(0x%lx) -> 0x%08lx", flags, (unsigned long)hr);
    if (hr == DD_OK && out) hook(*out, IF_DirectDrawClipper);
    return hr;
}

/* ------------------------------------------------------------------------- */
/* Start and stop                                                            */
/* ------------------------------------------------------------------------- */

static void summary(void);

static DWORD WINAPI ticker(LPVOID arg)
{
    int k = 0;
    (void)arg;
    while (!g_stop) {
        int f, s, n, any = 0;
        char line[1100];
        Sleep(1000);
        n = _snprintf(line, sizeof line, "TICK frames=%ld", (long)InterlockedExchange(&g_sec_frames, 0));
        for (f = 0; f < DL_IFACES; f++)
            for (s = 3; s < g_if_slots[f]; s++) {
                LONG c = InterlockedExchange(&g_sec[f][s], 0);
                if (c && n > 0 && n < (int)sizeof line - 48) {
                    n += _snprintf(line + n, sizeof line - n, " %s=%ld", g_m_name[f][s], (long)c);
                    any = 1;
                }
            }
        if (any) log_line("%s", line);
        flush();
        if (++k % 10 == 0) summary();      /* the game is often ended by closing its window: keep a summary on disc */
    }
    return 0;
}

static void start(HINSTANCE self)
{
    char dir[MAX_PATH], path[MAX_PATH], realp[MAX_PATH], env[32], *s;
    g_self = self;
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_qpc0);
    InitializeCriticalSection(&g_cs);
    g_tls = TlsAlloc();
    GetModuleFileNameA(NULL, dir, sizeof dir);           /* game folder */
    s = strrchr(dir, '\\');
    if (s) s[1] = 0;
    _snprintf(path, sizeof path, "%slogs", dir);
    CreateDirectoryA(path, NULL);
    _snprintf(path, sizeof path, "%slogs\\ddraw_log.txt", dir);
    g_log = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    _snprintf(g_sum_path, sizeof g_sum_path, "%slogs\\ddraw_log_summary.txt", dir);
    if (GetEnvironmentVariableA("NBA2001_DDRAW_FIRST", env, sizeof env)) g_first = atoi(env);
    if (!GetEnvironmentVariableA("NBA2001_DDRAW_REAL", realp, sizeof realp)) {
        GetSystemDirectoryA(realp, sizeof realp - 16);
        strcat(realp, "\\ddraw.dll");
    }
    log_line("ddraw_log %s (DirectX 7 call log), game folder %s", NBA2001_VERSION_LINE, dir);
    GetModuleFileNameA(self, path, sizeof path);
    log_line("this proxy: %s; command line: %s", path, GetCommandLineA());
    g_real_mod = LoadLibraryA(realp);
    if (!g_real_mod || g_real_mod == self) {
        log_line("FATAL: could not load the real ddraw %s (error %lu)", realp, GetLastError());
        flush();
        MessageBoxA(NULL, "ddraw_log could not load the real ddraw.dll.\nSee logs\\ddraw_log.txt.", "NBA Live 2001 ddraw_log", MB_ICONERROR);
        ExitProcess(2);
    }
    GetModuleFileNameA(g_real_mod, path, sizeof path);
    log_line("real ddraw: %s loaded at 0x%08lx", path, (unsigned long)(uintptr_t)g_real_mod);
    flush();
    g_ticker = CreateThread(NULL, 0, ticker, NULL, 0, NULL);
}

/* the summary goes to logs\ddraw_log_summary.txt, rewritten every ten seconds and at exit */
static HANDLE g_sum = INVALID_HANDLE_VALUE;

static void sum_line(const char *fmt, ...)
{
    char line[400];
    DWORD w;
    int n;
    va_list ap;
    va_start(ap, fmt);
    n = _vsnprintf(line, sizeof line - 3, fmt, ap);
    va_end(ap);
    if (n < 0 || n > (int)sizeof line - 3) n = (int)sizeof line - 3;
    line[n++] = '\r'; line[n++] = '\n';
    if (g_sum != INVALID_HANDLE_VALUE) WriteFile(g_sum, line, (DWORD)n, &w, NULL);
}

static void table(const char *title, seen_t *t, int n, int kind)
{
    int i;
    sum_line("%s (%d):", title, n);
    for (i = 0; i < n; i++) {
        if (kind == 0) sum_line("  state %lu = %lu (0x%lx): %ld times", (unsigned long)t[i].a, (unsigned long)t[i].b, (unsigned long)t[i].b, (long)t[i].count);
        else if (kind == 1) sum_line("  stage %lu state %lu = %lu (0x%lx): %ld times", (unsigned long)t[i].a, (unsigned long)t[i].b, (unsigned long)t[i].c, (unsigned long)t[i].c, (long)t[i].count);
        else sum_line("  %s type %lu FVF 0x%lx flags 0x%lx: %ld times, largest %lu", g_m_name[IF_Direct3DDevice7][t[i].a], (unsigned long)t[i].b,
                      (unsigned long)t[i].c, (unsigned long)t[i].d, (long)t[i].count, (unsigned long)t[i].max);
    }
}

static void summary(void)
{
    static LONG busy;
    int f, s;
    if (InterlockedExchange(&busy, 1)) return;
    g_sum = CreateFileA(g_sum_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    sum_line("ddraw_log summary at %.1f s, frames: %ld", now_ms() / 1000.0, (long)g_frames);
    sum_line("call counts (calls from the game's modules; calls the real ddraw made on its own objects in brackets):");
    for (f = 0; f < DL_IFACES; f++)
        for (s = 0; s < g_if_slots[f]; s++)
            if (g_count[f][s] || g_inner[f][s])
                sum_line("  %s::%s %ld (%ld)", g_if_name[f] + 1, g_m_name[f][s], (long)g_count[f][s], (long)g_inner[f][s]);
    table("render states used", g_rs, g_rs_n, 0);
    table("texture stage states used", g_tss, g_tss_n, 1);
    table("draw call shapes used", g_draw, g_draw_n, 2);
    if (g_sum != INVALID_HANDLE_VALUE) CloseHandle(g_sum);
    g_sum = INVALID_HANDLE_VALUE;
    InterlockedExchange(&busy, 0);
}

static void stop(void)
{
    g_stop = 1;
    summary();
    EnterCriticalSection(&g_cs);
    flush_locked();
    if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log);
    g_log = INVALID_HANDLE_VALUE;
    LeaveCriticalSection(&g_cs);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        start(inst);
    } else if (reason == DLL_PROCESS_DETACH) {
        stop();
    }
    return TRUE;
}

NBA2001_C_END
