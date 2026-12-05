/* ------------------------------------------------------------------------- */
/* Direct3D 11 renderer (stage B)                                            */
/* ------------------------------------------------------------------------- */
/*
 * One render target the size of the game's display holds the frame. Two things draw into it:
 *  - dx7z.dll's triangles (DrawIndexedPrimitive: already transformed and lit, FVF 0x1C4);
 *  - the pixels the game writes itself into the locked back buffer (menus, text, the pause screen).
 *    The back buffer the game sees is plain memory. After each Unlock the pixels that changed since
 *    the last look are laid over the render target (the "2D layer", as 99's menu layer). Before a
 *    Lock that may read, the render target is copied back into that memory if triangles were drawn
 *    since, so the game reads what is on screen.
 * Flip shows the render target. Writes to the primary surface (the movies) are shown directly.
 *
 * Sizes: the game works at its display size (640x480). The window is borderless and covers the
 * desktop ([ddraw] FullScreen=1, the default; 0 keeps a window of the game's size). The picture is
 * 4:3, as tall as the window and centred; the render target is the picture's size, so the triangles
 * are drawn at full resolution. The 2D layer is scaled up to it, and read-backs are scaled down.
 * The mouse position the game reads is mapped from the picture to the game's size (window.inc).
 *
 * Shaders are compiled at start with D3DCompile from d3dcompiler_47.dll (as 99's renderer).
 * Not yet: texture stages above the first, fog, colour keys, mip levels from the game.
 */
#include <d3dcompiler.h>


/* where the picture sits: the game's display, the render target, the window (set by Renderer::layout) */
struct Picture {
    DWORD gw, gh;                  /* the game's display */
    DWORD rw, rh;                  /* render target = the picture */
    DWORD sw, sh;                  /* window and swap chain */
    int px, py, full;              /* where the picture sits in the window */
};
static Picture g_pic;

static const char g_hlsl[] =
"cbuffer C : register(b0) { float4 vp; float4 ops; float4 ops2; float4 tfactor; float4 misc; };\n"
"Texture2D tx : register(t0); SamplerState sm : register(s0);\n"
"struct VI { float4 p : POSITION; float4 d : COLOR0; float4 s : COLOR1; float2 t : TEXCOORD0; };\n"
"struct VO { float4 p : SV_Position; float4 d : COLOR0; float4 s : COLOR1; float2 t : TEXCOORD0; };\n"
"VO vs_game(VI i) { VO o; float w = 1.0 / max(i.p.w, 1e-6);\n"
"  o.p = float4((i.p.x * vp.x - 1.0) * w, (1.0 - i.p.y * vp.y) * w, i.p.z * w, w); o.d = i.d; o.s = i.s; o.t = i.t; return o; }\n"
"float4 arg(float a, float4 tex, float4 dif, float4 spec) {\n"
"  if (a < 1.5) return dif; if (a < 2.5) return tex; if (a < 3.5) return tfactor; return spec; }\n"
"float4 op(float o, float4 a, float4 b) {\n"
"  if (o < 1.5) return b; if (o < 2.5) return a; if (o < 3.5) return b; if (o < 4.5) return a * b;\n"
"  if (o < 5.5) return a * b * 2.0; if (o < 6.5) return a * b * 4.0; if (o < 7.5) return a + b;\n"
"  if (o < 8.5) return a + b - 0.5; if (o < 9.5) return (a + b - 0.5) * 2.0; if (o < 10.5) return a - b;\n"
"  if (o < 11.5) return a + b - a * b; return a * b; }\n"
"float4 ps_game(VO i) : SV_Target {\n"
"  float4 tex = misc.y > 0.5 ? tx.Sample(sm, i.t) : float4(1, 1, 1, 1);\n"
"  float4 c;\n"
"  c.rgb = op(ops.x, arg(ops.y, tex, i.d, i.s), arg(ops.z, tex, i.d, i.s)).rgb;\n"
"  c.a = op(ops.w, arg(ops2.x, tex, i.d, i.s), arg(ops2.y, tex, i.d, i.s)).a;\n"
"  if (misc.x > 0.5) c.rgb += i.s.rgb;\n"
"  float f = ops2.z, r = ops2.w, keep = 1.0;\n"
"  if (f > 0.5) {\n"
"    if (f < 1.5) keep = 0.0; else if (f < 2.5) keep = c.a < r ? 1.0 : 0.0; else if (f < 3.5) keep = c.a == r ? 1.0 : 0.0;\n"
"    else if (f < 4.5) keep = c.a <= r ? 1.0 : 0.0; else if (f < 5.5) keep = c.a > r ? 1.0 : 0.0;\n"
"    else if (f < 6.5) keep = c.a != r ? 1.0 : 0.0; else if (f < 7.5) keep = c.a >= r ? 1.0 : 0.0; }\n"
"  clip(keep - 0.5);\n"
"  return saturate(c); }\n"
"struct QO { float4 p : SV_Position; float2 t : TEXCOORD0; };\n"
"QO vs_quad(uint id : SV_VertexID) { QO o; o.t = float2(id == 1 ? 2.0 : 0.0, id == 2 ? 2.0 : 0.0);\n"
"  o.p = float4(o.t.x * 2.0 - 1.0, 1.0 - o.t.y * 2.0, 0, 1); return o; }\n"
"float4 ps_quad(QO i) : SV_Target { return tx.Sample(sm, i.t); }\n"
/* the 2D layer. The texture holds the game's whole 2D picture, with alpha 1 on the pixels that changed.
   A pixel of the picture is rewritten, whole, when any layer pixel it is mixed from has changed, and it
   gets the smooth mix of all of them. So what the layer has drawn is always the smooth enlargement of the
   game's 2D picture as it is now. (Blending by the smoothed alpha left half-written edges, and a mask of
   the nearest pixel only left stale mixes: both showed as outlines of the mouse pointer where it had been.) */
"float4 ps_layer(QO i) : SV_Target { float4 c = tx.Sample(sm, i.t); clip(c.a - 0.002); return float4(c.rgb, 1.0); }\n";

static void w_hook_mouse(void);

/* The window belongs to the game's message thread, and the renderer is called on another thread that
   holds the game's own lock: changing the window from here would wait on that thread for ever. So the
   window procedure is replaced (no message involved) and the change is posted to it. */
constexpr UINT kMsgLayout = WM_APP + 0x2001;
static WNDPROC g_old_proc;

