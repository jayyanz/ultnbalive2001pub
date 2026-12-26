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
    DWORD tw, th;                  /* the render target the 3D is drawn into */
    DWORD rw, rh;                  /* render target = the picture */
    DWORD sw, sh;                  /* window and swap chain */
    int px, py, full;              /* where the picture sits in the window */
    UINT dpi;                      /* a window: the display scaling it was sized for */
};
static Picture g_pic;

static const char g_hlsl[] =
"cbuffer C : register(b0) { float4 vp; float4 ops; float4 ops2; float4 tfactor; float4 misc; float4 look; };\n"
"Texture2D tx : register(t0); SamplerState sm : register(s0);\n"
"struct VI { float4 p : POSITION; float4 d : COLOR0; float4 s : COLOR1; float2 t : TEXCOORD0; };\n"
"struct VO { float4 p : SV_Position; float4 d : COLOR0; float4 s : COLOR1; float2 t : TEXCOORD0; };\n"
"VO vs_game(VI i) { VO o; float w = 1.0 / max(i.p.w, 1e-6);\n"
"  o.p = float4(((i.p.x + vp.z) * vp.x - 1.0) * w, (1.0 - i.p.y * vp.y) * w, i.p.z * w, w); o.d = i.d; o.s = i.s; o.t = i.t; return o; }\n"
"float4 arg(float a, float4 tex, float4 dif, float4 spec) {\n"
"  if (a < 1.5) return dif; if (a < 2.5) return tex; if (a < 3.5) return tfactor; return spec; }\n"
"float4 op(float o, float4 a, float4 b) {\n"
"  if (o < 1.5) return b; if (o < 2.5) return a; if (o < 3.5) return b; if (o < 4.5) return a * b;\n"
"  if (o < 5.5) return a * b * 2.0; if (o < 6.5) return a * b * 4.0; if (o < 7.5) return a + b;\n"
"  if (o < 8.5) return a + b - 0.5; if (o < 9.5) return (a + b - 0.5) * 2.0; if (o < 10.5) return a - b;\n"
"  if (o < 11.5) return a + b - a * b; return a * b; }\n"
/* 2D art with Scaling=sharp or integer: each pixel of the art a sharp block, smoothed only over the one screen
   pixel where two of them meet (sampled with a smooth filter at the place this gives). The scale, screen pixels
   to one pixel of the art, is handed in (misc.z: the target's width over the game's). It was first worked out in
   the shader from how the texture place changes from pixel to pixel; along the edges of triangles that goes
   wrong, and the art showed rows of dots where its triangles meet (on a test PC, 6 Dec 2026: faint dotted
   lines across the menus, dashes round the line-up heads). */
"float2 sharp(float2 uv, float scale) { float2 sz; tx.GetDimensions(sz.x, sz.y);\n"
"  float2 t = uv * sz, d = frac(t) - 0.5; float region = 0.5 - 0.5 / max(scale, 1.0);\n"
"  return (floor(t) + (d - clamp(d, -region, region)) * max(scale, 1.0) + 0.5) / sz; }\n"
"float4 game(VO i) {\n"
"  float2 uv = misc.z > 0.5 ? sharp(i.t, misc.z) : i.t;\n"
"  float4 tex = misc.y > 0.5 ? tx.Sample(sm, uv) : float4(1, 1, 1, 1);\n"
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
"  if (vp.w > 0.5) c.a = saturate(c.a * 8.0);      /* Debug, ShadowTest=1: the shadows dark enough to count their layers */\n"
/* [ddraw] Look16 (standard 43): the colour cut to 5, 6 and 5 bits with a Voodoo's 4x4 ordered dither, in steps of the
   game's own pixel (look.y: target pixels to one game pixel), so it looks the same at any resolution */
"  if (look.x > 0.5) { const float bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };\n"
"    int2 q = int2(fmod(floor(i.p.xy / max(look.y, 1.0)), 4.0)); float d = (bayer[q.y * 4 + q.x] + 0.5) / 16.0;\n"
"    float3 n = float3(31.0, 63.0, 31.0); c.rgb = floor(saturate(c.rgb) * n + d) / n; }\n"
"  return saturate(c); }\n"
"float4 ps_game(VO i) : SV_Target { return game(i); }\n"
/* DepthBits=32: a draw whose corners all have one depth gets exactly that depth at every pixel (the shadows
   count on "not equal" failing the second time; interpolation would be a step off here and there) */
"struct PZ { float4 c : SV_Target; float d : SV_Depth; };\n"
"PZ ps_game_z(VO i) { PZ o; o.c = game(i); o.d = misc.w; return o; }\n"
"struct QO { float4 p : SV_Position; float2 t : TEXCOORD0; };\n"
"QO vs_quad(uint id : SV_VertexID) { QO o; o.t = float2(id == 1 ? 2.0 : 0.0, id == 2 ? 2.0 : 0.0);\n"
"  o.p = float4(o.t.x * 2.0 - 1.0, 1.0 - o.t.y * 2.0, 0, 1); return o; }\n"
"float4 ps_quad(QO i) : SV_Target { return tx.Sample(sm, i.t); }\n"
/* the PS2 movies: Y in tx (t0), Cb and Cr at t3 and t4; BT.601, limited range (16-235, 16-240) */
"Texture2D tcb : register(t3); Texture2D tcr : register(t4);\n"
"float4 ps_yuv(QO i) : SV_Target {\n"
"  float y = (tx.Sample(sm, i.t).r * 255.0 - 16.0) / 219.0;\n"
"  float cb = (tcb.Sample(sm, i.t).r * 255.0 - 128.0) / 224.0, cr = (tcr.Sample(sm, i.t).r * 255.0 - 128.0) / 224.0;\n"
"  return float4(saturate(float3(y + 1.402 * cr, y - 0.344136 * cb - 0.714136 * cr, y + 1.772 * cb)), 1.0); }\n"
"float4 ps_opaque(QO i) : SV_Target { return float4(tx.Sample(sm, i.t).rgb, 1.0); }\n"
/* The three passes on the finished 3D of a match, before the game's overlays are drawn over it (post()).
   misc.xy = one pixel of the target; ops.x = sharpening 0..1; ops.y = 1 for debanding. */
/* Edge smoothing of our own, after the published idea of FXAA (Lottes): where brightness steps between
   neighbours, blend along the edge; flat areas and fine texture are left. */
"float luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }\n"
"float4 ps_edge(QO i) : SV_Target { float2 px = misc.xy; float3 m = tx.Sample(sm, i.t).rgb;\n"
"  float lm = luma(m), ln = luma(tx.Sample(sm, i.t + float2(0, -px.y)).rgb), ls = luma(tx.Sample(sm, i.t + float2(0, px.y)).rgb);\n"
"  float lw = luma(tx.Sample(sm, i.t + float2(-px.x, 0)).rgb), le = luma(tx.Sample(sm, i.t + float2(px.x, 0)).rgb);\n"
"  float lo = min(lm, min(min(ln, ls), min(lw, le))), hi = max(lm, max(max(ln, ls), max(lw, le))), range = hi - lo;\n"
"  if (range < max(0.0312, hi * 0.125)) return float4(m, 1.0);\n"
"  float2 dir = abs(ln - ls) > abs(lw - le) ? float2(1.0, 0.0) : float2(0.0, 1.0);   /* along the edge */\n"
"  float3 a = 0.5 * (tx.Sample(sm, i.t + dir * px * 0.5).rgb + tx.Sample(sm, i.t - dir * px * 0.5).rgb);\n"
"  float3 b = 0.5 * a + 0.25 * (tx.Sample(sm, i.t + dir * px * 1.5).rgb + tx.Sample(sm, i.t - dir * px * 1.5).rgb);\n"
"  float lb = luma(b); return float4(lb < lo || lb > hi ? a : b, 1.0); }\n"
/* Sharpening: contrast-adaptive, after AMD FidelityFX CAS (MIT licence): each pixel is pushed away from the
   mean of its four neighbours, less where the neighbourhood already has contrast, never past its range.
   Debanding: a little noise below one step of 8 bits, which breaks up the bands of 16-bit textures and fog. */
/* [ddraw] Look16=v2 or v3 (standard 43): the Voodoo 2's and 3's output filter. As the frame went out, each pixel was
   averaged with its neighbours (4x1 along the line on a Voodoo 2, 2x2 on a Voodoo 3) where they differ by little, which
   took the dither away and left edges sharp. In steps of the game's pixels (look.y); look.z 2 = 4x1, 3 = 2x2. */
"float4 ps_vfilter(QO i) : SV_Target { float2 g = misc.xy * max(look.y, 1.0); float3 c0 = tx.Sample(sm, i.t).rgb, s = c0, t; float n = 1.0;\n"
"  float2 o[3]; if (look.z < 2.5) { o[0] = float2(-g.x, 0); o[1] = float2(g.x, 0); o[2] = float2(2.0 * g.x, 0); } else { o[0] = float2(g.x, 0); o[1] = float2(0, g.y); o[2] = g; }\n"
"  for (int k = 0; k < 3; k++) { t = tx.Sample(sm, i.t + o[k]).rgb; if (all(abs(t - c0) < 0.07)) { s += t; n += 1.0; } }\n"
"  return float4(s / n, 1.0); }\n"
"float4 ps_sharp(QO i) : SV_Target { float2 px = misc.xy; float3 e = tx.Sample(sm, i.t).rgb;\n"
"  float3 b = tx.Sample(sm, i.t + float2(0, -px.y)).rgb, d = tx.Sample(sm, i.t + float2(-px.x, 0)).rgb;\n"
"  float3 f = tx.Sample(sm, i.t + float2(px.x, 0)).rgb, h = tx.Sample(sm, i.t + float2(0, px.y)).rgb;\n"
"  if (ops.x > 0.0) { float3 mn = min(e, min(min(b, d), min(f, h))), mx = max(e, max(max(b, d), max(f, h)));\n"
"    float3 amp = sqrt(saturate(min(mn, 1.0 - mx) / max(mx, 1e-4)));\n"
"    float3 w = amp * (-1.0 / lerp(8.0, 5.0, ops.x));\n"
"    e = saturate((e + (b + d + f + h) * w) / (1.0 + 4.0 * w)); }\n"
"  if (ops.y > 0.0) { float n = frac(sin(dot(i.p.xy + misc.zw, float2(12.9898, 78.233))) * 43758.5453);\n"
"    float n2 = frac(sin(dot(i.p.xy + misc.zw, float2(39.3468, 11.135))) * 24634.6345); e += (n + n2 - 1.0) / 255.0; }\n"
"  return float4(e, 1.0); }\n"
/*
 * CRT filter ([ddraw] CRT=off|auto|sharp|soft, off by default), as in ultnbalive98 0.7.2. HLSL ports of two
 * DOSBox Staging shaders (resources/shaders/crt/):
 *   crt-hyllian.glsl: SPDX-FileCopyrightText 2020-2026 The DOSBox Staging Team,
 *     2021-2020 Hyllian <sergiogdb@gmail.com>, 2020-2020 Tyrells. SPDX-License-Identifier: MIT.
 *     Hyllian's CRT shader, ported from Libretro's crt-hyllian.glslp by Tyrells. Its mask_weights()
 *     is by hunterk (public domain).
 *   vga-1080p.glsl: SPDX-FileCopyrightText 2020-2026 The DOSBox Staging Team. SPDX-License-Identifier: MIT.
 * The MIT licence text is in third_party/CRT-SHADERS-LICENSE.txt and ships with every release.
 * Changes for this port: GLSL to HLSL (shader model 4), parameters fixed per preset and passed in the
 * constant buffer (ops = beam profile, ops2 = p0, tfactor = layout, output start x, y, source width), only
 * the phosphor layouts 0 to 2 kept, negative values clamped before pow().
 * Input is the picture reduced to the CRT's lines (ps_crt_down; CRTResolution): 4:3, or as wide as a wide match.
 * misc.x (ours): how far down a line to read, so that at two screen lines a CRT line one is bright and one dark.
 * misc.w = 1 (ours): fewer than two screen lines a CRT line, too few to show the dark gaps; only the mask is drawn.
 */