static LRESULT CALLBACK w_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == kMsgLayout) {
        /* The game makes its window "always on top" (WS_EX_TOPMOST, 0x404FD3), which on a desktop that is not
           switched to another mode keeps it over every other program after Alt+Tab. It is made an ordinary
           window here, and it is only brought to the top while it is the window in front: the game sets its
           display up again a few seconds after losing the front, and must not cover the other program then. */
        HWND fg = GetForegroundWindow();
        int front = !fg || fg == w, top = (GetWindowLongA(w, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        UINT keep = front ? 0 : SWP_NOZORDER | SWP_NOACTIVATE;
        if (top) {
            static LONG said;
            SetWindowPos(w, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (!front) SetWindowPos(w, fg, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);     /* behind the program in front */
            if (!InterlockedExchange(&said, 1)) g_log.line("window: the game's always-on-top style removed");
        }
        if (g_pic.full) {
            SetWindowLongA(w, GWL_STYLE, (LONG)(WS_POPUP | WS_VISIBLE));
            SetWindowPos(w, HWND_TOP, 0, 0, (int)g_pic.sw, (int)g_pic.sh, SWP_FRAMECHANGED | SWP_SHOWWINDOW | keep);
        } else {
            RECT rc = { 0, 0, (LONG)g_pic.sw, (LONG)g_pic.sh };
            AdjustWindowRectEx(&rc, (DWORD)GetWindowLongA(w, GWL_STYLE), FALSE, (DWORD)GetWindowLongA(w, GWL_EXSTYLE));
            SetWindowPos(w, HWND_TOP, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOACTIVATE | keep);
        }
        return 0;
    }
    if (msg == WM_WINDOWPOSCHANGING && lp) {           /* the game asking to be always on top again */
        WINDOWPOS *p = (WINDOWPOS *)lp;
        if (!(p->flags & SWP_NOZORDER) && p->hwndInsertAfter == HWND_TOPMOST) {
            HWND fg = GetForegroundWindow();
            if (!fg || fg == w) p->hwndInsertAfter = HWND_NOTOPMOST; else p->flags |= SWP_NOZORDER;
        }
    }
    if (msg >= WM_MOUSEFIRST && msg <= WM_MBUTTONDBLCLK && g_pic.rw && g_pic.rh) {
        /* the game takes the pointer from these messages, in its own display's coordinates */
        LONG x = ((LONG)(short)LOWORD(lp) - g_pic.px) * (LONG)g_pic.gw / (LONG)g_pic.rw, y = ((LONG)(short)HIWORD(lp) - g_pic.py) * (LONG)g_pic.gh / (LONG)g_pic.rh;
        x = x < 0 ? 0 : x > (LONG)g_pic.gw - 1 ? (LONG)g_pic.gw - 1 : x;
        y = y < 0 ? 0 : y > (LONG)g_pic.gh - 1 ? (LONG)g_pic.gh - 1 : y;
        lp = MAKELPARAM(x, y);
    }
    return CallWindowProcA(g_old_proc, w, msg, wp, lp);
}

namespace {

/*
 * The renderer: one object (g_renderer), all zero until start(). In an unnamed namespace so that its
 * functions stay local to this file, as the functions they were made from did. Its members are
 * public: the DirectDraw and Direct3D 7 methods in ddraw.cpp set the Direct3D 7 state (st_) and read
 * the counters directly, as they did when these were globals.
 */
class Renderer {
public:
    ID3D11Device *dev_;
    ID3D11DeviceContext *ctx_;
    IDXGISwapChain *swap_;
    ID3D11RenderTargetView *swap_v_, *rt_v_, *small_v_;
    ID3D11Texture2D *rt_, *ds_, *layer_, *stage_, *small_;
    ID3D11ShaderResourceView *rt_srv_, *layer_srv_;
    ID3D11DepthStencilView *ds_v_;
    ID3D11VertexShader *vs_game_, *vs_quad_;
    ID3D11PixelShader *ps_game_, *ps_quad_, *ps_layer_, *ps_next_;   /* ps_next_: for the next r_quad only */
    ID3D11InputLayout *il_;
    ID3D11Buffer *vb_, *ib_, *cb_;
    ID3D11BlendState *bs_off_, *bs_alpha_, *bs_game_;
    ID3D11DepthStencilState *dss_off_, *dss_game_;
    ID3D11RasterizerState *rs_, *rs_cw_, *rs_ccw_;
    ID3D11SamplerState *samp_point_, *samp_linear_, *samp_game_;
    DWORD *wide_;              /* a frame's worth of 32-bit pixels for uploads */
    int d3d_failed_, rt_changed_;
    volatile LONG draws_, readbacks_, layer_uploads_, dxt_textures_;

    static constexpr UINT kMaxVerts = 65536, kMaxIndices = kMaxVerts * 6;

    /* Direct3D 7 state as dx7z.dll sets it (render states by number, the first texture stage) */
    struct {
        DWORD rs[256];
        DWORD tss[8][32];
        surf *tex[8];
        int blend_dirty, depth_dirty, samp_dirty;
    } st_;

    ID3DBlob *compile(const char *entry, const char *target)
    {
        typedef HRESULT (WINAPI *compile_t)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
        static compile_t compile;
        ID3DBlob *code = NULL, *err = NULL;
        if (!compile) {
            HMODULE m = LoadLibraryA("d3dcompiler_47.dll");
            if (!m) m = LoadLibraryA("d3dcompiler_43.dll");
            if (m) compile = (compile_t)GetProcAddress(m, "D3DCompile");
            if (!compile) { g_log.line("Direct3D 11: no d3dcompiler_47.dll or d3dcompiler_43.dll"); return NULL; }
        }
        if (FAILED(compile(g_hlsl, sizeof g_hlsl - 1, "ddraw", NULL, NULL, entry, target, 0, 0, &code, &err))) {
            g_log.line("Direct3D 11: shader %s failed: %.300s", entry, err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
            return NULL;
        }
        return code;
    }

    int tex(DWORD w, DWORD h, DXGI_FORMAT fmt, UINT bind, D3D11_USAGE usage, UINT cpu, ID3D11Texture2D **out)
    {
        D3D11_TEXTURE2D_DESC d;
        memset(&d, 0, sizeof d);
        d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = fmt; d.SampleDesc.Count = 1;
        d.Usage = usage; d.BindFlags = bind; d.CPUAccessFlags = cpu;
        return SUCCEEDED(ID3D11Device_CreateTexture2D(dev_, &d, NULL, out));
    }

    void state_defaults(void)
    {
        int i;
        memset(&st_, 0, sizeof st_);
        st_.rs[D3DRENDERSTATE_ZENABLE] = 1; st_.rs[D3DRENDERSTATE_ZWRITEENABLE] = 1; st_.rs[D3DRENDERSTATE_ZFUNC] = D3DCMP_LESSEQUAL;
        st_.rs[D3DRENDERSTATE_SRCBLEND] = D3DBLEND_ONE; st_.rs[D3DRENDERSTATE_DESTBLEND] = D3DBLEND_ZERO;
        st_.rs[D3DRENDERSTATE_ALPHAFUNC] = D3DCMP_ALWAYS; st_.rs[D3DRENDERSTATE_TEXTUREFACTOR] = 0xFFFFFFFF;
        st_.rs[D3DRENDERSTATE_CULLMODE] = D3DCULL_CCW;
        for (i = 0; i < 8; i++) {
            st_.tss[i][D3DTSS_COLOROP] = i ? D3DTOP_DISABLE : D3DTOP_MODULATE; st_.tss[i][D3DTSS_COLORARG1] = D3DTA_TEXTURE; st_.tss[i][D3DTSS_COLORARG2] = D3DTA_CURRENT;
            st_.tss[i][D3DTSS_ALPHAOP] = i ? D3DTOP_DISABLE : D3DTOP_SELECTARG1; st_.tss[i][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE; st_.tss[i][D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
            st_.tss[i][D3DTSS_ADDRESSU] = st_.tss[i][D3DTSS_ADDRESSV] = D3DTADDRESS_WRAP;
            st_.tss[i][D3DTSS_MAGFILTER] = D3DTFG_POINT; st_.tss[i][D3DTSS_MINFILTER] = D3DTFN_POINT;
        }
        st_.blend_dirty = st_.depth_dirty = st_.samp_dirty = 1;
    }

    /* window and picture sizes for a game display of w x h */
    void layout(DWORD w, DWORD h)
    {
        g_pic.gw = w; g_pic.gh = h;
        g_pic.full = (int)g_settings.get_int("FullScreen", 1);
        if (g_pic.full) { g_pic.sw = (DWORD)GetSystemMetrics(SM_CXSCREEN); g_pic.sh = (DWORD)GetSystemMetrics(SM_CYSCREEN); }
        else { g_pic.sw = w; g_pic.sh = h; }
        g_pic.rh = g_pic.sh; g_pic.rw = g_pic.sh * 4 / 3;
        if (g_pic.rw > g_pic.sw) { g_pic.rw = g_pic.sw; g_pic.rh = g_pic.sw * 3 / 4; }
        g_pic.px = (int)(g_pic.sw - g_pic.rw) / 2; g_pic.py = (int)(g_pic.sh - g_pic.rh) / 2;
        if (!g_old_proc) g_old_proc = (WNDPROC)(LONG_PTR)SetWindowLongA(g_disp.wnd, GWL_WNDPROC, (LONG)(LONG_PTR)w_proc);
        PostMessageA(g_disp.wnd, kMsgLayout, 0, 0);
    }

    int start(DWORD w, DWORD h)
    {
        typedef HRESULT (WINAPI *create_t)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
                                           const DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
        static const D3D11_INPUT_ELEMENT_DESC il[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_B8G8R8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR", 1, DXGI_FORMAT_B8G8R8A8_UNORM, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
        DXGI_SWAP_CHAIN_DESC sd;
        D3D_FEATURE_LEVEL fl = (D3D_FEATURE_LEVEL)0;
        D3D11_BUFFER_DESC bd;
        D3D11_BLEND_DESC bl;
        D3D11_DEPTH_STENCIL_DESC ds;
        D3D11_RASTERIZER_DESC rs;
        D3D11_SAMPLER_DESC sm;
        ComRef<ID3D11Texture2D> bb;                /* the swap chain's buffer, released at the end of the scope */
        ID3DBlob *b;
        HMODULE d3d;
        create_t create;
        HRESULT hr;
        int ok = 1;
        if (d3d_failed_ || !g_disp.wnd) return 0;
        if (dev_) return g_pic.gw == w && g_pic.gh == h;       /* one display size per session for now */
        d3d_failed_ = 1;                                /* until everything below has worked */
        layout(w, h);
        d3d = LoadLibraryA("d3d11.dll");
        create = d3d ? (create_t)GetProcAddress(d3d, "D3D11CreateDeviceAndSwapChain") : NULL;
        if (!create) { g_log.line("Direct3D 11: d3d11.dll not available (error %lu)", GetLastError()); return 0; }
        memset(&sd, 0, sizeof sd);
        sd.BufferCount = 1;
        sd.BufferDesc.Width = g_pic.sw; sd.BufferDesc.Height = g_pic.sh;
        sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = g_disp.wnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        hr = create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &sd, &swap_, &dev_, &fl, &ctx_);
        if (FAILED(hr)) { g_log.line("Direct3D 11: device and swap chain failed, 0x%08lx", (unsigned long)hr); dev_ = NULL; return 0; }
        wide_ = (DWORD *)zalloc((size_t)w * h * 4);
        if (FAILED(IDXGISwapChain_GetBuffer(swap_, 0, IID_ID3D11Texture2D, (void **)bb.out()))) return 0;
        ok &= SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)bb.get(), NULL, &swap_v_));
        ok &= tex(g_pic.rw, g_pic.rh, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &rt_);
        /* A 16-bit depth buffer, as the game asks for and was written for. Its player shadows are drawn at one
           fixed depth (65534 of 65535) with "draw where the depth is not equal" and depth writing on, so that each
           pixel of a shadow is darkened once however many of its triangles cover it. That needs the same number
           to come out for every triangle, which 16 bits give and 24 do not (lines all through the shadows). */
        ok &= tex(g_pic.rw, g_pic.rh, DXGI_FORMAT_D16_UNORM, D3D11_BIND_DEPTH_STENCIL, D3D11_USAGE_DEFAULT, 0, &ds_);
        ok &= tex(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0, &small_);
        ok &= tex(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &layer_);
        ok &= tex(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &stage_);
        if (!ok) { g_log.line("Direct3D 11: textures failed"); return 0; }
        ok &= SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)rt_, NULL, &rt_v_));
        ok &= SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)small_, NULL, &small_v_));
        ok &= SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)rt_, NULL, &rt_srv_));
        ok &= SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)layer_, NULL, &layer_srv_));
        ok &= SUCCEEDED(ID3D11Device_CreateDepthStencilView(dev_, (ID3D11Resource *)ds_, NULL, &ds_v_));
        if ((b = compile("vs_game", "vs_4_0")) != NULL) {
            ok &= SUCCEEDED(ID3D11Device_CreateVertexShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs_game_));
            ok &= SUCCEEDED(ID3D11Device_CreateInputLayout(dev_, il, 4, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &il_));
        } else ok = 0;
        if ((b = compile("vs_quad", "vs_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreateVertexShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs_quad_)); else ok = 0;
        if ((b = compile("ps_game", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_game_)); else ok = 0;
        if ((b = compile("ps_quad", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_quad_)); else ok = 0;
        if ((b = compile("ps_layer", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_layer_)); else ok = 0;
        if (!ok) { g_log.line("Direct3D 11: views or shaders failed"); return 0; }
        memset(&bd, 0, sizeof bd);
        bd.Usage = D3D11_USAGE_DYNAMIC; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.ByteWidth = kMaxVerts * 32; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev_, &bd, NULL, &vb_));
        bd.ByteWidth = kMaxIndices * 2; bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev_, &bd, NULL, &ib_));
        bd.ByteWidth = 80; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev_, &bd, NULL, &cb_));
        memset(&bl, 0, sizeof bl);
        bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        ok &= SUCCEEDED(ID3D11Device_CreateBlendState(dev_, &bl, &bs_off_));
        bl.RenderTarget[0].BlendEnable = TRUE;
        bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        ok &= SUCCEEDED(ID3D11Device_CreateBlendState(dev_, &bl, &bs_alpha_));
        memset(&ds, 0, sizeof ds);
        ok &= SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev_, &ds, &dss_off_));
        memset(&rs, 0, sizeof rs);
        rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_NONE; rs.DepthClipEnable = FALSE; rs.ScissorEnable = TRUE;
        ok &= SUCCEEDED(ID3D11Device_CreateRasterizerState(dev_, &rs, &rs_));
        /* The game's cull mode (render state 22): the names on the backs of the jerseys are flat pieces drawn over
           the shirt with nothing but culling to hide them from the front. Clockwise is "front" in Direct3D 11's
           default, so Direct3D 7's CULL_CW (clockwise triangles not drawn) is CULL_FRONT here. */
        rs.CullMode = D3D11_CULL_FRONT;
        ok &= SUCCEEDED(ID3D11Device_CreateRasterizerState(dev_, &rs, &rs_cw_));
        rs.CullMode = D3D11_CULL_BACK;
        ok &= SUCCEEDED(ID3D11Device_CreateRasterizerState(dev_, &rs, &rs_ccw_));
        memset(&sm, 0, sizeof sm);
        sm.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.MaxLOD = D3D11_FLOAT32_MAX;
        ok &= SUCCEEDED(ID3D11Device_CreateSamplerState(dev_, &sm, &samp_point_));
        sm.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        ok &= SUCCEEDED(ID3D11Device_CreateSamplerState(dev_, &sm, &samp_linear_));
        if (!ok) { g_log.line("Direct3D 11: buffers or states failed"); return 0; }
        {
            float black[4] = { 0, 0, 0, 1 };
            ID3D11DeviceContext_ClearRenderTargetView(ctx_, rt_v_, black);
            ID3D11DeviceContext_ClearDepthStencilView(ctx_, ds_v_, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        }
        state_defaults();
        d3d_failed_ = 0;
        w_hook_mouse();
        g_log.line("Direct3D 11: feature level 0x%x; game %lux%lu, %s %lux%lu, picture and render target %lux%lu at (%d,%d)", (unsigned)fl, w, h,
           g_pic.full ? "borderless window over the desktop" : "window", g_pic.sw, g_pic.sh, g_pic.rw, g_pic.rh, g_pic.px, g_pic.py);
        return 1;
    }

    void view(int x, int y, DWORD w, DWORD h)
    {
        D3D11_VIEWPORT v = { (float)x, (float)y, (float)w, (float)h, 0, 1 };
        D3D11_RECT sc = { x, y, x + (LONG)w, y + (LONG)h };
        ID3D11DeviceContext_RSSetViewports(ctx_, 1, &v);
        ID3D11DeviceContext_RSSetScissorRects(ctx_, 1, &sc);
        ID3D11DeviceContext_RSSetState(ctx_, rs_);
    }

    /* The game's Direct3D 7 viewport, in game pixels. Direct3D 7 draws nothing outside it, and the game counts on
       that: the player busts of the line-ups screen are cut off at their panel by it. Zero size means none set. */
    int clip_x_, clip_y_, clip_w_, clip_h_;
    void clip(int x, int y, int w, int h) { clip_x_ = x; clip_y_ = y; clip_w_ = w; clip_h_ = h; }
    void clip_apply(void)
    {
        D3D11_RECT sc;
        if (clip_w_ <= 0 || clip_h_ <= 0 || !g_pic.gw || !g_pic.gh) return;
        sc.left = (LONG)((double)clip_x_ * g_pic.rw / g_pic.gw + 0.5); sc.top = (LONG)((double)clip_y_ * g_pic.rh / g_pic.gh + 0.5);
        sc.right = (LONG)((double)(clip_x_ + clip_w_) * g_pic.rw / g_pic.gw + 0.5); sc.bottom = (LONG)((double)(clip_y_ + clip_h_) * g_pic.rh / g_pic.gh + 0.5);
        ID3D11DeviceContext_RSSetScissorRects(ctx_, 1, &sc);
    }

    /* draw a texture over a rectangle of a target */
    void quad(ID3D11ShaderResourceView *src, ID3D11RenderTargetView *dst, ID3D11BlendState *blend, int x, int y, DWORD w, DWORD h, ID3D11SamplerState *samp)
    {
        ID3D11ShaderResourceView *none = NULL;
        view(x, y, w, h);
        ID3D11DeviceContext_OMSetRenderTargets(ctx_, 1, &dst, NULL);
        ID3D11DeviceContext_OMSetBlendState(ctx_, blend, NULL, 0xFFFFFFFF);
        ID3D11DeviceContext_OMSetDepthStencilState(ctx_, dss_off_, 0);
        ID3D11DeviceContext_IASetInputLayout(ctx_, NULL);
        ID3D11DeviceContext_IASetPrimitiveTopology(ctx_, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(ctx_, vs_quad_, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx_, ps_next_ ? ps_next_ : ps_quad_, NULL, 0);
        ps_next_ = NULL;
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 0, 1, &src);
        ID3D11DeviceContext_PSSetSamplers(ctx_, 0, 1, &samp);
        ID3D11DeviceContext_Draw(ctx_, 3, 0);
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 0, 1, &none);
    }

    /*
     * The screenshot key and the frame rate display, as in the 98 and 99 fixes. Page Down saves the picture
     * as it is shown (without the black bars) to screenshots\ in the game folder, 24-bit BMP. Ctrl+F11 turns
     * a frames-per-second number on and off at the top left. Keys count only while the game's window is in
     * front. [ddraw] ScreenshotKey=1/0, FpsKey=1/0, ShowFps=0/1 (on from the start), MaxFps=60 (0 = no limit; see r_pace).
     */
    ID3D11Texture2D *shot_tex_, *fps_tex_;
    ID3D11ShaderResourceView *fps_srv_;
    int keys_read_, shot_key_, fps_key_, fps_on_, shot_down_, fps_down_, shot_count_;
    DWORD fps_t0_, fps_n_, fps_value_;
    static constexpr int kFpsW = 21, kFpsH = 9;

    void screenshot(void)
    {
        ComRef<ID3D11Texture2D> bb;                /* the swap chain's buffer, released at the end of the scope */
        D3D11_MAPPED_SUBRESOURCE m;
        D3D11_BOX box = { (UINT)g_pic.px, (UINT)g_pic.py, 0, (UINT)g_pic.px + g_pic.rw, (UINT)g_pic.py + g_pic.rh, 1 };
        BITMAPFILEHEADER fh;
        BITMAPINFOHEADER ih;
        SYSTEMTIME t;
        char path[MAX_PATH];
        DWORD row = (g_pic.rw * 3 + 3) & ~3u, x, wr;
        BYTE *line;
        HANDLE f;
        int y;
        if (!shot_tex_ && !tex(g_pic.rw, g_pic.rh, DXGI_FORMAT_B8G8R8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &shot_tex_)) return;
        if (FAILED(IDXGISwapChain_GetBuffer(swap_, 0, IID_ID3D11Texture2D, (void **)bb.out()))) return;
        ID3D11DeviceContext_CopySubresourceRegion(ctx_, (ID3D11Resource *)shot_tex_, 0, 0, 0, 0, (ID3D11Resource *)bb.get(), 0, &box);
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)shot_tex_, 0, D3D11_MAP_READ, 0, &m))) return;
        _snprintf(path, sizeof path, "%sscreenshots", g_dir);
        CreateDirectoryA(path, NULL);
        GetLocalTime(&t);
        _snprintf(path, sizeof path, "%sscreenshots\\nba2001_%04u%02u%02u_%02u%02u%02u_%03d.bmp", g_dir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, ++shot_count_);
        f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        line = (BYTE *)zalloc(row);
        if (f != INVALID_HANDLE_VALUE && line) {
            memset(&fh, 0, sizeof fh); memset(&ih, 0, sizeof ih);
            fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + row * g_pic.rh;
            ih.biSize = sizeof ih; ih.biWidth = (LONG)g_pic.rw; ih.biHeight = (LONG)g_pic.rh; ih.biPlanes = 1; ih.biBitCount = 24; ih.biSizeImage = row * g_pic.rh;
            WriteFile(f, &fh, sizeof fh, &wr, NULL);
            WriteFile(f, &ih, sizeof ih, &wr, NULL);
            for (y = (int)g_pic.rh - 1; y >= 0; y--) {                    /* a BMP runs bottom to top */
                const BYTE *in = (const BYTE *)m.pData + (size_t)y * m.RowPitch;
                for (x = 0; x < g_pic.rw; x++) { line[x * 3] = in[x * 4]; line[x * 3 + 1] = in[x * 4 + 1]; line[x * 3 + 2] = in[x * 4 + 2]; }
                WriteFile(f, line, row, &wr, NULL);
            }
            g_log.line("screenshot: %s (%lux%lu)", path, g_pic.rw, g_pic.rh);
        } else g_log.line("screenshot: could not write %s (error %lu)", path, GetLastError());
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (line) HeapFree(GetProcessHeap(), 0, line);
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)shot_tex_, 0);
    }

    /* the number as 3x5 digits, yellow on black, into a small texture */
    void fps_draw(DWORD v)
    {
        static const WORD font[10] = { 0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF };
        D3D11_MAPPED_SUBRESOURCE m;
        DWORD px[kFpsW * kFpsH];
        int d, x, y, i;
        if (v > 99999) v = 99999;
        for (i = 0; i < kFpsW * kFpsH; i++) px[i] = 0xFF000000u;
        for (d = 4; d >= 0; d--, v /= 10) {
            if (!v && d != 4) break;                                  /* no leading zeros */
            for (y = 0; y < 5; y++)
                for (x = 0; x < 3; x++)
                    if (font[v % 10] >> (14 - (y * 3 + x)) & 1) px[(y + 2) * kFpsW + 1 + d * 4 + x] = 0xFFFFFF00u;
        }
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)fps_tex_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
        for (y = 0; y < kFpsH; y++) memcpy((BYTE *)m.pData + (size_t)y * m.RowPitch, px + y * kFpsW, kFpsW * 4);
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)fps_tex_, 0);
    }

    /* a surface is being freed: nothing here may point at it afterwards */
    void forget(surf *s)
    {
        int i;
        for (i = 0; i < 8; i++) if (st_.tex[i] == s) st_.tex[i] = NULL;
    }

    /* just before a frame is presented: the keys, the screenshot (before the number is drawn), the number */
    void extras(void)
    {
        DWORD now = GetTickCount();
        int front, down;
        if (!keys_read_) {
            keys_read_ = 1;
            shot_key_ = g_settings.get_int("ScreenshotKey", 1);
            fps_key_ = g_settings.get_int("FpsKey", 1);
            fps_on_ = g_settings.get_int("ShowFps", 0);
            fps_t0_ = now;
        }
        front = GetForegroundWindow() == g_disp.wnd;
        down = front && shot_key_ && (GetAsyncKeyState(VK_NEXT) & 0x8000);
        if (down && !shot_down_) screenshot();
        shot_down_ = down;
        down = front && fps_key_ && (GetAsyncKeyState(VK_F11) & 0x8000) && (GetAsyncKeyState(VK_CONTROL) & 0x8000);
        if (down && !fps_down_) { fps_on_ = !fps_on_; g_log.line("frame rate display: %s", fps_on_ ? "on" : "off"); }
        fps_down_ = down;
        {   /* once a minute (every 10 s with [ddraw] TimeLog=1), where things stand */
            static DWORD last, frames0, every;
            if (!last) { last = now; frames0 = (DWORD)g_disp.frames; every = g_settings.get_int("TimeLog", 0) ? 10000 : 60000; }
            if (now - last >= every) {
                char tl[600];
                int i, n = 0;
                tl[0] = 0;
                for (i = 0; every == 10000 && i < T_N; i++) {
                    n += _snprintf(tl + n, sizeof tl - n, "; %s %ld, %.0f ms, max %.1f", g_tm_name[i], g_tm_calls[i], g_tm_ms[i], g_tm_max[i]);
                    g_tm_calls[i] = 0; g_tm_ms[i] = 0; g_tm_max[i] = 0;
                }
                g_log.line("status: %lu frames in the last %lu s, %ld draw calls, %ld read-backs, surfaces made %ld, freed %ld, in use %ld%s",
                   (DWORD)g_disp.frames - frames0, every / 1000, draws_, readbacks_, g_surf_made, g_surf_freed, g_surf_made - g_surf_freed, tl);
                last = now; frames0 = (DWORD)g_disp.frames;
            }
        }
        fps_n_++;
        if (now - fps_t0_ >= 500) {
            fps_value_ = (fps_n_ * 1000 + (now - fps_t0_) / 2) / (now - fps_t0_);
            fps_n_ = 0; fps_t0_ = now;
            if (fps_on_ && fps_tex_) fps_draw(fps_value_);
        }
        if (!fps_on_) return;
        if (!fps_tex_) {
            if (!tex(kFpsW, kFpsH, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, &fps_tex_) ||
                FAILED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)fps_tex_, NULL, &fps_srv_))) { fps_on_ = 0; return; }
            fps_draw(fps_value_);
        }
        {
            DWORD k = g_pic.rh / 240 ? g_pic.rh / 240 : 1;                    /* 2 at 480 lines, 4 at 1080 */
            quad(fps_srv_, swap_v_, bs_off_, g_pic.px + (int)(4 * k), g_pic.py + (int)(4 * k), kFpsW * k, kFpsH * k, samp_point_);
        }
    }

    /* show a picture-sized or game-sized texture in the window, bars black */
    /*
     * Frame rate limit. On the DirectDraw of the game's day Flip waited for the display, so the game never drew
     * more frames than the monitor showed (60 to 85 a second). Our Flip does not wait, and with the device
     * description fault fixed a match runs at over 1,000 frames a second on a PC, which the game was never run
     * at. [ddraw] MaxFps=60 (default) holds each Flip until 1/60 s after the one before; 0 = no limit.
     */
    void pace(void)
    {
        static int fps = -1;
        static LARGE_INTEGER next;
        static HANDLE timer;
        LARGE_INTEGER now;
        LONGLONG period, left;
        if (fps < 0) {
            fps = (int)g_settings.get_int("MaxFps", 60);
            if (fps > 0 && fps < 10) fps = 10;
            if (fps > 0) timer = CreateWaitableTimerExA(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
            g_log.line("frame rate limit: %d a second%s", fps, fps <= 0 ? " (none)" : timer ? "" : " (plain Sleep)");
        }
        if (fps <= 0) return;
        period = g_time.ticks_per_second() / fps;
        QueryPerformanceCounter(&now);
        if (!next.QuadPart || now.QuadPart - next.QuadPart > period * 4) next.QuadPart = now.QuadPart;    /* first frame, or far behind */
        for (;;) {
            QueryPerformanceCounter(&now);
            left = next.QuadPart - now.QuadPart;
            if (left <= 0) break;
            if (left * 1000 > g_time.ticks_per_second() * 2) {                 /* more than 2 ms: sleep most of it */
                LONGLONG ms10 = left * 10000000 / g_time.ticks_per_second() - 10000;      /* 100 ns units, less 1 ms */
                LARGE_INTEGER due; due.QuadPart = -ms10;
                if (timer && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(timer, 100);
                else Sleep(1);
            } else YieldProcessor();
        }
        next.QuadPart += period;
    }

    void to_window(ID3D11ShaderResourceView *src, ID3D11SamplerState *samp)
    {
        float black[4] = { 0, 0, 0, 1 };
        if (g_pic.px || g_pic.py) ID3D11DeviceContext_ClearRenderTargetView(ctx_, swap_v_, black);
        quad(src, swap_v_, bs_off_, g_pic.px, g_pic.py, g_pic.rw, g_pic.rh, samp);
        extras();
        IDXGISwapChain_Present(swap_, 0, 0);
    }

    DWORD widen565(DWORD p)
    {
        DWORD r = p >> 11, g = (p >> 5) & 63, b = p & 31;
        return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
    }

    /* the game wrote to the primary surface (the movies): show it as it is */
    void show_surface(surf *s)
    {
        DWORD x, y;
        if (!s || !s->mem || !start(s->w, s->h)) return;
        for (y = 0; y < s->h; y++) {
            DWORD *out = wide_ + (size_t)y * s->w;
            if (s->bpp == 16) {
                const WORD *in = (const WORD *)(s->mem + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) out[x] = 0xFF000000u | widen565(in[x]);
            } else {
                const DWORD *in = (const DWORD *)(s->mem + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) out[x] = 0xFF000000u | in[x];
            }
        }
        ID3D11DeviceContext_UpdateSubresource(ctx_, (ID3D11Resource *)layer_, 0, NULL, wide_, s->w * 4, 0);
        to_window(layer_srv_, samp_linear_);
        if (InterlockedIncrement(&g_disp.frames) == 1) g_log.line("first frame shown (%lux%lu, %lu bits, written to the primary)", s->w, s->h, s->bpp);
    }

    /* after the game wrote to the back buffer: lay the pixels that changed over the render target */
    void layer_sync(surf *s)
    {
        size_t bytes;
        DWORD x, y, changed = 0;
        if (!s || !s->mem || !start(s->w, s->h)) return;
        bytes = (size_t)s->pitch * s->h;
        if (!s->shadow) {
            s->shadow = (BYTE *)zalloc(bytes + 16);
            if (!s->shadow) return;
            memset(s->shadow, 0xA5, bytes);          /* nothing matches: the first look takes every pixel */
        }
        if (!memcmp(s->mem, s->shadow, bytes)) return;
        for (y = 0; y < s->h; y++) {
            DWORD *out = wide_ + (size_t)y * s->w;
            if (s->bpp == 16) {
                const WORD *in = (const WORD *)(s->mem + (size_t)y * s->pitch), *old = (const WORD *)(s->shadow + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) { DWORD c = widen565(in[x]); if (in[x] != old[x]) { c |= 0xFF000000u; changed++; } out[x] = c; }
            } else {
                const DWORD *in = (const DWORD *)(s->mem + (size_t)y * s->pitch), *old = (const DWORD *)(s->shadow + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) { DWORD c = in[x] & 0xFFFFFFu; if (in[x] != old[x]) { c |= 0xFF000000u; changed++; } out[x] = c; }
            }
        }
        memcpy(s->shadow, s->mem, bytes);
        if (!changed) return;
        ID3D11DeviceContext_UpdateSubresource(ctx_, (ID3D11Resource *)layer_, 0, NULL, wide_, s->w * 4, 0);
        ps_next_ = ps_layer_;
        quad(layer_srv_, rt_v_, bs_off_, 0, 0, g_pic.rw, g_pic.rh, g_pic.rw == g_pic.gw ? samp_point_ : samp_linear_);
        InterlockedIncrement(&layer_uploads_);
    }

    /* before the game reads the back buffer: bring back what the triangles drew since the last look */
    void readback(surf *s)
    {
        D3D11_MAPPED_SUBRESOURCE m;
        DWORD x, y;
        if (!rt_changed_ || !s || !s->mem || !dev_ || s->w != g_pic.gw || s->h != g_pic.gh) return;
        rt_changed_ = 0;
        quad(rt_srv_, small_v_, bs_off_, 0, 0, g_pic.gw, g_pic.gh, samp_linear_);      /* down to the game's size */
        ID3D11DeviceContext_CopyResource(ctx_, (ID3D11Resource *)stage_, (ID3D11Resource *)small_);
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)stage_, 0, D3D11_MAP_READ, 0, &m))) return;
        for (y = 0; y < s->h; y++) {
            const DWORD *in = (const DWORD *)((const BYTE *)m.pData + (size_t)y * m.RowPitch);
            if (s->bpp == 16) {
                WORD *out = (WORD *)(s->mem + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) { DWORD p = in[x]; out[x] = (WORD)(((p >> 19) & 31) << 11 | ((p >> 10) & 63) << 5 | ((p >> 3) & 31)); }
            } else memcpy(s->mem + (size_t)y * s->pitch, in, (size_t)s->w * 4);
        }
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)stage_, 0);
        if (!s->shadow) s->shadow = (BYTE *)zalloc((size_t)s->pitch * s->h + 16);
        if (s->shadow) memcpy(s->shadow, s->mem, (size_t)s->pitch * s->h);
        InterlockedIncrement(&readbacks_);
    }

    /* Flip: show the render target */
    void present(surf *back)
    {
        if (!back || !start(back->w, back->h)) return;
        to_window(rt_srv_, samp_point_);
        if (InterlockedIncrement(&g_disp.frames) == 1) g_log.line("first frame shown (%lux%lu, flipped)", back->w, back->h);
    }

    void clear(surf *back, DWORD flags, D3DCOLOR color, float z)
    {
        if (!back || !start(back->w, back->h)) return;
        if (flags & D3DCLEAR_TARGET) {
            float c[4] = { ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f, (color & 255) / 255.0f, 1.0f };
            ID3D11DeviceContext_ClearRenderTargetView(ctx_, rt_v_, c);
            rt_changed_ = 1;
        }
        if (flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) ID3D11DeviceContext_ClearDepthStencilView(ctx_, ds_v_, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, z, 0);
    }

    /* a texture surface's pixels as a Direct3D 11 texture, made again when the game changed them */
    ID3D11ShaderResourceView *texture(surf *s)
    {
        DWORD x, y, *out;
        const DDPIXELFORMAT *p;
        if (!s || !s->mem || !s->w || !s->h) return NULL;
        if (s->srv && !s->dirty) return s->srv;
        if (!s->tex) {
            DXGI_FORMAT fmt = !s->fourcc ? DXGI_FORMAT_B8G8R8A8_UNORM : s->fourcc == MAKEFOURCC('D', 'X', 'T', '1') ? DXGI_FORMAT_BC1_UNORM : DXGI_FORMAT_BC2_UNORM;
            if (s->fourcc && ((s->w & 3) || (s->h & 3))) return NULL;     /* block-compressed textures come in multiples of four */
            if (!tex(s->w, s->h, fmt, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &s->tex)) return NULL;
            if (FAILED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)s->tex, NULL, &s->srv))) return NULL;
        }
        if (s->fourcc) {                                                  /* DXT1 is BC1, DXT2 and DXT3 are BC2: no conversion */
            ID3D11DeviceContext_UpdateSubresource(ctx_, (ID3D11Resource *)s->tex, 0, NULL, s->mem, ((s->w + 3) / 4) * (s->fourcc == MAKEFOURCC('D', 'X', 'T', '1') ? 8 : 16), 0);
            s->dirty = 0;
            InterlockedIncrement(&dxt_textures_);
            return s->srv;
        }
        out = (DWORD *)HeapAlloc(GetProcessHeap(), 0, (size_t)s->w * s->h * 4);
        if (!out) return NULL;
        p = &s->pf;
        for (y = 0; y < s->h; y++) {
            DWORD *o = out + (size_t)y * s->w;
            if (s->bpp == 32) {
                const DWORD *in = (const DWORD *)(s->mem + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) o[x] = p->dwRGBAlphaBitMask ? in[x] : (in[x] | 0xFF000000u);
            } else if (s->bpp == 16) {
                const WORD *in = (const WORD *)(s->mem + (size_t)y * s->pitch);
                if (p->dwRBitMask == 0xF800) for (x = 0; x < s->w; x++) o[x] = 0xFF000000u | widen565(in[x]);
                else if (p->dwRBitMask == 0x7C00) for (x = 0; x < s->w; x++) {
                    DWORD v = in[x], r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
                    o[x] = ((p->dwRGBAlphaBitMask && !(v & 0x8000)) ? 0 : 0xFF000000u) | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
                } else for (x = 0; x < s->w; x++) {      /* 4444 */
                    DWORD v = in[x], a = v >> 12, r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
                    o[x] = (a * 17) << 24 | (r * 17) << 16 | (g * 17) << 8 | (b * 17);
                }
            } else memset(o, 0xFF, (size_t)s->w * 4);
        }
        ID3D11DeviceContext_UpdateSubresource(ctx_, (ID3D11Resource *)s->tex, 0, NULL, out, s->w * 4, 0);
        HeapFree(GetProcessHeap(), 0, out);
        s->dirty = 0;
        return s->srv;
    }

    void apply_state(void)
    {
        if (st_.blend_dirty) {
            D3D11_BLEND_DESC bl;
            DWORD s = st_.rs[D3DRENDERSTATE_SRCBLEND], d = st_.rs[D3DRENDERSTATE_DESTBLEND];
            if (s < 1 || s > 11) s = D3DBLEND_ONE;
            if (d < 1 || d > 11) d = D3DBLEND_ZERO;
            if (bs_game_) ID3D11BlendState_Release(bs_game_);
            bs_game_ = NULL;
            memset(&bl, 0, sizeof bl);
            bl.RenderTarget[0].BlendEnable = st_.rs[D3DRENDERSTATE_ALPHABLENDENABLE] != 0;
            bl.RenderTarget[0].SrcBlend = (D3D11_BLEND)s; bl.RenderTarget[0].DestBlend = (D3D11_BLEND)d;      /* the two APIs number them alike */
            bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
            bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            ID3D11Device_CreateBlendState(dev_, &bl, &bs_game_);
            st_.blend_dirty = 0;
        }
        if (st_.depth_dirty) {
            D3D11_DEPTH_STENCIL_DESC ds;
            DWORD f = st_.rs[D3DRENDERSTATE_ZFUNC];
            if (dss_game_) ID3D11DepthStencilState_Release(dss_game_);
            dss_game_ = NULL;
            memset(&ds, 0, sizeof ds);
            ds.DepthEnable = st_.rs[D3DRENDERSTATE_ZENABLE] != 0;
            ds.DepthWriteMask = st_.rs[D3DRENDERSTATE_ZWRITEENABLE] ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
            ds.DepthFunc = (D3D11_COMPARISON_FUNC)(f >= 1 && f <= 8 ? f : D3DCMP_LESSEQUAL);                    /* numbered alike too */
            ID3D11Device_CreateDepthStencilState(dev_, &ds, &dss_game_);
            st_.depth_dirty = 0;
        }
        if (st_.samp_dirty) {
            D3D11_SAMPLER_DESC sm;
            DWORD u = st_.tss[0][D3DTSS_ADDRESSU], v = st_.tss[0][D3DTSS_ADDRESSV];
            int mag = st_.tss[0][D3DTSS_MAGFILTER] >= D3DTFG_LINEAR, min = st_.tss[0][D3DTSS_MINFILTER] >= D3DTFN_LINEAR;
            if (samp_game_) ID3D11SamplerState_Release(samp_game_);
            samp_game_ = NULL;
            memset(&sm, 0, sizeof sm);
            sm.Filter = mag && min ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : mag ? D3D11_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT :
                        min ? D3D11_FILTER_MIN_LINEAR_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_POINT;
            sm.AddressU = (D3D11_TEXTURE_ADDRESS_MODE)(u >= 1 && u <= 4 ? u : 1);
            sm.AddressV = (D3D11_TEXTURE_ADDRESS_MODE)(v >= 1 && v <= 4 ? v : 1);
            sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sm.MaxLOD = D3D11_FLOAT32_MAX;
            ID3D11Device_CreateSamplerState(dev_, &sm, &samp_game_);
            st_.samp_dirty = 0;
        }
    }

    void draw(surf *back, const void *verts, DWORD nverts, const WORD *idx, DWORD nidx)
    {
        D3D11_MAPPED_SUBRESOURCE m;
        ID3D11ShaderResourceView *srv, *none = NULL;
        UINT stride = 32, off = 0;
        float c[20];
        DWORD tf = st_.rs[D3DRENDERSTATE_TEXTUREFACTOR];
        if (!back || !start(back->w, back->h) || !nverts || !nidx || nverts > kMaxVerts || nidx > kMaxIndices) return;
        apply_state();
        srv = texture(st_.tex[0]);
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)vb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
        memcpy(m.pData, verts, (size_t)nverts * 32);
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)vb_, 0);
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)ib_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
        memcpy(m.pData, idx, (size_t)nidx * 2);
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)ib_, 0);
        memset(c, 0, sizeof c);
        c[0] = 2.0f / (float)g_pic.gw; c[1] = 2.0f / (float)g_pic.gh;
        c[4] = (float)st_.tss[0][D3DTSS_COLOROP]; c[5] = (float)(st_.tss[0][D3DTSS_COLORARG1] & 15); c[6] = (float)(st_.tss[0][D3DTSS_COLORARG2] & 15);
        c[7] = (float)st_.tss[0][D3DTSS_ALPHAOP];
        c[8] = (float)(st_.tss[0][D3DTSS_ALPHAARG1] & 15); c[9] = (float)(st_.tss[0][D3DTSS_ALPHAARG2] & 15);
        c[10] = st_.rs[D3DRENDERSTATE_ALPHATESTENABLE] ? (float)st_.rs[D3DRENDERSTATE_ALPHAFUNC] : 0.0f;
        c[11] = (float)(st_.rs[D3DRENDERSTATE_ALPHAREF] & 255) / 255.0f;
        c[12] = ((tf >> 16) & 255) / 255.0f; c[13] = ((tf >> 8) & 255) / 255.0f; c[14] = (tf & 255) / 255.0f; c[15] = (tf >> 24) / 255.0f;
        c[16] = st_.rs[D3DRENDERSTATE_SPECULARENABLE] ? 1.0f : 0.0f;
        c[17] = srv ? 1.0f : 0.0f;
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
        memcpy(m.pData, c, sizeof c);
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)cb_, 0);
        view(0, 0, g_pic.rw, g_pic.rh);
        clip_apply();
        { DWORD cull = st_.rs[D3DRENDERSTATE_CULLMODE]; if (cull == D3DCULL_CW) ID3D11DeviceContext_RSSetState(ctx_, rs_cw_); else if (cull == D3DCULL_CCW) ID3D11DeviceContext_RSSetState(ctx_, rs_ccw_); }
        ID3D11DeviceContext_OMSetRenderTargets(ctx_, 1, &rt_v_, ds_v_);
        ID3D11DeviceContext_OMSetBlendState(ctx_, bs_game_, NULL, 0xFFFFFFFF);
        ID3D11DeviceContext_OMSetDepthStencilState(ctx_, dss_game_, 0);
        ID3D11DeviceContext_IASetInputLayout(ctx_, il_);
        ID3D11DeviceContext_IASetPrimitiveTopology(ctx_, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_IASetVertexBuffers(ctx_, 0, 1, &vb_, &stride, &off);
        ID3D11DeviceContext_IASetIndexBuffer(ctx_, ib_, DXGI_FORMAT_R16_UINT, 0);
        ID3D11DeviceContext_VSSetShader(ctx_, vs_game_, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx_, ps_game_, NULL, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(ctx_, 0, 1, &cb_);
        ID3D11DeviceContext_PSSetConstantBuffers(ctx_, 0, 1, &cb_);
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 0, 1, srv ? &srv : &none);
        ID3D11DeviceContext_PSSetSamplers(ctx_, 0, 1, &samp_game_);
        ID3D11DeviceContext_DrawIndexed(ctx_, nidx, 0, 0);
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 0, 1, &none);
        rt_changed_ = 1;
        InterlockedIncrement(&draws_);
    }
};
Renderer g_renderer;

}  /* unnamed namespace */