"Texture2D ramp : register(t1); SamplerState rs : register(s1);\n"
"float3 ramped(float3 c) { float2 k = float2(255.0 / 256.0, 0.5 / 256.0);\n"
"  return float3(ramp.Sample(rs, float2(c.r * k.x + k.y, 0.5)).r, ramp.Sample(rs, float2(c.g * k.x + k.y, 0.5)).g, ramp.Sample(rs, float2(c.b * k.x + k.y, 0.5)).b); }\n"
/* down to the CRT's lines (misc.y; misc.z x misc.z smooth taps a pixel); misc.x = 1: through the game's gamma ramp here */
"float4 ps_crt_down(QO i) : SV_Target {\n"
"  float2 px = float2(1.0 / tfactor.w, 1.0 / misc.y); float n = misc.z; float3 c = 0;\n"
"  for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) if (x < (int)n && y < (int)n)\n"
"    c += tx.SampleLevel(sm, i.t + px * ((float2(x, y) + 0.5) / n - 0.5), 0).rgb;\n"
"  c = saturate(c / (n * n)); if (misc.x > 0.5) c = ramped(c);\n"
"  return float4(c, 1); }\n"
"float gmod(float x, float y) { return x - y * floor(x / y); }\n"
"float3 mask_weights(float2 coord, float mask_intensity, int layout) {\n"
"  float on = 1.0, off = 1.0 - mask_intensity;\n"
"  float3 green = float3(off, on, off), magenta = float3(on, off, on);\n"
"  float3 aperture = lerp(magenta, green, floor(gmod(coord.x, 2.0)));\n"
"  if (layout == 1) return aperture;\n"
"  if (layout == 2) return lerp(aperture, lerp(green, magenta, floor(gmod(coord.x, 2.0))), floor(gmod(coord.y, 2.0)));\n"
"  return float3(1, 1, 1);\n"
"}\n"
"#define TS float2(tfactor.w, misc.y)\n"
"float4 gin(float4 c, float g) { return pow(max(c, 0.0), g); }\n"
"float4 ps_crt_hyllian(QO i) : SV_Target {\n"
"  float4 profile = ops;\n"
"  float bf = 0.0, cf = ops2.x > 0.5 ? 0.5 : 0.0;\n"
"  float4 r0 = float4((-bf - 6.0*cf)/6.0, (3.0*bf + 12.0*cf)/6.0, (-3.0*bf - 6.0*cf)/6.0, bf/6.0);\n"
"  float4 r1 = float4((12.0 - 9.0*bf - 6.0*cf)/6.0, (-18.0 + 12.0*bf + 6.0*cf)/6.0, 0.0, (6.0 - 2.0*bf)/6.0);\n"
"  float4 r2 = float4(-(12.0 - 9.0*bf - 6.0*cf)/6.0, (18.0 - 15.0*bf - 12.0*cf)/6.0, (3.0*bf + 6.0*cf)/6.0, bf/6.0);\n"
"  float4 r3 = float4((bf + 6.0*cf)/6.0, -cf, 0.0, 0.0);\n"
"  float2 dx = float2(1.0 / TS.x, 0.0), dy = float2(0.0, 1.0 / TS.y);\n"
"  float2 pc = i.t * TS + float2(-0.5, misc.x - 0.5);\n"
"  float2 tc = (floor(pc) + float2(0.5, 0.5)) / TS;\n"
"  float2 fp = frac(pc);\n"
"  float g = ops2.z;\n"
"  float4 c00 = gin(tx.SampleLevel(sm, tc - dx, 0), g),       c01 = gin(tx.SampleLevel(sm, tc, 0), g);\n"
"  float4 c02 = gin(tx.SampleLevel(sm, tc + dx, 0), g),       c03 = gin(tx.SampleLevel(sm, tc + 2.0 * dx, 0), g);\n"
"  float4 c10 = gin(tx.SampleLevel(sm, tc - dx + dy, 0), g),  c11 = gin(tx.SampleLevel(sm, tc + dy, 0), g);\n"
"  float4 c12 = gin(tx.SampleLevel(sm, tc + dx + dy, 0), g),  c13 = gin(tx.SampleLevel(sm, tc + 2.0 * dx + dy, 0), g);\n"
"  float4 v = float4(fp.x * fp.x * fp.x, fp.x * fp.x, fp.x, 1.0);\n"
"  float4 w = float4(dot(v, r0), dot(v, r1), dot(v, r2), dot(v, r3));\n"
"  float4 color0 = c00 * w.x + c01 * w.y + c02 * w.z + c03 * w.w;\n"
"  float4 color1 = c10 * w.x + c11 * w.y + c12 * w.z + c13 * w.w;\n"
"  float4 aux = color0;\n"
"  color0 = clamp(color0, min(c01, c02), max(c01, c02));\n"
"  color0 = lerp(aux, color0, step(0.0, (c00 - c01) * (c02 - c03)));\n"
"  aux = color1;\n"
"  color1 = clamp(color1, min(c11, c12), max(c11, c12));\n"
"  color1 = lerp(aux, color1, step(0.0, (c10 - c11) * (c12 - c13)));\n"
"  float pos0 = fp.y, pos1 = 1.0 - fp.y;\n"
"  float4 lum0 = lerp(profile.yyyy, profile.zzzz, color0);\n"
"  float4 lum1 = lerp(profile.yyyy, profile.zzzz, color1);\n"
"  float4 d0 = 4.0 * profile.x * pos0 / (lum0 + 0.0000001);\n"
"  float4 d1 = 4.0 * profile.x * pos1 / (lum1 + 0.0000001);\n"
"  d0 = exp(-d0 * d0); d1 = exp(-d1 * d1);\n"
"  float4 c = misc.w > 0.5 ? 1.35 * lerp(color0, color1, pos0) : profile.w * (color0 * d0 + color1 * d1);\n"
"  c.rgb *= mask_weights(i.p.xy - tfactor.yz, ops2.y, (int)tfactor.x);\n"
"  c = saturate(pow(max(c, 0.0), 1.0 / ops2.w));\n"
"  return float4(c.rgb, 1.0);\n"
"}\n"
"float weight(float w) { w = min(w, 1.0); w = 1.0 - w * w; return w * w; }\n"
"float4 vtex(float2 uv) { return pow(max(tx.SampleLevel(sm, uv, 0), 0.0), 2.4); }\n"
"float4 ps_crt_vga(QO i) : SV_Target {\n"
"  float2 onex = float2(1.0 / TS.x, 0.0), oney = float2(0.0, 1.0 / TS.y);\n"
"  float2 coords = i.t * TS;\n"
"  float2 pcen = floor(coords) + float2(0.5, 0.5);\n"
"  float2 tco = pcen / TS;\n"
"  float4 c = vtex(tco);\n"
"  float dx = coords.x - pcen.x;\n"
"  float h00 = weight(dx / 0.85);\n"
"  c *= h00;\n"
"  float2 co01; if (dx > 0.0) { co01 = onex; dx = 1.0 - dx; } else { co01 = -onex; dx = 1.0 + dx; }\n"
"  float4 nb = vtex(tco + co01);\n"
"  float h01 = weight(dx / 0.85);\n"
"  c = c + nb * h01;\n"
"  float dy = coords.y - pcen.y;\n"
"  float v00 = weight(dy / 0.80);\n"
"  c *= v00;\n"
"  float2 co10; if (dy > 0.0) { co10 = oney; dy = 1.0 - dy; } else { co10 = -oney; dy = 1.0 + dy; }\n"
"  nb = vtex(tco + co10);\n"
"  float v10 = weight(dy / 0.80);\n"
"  c = c + nb * (v10 * h00);\n"
"  nb = vtex(tco + co01 + co10);\n"
"  c = c + nb * (v10 * h01);\n"
"  float2 mc = i.p.xy - tfactor.yz;\n"
"  float lum = dot(float3(0.2126, 0.7152, 0.0722), c.rgb);\n"
"  float eo = floor(gmod(mc.y, 2.0));\n"
"  float dim = lerp(1.0 - 0.85, 1.0 - 0.80, lum);\n"
"  c.rgb *= saturate(eo + dim);\n"
"  c.rgb *= lerp(4.80, 1.40, eo);\n"
"  float sat = lerp(1.2, 1.03, eo);\n"
"  float l = length(c);\n"
"  c.r = pow(c.r + 1e-7, sat); c.g = pow(c.g + 1e-7, sat); c.b = pow(c.b + 1e-7, sat);\n"
"  c = normalize(c) * l;\n"
"  c.rgb *= mask_weights(mc, 0.10, 2);\n"
"  c = pow(max(c, 0.0), 1.0 / 2.62);\n"
"  return saturate(float4(c.rgb, 1.0));\n"
"}\n"
/* the picture through the game's gamma ramp (256 entries, red, green and blue each looked up by its own level) */
"float4 ps_gamma(QO i) : SV_Target { float4 c = saturate(tx.Sample(sm, i.t)); float2 k = float2(255.0 / 256.0, 0.5 / 256.0);\n"
"  return float4(ramp.Sample(rs, float2(c.r * k.x + k.y, 0.5)).r, ramp.Sample(rs, float2(c.g * k.x + k.y, 0.5)).g,\n"
"                ramp.Sample(rs, float2(c.b * k.x + k.y, 0.5)).b, 1.0); }\n"
/* the 2D layer. The texture holds the game's whole 2D picture, with alpha 1 on the pixels that changed.
   A pixel of the picture is rewritten, whole, when any layer pixel it is mixed from has changed, and it
   gets the smooth mix of all of them. So what the layer has drawn is always the smooth enlargement of the
   game's 2D picture as it is now. (Blending by the smoothed alpha left half-written edges, and a mask of
   the nearest pixel only left stale mixes: both showed as outlines of the mouse pointer where it had been.) */
/* the picture brought down to the game's size for it to read (readback). Alpha's lowest bit: the picture's
   pixels under this game pixel are not all one colour (up to 8x8 looked at). */
"float4 ps_down(QO i) : SV_Target { float4 c = tx.Sample(sm, i.t); int2 g = int2(i.p.xy);\n"
"  int2 a = int2(floor(g * misc.xy)), b = int2(ceil((g + 1) * misc.xy)); float3 lo = 1.0, hi = 0.0;\n"
"  for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { int2 q = a + int2(x, y);\n"
"    if (q.x < b.x && q.y < b.y) { float3 v = tx.Load(int3(q, 0)).rgb; lo = min(lo, v); hi = max(hi, v); } }\n"
"  float f = any(hi - lo > 0.6 / 255.0) ? 1.0 : 0.0, al = floor(saturate(c.a) * 255.0 + 0.5);\n"
"  return float4(c.rgb, (al - fmod(al, 2.0) + f) / 255.0); }\n"
"float4 ps_layer(QO i) : SV_Target { float4 c = tx.Sample(sm, i.t); clip(c.a - 0.002); return float4(c.rgb, 1.0); }\n"
"float4 ps_layer_sharp(QO i) : SV_Target { float4 c = tx.Sample(sm, sharp(i.t, misc.z)); clip(c.a - 0.002); return float4(c.rgb, 1.0); }\n";

static void w_hook_mouse(void);

/* The window belongs to the game's message thread, and the renderer is called on another thread that
   holds the game's own lock: changing the window from here would wait on that thread for ever. So the
   window procedure is replaced (no message involved) and the change is posted to it. */
constexpr UINT kMsgLayout = WM_APP + 0x2001;
static WNDPROC g_old_proc;
static int g_win_placed, g_win_cx, g_win_cy;      /* FullScreen=0: the middle of the window, on the screen */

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
            /* A window (FullScreen=0) has a title bar, so it can be moved (the game's own window has none, and
               its menus need the clicks inside it). It starts in the middle of the screen; when the game's display
               changes size (menus, match) it keeps its middle where the player left it (6 Dec 2026). */
            const DWORD style = WS_CAPTION | WS_VISIBLE;
            RECT rc = { 0, 0, (LONG)g_pic.sw, (LONG)g_pic.sh }, cr = { 0, 0, 0, 0 };
            POINT o = { 0, 0 };
            int cx = GetSystemMetrics(SM_CXSCREEN) / 2, cy = GetSystemMetrics(SM_CYSCREEN) / 2, x, y, ww, wh;
            int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
            int vr = vx + GetSystemMetrics(SM_CXVIRTUALSCREEN), vb = vy + GetSystemMetrics(SM_CYVIRTUALSCREEN);
            (void)o; (void)cr;
            if (g_win_placed) { cx = g_win_cx; cy = g_win_cy; } else { g_win_cx = cx; g_win_cy = cy; g_win_placed = 1; }
            if ((DWORD)GetWindowLongA(w, GWL_STYLE) != style) SetWindowLongA(w, GWL_STYLE, (LONG)style);
            AdjustWindowRectEx(&rc, style, FALSE, (DWORD)GetWindowLongA(w, GWL_EXSTYLE));
            ww = rc.right - rc.left; wh = rc.bottom - rc.top;
            x = cx - (int)g_pic.sw / 2 + rc.left; y = cy - (int)g_pic.sh / 2 + rc.top;
            if (x + ww > vr) x = vr - ww;
            if (y + wh > vb) y = vb - wh;
            if (x < vx) x = vx;
            if (y < vy) y = vy;                         /* the title bar stays in reach */
            SetWindowPos(w, HWND_TOP, x, y, ww, wh, SWP_FRAMECHANGED | SWP_NOACTIVATE | keep);
        }
        return 0;
    }
    if (!g_pic.full && g_pic.sw && ((msg >= WM_NCCALCSIZE && msg <= WM_NCACTIVATE) || (msg >= WM_NCMOUSEMOVE && msg <= WM_NCLBUTTONUP) ||
                                    (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_MOVE))) {
        /* The window's title bar (FullScreen=0) is Windows' business, not the game's: drawing it, and moving the
           window by it. DefWindowProcA is found by name, so the import table stays as it was. */
        typedef LRESULT (WINAPI *def_t)(HWND, UINT, WPARAM, LPARAM);
        static def_t def;
        if (!def) { HMODULE u = LoadLibraryA("user32.dll"); def = u ? (def_t)(void *)GetProcAddress(u, "DefWindowProcA") : NULL; }
        if (def) return def(w, msg, wp, lp);
    }
    /* Alt+Enter (standard 2): full screen and a window, kept in ultnbalive2001.ini; the picture is made again at once.
       Either Alt: the right one is AltGr on some keyboard layouts, which Windows sends as Ctrl+Alt, so Enter comes as
       WM_KEYDOWN, not WM_SYSKEYDOWN (only the left Alt worked on a test PC, 9 Dec 2026). */
    int alt_enter = ((msg == WM_SYSKEYDOWN || msg == WM_SYSCHAR) && (lp & (1 << 29))) ||
                    ((msg == WM_KEYDOWN || msg == WM_CHAR) && (GetKeyState(VK_RMENU) & 0x8000));
    if (alt_enter && (wp == VK_RETURN || wp == '\r')) {
        if ((msg == WM_SYSKEYDOWN || msg == WM_KEYDOWN) && !(lp & (1 << 30)) && g_core && g_core->size >= sizeof(CoreLink)) {
            IniSection ini;
            const char *to = g_pic.full ? "0" : "1";
            ini.init(g_dir, "ddraw");
            bool kept = ini.set("FullScreen", to);
            g_log.line("Alt+Enter: %s%s", g_pic.full ? "a window" : "full screen", kept ? "" : " (could NOT be saved)");
            InterlockedIncrement(&g_core->settings_count);         /* read again at the next frame (crt_check) */
        }
        return 0;
    }
    /* Closing (Release 6): the game swallows Alt+F4 and does nothing on WM_CLOSE. The core takes it from here. */
    if (g_core && g_core->size >= sizeof(CoreLink) && g_core->closed) {
        if (msg == WM_SYSKEYDOWN && wp == VK_F4) { PostMessageA(w, WM_CLOSE, 0, 0); return 0; }
        if (msg == WM_CLOSE) { g_core->closed(); return 0; }
    }
    if (msg == WM_EXITSIZEMOVE && !g_pic.full) {       /* where the player put it: its middle is kept from here on */
        static LONG said;
        POINT o = { 0, 0 };
        RECT cr = { 0, 0, 0, 0 };
        if (ClientToScreen(w, &o) && GetClientRect(w, &cr) && cr.right > 0) { g_win_cx = o.x + cr.right / 2; g_win_cy = o.y + cr.bottom / 2; }
        if (!InterlockedExchange(&said, 1)) g_log.line("window: moved by its title bar");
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
    ID3D11Texture2D *rt_, *rt_res_, *ds_, *layer_, *stage_, *small_;       /* rt_res_: the multisampled target resolved (Msaa) */
    int scale_ = -1, msaa_ = 1, rt_ms_dirty_;
    int mipmaps_ = -1, trilinear_ = -1, aniso_ = 0;
    UINT samples_;                 /* sample count for the next tex() */
    ID3D11ShaderResourceView *rt_srv_, *layer_srv_;
    ID3D11DepthStencilView *ds_v_;
    ID3D11VertexShader *vs_game_, *vs_quad_;
    ID3D11PixelShader *ps_game_, *ps_game_z_, *ps_opaque_, *ps_quad_, *ps_layer_, *ps_next_;   /* ps_next_: for the next r_quad only */
    ID3D11PixelShader *ps_crt_down_, *ps_crt_hyllian_, *ps_crt_vga_;
    ID3D11Texture2D *crt_tex_;
    ID3D11RenderTargetView *crt_v_;
    ID3D11ShaderResourceView *crt_srv_;
    DWORD crt_w_, crt_h_ = 480;                /* the CRT's picture */
    float crt_shift_ = 0.0f;                   /* how far down a CRT line the picture is read, in lines (960p) */
    int crt_res_ = 480, crt_match_ = -1;       /* [ddraw] CRTResolution, the level's lines; the match or the menus, when the picture was laid out */
    DWORD crt_room_ = 0;                       /* the height the CRT's picture was fitted to, and how */
    CrtFit fit_ = {};
    LONG settings_seen_ = 0;                   /* CoreLink::settings_count when the settings were last read */
    int crt_ = -1, crt_vga_, crt_said_;        /* [ddraw] CRT: 0 off, 1 standard, 2 sharp, 3 soft; standard at two lines a game line */
    ID3D11PixelShader *ps_gamma_, *ps_edge_, *ps_sharp_, *ps_layer_sharp_, *ps_down_, *ps_vfilter_ = NULL;
    ID3D11Texture2D *vf_tex_ = NULL;
    ID3D11RenderTargetView *vf_v_ = NULL;
    ID3D11ShaderResourceView *vf_srv_ = NULL;
    DWORD *edge_idx_, edge_n_, edge_cap_; LONG edge_total_; int edges_ = -1;      /* see readback */
    ID3D11Texture2D *post_[2];                 /* two pictures of the target's size for the passes on the 3D */
    ID3D11RenderTargetView *post_v_[2];
    ID3D11ShaderResourceView *post_srv_[2];
    int sharpen_ = -1, edge_aa_ = 0, deband_ = 0, post_done_, post_off_, post_said_;   /* [ddraw] Sharpen, Fxaa, Deband; done for this frame */
    DWORD post_frames_;
    volatile LONG flat_draws_, post_runs_;
    ID3D11Texture2D *ramp_tex_;
    ID3D11ShaderResourceView *ramp_srv_;
    WORD ramp_mid_;
    WORD ramp_[3][256];            /* the gamma ramp the game last set (identity until it does) */
    int ramp_on_, ramp_dirty_;     /* the ramp is not the identity; the texture is behind the table */
    ID3D11InputLayout *il_;
    ID3D11Buffer *vb_, *ib_, *cb_;
    UINT vb_at_ = 0xFFFFFFFFu, ib_at_ = 0xFFFFFFFFu;   /* where the next draw's vertices and indices go (see draw) */
    int draw_ring_ = -1;
    ID3D11BlendState *bs_off_, *bs_alpha_, *bs_game_;
    ID3D11DepthStencilState *dss_off_, *dss_game_;
    ID3D11RasterizerState *rs_, *rs_cw_, *rs_ccw_;
    ID3D11SamplerState *samp_point_, *samp_linear_, *samp_game_, *samp_2d_;
    /* A frame the game holds (FullResHeld, see held_capture) */
    enum { kHeld = 256 };
    ID3D11Texture2D *held_tex_;
    ID3D11RenderTargetView *held_v_;
    DWORD *held_rgb_, held_w_, held_h_;
    LONG held_frame_;
    int held_on_ = -1, held_valid_, held_match_;
    int depth32_ = -1, shadow_test_ = 0;       /* [ddraw] DepthBits=32; Debug ShadowTest=1 */
    int sharp_draws_ = -1;
    int scaling_ = -1;                         /* [ddraw] Scaling: 0 standard, 1 sharp, 2 integer */
    int hud_scale_ = -1;                       /* [ddraw] HudScale, per cent (standard 18) */
    int look16_ = -1;                          /* [ddraw] Look16: 0 off, 1 Voodoo 1 (dither), 2 Voodoo 2 (4x1 filter), 3 Voodoo 3 (2x2 filter) */
    int vsync_ = -1;                           /* [ddraw] VSync: 0 off (as 0.4.0), 1 on, 2 adaptive (standard 22) */
    UINT swap_flags_ = 0;                      /* the swap chain's flags (ALLOW_TEARING with VariableRefresh) */
    int flip_ = 0, tearing_ = 0;               /* flip model; tearing allowed (variable refresh and VSync off work in a window) */
    LARGE_INTEGER last_present_ = { 0 };
    double refresh_ms_ = 0.0;                  /* one refresh of the screen, for VSync=2 */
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
        d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = fmt; d.SampleDesc.Count = samples_ ? samples_ : 1;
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
        else {
            /* a window: the game's size times the display scaling (standard 3: the game is DPI aware, so at 150% Windows
               no longer enlarges and blurs it; we enlarge it, sharply) */
            typedef UINT (WINAPI *dpi_t)(HWND);
            static dpi_t dpi_for;
            static int looked;
            UINT dpi = 96;
            if (!looked) { HMODULE u = GetModuleHandleA("user32.dll"); dpi_for = u ? (dpi_t)(void *)GetProcAddress(u, "GetDpiForWindow") : NULL; looked = 1; }
            if (dpi_for && g_disp.wnd) dpi = dpi_for(g_disp.wnd);
            if (dpi < 96 || dpi > 960) dpi = 96;
            g_pic.sw = (w * dpi / 96) & ~1u; g_pic.sh = (h * dpi / 96) & ~1u;
            if (dpi != 96 && g_pic.dpi != dpi) g_log.line("window: display scaling %u%%, the window %lux%lu", dpi * 100 / 96, g_pic.sw, g_pic.sh);
            g_pic.dpi = dpi;
        }
        if (w * 3 > h * 4) {            /* a wide game display (widescreen match): the largest picture of its shape */
            g_pic.rw = g_pic.sw; g_pic.rh = (DWORD)((ULONGLONG)g_pic.sw * h / w);
            if (g_pic.rh > g_pic.sh) { g_pic.rh = g_pic.sh; g_pic.rw = (DWORD)((ULONGLONG)g_pic.sh * w / h); }
            if (g_pic.sw - g_pic.rw <= 2) g_pic.rw = g_pic.sw;          /* rounding of the game's width: fill the screen */
            if (g_pic.sh - g_pic.rh <= 2) g_pic.rh = g_pic.sh;
        } else {                        /* everything else is shown 4:3, as the game's menus are made */
            g_pic.rh = g_pic.sh; g_pic.rw = g_pic.sh * 4 / 3;
            if (g_pic.rw > g_pic.sw) { g_pic.rw = g_pic.sw; g_pic.rh = g_pic.sw * 3 / 4; }
        }
        /* [ddraw] Scaling: how the game's 2D art (menus, the score and the other match overlays) is enlarged.
           standard = smoothly, as 0.2.0; sharp = each pixel of the art a sharp block with only its rim smoothed;
           integer = as sharp, and the picture is the largest whole multiple of 480 lines that fits the screen
           (1080 lines: 960; 1440: 1440; 2160: 1920), so every pixel of the art covers the same whole number of
           screen pixels. */
        if (scaling_ < 0) {
            char t[16];
            t[0] = 0;
            if (!g_core) g_core = core_link_find();
            if (g_core && g_core->size >= sizeof(CoreLink) && g_core->ddraw_text) g_core->ddraw_text("Scaling", "standard", t, sizeof t);
            scaling_ = (t[0] | 0x20) == 's' && (t[1] | 0x20) == 'h' ? 1 : (t[0] | 0x20) == 'i' ? 2 : 0;
            g_log.line("2D scaling: %s", scaling_ == 1 ? "sharp" : scaling_ == 2 ? "integer" : "standard");
        }
        if (crt_ < 0) {
            char t[16];
            t[0] = 0;
            if (g_core && g_core->size >= sizeof(CoreLink) && g_core->ddraw_text) g_core->ddraw_text("CRT", "off", t, sizeof t);
            crt_ = (t[0] | 0x20) == 'a' ? 1 : (t[0] | 0x20) != 's' ? 0 : (t[1] | 0x20) == 't' ? 1 : (t[1] | 0x20) == 'h' ? 2 : 3;      /* auto: standard's name until 0.3.0 */
            t[0] = 0;
            if (g_core && g_core->size >= sizeof(CoreLink) && g_core->ddraw_text) g_core->ddraw_text("CRTResolution", "480p", t, sizeof t);
            /* ld, sd, hd, fullhd; 240p, 480p and 960p are the names of this version's first builds */
            { char k = t[0] | 0x20; crt_res_ = k == 'l' || k == '2' ? 240 : k == 'h' || k == '7' ? 720 : k == 'f' || k == '9' || k == '1' ? 1080 : 480; }
            g_log.line("CRT filter: %s, level %d", crt_ == 1 ? "standard" : crt_ == 2 ? "sharp" : crt_ == 3 ? "soft" : "off", crt_res_);
        }
        /* the CRT's lines, fitted to the screen (crt_fit.h) */
        crt_match_ = g_core && g_core->size >= sizeof(CoreLink) ? (int)g_core->match_view : 0;
        crt_room_ = g_pic.rh;
        fit_ = crt_fit((unsigned)crt_res_, crt_room_, scaling_ == 2, !crt_match_);
        crt_h_ = fit_.lines;
        crt_w_ = w * 3 > h * 4 ? (DWORD)(((ULONGLONG)crt_h_ * g_pic.rw / g_pic.rh + 1) & ~1u) : crt_h_ * 4 / 3;
        if (crt_ && fit_.height < g_pic.rh) {
            if (fit_.height + fit_.rows < g_pic.rh) {           /* a smaller picture: its width follows */
                g_pic.rw = fit_.rows * crt_w_;
                if (g_pic.rw > g_pic.sw) g_pic.rw = g_pic.sw;
            }
            g_pic.rh = fit_.height;
        }
        crt_shift_ = fit_.rows == 2 ? 0.25f : 0.0f;             /* two rows a line: one on the beam's middle, one in the gap, not two beside it */
        /* sd with CRT=standard at two rows a line: DOSBox's VGA look, made for exactly that; otherwise crt-hyllian */
        crt_vga_ = crt_ == 1 && crt_res_ <= 480 && crt_h_ >= 400 && fit_.rows == 2 && g_pic.rw == 2 * crt_w_;
        if (g_core && g_core->size >= sizeof(CoreLink)) g_core->crt_now = crt_;
        if (scaling_ == 2 && g_pic.rh >= 480 && !crt_) {
            DWORD n = g_pic.rh / 480, rw0 = g_pic.rw, rh0 = g_pic.rh;
            g_pic.rh = n * 480; g_pic.rw = (DWORD)((ULONGLONG)rw0 * g_pic.rh / rh0 + 1) & ~1u;
        }
        g_pic.px = (int)(g_pic.sw - g_pic.rw) / 2; g_pic.py = (int)(g_pic.sh - g_pic.rh) / 2;
        /* The render target. A game display 480 lines high (the game's own default, and its menus) is drawn at
           the picture's size, as 0.2.0 did; any other size chosen in the game's menu is drawn at that size
           (B17, option a). [ddraw] RenderScale=100 (per cent, 50 to 400) multiplies either; Msaa=0, 2, 4 or 8. */
        if (scale_ < 0) {
            scale_ = (int)g_settings.get_int("RenderScale", 100); if (scale_ < 50 || scale_ > 400) scale_ = 100;
            msaa_ = (int)g_settings.get_int("Msaa", 4); if (msaa_ != 2 && msaa_ != 4 && msaa_ != 8) msaa_ = 1;
        }
        g_pic.tw = h == 480 ? g_pic.rw : w; g_pic.th = h == 480 ? g_pic.rh : h;
        g_pic.tw = g_pic.tw * (DWORD)scale_ / 100; g_pic.th = g_pic.th * (DWORD)scale_ / 100;
        while (g_pic.tw > 8192 || g_pic.th > 8192) { g_pic.tw /= 2; g_pic.th /= 2; }
        if (!g_core) g_core = core_link_find();
        /* the screen's shape, for the core's widescreen matches: in a window too, so a match there is as wide as full screen */
        if (g_core) { g_core->screen_w = (LONG)GetSystemMetrics(SM_CXSCREEN); g_core->screen_h = (LONG)GetSystemMetrics(SM_CYSCREEN); }
        if (!g_old_proc) g_old_proc = (WNDPROC)(LONG_PTR)SetWindowLongA(g_disp.wnd, GWL_WNDPROC, (LONG)(LONG_PTR)w_proc);
        PostMessageA(g_disp.wnd, kMsgLayout, 0, 0);
    }

    /* everything whose size follows the game's display or the picture: made at the start and again at a change of display */
    int targets(DWORD w, DWORD h)
    {
        int ok = 1;
        wide_ = (DWORD *)zalloc((size_t)w * h * 4);
        if (msaa_ > 1) {               /* as many samples as asked, or as the card gives for this format */
            UINT q = 0;
            while (msaa_ > 1 && (FAILED(ID3D11Device_CheckMultisampleQualityLevels(dev_, DXGI_FORMAT_B8G8R8A8_UNORM, (UINT)msaa_, &q)) || !q)) msaa_ /= 2;
        }
        samples_ = (UINT)msaa_;
        ok &= tex(g_pic.tw, g_pic.th, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET | (msaa_ > 1 ? 0 : D3D11_BIND_SHADER_RESOURCE), D3D11_USAGE_DEFAULT, 0, &rt_);
        /* A 16-bit depth buffer, as the game asks for and was written for. Its player shadows are drawn at one
           fixed depth (65534 of 65535) with "draw where the depth is not equal" and depth writing on, so that each
           pixel of a shadow is darkened once however many of its triangles cover it. That needs the same number
           to come out for every triangle, which 16 bits give and 24 do not (lines all through the shadows). */
        /* [ddraw] DepthBits=32: a 32-bit floating-point depth buffer, for far surfaces that flicker against each
           other. The shadows then get their one depth written exactly (ps_game_z). 16 is the default. */
        if (depth32_ < 0) {
            depth32_ = g_settings.get_int("DepthBits", 16) == 32;
            shadow_test_ = NBA2001_DEBUG && g_settings.get_int("ShadowTest", 0);
            g_log.line("depth buffer: %d bits", depth32_ ? 32 : 16);
        }
        ok &= tex(g_pic.tw, g_pic.th, depth32_ ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_D16_UNORM, D3D11_BIND_DEPTH_STENCIL, D3D11_USAGE_DEFAULT, 0, &ds_);
        samples_ = 1;
        if (msaa_ > 1) ok &= tex(g_pic.tw, g_pic.th, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &rt_res_);
        ok &= tex(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0, &small_);
        ok &= tex(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &layer_);
        ok &= tex(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &stage_);
        if (!ok) return 0;
        ok &= SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)rt_, NULL, &rt_v_));
        ok &= SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)small_, NULL, &small_v_));
        ok &= SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)(rt_res_ ? rt_res_ : rt_), NULL, &rt_srv_));
        ok &= SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)layer_, NULL, &layer_srv_));
        ok &= SUCCEEDED(ID3D11Device_CreateDepthStencilView(dev_, (ID3D11Resource *)ds_, NULL, &ds_v_));
        rt_ms_dirty_ = 1;
        if (sharpen_ < 0) {
            sharpen_ = (int)g_settings.get_int("Sharpen", 0); if (sharpen_ < 0 || sharpen_ > 100) sharpen_ = 0;
            edge_aa_ = (int)g_settings.get_int("Fxaa", 0) != 0; deband_ = (int)g_settings.get_int("Deband", 0) != 0;
            g_log.line("on the 3D of a match: Fxaa=%d Sharpen=%d Deband=%d", edge_aa_, sharpen_, deband_);
        }
        for (int i = 0; ok && i < 2 && (sharpen_ || edge_aa_ || deband_); i++) {
            ok &= tex(g_pic.tw, g_pic.th, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &post_[i]);
            if (ok) ok &= SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)post_[i], NULL, &post_v_[i]));
            if (ok) ok &= SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)post_[i], NULL, &post_srv_[i]));
        }
        return ok;
    }

    /* the game changed its display (menus 640x480, a match in the details' size): the same window, new targets */
    int resize(DWORD w, DWORD h)
    {
        float black[4] = { 0, 0, 0, 1 };
        ID3D11DeviceContext_OMSetRenderTargets(ctx_, 0, NULL, NULL);
        ID3D11DeviceContext_Flush(ctx_);
#define DROP(T, p) do { if (p) { T##_Release(p); p = NULL; } } while (0)
        DROP(ID3D11RenderTargetView, rt_v_); DROP(ID3D11RenderTargetView, small_v_); DROP(ID3D11ShaderResourceView, rt_srv_);
        DROP(ID3D11ShaderResourceView, layer_srv_); DROP(ID3D11DepthStencilView, ds_v_);
        DROP(ID3D11Texture2D, rt_); DROP(ID3D11Texture2D, rt_res_); DROP(ID3D11Texture2D, ds_); DROP(ID3D11Texture2D, small_); DROP(ID3D11Texture2D, layer_); DROP(ID3D11Texture2D, stage_);
        DROP(ID3D11Texture2D, shot_tex_);
        DROP(ID3D11RenderTargetView, crt_v_); DROP(ID3D11ShaderResourceView, crt_srv_); DROP(ID3D11Texture2D, crt_tex_);
        DROP(ID3D11RenderTargetView, vf_v_); DROP(ID3D11ShaderResourceView, vf_srv_); DROP(ID3D11Texture2D, vf_tex_);
        DROP(ID3D11RenderTargetView, held_v_); DROP(ID3D11Texture2D, held_tex_); held_valid_ = 0;
        for (int i = 0; i < 2; i++) { DROP(ID3D11RenderTargetView, post_v_[i]); DROP(ID3D11ShaderResourceView, post_srv_[i]); DROP(ID3D11Texture2D, post_[i]); }
#undef DROP
        if (wide_) { HeapFree(GetProcessHeap(), 0, wide_); wide_ = NULL; }
        layout(w, h);
        {   /* In a window (FullScreen=0) the window takes the new size, and the picture shown must too: it kept the
               menus' 640x480, so a match showed its top left corner enlarged (a test PC, 6 Dec 2026). */
            DXGI_SWAP_CHAIN_DESC sd;
            if (SUCCEEDED(IDXGISwapChain_GetDesc(swap_, &sd)) && (sd.BufferDesc.Width != g_pic.sw || sd.BufferDesc.Height != g_pic.sh)) {
                ID3D11Texture2D *bb = NULL;
                HRESULT hr;
                if (swap_v_) { ID3D11RenderTargetView_Release(swap_v_); swap_v_ = NULL; }
                hr = IDXGISwapChain_ResizeBuffers(swap_, 0, g_pic.sw, g_pic.sh, DXGI_FORMAT_UNKNOWN, swap_flags_);
                if (SUCCEEDED(IDXGISwapChain_GetBuffer(swap_, 0, IID_ID3D11Texture2D, (void **)&bb)) && bb) {
                    ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)bb, NULL, &swap_v_);
                    ID3D11Texture2D_Release(bb);
                }
                g_log.line("window: the picture shown is now %lux%lu (was %ux%u)%s", g_pic.sw, g_pic.sh, sd.BufferDesc.Width, sd.BufferDesc.Height, FAILED(hr) ? ": the change failed" : "");
                if (!swap_v_) { g_log.line("Direct3D 11: no picture to show after the change"); d3d_failed_ = 1; return 0; }
            }
        }
        if (!targets(w, h)) {
            if (scale_ > 100 || msaa_ > 1) {                     /* more than the card has memory for (the in-game menu offers it): without */
                g_log.line("Direct3D 11: RenderScale=%d with Msaa=%d is too much for the graphics card, now 100 and 0", scale_, msaa_);
                scale_ = 100; msaa_ = 1;
                return resize(w, h);
            }
            g_log.line("Direct3D 11: targets for %lux%lu failed", w, h); d3d_failed_ = 1; return 0;
        }
        ID3D11DeviceContext_ClearRenderTargetView(ctx_, rt_v_, black);
        ID3D11DeviceContext_ClearDepthStencilView(ctx_, ds_v_, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        st_.blend_dirty = st_.depth_dirty = st_.samp_dirty = 1;
        g_log.line("display change: game %lux%lu, picture %lux%lu at (%d,%d), render target %lux%lu, %d sample%s", w, h, g_pic.rw, g_pic.rh, g_pic.px, g_pic.py, g_pic.tw, g_pic.th, msaa_, msaa_ > 1 ? "s" : "");
        return 1;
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
        HRESULT hr = E_FAIL;
        int ok = 1;
        if (d3d_failed_ || !g_disp.wnd) return 0;
        if (dev_) return (g_pic.gw == w && g_pic.gh == h) || resize(w, h);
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
        /* [ddraw] VariableRefresh=1 (standard 22): the flip model, with tearing allowed where Windows offers it, so a
           G-Sync or FreeSync screen follows the game's frames in a borderless window, and VSync=0 presents at once.
           0 = the swap chain of 0.4.0 (one buffer, copied by the desktop compositor). */
        if (g_settings.get_int("VariableRefresh", 1)) {
            typedef HRESULT (WINAPI *mkf_t)(REFIID, void **);
            HMODULE dx = LoadLibraryA("dxgi.dll");
            mkf_t mk = dx ? (mkf_t)GetProcAddress(dx, "CreateDXGIFactory1") : NULL;
            IDXGIFactory5 *f5 = NULL;
            IDXGIFactory1 *f1 = NULL;
            BOOL allow = FALSE;
            if (mk && SUCCEEDED(mk(IID_IDXGIFactory1, (void **)&f1)) && f1) {
                if (SUCCEEDED(IDXGIFactory1_QueryInterface(f1, IID_IDXGIFactory5, (void **)&f5)) && f5) {
                    if (FAILED(IDXGIFactory5_CheckFeatureSupport(f5, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof allow))) allow = FALSE;
                    IDXGIFactory5_Release(f5);
                }
                IDXGIFactory1_Release(f1);
            }
            sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            sd.Flags = allow ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
            hr = create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &sd, &swap_, &dev_, &fl, &ctx_);
            if (SUCCEEDED(hr)) { flip_ = 1; tearing_ = allow != FALSE; swap_flags_ = sd.Flags; }
            else {
                g_log.line("Direct3D 11: the flip model was refused (0x%08lx): the swap chain of 0.4.0", (unsigned long)hr);
                swap_ = NULL; dev_ = NULL; ctx_ = NULL;
                sd.BufferCount = 1; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD; sd.Flags = 0;
            }
        }
        if (!flip_) hr = create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &sd, &swap_, &dev_, &fl, &ctx_);
        if (FAILED(hr)) { g_log.line("Direct3D 11: device and swap chain failed, 0x%08lx", (unsigned long)hr); dev_ = NULL; return 0; }
        {
            DEVMODEA dm;
            memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
            refresh_ms_ = EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1 ? 1000.0 / dm.dmDisplayFrequency : 1000.0 / 60.0;
            g_log.line("present: %s%s, the screen at %.0f Hz", flip_ ? "flip model" : "the swap chain of 0.4.0 (one buffer)",
                       flip_ ? (tearing_ ? ", tearing allowed (variable refresh)" : ", no tearing offered (no variable refresh)") : "", 1000.0 / refresh_ms_);
        }
        {   /* Alt+Enter is ours (w_proc). Left to DXGI, it also made the swap chain exclusive full screen on Windows,
               the window's picture stretched over the whole screen (a test PC, 9 Dec 2026; Wine's DXGI does not do it). */
            IDXGIFactory *f = NULL;
            if (SUCCEEDED(IDXGISwapChain_GetParent(swap_, IID_IDXGIFactory, (void **)&f)) && f) {
                hr = IDXGIFactory_MakeWindowAssociation(f, g_disp.wnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
                if (FAILED(hr)) g_log.line("Direct3D 11: DXGI's own Alt+Enter could not be turned off, 0x%08lx", (unsigned long)hr);
                IDXGIFactory_Release(f);
            }
        }
        if (FAILED(IDXGISwapChain_GetBuffer(swap_, 0, IID_ID3D11Texture2D, (void **)bb.out()))) return 0;
        ok &= SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)bb.get(), NULL, &swap_v_));
        ok &= targets(w, h);
        if (!ok) { g_log.line("Direct3D 11: textures failed"); return 0; }
        if ((b = compile("vs_game", "vs_4_0")) != NULL) {
            ok &= SUCCEEDED(ID3D11Device_CreateVertexShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs_game_));
            ok &= SUCCEEDED(ID3D11Device_CreateInputLayout(dev_, il, 4, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &il_));
        } else ok = 0;
        if ((b = compile("vs_quad", "vs_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreateVertexShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs_quad_)); else ok = 0;
        if ((b = compile("ps_game", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_game_)); else ok = 0;
        if ((b = compile("ps_opaque", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_opaque_)); else ok = 0;
        if ((b = compile("ps_game_z", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_game_z_)); else ok = 0;
        if ((b = compile("ps_quad", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_quad_)); else ok = 0;
        if ((b = compile("ps_layer_sharp", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_layer_sharp_)); else ok = 0;
        if ((b = compile("ps_down", "ps_4_0")) != NULL) ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_down_);
        /* the CRT filter is an extra: if its shaders do not compile, it is off */
        if ((b = compile("ps_crt_down", "ps_4_0")) != NULL) ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_crt_down_);
        if ((b = compile("ps_crt_hyllian", "ps_4_0")) != NULL) ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_crt_hyllian_);
        if ((b = compile("ps_crt_vga", "ps_4_0")) != NULL) ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_crt_vga_);
        if ((b = compile("ps_edge", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_edge_)); else ok = 0;
        if ((b = compile("ps_vfilter", "ps_4_0")) != NULL) ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_vfilter_);
        if ((b = compile("ps_sharp", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_sharp_)); else ok = 0;
        if ((b = compile("ps_gamma", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_gamma_)); else ok = 0;
        ok &= tex(256, 1, DXGI_FORMAT_R16G16B16A16_UNORM, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, &ramp_tex_);
        if (ok) ok &= SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)ramp_tex_, NULL, &ramp_srv_));
        if ((b = compile("ps_layer", "ps_4_0")) != NULL) ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_layer_)); else ok = 0;
        if (!ok) { g_log.line("Direct3D 11: views or shaders failed"); return 0; }
        memset(&bd, 0, sizeof bd);
        bd.Usage = D3D11_USAGE_DYNAMIC; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.ByteWidth = kMaxVerts * 32; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev_, &bd, NULL, &vb_));
        bd.ByteWidth = kMaxIndices * 2; bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev_, &bd, NULL, &ib_));
        vb_at_ = ib_at_ = 0xFFFFFFFFu;                  /* the first draw into new buffers throws away */
        bd.ByteWidth = 96; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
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
        g_log.line("render target %lux%lu (RenderScale %d), %d sample%s", g_pic.tw, g_pic.th, scale_, msaa_, msaa_ > 1 ? "s (Msaa)" : "");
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
        sc.left = (LONG)((double)clip_x_ * g_pic.tw / g_pic.gw + 0.5); sc.top = (LONG)((double)clip_y_ * g_pic.th / g_pic.gh + 0.5);
        sc.right = (LONG)((double)(clip_x_ + clip_w_) * g_pic.tw / g_pic.gw + 0.5); sc.bottom = (LONG)((double)(clip_y_ + clip_h_) * g_pic.th / g_pic.gh + 0.5);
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
     * as it is shown (without the black bars) to screenshots\ in the game folder, as a PNG (the kit). Ctrl+F11 turns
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
        if (shot_tex_) {
            D3D11_TEXTURE2D_DESC d;
            ID3D11Texture2D_GetDesc(shot_tex_, &d);
            if (d.Width != g_pic.rw || d.Height != g_pic.rh) { ID3D11Texture2D_Release(shot_tex_); shot_tex_ = NULL; }
        }
        if (!shot_tex_ && !tex(g_pic.rw, g_pic.rh, DXGI_FORMAT_B8G8R8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &shot_tex_)) return;
        if (FAILED(IDXGISwapChain_GetBuffer(swap_, 0, IID_ID3D11Texture2D, (void **)bb.out()))) return;
        ID3D11DeviceContext_CopySubresourceRegion(ctx_, (ID3D11Resource *)shot_tex_, 0, 0, 0, 0, (ID3D11Resource *)bb.get(), 0, &box);
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)shot_tex_, 0, D3D11_MAP_READ, 0, &m))) return;
        /* standard 9: a PNG, written by the kit on a thread of its own (the pixels are copied first) */
        bool ok = kit::screenshot(kit_dir(g_dir), L"ultnbalive2001", m.pData, (int)g_pic.rw, (int)g_pic.rh, (int)m.RowPitch, true);
        g_log.line("screenshot: %s (%lux%lu, PNG)", ok ? "being saved to screenshots" : "could NOT be saved", g_pic.rw, g_pic.rh);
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
        if (NBA2001_DEBUG) {                 /* Debug test aid (Release 4): Ctrl+F10 switches the frame rate limit between 60 and 120 */
            static int cap_down;
            down = front && (GetAsyncKeyState(VK_F10) & 0x8000) && (GetAsyncKeyState(VK_CONTROL) & 0x8000);
            if (down && !cap_down && max_fps_ >= 0) { max_fps_ = max_fps_ == 60 ? 120 : 60; g_log.line("frame rate limit: now %d a second (Ctrl+F10)", max_fps_); }
            cap_down = down;
            {                                /* Ctrl+F8: the passes on the 3D (Fxaa, Sharpen, Deband) off and on again, to compare */
                static int post_down;
                down = front && (GetAsyncKeyState(VK_F8) & 0x8000) && (GetAsyncKeyState(VK_CONTROL) & 0x8000);
                if (down && !post_down) { post_off_ = !post_off_; g_log.line("passes on the 3D: %s (Ctrl+F8)", post_off_ ? "off" : "as set"); }
                post_down = down;
            }
            if (g_core && g_core->size >= sizeof(CoreLink)) {    /* Ctrl+F7: the CRT filter off / auto, as the pad's right stick button */
                static int crt_down;
                down = front && (GetAsyncKeyState(VK_F7) & 0x8000) && (GetAsyncKeyState(VK_CONTROL) & 0x8000);
                if (down && !crt_down) g_core->crt_want = crt_ > 0 ? 0 : 1;
                crt_down = down;
            }
            if (g_core && g_core->pace_key) {    /* Ctrl+F9: the core's pacing modes; the number shown is then mode x 1000 + frames a second */
                static int pace_down;
                down = front && (GetAsyncKeyState(VK_F9) & 0x8000) && (GetAsyncKeyState(VK_CONTROL) & 0x8000);
                if (down && !pace_down) g_core->pace_key();
                pace_down = down;
            }
        }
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
                g_log.line("status: %lu frames in the last %lu s, %ld draw calls (%ld of 2D art drawn sharp), %ld frames with the passes on the 3D, %ld read-backs, surfaces made %ld, freed %ld, in use %ld%s",
                   (DWORD)g_disp.frames - frames0, every / 1000, draws_, flat_draws_, post_runs_, readbacks_, g_surf_made, g_surf_freed, g_surf_made - g_surf_freed, tl);
                last = now; frames0 = (DWORD)g_disp.frames;
            }
        }
        fps_n_++;
        if (now - fps_t0_ >= 500) {
            fps_value_ = (fps_n_ * 1000 + (now - fps_t0_) / 2) / (now - fps_t0_);
            if (NBA2001_DEBUG && g_core && g_core->pace_key) fps_value_ = (fps_value_ > 999 ? 999 : fps_value_) + 1000 * (DWORD)g_core->pace_mode;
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
    int max_fps_ = -1;        /* -1 until read; Debug: Ctrl+F10 switches between 60 and 120 (see extras) */
    void pace(void)
    {
        int &fps = max_fps_;
        static LARGE_INTEGER next;
        static HANDLE timer;
        LARGE_INTEGER now;
        LONGLONG period, left;
        if (fps < 0) {
            fps = (int)g_settings.get_int("MaxFps", 60);
            if (fps > 0 && fps < 10) fps = 10;
            if (fps > 0 && !timer) timer = CreateWaitableTimerExA(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
            g_log.line("frame rate limit: %d a second%s", fps, fps <= 0 ? " (none)" : timer ? "" : " (plain Sleep)");
        }
        if (g_core) g_core->max_fps = fps;                         /* the core's step lock counts by it */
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

    /*
     * The game's gamma ramp (IDirectDrawGammaControl::SetGammaRamp, from its Gamma slider on the Detail Settings
     * screen through dx7z.dll, which multiplies the ramp it read at the start by the slider's value). On the
     * hardware of its day the ramp was in the display, so it covered everything shown: here it is applied when
     * the finished picture goes to the window, menus and movies included. An identity ramp costs nothing.
     */
    void set_ramp(const DDGAMMARAMP *r)
    {
        int i, on = 0;
        for (i = 0; i < 256; i++) {
            ramp_[0][i] = r->red[i]; ramp_[1][i] = r->green[i]; ramp_[2][i] = r->blue[i];
            if (r->red[i] != i * 257 || r->green[i] != i * 257 || r->blue[i] != i * 257) on = 1;
        }
        if (on != ramp_on_ || r->green[128] != ramp_mid_) g_log.line("gamma ramp: %s (middle %u, top %u of 65535)", on ? "set by the game" : "back to plain", (unsigned)r->green[128], (unsigned)r->green[255]);
        ramp_mid_ = r->green[128];
        ramp_on_ = on; ramp_dirty_ = 1;
    }
    void get_ramp(DDGAMMARAMP *r)
    {
        int i;
        for (i = 0; i < 256; i++) {
            if (!ramp_on_ && !ramp_dirty_) { r->red[i] = r->green[i] = r->blue[i] = (WORD)(i * 257); continue; }
            r->red[i] = ramp_[0][i]; r->green[i] = ramp_[1][i]; r->blue[i] = ramp_[2][i];
        }
    }

    void to_window(ID3D11ShaderResourceView *src, ID3D11SamplerState *samp)
    {
        float black[4] = { 0, 0, 0, 1 };
        if (look16_ >= 2 && ps_vfilter_) {                                /* the Voodoo's output filter, over the whole frame */
            if (!vf_tex_ && tex(g_pic.tw, g_pic.th, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &vf_tex_)) {
                ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)vf_tex_, NULL, &vf_v_);
                ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)vf_tex_, NULL, &vf_srv_);
            }
            if (vf_v_ && vf_srv_) {
                D3D11_MAPPED_SUBRESOURCE m;
                float c[24];
                memset(c, 0, sizeof c);
                c[16] = 1.0f / (float)g_pic.tw; c[17] = 1.0f / (float)g_pic.th;                        /* misc.xy */
                c[21] = g_pic.gw ? (float)g_pic.tw / (float)g_pic.gw : 1.0f; c[22] = (float)look16_;    /* look.y, look.z */
                if (SUCCEEDED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                    memcpy(m.pData, c, sizeof c);
                    ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)cb_, 0);
                    ID3D11DeviceContext_PSSetConstantBuffers(ctx_, 0, 1, &cb_);
                    ps_next_ = ps_vfilter_;
                    quad(src, vf_v_, bs_off_, 0, 0, g_pic.tw, g_pic.th, samp_point_);
                    src = vf_srv_;
                }
            }
        }
        if (g_pic.px || g_pic.py) ID3D11DeviceContext_ClearRenderTargetView(ctx_, swap_v_, black);
        if (ramp_on_ && ramp_tex_) {
            if (ramp_dirty_) {
                D3D11_MAPPED_SUBRESOURCE m;
                if (SUCCEEDED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)ramp_tex_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                    WORD *o = (WORD *)m.pData;
                    for (int i = 0; i < 256; i++) { o[i * 4] = ramp_[0][i]; o[i * 4 + 1] = ramp_[1][i]; o[i * 4 + 2] = ramp_[2][i]; o[i * 4 + 3] = 0xFFFF; }
                    ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)ramp_tex_, 0);
                    ramp_dirty_ = 0;
                }
            }
            ID3D11DeviceContext_PSSetShaderResources(ctx_, 1, 1, &ramp_srv_);
            ID3D11DeviceContext_PSSetSamplers(ctx_, 1, 1, &samp_linear_);
            ps_next_ = ps_gamma_;
        }
        if (crt_ > 0 && !crt_tex_ && ps_crt_down_ && ps_crt_hyllian_ && ps_crt_vga_) {      /* made at first use and after each change of display */
            if (!tex(crt_w_, crt_h_, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &crt_tex_) ||
                FAILED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)crt_tex_, NULL, &crt_v_)) ||
                FAILED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)crt_tex_, NULL, &crt_srv_))) { g_log.line("CRT filter: could not make its %lux%lu picture; off", crt_w_, crt_h_); crt_ = 0; }
            crt_said_ = 0;
        }
        if (crt_ > 0 && crt_v_ && crt_srv_) {
            /* the picture as the game's own 480 lines (with the game's gamma ramp), then those lines on a simulated CRT */
            D3D11_MAPPED_SUBRESOURCE m;
            float c[24];
            int gamma = ps_next_ == ps_gamma_;
            memset(c, 0, sizeof c);
            c[15] = (float)crt_w_; c[16] = gamma ? 1.0f : 0.0f; c[17] = (float)crt_h_; c[18] = crt_h_ < 480 || g_pic.th > 5 * crt_h_ ? 4.0f : 2.0f;
            c[19] = fit_.mask_only ? 1.0f : 0.0f;
            if (SUCCEEDED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, c, sizeof c); ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)cb_, 0); }
            ID3D11DeviceContext_PSSetConstantBuffers(ctx_, 0, 1, &cb_);
            ps_next_ = ps_crt_down_;
            quad(src, crt_v_, bs_off_, 0, 0, crt_w_, crt_h_, samp_linear_);
            if (crt_vga_) ps_next_ = ps_crt_vga_;
            else {
                ps_next_ = ps_crt_hyllian_;
                if (crt_ == 2) { c[4] = 0.62f; c[5] = 1.00f; c[6] = 1.00f; c[7] = 1.40f; c[8] = 1.0f; }         /* sharp: Catmull-Rom, beam profile 1 */
                else if (crt_ == 3) { c[4] = 0.72f; c[5] = 1.00f; c[6] = 1.00f; c[7] = 1.20f; c[8] = 0.0f; }    /* soft: Hermite, beam profile 2 */
                else { c[4] = 0.85f; c[5] = 0.95f; c[6] = 1.30f; c[7] = 2.50f; c[8] = 0.0f; }                   /* standard: the file's own values */
                c[9] = 0.55f; c[10] = 2.4f; c[11] = 2.0f;                                                   /* mask, gamma in, gamma out */
                if (crt_res_ > 480 && !fit_.mask_only) {
                    /* a good monitor: fainter lines (beam), a finer mask, and a gain that keeps the filter's brightness at sd */
                    static const float kBeam[2][3][2] = { { { 0.61f, 1.675f }, { 0.53f, 1.110f }, { 0.54f, 0.839f } },        /* hd: standard, sharp, soft */
                                                          { { 0.51f, 1.334f }, { 0.49f, 0.974f }, { 0.49f, 0.723f } } };      /* fullhd */
                    const float *b = kBeam[crt_res_ > 720][crt_ - 1];
                    c[4] = b[0]; c[7] = b[1]; c[9] = crt_res_ > 720 ? 0.32f : 0.42f;
                }
            }
            c[12] = 2.0f; c[13] = (float)g_pic.px; c[14] = (float)g_pic.py; c[16] = crt_shift_;
            if (SUCCEEDED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, c, sizeof c); ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)cb_, 0); }
            quad(crt_srv_, swap_v_, bs_off_, g_pic.px, g_pic.py, g_pic.rw, g_pic.rh, samp_point_);
            if (!crt_said_) { crt_said_ = 1; g_log.line("CRT filter: %s, its picture %lux%lu, shown %lux%lu at (%d,%d)", crt_vga_ ? "vga-1080p (two lines a game line)" : crt_ == 2 ? "crt-hyllian sharp" : crt_ == 3 ? "crt-hyllian soft" : "crt-hyllian", crt_w_, crt_h_, g_pic.rw, g_pic.rh, g_pic.px, g_pic.py); }
        } else
        quad(src, swap_v_, bs_off_, g_pic.px, g_pic.py, g_pic.rw, g_pic.rh, samp);
        extras();
        {   /* [ddraw] VSync (standard 22): 0 = at once (0.4.0; the frame rate limit paces), 1 = with the screen's refresh,
               2 = adaptive: with the refresh, but at once when the frame came too late for it (no stall to the next) */
            LARGE_INTEGER now, f;
            UINT sync = 0, flags = 0;
            if (vsync_ < 0) { vsync_ = (int)g_settings.get_int("VSync", 0); if (vsync_ < 0 || vsync_ > 2) vsync_ = 0; g_log.line("present: VSync %s", vsync_ == 1 ? "on" : vsync_ == 2 ? "adaptive" : "off"); }
            QueryPerformanceCounter(&now); QueryPerformanceFrequency(&f);
            if (vsync_ == 1) sync = 1;
            else if (vsync_ == 2) sync = last_present_.QuadPart && (double)(now.QuadPart - last_present_.QuadPart) * 1000.0 / (double)f.QuadPart > refresh_ms_ * 1.05 ? 0 : 1;
            if (!sync && tearing_) flags = DXGI_PRESENT_ALLOW_TEARING;
            last_present_ = now;
            IDXGISwapChain_Present(swap_, sync, flags);
        }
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
        if (!s->laid) s->laid = (BYTE *)zalloc(bytes + 16);
        if (s->laid) for (y = 0; y < s->h; y++) {                     /* what the game wrote, kept for readback */
            if (s->bpp == 16) {
                const WORD *in = (const WORD *)(s->mem + (size_t)y * s->pitch), *old = (const WORD *)(s->shadow + (size_t)y * s->pitch);
                WORD *ld = (WORD *)(s->laid + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) if (in[x] != old[x]) ld[x] = in[x];
            } else {
                const DWORD *in = (const DWORD *)(s->mem + (size_t)y * s->pitch), *old = (const DWORD *)(s->shadow + (size_t)y * s->pitch);
                DWORD *ld = (DWORD *)(s->laid + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) if (in[x] != old[x]) ld[x] = in[x] & 0xFFFFFFu;
            }
        }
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
        if (scaling_ > 0) {                              /* the sharp sampling's scale, for ps_layer_sharp (misc.z) */
            D3D11_MAPPED_SUBRESOURCE m;
            float c[24];
            memset(c, 0, sizeof c);
            c[18] = g_pic.tw > g_pic.gw ? (float)g_pic.tw / (float)g_pic.gw : 1.0f;
            if (SUCCEEDED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, c, sizeof c); ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)cb_, 0); }
            ID3D11DeviceContext_PSSetConstantBuffers(ctx_, 0, 1, &cb_);
        }
        ps_next_ = scaling_ > 0 ? ps_layer_sharp_ : ps_layer_;
        quad(layer_srv_, rt_v_, bs_off_, 0, 0, g_pic.tw, g_pic.th, g_pic.tw == g_pic.gw ? samp_point_ : samp_linear_);
        rt_ms_dirty_ = 1;
        InterlockedIncrement(&layer_uploads_);
    }

    /* before the game reads the back buffer: bring back what the triangles drew since the last look.
     *
     * Edges (since build 20261206.0600; Debug: LayerEdges=0 = as before). The game often writes its 2D again
     * with the colours it already had, and only pixels whose value changes are laid over the picture. Where
     * triangles covered part of a game pixel of that 2D (the edge of a head on the line-ups screen, picture
     * larger than the game's), the value read back for it could be the 2D's own colour still: the game wrote
     * the same again, nothing changed, and the triangles' pixels stayed in that corner for good. Smooth
     * enlarging hid most of it (pixels near a changed one are written again); sharp and integer showed rows of
     * dots that kept the colour of whatever touched them last (a test PC, 6 Dec 2026). So a game pixel
     * that is not one colour in the picture, but reads back as the colour the game last wrote there, is handed
     * to the game one step off in green: writing the old colour again then counts as a change. The step
     * stays in the game's copy until the next read-back or clear replaces it (the game locks several times a
     * frame, and may write at any of them); it is never drawn unless the game copies it somewhere.
     */
    void readback(surf *s)
    {
        D3D11_MAPPED_SUBRESOURCE m;
        DWORD x, y;
        int edges;
        if (!rt_changed_ || !s || !s->mem || !dev_ || s->w != g_pic.gw || s->h != g_pic.gh) return;
        rt_changed_ = 0;
        resolve();
        if (edges_ < 0) edges_ = !NBA2001_DEBUG || g_settings.get_int("LayerEdges", 1);
        edge_n_ = 0;
        edges = edges_ && ps_down_ && s->laid && g_pic.tw > g_pic.gw;
        if (edges && edge_cap_ < s->w * s->h) {
            if (edge_idx_) HeapFree(GetProcessHeap(), 0, edge_idx_);
            edge_idx_ = (DWORD *)zalloc((size_t)s->w * s->h * 4); edge_cap_ = edge_idx_ ? s->w * s->h : 0;
            if (!edge_idx_) edges = 0;
        }
        if (edges) {
            float c[24];
            memset(c, 0, sizeof c);
            c[16] = (float)g_pic.tw / (float)g_pic.gw; c[17] = (float)g_pic.th / (float)g_pic.gh;
            if (SUCCEEDED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, c, sizeof c); ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)cb_, 0); }
            ID3D11DeviceContext_PSSetConstantBuffers(ctx_, 0, 1, &cb_);
            ps_next_ = ps_down_;
        }
        quad(rt_srv_, small_v_, bs_off_, 0, 0, g_pic.gw, g_pic.gh, samp_linear_);      /* down to the game's size */
        ID3D11DeviceContext_CopyResource(ctx_, (ID3D11Resource *)stage_, (ID3D11Resource *)small_);
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)stage_, 0, D3D11_MAP_READ, 0, &m))) return;
        for (y = 0; y < s->h; y++) {
            const DWORD *in = (const DWORD *)((const BYTE *)m.pData + (size_t)y * m.RowPitch);
            if (s->bpp == 16) {
                WORD *out = (WORD *)(s->mem + (size_t)y * s->pitch);
                for (x = 0; x < s->w; x++) { DWORD p = in[x]; out[x] = (WORD)(((p >> 19) & 31) << 11 | ((p >> 10) & 63) << 5 | ((p >> 3) & 31)); }
            } else memcpy(s->mem + (size_t)y * s->pitch, in, (size_t)s->w * 4);
            if (edges) for (x = 0; x < s->w; x++) if ((in[x] >> 24) & 1) {
                if (s->bpp == 16) {
                    WORD *out = (WORD *)(s->mem + (size_t)y * s->pitch);
                    if (out[x] == ((const WORD *)(s->laid + (size_t)y * s->pitch))[x]) { out[x] ^= 0x0020; edge_idx_[edge_n_++] = y * s->w + x; }
                } else {
                    DWORD *out = (DWORD *)(s->mem + (size_t)y * s->pitch);
                    if ((out[x] & 0xFFFFFFu) == ((const DWORD *)(s->laid + (size_t)y * s->pitch))[x]) { out[x] ^= 0x100; edge_idx_[edge_n_++] = y * s->w + x; }
                }
            }
        }
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)stage_, 0);
        if (edge_n_) { if (!edge_total_) g_log.line("2D edges: %lu game pixels handed over one step off (the triangles had touched them)", edge_n_); InterlockedExchangeAdd(&edge_total_, (LONG)edge_n_); }
        if (!s->shadow) s->shadow = (BYTE *)zalloc((size_t)s->pitch * s->h + 16);
        if (s->shadow) memcpy(s->shadow, s->mem, (size_t)s->pitch * s->h);
        InterlockedIncrement(&readbacks_);
        if (clip_x_ == 0 && clip_y_ == 0 && clip_w_ == kHeld && clip_h_ == kHeld && g_pic.gw > kHeld && g_pic.gh > kHeld) held_capture(s);
    }

    /*
     * Full resolution where the game holds a frame ([ddraw] FullResHeld=1, default). At a camera cut the game
     * draws its view once more into a 256x256 corner of the back buffer, reads that back (0x418650) and makes
     * a texture of it: the card that turns away. We draw that corner at the target's scale like everything
     * else, so it is there at full resolution when the game reads it. Here, at that read, the corner is kept
     * (held_tex_) together with the 256x256 picture the game was given; when the game then fills a 256x256
     * texture with that same picture (upload_level compares), the texture gets the kept corner instead.
     */
    void held_capture(surf *s)
    {
        DWORD x, y, w = (DWORD)(((ULONGLONG)kHeld * g_pic.tw + g_pic.gw / 2) / g_pic.gw), h = (DWORD)(((ULONGLONG)kHeld * g_pic.th + g_pic.gh / 2) / g_pic.gh);
        if (held_on_ < 0) { held_on_ = (int)g_settings.get_int("FullResHeld", 1); g_log.line("frames the game holds at full resolution (FullResHeld): %s", held_on_ ? "on" : "off"); }
        if (!held_on_ || w <= kHeld || h <= kHeld) return;                /* nothing to gain */
        if (held_tex_ && (held_w_ != w || held_h_ != h)) { ID3D11RenderTargetView_Release(held_v_); ID3D11Texture2D_Release(held_tex_); held_v_ = NULL; held_tex_ = NULL; }
        if (!held_tex_) {
            if (!tex(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &held_tex_)) return;
            if (FAILED(ID3D11Device_CreateRenderTargetView(dev_, (ID3D11Resource *)held_tex_, NULL, &held_v_))) { ID3D11Texture2D_Release(held_tex_); held_tex_ = NULL; return; }
            held_w_ = w; held_h_ = h;
        }
        if (!held_rgb_) held_rgb_ = (DWORD *)zalloc((size_t)kHeld * kHeld * 4);
        if (!held_rgb_) return;
        ps_next_ = ps_opaque_;
        quad(rt_srv_, held_v_, bs_off_, 0, 0, g_pic.tw, g_pic.th, samp_point_);     /* the corner, one to one (the rest falls outside) */
        for (y = 0; y < kHeld; y++) {
            DWORD *o = held_rgb_ + (size_t)y * kHeld;
            if (s->bpp == 16) { const WORD *in = (const WORD *)(s->mem + (size_t)y * s->pitch); for (x = 0; x < kHeld; x++) o[x] = widen565(in[x]); }
            else { const DWORD *in = (const DWORD *)(s->mem + (size_t)y * s->pitch); for (x = 0; x < kHeld; x++) o[x] = in[x] & 0xFFFFFFu; }
        }
        held_valid_ = 1; held_frame_ = g_disp.frames;
        if (NBA2001_DEBUG) g_log.line("held frame: the game read a 256x256 view (frame %ld); kept at %lux%lu", (long)g_disp.frames, w, h);
    }

    /* is this 256x256 texture picture (32 bits a pixel) the view the game last read? Sampled, with room for the
       rounding of 16-bit formats. A picture of one flat colour is not taken as a match. */
    int held_same(const DWORD *px)
    {
        DWORD x, y, lo = 255, hi = 0;
        if (!held_valid_ || !held_rgb_ || g_disp.frames - held_frame_ > 600) return 0;
        for (y = 2; y < kHeld; y += 5) for (x = 3; x < kHeld; x += 7) {
            DWORD a = px[y * kHeld + x], b = held_rgb_[y * kHeld + x];
            int k;
            for (k = 0; k < 24; k += 8) { int d = (int)((a >> k) & 255) - (int)((b >> k) & 255); if (d > 12 || d < -12) return 0; }
            if ((b & 255) < lo) lo = b & 255;
            if ((b & 255) > hi) hi = b & 255;
        }
        return hi - lo > 16;
    }

    /*
     * The passes on the 3D of a match. The core says when the game starts on its overlays (CoreLink.overlays):
     * what is in the target then is the finished 3D, and it is smoothed at its edges ([ddraw] Fxaa=1),
     * sharpened (Sharpen=1 to 100) and given its debanding noise (Deband=1) before the score and the rest are
     * drawn over it, so text and boxes stay as they are. Menus, and a frame the game draws no overlays for
     * (the replay screen), are not touched.
     */
    void post(void)
    {
        ID3D11Buffer *cb = cb_;
        D3D11_MAPPED_SUBRESOURCE m;
        ID3D11ShaderResourceView *src;
        float c[24];
        post_done_ = 1;
        if (!post_[0] || !post_[1] || post_off_) return;
        InterlockedIncrement(&post_runs_);
        if (!post_said_) { post_said_ = 1; g_log.line("passes on the 3D: first run, on a target of %dx%d", g_pic.tw, g_pic.th); }
        resolve();
        src = rt_srv_;
        memset(c, 0, sizeof c);
        c[4] = (float)sharpen_ / 100.0f; c[5] = deband_ ? 1.0f : 0.0f;                  /* ops.x, ops.y */
        c[16] = 1.0f / (float)g_pic.tw; c[17] = 1.0f / (float)g_pic.th;                 /* misc.xy */
        c[18] = (float)(post_frames_ % 61) * 3.7f; c[19] = (float)(post_frames_++ % 53) * 5.3f;   /* misc.zw: the noise moves */
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
        memcpy(m.pData, c, sizeof c);
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)cb_, 0);
        ID3D11DeviceContext_PSSetConstantBuffers(ctx_, 0, 1, &cb);
        if (edge_aa_) { ps_next_ = ps_edge_; quad(src, post_v_[0], bs_off_, 0, 0, g_pic.tw, g_pic.th, samp_linear_); src = post_srv_[0]; }
        if (sharpen_ || deband_) { ps_next_ = ps_sharp_; quad(src, post_v_[1], bs_off_, 0, 0, g_pic.tw, g_pic.th, samp_point_); src = post_srv_[1]; }
        quad(src, rt_v_, bs_off_, 0, 0, g_pic.tw, g_pic.th, samp_point_);              /* back into the target (every sample of it) */
        rt_ms_dirty_ = 1;
    }

    /* Msaa: the many-sampled target made into a picture, before anything reads it as one */
    void resolve(void)
    {
        if (!rt_res_ || !rt_ms_dirty_) return;
        ID3D11DeviceContext_ResolveSubresource(ctx_, (ID3D11Resource *)rt_res_, 0, (ID3D11Resource *)rt_, 0, DXGI_FORMAT_B8G8R8A8_UNORM);
        rt_ms_dirty_ = 0;
    }

    /* Flip: show the render target */
    /* the CRT filter switched while the game runs (the pad's right stick button through the core; Debug: Ctrl+F7):
       everything that follows the picture's size is made again, and the game's 2D is laid over it afresh */
    void crt_check(surf *back)
    {
        LONG want;
        if (!g_core || g_core->size < sizeof(CoreLink) || !dev_) return;
        if (g_core->settings_count != settings_seen_) {          /* the in-game menu saved settings: read them all again */
            settings_seen_ = g_core->settings_count;
            g_core->crt_want = -1;
            scaling_ = crt_ = scale_ = depth32_ = sharpen_ = held_on_ = trilinear_ = max_fps_ = hud_scale_ = vsync_ = look16_ = -1;
            fps_on_ = (int)g_settings.get_int("ShowFps", 0);
            g_log.line("settings changed in the game: read again");
        } else {
            want = g_core->crt_want;
            if (crt_ > 0 && crt_match_ != (int)g_core->match_view && (g_core->match_runs || !g_core->match_view) &&
                !(crt_fit((unsigned)crt_res_, crt_room_, scaling_ == 2, !g_core->match_view) == fit_)) want = crt_;
                                                             /* the match and the menus at the same size; not yet while the match loads: its loading screen is a menu picture */
            else if (want < 0 || want > 3 || want == crt_) return;
            crt_ = (int)want;
            g_log.line("CRT filter: now %s", crt_ == 1 ? "standard" : crt_ == 2 ? "sharp" : crt_ == 3 ? "soft" : "off");
        }
        resize(g_pic.gw, g_pic.gh);
        if (back && back->shadow) memset(back->shadow, 0xA5, (size_t)back->pitch * back->h);
        if (back) layer_sync(back);
    }

    void present(surf *back)
    {
        if (!back || !start(back->w, back->h)) return;
        crt_check(back);
        post_done_ = 0;
        resolve();
        to_window(rt_srv_, g_pic.tw == g_pic.rw && g_pic.th == g_pic.rh ? samp_point_ : samp_linear_);
        if (InterlockedIncrement(&g_disp.frames) == 1) g_log.line("first frame shown (%lux%lu, flipped)", back->w, back->h);
    }

    /* The PS2 movies (Release 8.1, nba2001_link.h): the core's decoder gives three 8-bit planes; they are drawn
       straight to the window, in the largest 4:3 rectangle that fits, black around it, with no CRT filter or Scaling
       (decision M4) and the screen's own pacing left to the core (the audio clock). */
    ID3D11Texture2D *mv_tex_[3] = {};
    ID3D11ShaderResourceView *mv_srv_[3] = {};
    ID3D11PixelShader *ps_yuv_ = NULL;
    DWORD mv_w_ = 0, mv_h_ = 0;
    LONG mv_frames_ = 0;

    int movie_begin(DWORD w, DWORD h)
    {
        UINT keep = samples_;
        ID3DBlob *b;
        int ok = 1;
        if (!w || !h || (w | h) & 1) return 0;
        if (!dev_ && !start(g_disp.w ? g_disp.w : 640, g_disp.h ? g_disp.h : 480)) { g_log.line("movies: no Direct3D 11 device yet"); return 0; }
        movie_end();
        if (!ps_yuv_) {
            if ((b = compile("ps_yuv", "ps_4_0")) == NULL) return 0;
            ok = SUCCEEDED(ID3D11Device_CreatePixelShader(dev_, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_yuv_));
            ID3D10Blob_Release(b);
            if (!ok) return 0;
        }
        samples_ = 1;
        for (int i = 0; i < 3 && ok; i++)
            ok = tex(i ? w / 2 : w, i ? h / 2 : h, DXGI_FORMAT_R8_UNORM, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, &mv_tex_[i]) &&
                 SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)mv_tex_[i], NULL, &mv_srv_[i]));
        samples_ = keep;
        if (!ok) { movie_end(); g_log.line("movies: could not make the %lux%lu planes", w, h); return 0; }
        mv_w_ = w; mv_h_ = h; mv_frames_ = 0;
        return 1;
    }

    void movie_frame(const BYTE *y, const BYTE *u, const BYTE *v, int ys, int cs)
    {
        float black[4] = { 0, 0, 0, 1 };
        const BYTE *plane[3] = { y, u, v };
        ID3D11ShaderResourceView *none[5] = {};
        DWORD sw = g_pic.sw, sh = g_pic.sh, pw, ph;
        if (!mv_srv_[0] || !swap_v_) return;
        for (int i = 0; i < 3; i++) ID3D11DeviceContext_UpdateSubresource(ctx_, (ID3D11Resource *)mv_tex_[i], 0, NULL, plane[i], (UINT)(i ? cs : ys), 0);
        pw = sh * 4 / 3; ph = sh;
        if (pw > sw) { pw = sw; ph = sw * 3 / 4; }
        ID3D11DeviceContext_ClearRenderTargetView(ctx_, swap_v_, black);
        view((int)(sw - pw) / 2, (int)(sh - ph) / 2, pw, ph);
        ID3D11DeviceContext_OMSetRenderTargets(ctx_, 1, &swap_v_, NULL);
        ID3D11DeviceContext_OMSetBlendState(ctx_, bs_off_, NULL, 0xFFFFFFFF);
        ID3D11DeviceContext_OMSetDepthStencilState(ctx_, dss_off_, 0);
        ID3D11DeviceContext_RSSetState(ctx_, rs_);
        ID3D11DeviceContext_IASetInputLayout(ctx_, NULL);
        ID3D11DeviceContext_IASetPrimitiveTopology(ctx_, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(ctx_, vs_quad_, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx_, ps_yuv_, NULL, 0);
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 0, 1, &mv_srv_[0]);
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 3, 2, &mv_srv_[1]);
        ID3D11DeviceContext_PSSetSamplers(ctx_, 0, 1, &samp_linear_);
        ID3D11DeviceContext_Draw(ctx_, 3, 0);
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 0, 5, none);
        IDXGISwapChain_Present(swap_, vsync_ == 1 ? 1 : 0, vsync_ != 1 && tearing_ ? DXGI_PRESENT_ALLOW_TEARING : 0);
        if (InterlockedIncrement(&mv_frames_) == 1)
            g_log.line("movies: first frame shown, %lux%lu planes in %lux%lu at (%lu,%lu) of %lux%lu", mv_w_, mv_h_, pw, ph, (sw - pw) / 2, (sh - ph) / 2, sw, sh);
    }

    void movie_end(void)
    {
        for (int i = 0; i < 3; i++) {
            if (mv_srv_[i]) { ID3D11ShaderResourceView_Release(mv_srv_[i]); mv_srv_[i] = NULL; }
            if (mv_tex_[i]) { ID3D11Texture2D_Release(mv_tex_[i]); mv_tex_[i] = NULL; }
        }
        if (mv_w_) g_log.line("movies: %ld frames shown", (long)mv_frames_);
        mv_w_ = mv_h_ = 0;
    }

    void clear(surf *back, DWORD flags, D3DCOLOR color, float z)
    {
        if (!back || !start(back->w, back->h)) return;
        if (flags & D3DCLEAR_TARGET) {
            float c[4] = { ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f, (color & 255) / 255.0f, 1.0f };
            ID3D11DeviceContext_ClearRenderTargetView(ctx_, rt_v_, c);
            rt_changed_ = 1; rt_ms_dirty_ = 1; rt_ms_dirty_ = 1;
        }
        if (flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) ID3D11DeviceContext_ClearDepthStencilView(ctx_, ds_v_, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, z, 0);
    }

    /* a texture surface's pixels as a Direct3D 11 texture, made again when the game changed them */
    /* one level of a texture from the game's surface: DXT as it is, everything else widened to 32 bits */
    void upload_level(surf *s, ID3D11Texture2D *t, UINT level)
    {
        DWORD x, y, *out;
        const DDPIXELFORMAT *p;
        if (s->fourcc) {                                                  /* DXT1 is BC1, DXT2 and DXT3 are BC2: no conversion */
            ID3D11DeviceContext_UpdateSubresource(ctx_, (ID3D11Resource *)t, level, NULL, s->mem, ((s->w + 3) / 4) * (s->fourcc == MAKEFOURCC('D', 'X', 'T', '1') ? 8 : 16), 0);
            InterlockedIncrement(&dxt_textures_);
            return;
        }
        out = (DWORD *)HeapAlloc(GetProcessHeap(), 0, (size_t)s->w * s->h * 4);
        if (!out) return;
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
        if (!level && s->w == kHeld && s->h == kHeld && held_valid_) {
            held_match_ = held_same(out);
            if (NBA2001_DEBUG && g_disp.frames - held_frame_ <= 600) g_log.line("held frame: a 256x256 texture filled %ld frames after the read (%lu bits, red mask 0x%lX): %s", (long)(g_disp.frames - held_frame_), s->bpp, p->dwRBitMask, held_match_ ? "the same picture" : "another picture");
        }
        ID3D11DeviceContext_UpdateSubresource(ctx_, (ID3D11Resource *)t, level, NULL, out, s->w * 4, 0);
        HeapFree(GetProcessHeap(), 0, out);
    }

    /*
     * The texture for one of the game's surfaces. The game makes most of its textures with their smaller
     * levels attached (a mip chain) and asks for them to be used (mip filter "point" on nine draws in ten of
     * a match); up to 0.2.0 only the top level was taken, so far textures shimmered. [ddraw] MipMaps=1
     * (default) takes every level the game filled, as long as each is half the one before; 0 = the top level
     * only, as 0.2.0.
     */
    ID3D11ShaderResourceView *texture(surf *s, int for3d = 0)
    {
        surf *lv;
        UINT n, i;
        int dirty;
        if (!s || !s->mem || !s->w || !s->h) return NULL;
        if (mipmaps_ < 0) mipmaps_ = (int)g_settings.get_int("MipMaps", 1);
        for (n = 1, lv = s; mipmaps_ && lv->next_mip && n < 14; n++) {
            surf *m = lv->next_mip;
            DWORD w = lv->w > 1 ? lv->w / 2 : 1, h = lv->h > 1 ? lv->h / 2 : 1;
            if (!m->mem || m->w != w || m->h != h || m->fourcc != s->fourcc || m->bpp != s->bpp || (s->fourcc && ((m->w & 3) || (m->h & 3)))) break;
            lv = m;
        }
        if (NBA2001_DEBUG && n == 1) {      /* Debug, MipLog=1: the kinds of texture with one level, drawn in 3D or flat (item 6, standard 28) */
            static int log = -1, seen_n;
            static DWORD seen[48];
            DWORD key = (s->w << 20 ^ s->h << 8 ^ s->fourcc ^ s->bpp) * 2 + (DWORD)for3d;
            int k;
            if (log < 0) log = (int)g_settings.get_int("MipLog", 0);
            for (k = 0; k < seen_n && seen[k] != key; k++) ;
            if (log > 0 && k == seen_n && seen_n < 48) { seen[seen_n++] = key; g_log.line("mip: a texture with one level, %s: %lux%lu, %s, %lu bits", for3d ? "3D" : "flat", (unsigned long)s->w, (unsigned long)s->h, s->fourcc ? "DXT" : "plain", (unsigned long)s->bpp); }
        }
        for (dirty = 0, lv = s, i = 0; i < n; i++, lv = lv->next_mip) dirty |= lv->dirty;
        if (s->srv && !dirty && s->levels == n) return s->srv;
        if (s->tex && (s->levels != n || s->held)) {                      /* the chain changed, or it held our copy of a frame: start again */
            if (s->srv) ID3D11ShaderResourceView_Release(s->srv);
            ID3D11Texture2D_Release(s->tex);
            s->srv = NULL; s->tex = NULL; s->held = 0;
        }
        if (!s->tex) {
            D3D11_TEXTURE2D_DESC d;
            if (s->fourcc && ((s->w & 3) || (s->h & 3))) return NULL;     /* block-compressed textures come in multiples of four */
            memset(&d, 0, sizeof d);
            d.Width = s->w; d.Height = s->h; d.MipLevels = n; d.ArraySize = 1; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            d.Format = !s->fourcc ? DXGI_FORMAT_B8G8R8A8_UNORM : s->fourcc == MAKEFOURCC('D', 'X', 'T', '1') ? DXGI_FORMAT_BC1_UNORM : DXGI_FORMAT_BC2_UNORM;
            if (FAILED(ID3D11Device_CreateTexture2D(dev_, &d, NULL, &s->tex))) return NULL;
            if (FAILED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)s->tex, NULL, &s->srv))) return NULL;
            s->levels = n;
            dirty = -1;                                                   /* every level */
        }
        for (lv = s, i = 0; i < n; i++, lv = lv->next_mip) {
            if (dirty < 0 || lv->dirty) upload_level(lv, s->tex, i);
            lv->dirty = 0;
        }
        if (held_match_) {                                               /* the frame the game captured: our full-resolution copy of it */
            D3D11_TEXTURE2D_DESC d;
            ID3D11Texture2D *t = NULL;
            ID3D11ShaderResourceView *v = NULL;
            held_match_ = 0;
            memset(&d, 0, sizeof d);
            d.Width = held_w_; d.Height = held_h_; d.MipLevels = 1; d.ArraySize = 1; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            if (SUCCEEDED(ID3D11Device_CreateTexture2D(dev_, &d, NULL, &t)) && SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)t, NULL, &v))) {
                ID3D11DeviceContext_CopyResource(ctx_, (ID3D11Resource *)t, (ID3D11Resource *)held_tex_);
                ID3D11ShaderResourceView_Release(s->srv); ID3D11Texture2D_Release(s->tex);
                s->tex = t; s->srv = v; s->held = 1;
                g_log.line("held frame: the game's 256x256 capture shown at %lux%lu", held_w_, held_h_);
            } else if (t) ID3D11Texture2D_Release(t);
        }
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
            DWORD mipf = st_.tss[0][D3DTSS_MIPFILTER];                    /* 1 none, 2 point, 3 linear */
            int mip = mipf == D3DTFP_LINEAR || (mipf == D3DTFP_POINT && trilinear_);
            float bias;
            if (trilinear_ < 0) {                                         /* first use: the two filter settings */
                if (mipmaps_ < 0) mipmaps_ = (int)g_settings.get_int("MipMaps", 1);
                trilinear_ = (int)g_settings.get_int("Trilinear", 1);
                aniso_ = (int)g_settings.get_int("Anisotropy", 16);
                if (aniso_ < 2) aniso_ = 0; else if (aniso_ > 16) aniso_ = 16;
                g_log.line("texture filtering: MipMaps=%d Trilinear=%d Anisotropy=%d", mipmaps_, trilinear_, aniso_);
                mip = mipf == D3DTFP_LINEAR || (mipf == D3DTFP_POINT && trilinear_);
            }
            if (samp_game_) ID3D11SamplerState_Release(samp_game_);
            samp_game_ = NULL;
            memset(&sm, 0, sizeof sm);
            /* [ddraw] Trilinear=1: levels blended where the game asks for the nearest one. Anisotropy=2 to 16:
               where the game filters smoothly, as many samples along the slope of a surface seen at an angle. */
            if (aniso_ && mag && min) { sm.Filter = D3D11_FILTER_ANISOTROPIC; sm.MaxAnisotropy = (UINT)aniso_; }
            else sm.Filter = (D3D11_FILTER)((min ? 0x10 : 0) | (mag ? 0x4 : 0) | (mip ? 0x1 : 0));      /* the three bits of D3D11_FILTER */
            sm.AddressU = (D3D11_TEXTURE_ADDRESS_MODE)(u >= 1 && u <= 4 ? u : 1);
            sm.AddressV = (D3D11_TEXTURE_ADDRESS_MODE)(v >= 1 && v <= 4 ? v : 1);
            sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sm.MaxLOD = mipf <= D3DTFP_NONE ? 0.0f : D3D11_FLOAT32_MAX;       /* no mip filter: the top level only */
            memcpy(&bias, &st_.tss[0][D3DTSS_MIPMAPLODBIAS], 4);
            if (bias > -8.0f && bias < 8.0f) sm.MipLODBias = bias;
            ID3D11Device_CreateSamplerState(dev_, &sm, &samp_game_);
            if (samp_2d_) ID3D11SamplerState_Release(samp_2d_);
            samp_2d_ = NULL;
            if (scaling_ > 0) {                /* the same wrapping, smooth, top level only: for the sharp sampling of 2D art */
                sm.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sm.MaxAnisotropy = 0; sm.MaxLOD = 0.0f; sm.MipLODBias = 0.0f;
                ID3D11Device_CreateSamplerState(dev_, &sm, &samp_2d_);
            }
            st_.samp_dirty = 0;
        }
    }

    /* Release 8.3, the PS2 crowd (CoreLink.crowd_tl): triangles with depth test and write after the arena's draw.
       tex < 0: solid colour; otherwise one of crowd_tex's textures, modulated twice by the vertex colour (the PS2's own
       blend), cut out by alpha. */
    surf crowd_surf_[64];
    int crowd_ntex_ = 0;
    int crowd_tex(const void *bgra, int w, int h)
    {
        D3D11_TEXTURE2D_DESC d;
        D3D11_SUBRESOURCE_DATA sd;
        surf *s;
        if (!dev_ || crowd_ntex_ >= 64 || w <= 0 || h <= 0) return -1;
        s = &crowd_surf_[crowd_ntex_];
        memset(s, 0, sizeof *s);
        memset(&d, 0, sizeof d);
        d.Width = (UINT)w; d.Height = (UINT)h; d.MipLevels = 1; d.ArraySize = 1; d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.pSysMem = bgra; sd.SysMemPitch = (UINT)w * 4; sd.SysMemSlicePitch = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(dev_, &d, &sd, &s->tex))) return -1;
        if (FAILED(ID3D11Device_CreateShaderResourceView(dev_, (ID3D11Resource *)s->tex, NULL, &s->srv))) return -1;
        s->w = (DWORD)w; s->h = (DWORD)h; s->bpp = 32; s->levels = 1; s->mem = (BYTE *)bgra; s->ref = 1;
        return crowd_ntex_++;
    }
    void crowd_tl(surf *back, const void *verts, DWORD nverts, const WORD *idx, DWORD nidx, int tex)
    {
        DWORD rs[256], tss0[32];
        surf *t0 = st_.tex[0];
        memcpy(rs, st_.rs, sizeof rs); memcpy(tss0, st_.tss[0], sizeof tss0);
        st_.tex[0] = tex >= 0 && tex < crowd_ntex_ ? &crowd_surf_[tex] : NULL;
        st_.rs[D3DRENDERSTATE_ZENABLE] = 1; st_.rs[D3DRENDERSTATE_ZWRITEENABLE] = 1; st_.rs[D3DRENDERSTATE_ZFUNC] = D3DCMP_LESSEQUAL;
        st_.rs[D3DRENDERSTATE_ALPHABLENDENABLE] = 0; st_.rs[D3DRENDERSTATE_CULLMODE] = D3DCULL_NONE;
        st_.rs[D3DRENDERSTATE_SPECULARENABLE] = 0; st_.rs[D3DRENDERSTATE_FOGENABLE] = 0;
        if (st_.tex[0]) {
            st_.rs[D3DRENDERSTATE_ALPHATESTENABLE] = 1; st_.rs[D3DRENDERSTATE_ALPHAFUNC] = D3DCMP_GREATER; st_.rs[D3DRENDERSTATE_ALPHAREF] = 0x60;
            st_.tss[0][D3DTSS_COLOROP] = D3DTOP_MODULATE2X; st_.tss[0][D3DTSS_COLORARG1] = D3DTA_TEXTURE; st_.tss[0][D3DTSS_COLORARG2] = D3DTA_DIFFUSE;
            st_.tss[0][D3DTSS_ALPHAOP] = D3DTOP_SELECTARG1; st_.tss[0][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
            st_.tss[0][D3DTSS_ADDRESSU] = st_.tss[0][D3DTSS_ADDRESSV] = D3DTADDRESS_WRAP;
        } else {
            st_.rs[D3DRENDERSTATE_ALPHATESTENABLE] = 0;
            st_.tss[0][D3DTSS_COLOROP] = D3DTOP_SELECTARG1; st_.tss[0][D3DTSS_COLORARG1] = D3DTA_DIFFUSE;
            st_.tss[0][D3DTSS_ALPHAOP] = D3DTOP_SELECTARG1; st_.tss[0][D3DTSS_ALPHAARG1] = D3DTA_DIFFUSE;
        }
        st_.blend_dirty = st_.depth_dirty = st_.samp_dirty = 1;
        draw(back, verts, nverts, idx, nidx);
        memcpy(st_.rs, rs, sizeof rs); memcpy(st_.tss[0], tss0, sizeof tss0); st_.tex[0] = t0;
        st_.blend_dirty = st_.depth_dirty = st_.samp_dirty = 1;
    }
    void draw(surf *back, const void *verts, DWORD nverts, const WORD *idx, DWORD nidx)
    {
        D3D11_MAPPED_SUBRESOURCE m;
        ID3D11ShaderResourceView *srv, *none = NULL;
        UINT stride = 32, off = 0;
        float c[24];
        int flat = 0, flat_z = 0;
        DWORD tf = st_.rs[D3DRENDERSTATE_TEXTUREFACTOR];
        if (!back || !start(back->w, back->h) || !nverts || !nidx || nverts > kMaxVerts || nidx > kMaxIndices) return;
        if (g_core && g_core->overlays && !post_done_ && (sharpen_ > 0 || edge_aa_ || deband_)) post();
        apply_state();
        srv = texture(st_.tex[0], st_.rs[D3DRENDERSTATE_ZENABLE] != 0);
        /* [ddraw] HudScale (standard 18): the match overlays (score, clocks, stat boxes: what the game draws while
           CoreLink.overlays is set, but for the presentation screens of layer 1) larger or smaller, 50 to 200 per cent;
           100 = as the game draws them. Each draw grows from the screen point of its region: a corner, the middle of an
           edge, or the middle (thirds of the layout across and down), so a panel and its text grow together and stay
           in their corner. The player markers are not overlays (drawn with the 3D). Where they sit is WideOverlays. */
        if (hud_scale_ < 0) { hud_scale_ = (int)g_settings.get_int("HudScale", 100); if (hud_scale_ < 50 || hud_scale_ > 200) hud_scale_ = 100; }
        if (hud_scale_ != 100 && g_core && g_core->overlays && g_core->overlay_layer != 1 && nverts <= kMaxVerts) {
            static float moved[kMaxVerts * 8];
            const float *v = (const float *)verts;
            float x0 = v[0], x1 = v[0], y0 = v[1], y1 = v[1], cx, cy, ax, ay, k = hud_scale_ / 100.0f;
            float w = (float)g_pic.gw - 2.0f * (float)g_core->shift_x, h = (float)g_pic.gh;      /* the layout's own width (4:3 with WideOverlays=4:3) */
            DWORD i;
            for (i = 1; i < nverts; i++) {
                float x = v[i * 8], y = v[i * 8 + 1];
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
            cx = (x0 + x1) * 0.5f; cy = (y0 + y1) * 0.5f;
            ax = cx < w / 3 ? 0.0f : cx > w * 2 / 3 ? w : w * 0.5f;
            ay = cy < h / 3 ? 0.0f : cy > h * 2 / 3 ? h : h * 0.5f;
            memcpy(moved, verts, (size_t)nverts * 32);
            for (i = 0; i < nverts; i++) { moved[i * 8] = ax + (moved[i * 8] - ax) * k; moved[i * 8 + 1] = ay + (moved[i * 8 + 1] - ay) * k; }
            verts = moved;
        }
        /* The vertices and indices go one after another into the two buffers, which are thrown away only when full
           (since build 20261206.1100). Before, each draw threw away both whole buffers (2 MB and 768 KB) to write a
           few hundred bytes: about 160 times a frame in a match. On a handheld PC (AMD) that kept the game's thread
           in the driver for about 15 ms a frame, and a match ran at about 50 frames a second with the GPU 30% busy
           (6 Dec 2026). Debug: DrawRing=0 = as before. */
        if (draw_ring_ < 0) draw_ring_ = !NBA2001_DEBUG || g_settings.get_int("DrawRing", 1);
        if (!draw_ring_) vb_at_ = ib_at_ = 0xFFFFFFFFu;
        {
            D3D11_MAP how = D3D11_MAP_WRITE_NO_OVERWRITE;
            if (vb_at_ > kMaxVerts || kMaxVerts - vb_at_ < nverts) { how = D3D11_MAP_WRITE_DISCARD; vb_at_ = 0; }
            if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)vb_, 0, how, 0, &m))) { vb_at_ = 0xFFFFFFFFu; return; }
            memcpy((BYTE *)m.pData + (size_t)vb_at_ * 32, verts, (size_t)nverts * 32);
            ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)vb_, 0);
            how = D3D11_MAP_WRITE_NO_OVERWRITE;
            if (ib_at_ > kMaxIndices || kMaxIndices - ib_at_ < nidx) { how = D3D11_MAP_WRITE_DISCARD; ib_at_ = 0; }
            if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)ib_, 0, how, 0, &m))) { ib_at_ = 0xFFFFFFFFu; return; }
            memcpy((BYTE *)m.pData + (size_t)ib_at_ * 2, idx, (size_t)nidx * 2);
            ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)ib_, 0);
        }
        memset(c, 0, sizeof c);
        c[0] = 2.0f / (float)g_pic.gw; c[1] = 2.0f / (float)g_pic.gh;
        c[2] = g_core ? (float)g_core->shift_x : 0.0f;       /* widescreen: the match overlays drawn in the middle 4:3 */
        c[4] = (float)st_.tss[0][D3DTSS_COLOROP]; c[5] = (float)(st_.tss[0][D3DTSS_COLORARG1] & 15); c[6] = (float)(st_.tss[0][D3DTSS_COLORARG2] & 15);
        c[7] = (float)st_.tss[0][D3DTSS_ALPHAOP];
        c[8] = (float)(st_.tss[0][D3DTSS_ALPHAARG1] & 15); c[9] = (float)(st_.tss[0][D3DTSS_ALPHAARG2] & 15);
        c[10] = st_.rs[D3DRENDERSTATE_ALPHATESTENABLE] ? (float)st_.rs[D3DRENDERSTATE_ALPHAFUNC] : 0.0f;
        c[11] = (float)(st_.rs[D3DRENDERSTATE_ALPHAREF] & 255) / 255.0f;
        c[12] = ((tf >> 16) & 255) / 255.0f; c[13] = ((tf >> 8) & 255) / 255.0f; c[14] = (tf & 255) / 255.0f; c[15] = (tf >> 24) / 255.0f;
        c[16] = st_.rs[D3DRENDERSTATE_SPECULARENABLE] ? 1.0f : 0.0f;
        c[17] = srv ? 1.0f : 0.0f;
        /* [ddraw] Scaling=sharp or integer: 2D art is what the game draws flat on the screen with no depth test
           (menus, the score and the other match overlays): every corner at the same depth and the same 1/w. */
        /* Build 20261206.0500 took this out on a wrong guess at the cause of the dots of readback's edges; back
           since 0700 (tested and kept). Debug: SharpDraws=0 leaves the triangle-drawn art smooth. */
        if (sharp_draws_ < 0) sharp_draws_ = !NBA2001_DEBUG || g_settings.get_int("SharpDraws", 1);
        if (sharp_draws_ > 0 && scaling_ > 0 && srv && samp_2d_ && !st_.rs[D3DRENDERSTATE_ZENABLE]) {
            const float *v = (const float *)verts;
            DWORD k;
            for (k = 1; k < nverts && v[k * 8 + 3] == v[3] && v[k * 8 + 2] == v[2]; k++) ;
            flat = k == nverts;
        }
        c[18] = flat ? (g_pic.tw > g_pic.gw ? (float)g_pic.tw / (float)g_pic.gw : 1.0f) : 0.0f;      /* misc.z: sharp sampling, and its scale */
        if (look16_ < 0) {
            char t[16];
            g_settings.get_text("Look16", "off", t, sizeof t);
            look16_ = (t[0] | 0x20) == 'v' ? (t[1] >= '1' && t[1] <= '3' ? t[1] - '0' : 1) : t[0] >= '1' && t[0] <= '3' ? t[0] - '0' : 0;
            g_log.line("16-bit look: %s", look16_ == 1 ? "Voodoo 1 (dither)" : look16_ == 2 ? "Voodoo 2 (dither, 4x1 output filter)" : look16_ == 3 ? "Voodoo 3 (dither, 2x2 output filter)" : "off");
        }
        c[20] = look16_ > 0 ? 1.0f : 0.0f;                               /* look.x */
        c[21] = g_pic.gw ? (float)g_pic.tw / (float)g_pic.gw : 1.0f;       /* look.y: target pixels to one game pixel */
        if (depth32_ > 0 || shadow_test_) {
            const float *v = (const float *)verts;
            DWORD k;
            for (k = 1; k < nverts && v[k * 8 + 2] == v[2]; k++) ;
            flat_z = k == nverts;
            c[19] = v[2];
            if (shadow_test_ && flat_z && st_.rs[D3DRENDERSTATE_ZFUNC] == D3DCMP_NOTEQUAL) c[3] = 1.0f;
        }
        if (FAILED(ID3D11DeviceContext_Map(ctx_, (ID3D11Resource *)cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
        memcpy(m.pData, c, sizeof c);
        ID3D11DeviceContext_Unmap(ctx_, (ID3D11Resource *)cb_, 0);
        view(0, 0, g_pic.tw, g_pic.th);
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
        ID3D11DeviceContext_PSSetShader(ctx_, depth32_ > 0 && flat_z ? ps_game_z_ : ps_game_, NULL, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(ctx_, 0, 1, &cb_);
        ID3D11DeviceContext_PSSetConstantBuffers(ctx_, 0, 1, &cb_);
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 0, 1, srv ? &srv : &none);
        ID3D11DeviceContext_PSSetSamplers(ctx_, 0, 1, flat ? &samp_2d_ : &samp_game_);
        if (flat) InterlockedIncrement(&flat_draws_);
        if (NBA2001_DEBUG && st_.rs[D3DRENDERSTATE_ALPHATESTENABLE]) {         /* Debug, AlphaLog=1: spike S6.6 */
            static int log = -1, seen_n;
            static DWORD seen[32];
            static ULONGLONG n_at, n_open;
            if (log < 0) log = (int)g_settings.get_int("AlphaLog", 0);
            if (log > 0) {
                surf *t = st_.tex[0];
                int blend = st_.rs[D3DRENDERSTATE_ALPHABLENDENABLE] != 0, i;
                DWORD key = (t ? (t->w << 20 | t->h << 8) : 0) ^ (st_.rs[D3DRENDERSTATE_ALPHAFUNC] << 4) ^ (st_.rs[D3DRENDERSTATE_ALPHAREF] & 255) << 24 ^ (DWORD)blend;
                n_at++; if (!blend) n_open++;
                for (i = 0; i < seen_n && seen[i] != key; i++) ;
                if (i == seen_n && seen_n < 32) {
                    seen[seen_n++] = key;
                    g_log.line("alpha test: texture %lux%lu, func %lu, ref %lu, blend %s (src %lu dst %lu), z write %lu, %lu triangles, %s; so far %llu draws, %llu without blending",
                        t ? (unsigned long)t->w : 0, t ? (unsigned long)t->h : 0, (unsigned long)st_.rs[D3DRENDERSTATE_ALPHAFUNC], (unsigned long)(st_.rs[D3DRENDERSTATE_ALPHAREF] & 255),
                        blend ? "on" : "off", (unsigned long)st_.rs[D3DRENDERSTATE_SRCBLEND], (unsigned long)st_.rs[D3DRENDERSTATE_DESTBLEND],
                        (unsigned long)st_.rs[D3DRENDERSTATE_ZWRITEENABLE], (unsigned long)(nidx / 3), g_core && g_core->match_view ? "match" : "menus",
                        n_at, n_open);
                }
            }
        }
        ID3D11DeviceContext_DrawIndexed(ctx_, nidx, ib_at_, (INT)vb_at_);
        vb_at_ += nverts; ib_at_ += nidx;
        ID3D11DeviceContext_PSSetShaderResources(ctx_, 0, 1, &none);
        rt_changed_ = 1; rt_ms_dirty_ = 1;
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