/* ------------------------------------------------------------------------- */
/* Window: the mouse                                                         */
/* ------------------------------------------------------------------------- */
/*
 * The game takes the pointer from the window's mouse messages (mapped in w_proc) and draws its own
 * arrow, in its display's coordinates (640x480). It also imports GetCursorPos, ScreenToClient and
 * the like; with a larger window those are answered here the same way: the real position inside the picture is mapped to the game's size, and the game's
 * window is treated as sitting at the screen's origin with a client area of the game's size.
 */
static LONG w_clamp(LONG v, LONG hi) { return v < 0 ? 0 : v > hi ? hi : v; }

static BOOL WINAPI w_GetCursorPos(POINT *p)
{
    POINT c;
    if (!p || !GetCursorPos(&c)) return FALSE;
    ScreenToClient(g_disp.wnd, &c);
    p->x = w_clamp((c.x - g_pic.px) * (LONG)g_pic.gw / (LONG)g_pic.rw, (LONG)g_pic.gw - 1);
    p->y = w_clamp((c.y - g_pic.py) * (LONG)g_pic.gh / (LONG)g_pic.rh, (LONG)g_pic.gh - 1);
    return TRUE;
}

static BOOL WINAPI w_SetCursorPos(int x, int y)
{
    POINT c;
    c.x = g_pic.px + x * (LONG)g_pic.rw / (LONG)g_pic.gw; c.y = g_pic.py + y * (LONG)g_pic.rh / (LONG)g_pic.gh;
    ClientToScreen(g_disp.wnd, &c);
    return SetCursorPos(c.x, c.y);
}

static BOOL WINAPI w_ScreenToClient(HWND w, POINT *p) { return w == g_disp.wnd ? TRUE : ScreenToClient(w, p); }
static BOOL WINAPI w_ClientToScreen(HWND w, POINT *p) { return w == g_disp.wnd ? TRUE : ClientToScreen(w, p); }

static BOOL WINAPI w_GetClientRect(HWND w, RECT *r)
{
    if (w != g_disp.wnd || !r) return GetClientRect(w, r);
    r->left = r->top = 0; r->right = (LONG)g_pic.gw; r->bottom = (LONG)g_pic.gh;
    return TRUE;
}

static void w_hook_mouse(void)
{
    HMODULE exe = GetModuleHandleA(NULL);
    ImportTable imports(exe);
    int n = 0;
    n += imports.hook("USER32.dll", "GetCursorPos", (void *)w_GetCursorPos) != NULL;
    n += imports.hook("USER32.dll", "SetCursorPos", (void *)w_SetCursorPos) != NULL;
    n += imports.hook("USER32.dll", "ScreenToClient", (void *)w_ScreenToClient) != NULL;
    n += imports.hook("USER32.dll", "ClientToScreen", (void *)w_ClientToScreen) != NULL;
    n += imports.hook("USER32.dll", "GetClientRect", (void *)w_GetClientRect) != NULL;
    g_log.line("mouse: %d of 5 pointer functions of the exe answered in the game's coordinates", n);
}

