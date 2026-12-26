/* Release 8.3: builds the PS2 3D crowd's data file from the player's own PS2 disc (CC0). A port of the workspace tools
   the spike used (investigations 13): the person's mesh from the crowd's VU1 program (as src/tests/crowd_walk_test.cpp),
   its atlases, clips and seats; the arena model's chairs and officials' table; the playback constants and behaviour
   groups from SLUS_201.02; the extra corner rows. Its output is byte for byte the file the tools made, which the
   caller checks by SHA-256. Nothing of EA's is in this source: only where things are in the disc's files. */
#include "ps2crowd.h"
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace ps2crowd {

const Source kSources[7] = {
    { "SS\\XCROWD.CPF", 6496, "3c80b14ec4354119d5ea15fb066d44f4b5607b38925ad25e2867873aaeea6d23" },
    { "SS\\XCROWD.ANM", 208960, "2061f17e068a14a49483e0824fa8f887f13b51603652673d06766fc63fa29d12" },
    { "SS\\XCRWDPOS.BIN", 45712, "d58ac717ceadd0ffb38c8bf08a50bbee661b099a628e1bcdb44e087d74da5687" },
    { "SS\\XNONE.SSH", 62992, "fe9359bad2910aaeb4bdb472273e6173877d5e7e5d896bf70ab82d9f02b94658" },
    { "NET\\RENDER\\XCOURTS.VIV", 2554182, "cd83579ecdc427d528e2521a596f7419b814f515897cd1befd5b204bb1c7bee8" },
    { "NET\\RENDER\\XRENCMN.VIV", 3130995, "9c7ea56496c46a8d9ba73d9762397fc04b4a9f451782472f2c87811b1da0d903" },
    { "SLUS_201.02", 3783728, "458f35d56022cfd57e4241242802fc9e3fde8806031b2458b690e6a18e6835ec" },
};
const char kSha256[] = "5ab2e6d6532c4318a4085e287d6737f0c5e1eed628cc2478948a59923b47aed6";

namespace {

using Bytes = std::vector<uint8_t>;
struct Fail { std::string why; };
void need(bool ok, const char *why) { if (!ok) throw Fail{ why }; }

uint32_t u32(const Bytes &b, size_t o) { need(o + 4 <= b.size(), "a file is shorter than expected"); return (uint32_t)b[o] | (uint32_t)b[o + 1] << 8 | (uint32_t)b[o + 2] << 16 | (uint32_t)b[o + 3] << 24; }
uint16_t u16(const Bytes &b, size_t o) { need(o + 2 <= b.size(), "a file is shorter than expected"); return (uint16_t)(b[o] | b[o + 1] << 8); }
int16_t s16(const Bytes &b, size_t o) { return (int16_t)u16(b, o); }
uint32_t be32(const Bytes &b, size_t o) { need(o + 4 <= b.size(), "a file is shorter than expected"); return (uint32_t)b[o] << 24 | (uint32_t)b[o + 1] << 16 | (uint32_t)b[o + 2] << 8 | b[o + 3]; }
float f32(const Bytes &b, size_t o) { uint32_t u = u32(b, o); float f; std::memcpy(&f, &u, 4); return f; }

void put(Bytes &o, const void *p, size_t n) { o.insert(o.end(), (const uint8_t *)p, (const uint8_t *)p + n); }
void put32(Bytes &o, uint32_t x) { for (int i = 0; i < 4; i++) o.push_back((uint8_t)(x >> (8 * i))); }
void put16(Bytes &o, uint16_t x) { o.push_back((uint8_t)x); o.push_back((uint8_t)(x >> 8)); }
void putf(Bytes &o, double d) { float f = (float)d; uint32_t u; std::memcpy(&u, &f, 4); put32(o, u); }
void puts(Bytes &o, const char *s) { put(o, s, std::strlen(s)); }

/* ---- RGBA texels to the core's BGRA (PS2 alpha: 0x80 is opaque) ---- */
struct Rgba { uint8_t r, g, b, a; };
struct Image { int w = 0, h = 0; std::vector<Rgba> px; bool found = false; };
void bgra(Bytes &o, const Image &im)
{
    for (const Rgba &c : im.px) { o.push_back(c.b); o.push_back(c.g); o.push_back(c.r); o.push_back((uint8_t)(c.a * 2 > 255 ? 255 : c.a * 2)); }
}

/* ---- .ssh texture banks: 8-bit (palette of 256, CLUT-swizzled) and 4-bit (palette of 16) ---- */
Image ssh(const Bytes &b, const char *name, bool allow4)
{
    Image im;
    uint32_t n = u32(b, 8);
    size_t eo = 0;
    for (uint32_t i = 0; i < n; i++) {
        need(16 + i * 8 + 8 <= b.size(), "a texture bank is damaged");
        if (std::memcmp(&b[16 + i * 8], name, 4) == 0) { eo = u32(b, 20 + i * 8); im.found = true; }
    }
    if (!im.found) return im;
    im.w = u16(b, eo + 4); im.h = u16(b, eo + 6);
    bool four = allow4 && b[eo] == 1;
    size_t bytes = four ? (size_t)im.w * im.h / 2 : (size_t)im.w * im.h;
    size_t po = eo + 16 + bytes;
    need(po <= b.size(), "a texture bank is damaged");
    while (true) {
        need(po < b.size(), "a texture bank is damaged");
        uint8_t t = b[po];
        if (t == 0x21 || t == 0x22 || t == 0x23 || t == 0x24 || t == 0x2A) break;
        po++;
    }
    int pn = four ? 16 : 256;
    need(po + 16 + (size_t)pn * 4 <= b.size(), "a texture bank is damaged");
    std::vector<Rgba> pal(pn);
    for (int k = 0; k < pn; k++) { const uint8_t *p = &b[po + 16 + k * 4]; pal[k] = { p[0], p[1], p[2], p[3] }; }
    if (four) {
        for (size_t i = 0; i < bytes; i++) { uint8_t x = b[eo + 16 + i]; im.px.push_back(pal[x & 15]); im.px.push_back(pal[x >> 4]); }
    } else {
        std::vector<Rgba> sw(256);
        for (int k = 0; k < 256; k++) sw[k] = pal[(k & ~0x18) | ((k & 0x08) << 1) | ((k & 0x10) >> 1)];
        for (size_t i = 0; i < bytes; i++) im.px.push_back(sw[b[eo + 16 + i]]);
    }
    return im;
}

/* ---- .viv archives (BIGF, big-endian directory) and EA RefPack ---- */
struct Entry { std::string name; uint32_t off, size; };
std::vector<Entry> viv(const Bytes &d)
{
    need(d.size() >= 16 && (!std::memcmp(d.data(), "BIGF", 4) || !std::memcmp(d.data(), "BIG4", 4) || !std::memcmp(d.data(), "BIGH", 4)), "an archive is not the expected kind");
    uint32_t n = be32(d, 8);
    size_t p = 16;
    std::vector<Entry> es;
    for (uint32_t i = 0; i < n; i++) {
        Entry e; e.off = be32(d, p); e.size = be32(d, p + 4); p += 8;
        while (p < d.size() && d[p]) e.name += (char)d[p++];
        need(p < d.size(), "an archive is damaged");
        p++;
        need((uint64_t)e.off + e.size <= d.size(), "an archive is damaged");
        es.push_back(e);
    }
    return es;
}
Bytes refpack(const uint8_t *d, size_t len)
{
    Bytes out;
    size_t i = 0;
    auto at = [&](size_t k) { need(k < len, "a packed file is damaged"); return d[k]; };
    int flags = at(0) << 8 | at(1); i = 2;
    i += (flags & 0x8000) ? 4 : 3;
    if (flags & 0x0100) i += (flags & 0x8000) ? 4 : 3;
    auto lit = [&](size_t n) { need(i + n <= len, "a packed file is damaged"); out.insert(out.end(), d + i, d + i + n); i += n; };
    while (i < len) {
        uint8_t b0 = d[i];
        size_t l, o;
        if (b0 < 0x80) {
            uint8_t b1 = at(i + 1); i += 2;
            lit(b0 & 3);
            l = ((b0 >> 2) & 7) + 3; o = ((b0 & 0x60) << 3) + b1 + 1;
        } else if (b0 < 0xC0) {
            uint8_t b1 = at(i + 1), b2 = at(i + 2); i += 3;
            lit(b1 >> 6);
            l = (b0 & 0x3F) + 4; o = ((b1 & 0x3F) << 8) + b2 + 1;
        } else if (b0 < 0xE0) {
            uint8_t b1 = at(i + 1), b2 = at(i + 2), b3 = at(i + 3); i += 4;
            lit(b0 & 3);
            l = ((b0 & 0x0C) << 6) + b3 + 5; o = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1;
        } else if (b0 < 0xFC) {
            i += 1; lit(((b0 & 0x1F) << 2) + 4); continue;
        } else {
            i += 1; lit(b0 & 3); break;
        }
        need(o <= out.size(), "a packed file is damaged");
        for (size_t k = 0; k < l; k++) out.push_back(out[out.size() - o]);
    }
    return out;
}
Bytes member(const Bytes &d, const std::vector<Entry> &es, const char *name)
{
    for (const Entry &e : es) {
        if (e.name != name) continue;
        const uint8_t *p = &d[e.off];
        if (e.size > 2 && p[1] == 0xFB && (p[0] & 0xFE) == 0x10) return refpack(p, e.size);
        return Bytes(p, p + e.size);
    }
    throw Fail{ std::string("an archive has no ") + name };
}

/* ---- the PS2 arena model (.e3x): materials, then VIF chunks grouped by material ---- */
struct Chunk { int mat = -1; std::vector<int> strips; std::vector<std::pair<int, int>> uv; std::vector<Rgba> col; std::vector<int> pos; /* x,y,z */ bool has_col = false, has_uv = false, has_pos = false, has_strips = false; };
struct Model { std::vector<std::string> mats; float scale = 0; std::vector<Chunk> chunks; };

size_t unpack_size(int cmd, int num)
{
    static const int VL[3] = { 4, 2, 1 };
    int vn = (cmd >> 2) & 3, vl = cmd & 3;
    if (vl == 3) return (size_t)num * 2;
    return (size_t)num * (vn + 1) * VL[vl];
}
Model e3x(const Bytes &b)
{
    Model m;
    uint32_t n = u32(b, 4);
    need(32 + (size_t)n * 100 + 24 <= b.size(), "the arena model is damaged");
    for (uint32_t i = 0; i < n; i++) m.mats.push_back(std::string((const char *)&b[32 + i * 100 + 20], 4));
    m.scale = f32(b, 32 + n * 100 + 12);
    const uint8_t key[4] = { 0x00, 0x80, 0x02, 0x6C };
    std::vector<size_t> starts;
    for (size_t p = 32 + (size_t)n * 100; p + 4 <= b.size(); p++) if (!std::memcmp(&b[p], key, 4)) starts.push_back(p);
    bool have_prev = false; size_t prev_end = 0; int gmat = -1;
    for (size_t s : starts) {
        size_t end = std::min(s + 8000, b.size());
        Chunk ch;
        bool mscal = false; size_t chunk_end = 0;
        bool stop = false;   /* the chunk's fields are taken up to its first MSCAL */
        size_t p = s;
        while (p + 4 <= end) {
            uint32_t w = u32(b, p);
            int cmd = (w >> 24) & 0x7F, num = (w >> 16) & 0xFF, imm = w & 0xFFFF;
            size_t at = p; p += 4;
            if (cmd >= 0x60) {
                int nn = num ? num : 256;
                size_t sz = (unpack_size(cmd, nn) + 3) & ~(size_t)3;
                if (!stop) {
                    int addr = imm & 0x3FF; (void)addr;
                    auto pl = [&](size_t k) { need(p + k < b.size(), "the arena model is damaged"); return p + k; };
                    if (cmd == 0x66) { ch.strips.clear(); for (int i = 0; i < nn; i++) ch.strips.push_back(b[pl(i * 2)]); ch.has_strips = true; }
                    else if (cmd == 0x75) { ch.uv.clear(); for (int i = 0; i < nn; i++) { pl(i * 4 + 3); ch.uv.push_back({ s16(b, p + i * 4), s16(b, p + i * 4 + 2) }); } ch.has_uv = true; }
                    else if (cmd == 0x7E) { ch.col.clear(); for (int i = 0; i < nn; i++) { pl(i * 4 + 3); ch.col.push_back({ b[p + i * 4], b[p + i * 4 + 1], b[p + i * 4 + 2], b[p + i * 4 + 3] }); } ch.has_col = true; }
                    else if (cmd == 0x79) { ch.pos.clear(); for (int i = 0; i < nn; i++) { pl(i * 6 + 5); for (int a = 0; a < 3; a++) ch.pos.push_back(s16(b, p + i * 6 + a * 2)); } ch.has_pos = true; }
                }
                p += sz;
            } else if (cmd == 0x20) p += 4;
            else if (cmd == 0x30 || cmd == 0x31) p += 16;
            else if (cmd == 0x4A) p += (size_t)(num ? num : 256) * 8;
            else if (cmd == 0x50 || cmd == 0x51) p += (size_t)(imm ? imm : 65536) * 16;
            else if (cmd == 0x14) { if (!mscal) { mscal = true; chunk_end = at + 4; } stop = true; }
        }
        if (!have_prev || s - prev_end > 0x40) {
            for (size_t q = s - 0x60; q < s; q += 4) {
                uint32_t a0 = u32(b, q), a1 = u32(b, q + 4), a2 = u32(b, q + 8), a3 = u32(b, q + 12);
                if (a1 == 8 && a3 == 3 && a0 % 16 == 0 && a0 > 0) { gmat = (int)a2; break; }
            }
        }
        have_prev = mscal; prev_end = chunk_end;
        ch.mat = gmat;
        m.chunks.push_back(ch);
    }
    return m;
}
std::vector<int> triangles(const Chunk &ch)
{
    std::vector<int> out;
    int k = 0;
    for (int L : ch.strips) {
        for (int i = 2; i < L; i++) {
            int a = k + i - 2, b = k + i - 1, c = k + i;
            if (i % 2) std::swap(a, b);
            out.insert(out.end(), { a, b, c });
        }
        k += L;
    }
    return out;
}
bool is_mat(const Model &m, const Chunk &ch, const char *name) { return ch.mat >= 0 && ch.mat < (int)m.mats.size() && m.mats[ch.mat] == name; }

/* one material's chunks as a triangle list: x, y, z, u, v (floats) and the diffuse colour, in PS2 world units */
struct Vert { float x, y, z, u, v; uint32_t c; };
void geometry(const Model &m, const char *mat, std::vector<Vert> &vs, std::vector<int> &ts)
{
    double sc = m.scale;
    for (const Chunk &ch : m.chunks) {
        if (!is_mat(m, ch, mat)) continue;
        need(ch.has_pos && ch.has_col && ch.has_uv && ch.has_strips, "the arena model is damaged");
        int base = (int)vs.size(), nv = (int)ch.pos.size() / 3;
        need((int)ch.col.size() >= nv && (int)ch.uv.size() >= nv, "the arena model is damaged");
        for (int k = 0; k < nv; k++) {
            const Rgba &c = ch.col[k];   /* V4-8 RGBA, 0x80 = 1.0: drawn MODULATE2X, so the raw byte is the diffuse */
            vs.push_back({ (float)(ch.pos[k * 3] * sc), (float)(ch.pos[k * 3 + 1] * sc), (float)(ch.pos[k * 3 + 2] * sc),
                           (float)(ch.uv[k].first / 4096.0), (float)(ch.uv[k].second / 4096.0), 0xFF000000u | (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b });
        }
        for (int t : triangles(ch)) ts.push_back(base + t);
    }
}
void put_geometry(Bytes &o, const std::vector<Vert> &vs, const std::vector<int> &ts)
{
    for (const Vert &v : vs) { putf(o, v.x); putf(o, v.y); putf(o, v.z); putf(o, v.u); putf(o, v.v); put32(o, v.c); }
    for (int t : ts) { need(t >= 0 && t < 65536, "too many vertices"); put16(o, (uint16_t)t); }
}

/* ---- the crowd person's VU1 program: which position reaches which strip slot (crowd_walk_test.cpp) ---- */
struct Walk {
    int vf[32], acc = -1, q = -1;
    std::map<int, std::vector<int>> stored;
    bool mixed = false;
    Walk() { for (int &t : vf) t = -1; }
    int merge(std::initializer_list<int> in)
    {
        int t = -1;
        for (int x : in) { if (x < 0) continue; if (t >= 0 && t != x) mixed = true; t = x; }
        return t;
    }
    void pair(uint32_t lo, uint32_t up)
    {
        int op = up & 0x3F, fd = (up >> 6) & 31, fs = (up >> 11) & 31, ft = (up >> 16) & 31;
        if (op < 0x3C) {
            bool acc_in = (op >= 0x08 && op <= 0x0F) || op == 0x21 || op == 0x23 || op == 0x25 || op == 0x27 || op == 0x29 || op == 0x2D || op == 0x2E;
            bool q_in = op == 0x1C || op == 0x20 || op == 0x21 || op == 0x24 || op == 0x25;
            int t = merge({ vf[fs], vf[ft], acc_in ? acc : -1, q_in ? q : -1 });
            if (fd) vf[fd] = t;
        } else {
            int op2 = (int)(((up >> 4) & 0x7C) | (up & 3));
            if (op2 == 0x2F || op2 == 0x1F) ;
            else if ((op2 >= 0x10 && op2 <= 0x17) || op2 == 0x1D) { if (ft) vf[ft] = vf[fs]; }
            else {
                bool acc_in = (op2 >= 0x08 && op2 <= 0x0F) || op2 == 0x21 || op2 == 0x23 || op2 == 0x25 || op2 == 0x27 || op2 == 0x29 || op2 == 0x2D;
                bool q_in = op2 == 0x1C || op2 == 0x20 || op2 == 0x21 || op2 == 0x24 || op2 == 0x25;
                acc = merge({ vf[fs], vf[ft], acc_in ? acc : -1, q_in ? q : -1 });
            }
        }
        if (up & 0x80000000u) return;
        int o7 = (int)(lo >> 25), lft = (lo >> 16) & 31, lfs = (lo >> 11) & 31, imm = (int)(lo & 0x7FF);
        if (imm & 0x400) imm -= 0x800;
        if (o7 == 0x00) { if (lft) vf[lft] = imm >= 13 && imm <= 85 ? imm - 13 : -1; }
        else if (o7 == 0x01) stored[imm].push_back(vf[lfs]);
        else if (o7 == 0x40 && (lo & 0x3F) >= 0x3C) {
            int f2 = (int)(((lo & 0x7C0) >> 4) | (lo & 3));
            if (f2 == 0x38) q = merge({ vf[lfs], vf[lft] });
            else if ((f2 == 0x30 || f2 == 0x31) && lft) vf[lft] = vf[lfs];
        }
    }
};
void person(const Bytes &slus, const Bytes &cpf, Bytes &o)
{
    static const struct { uint32_t off, size; } code[] = { { 0x394D78, 0x800 }, { 0x395580, 0x800 }, { 0x395D88, 0x410 } };
    Walk w;
    for (auto &c : code) for (uint32_t p = c.off; p < c.off + c.size; p += 8) w.pair(u32(slus, p), u32(slus, p + 4));
    need(!w.mixed, "the crowd's program is not the expected one");
    auto qw = [&](int i) { return (size_t)0x20 + (size_t)i * 16; };
    struct V { int pos, part; float u, v; };
    std::vector<V> verts;
    std::vector<int> tris;
    static const struct { int uv0, xyz0, n; } strips[] = { { 90, 91, 149 }, { 391, 392, 6 } };
    for (int s = 0; s < 2; s++) {
        std::vector<std::pair<int, int>> idx;
        for (int k = 0; k < strips[s].n; k++) {
            int slot = strips[s].xyz0 + 2 * k;
            auto it = w.stored.find(slot);
            need(it != w.stored.end() && !it->second.empty(), "the crowd's program is not the expected one");
            int pos = it->second[0];
            for (int t : it->second) need(t == pos && t >= 0, "the crowd's program is not the expected one");
            uint32_t u = u32(cpf, qw(strips[s].uv0 + 2 * k)), v = u32(cpf, qw(strips[s].uv0 + 2 * k) + 4);
            int adc = (int)(u32(cpf, qw(slot) + 12) >> 15) & 1;
            verts.push_back({ pos, s, (float)((u & 0x3FFF) / 16.0 / 64.0), (float)((v & 0x3FFF) / 16.0 / 64.0) });
            idx.push_back({ (int)verts.size() - 1, adc });
        }
        for (int i = 2; i < (int)idx.size(); i++) {
            if (idx[i].second) continue;
            int a = idx[i - 2].first, b = idx[i - 1].first, c = idx[i].first;
            if (i % 2) std::swap(a, b);
            tris.insert(tris.end(), { a, b, c });
        }
    }
    puts(o, "PCR2"); put32(o, (uint32_t)verts.size()); put32(o, (uint32_t)(tris.size() / 3));
    for (const V &v : verts) { put16(o, (uint16_t)v.pos); put16(o, (uint16_t)v.part); putf(o, v.u); putf(o, v.v); }
    for (int t : tris) put16(o, (uint16_t)t);
}

/* ---- SLUS_201.02 (ELF): a virtual address to a file offset, by its loaded segments ---- */
size_t elf_off(const Bytes &e, uint32_t va)
{
    uint32_t phoff = u32(e, 0x1C);
    int phentsize = u16(e, 0x2A), phnum = u16(e, 0x2C);
    for (int i = 0; i < phnum; i++) {
        size_t h = phoff + (size_t)i * phentsize;
        uint32_t type = u32(e, h), off = u32(e, h + 4), vaddr = u32(e, h + 8), filesz = u32(e, h + 16);
        if (type == 1 && vaddr <= va && va < vaddr + filesz) return off + (va - vaddr);
    }
    throw Fail{ "the PS2 program has no such address" };
}

}  // namespace

bool build(const ReadFn &read, std::vector<uint8_t> &out, std::string &err)
{
    out.clear();
    try {
        Bytes f[7];
        for (int i = 0; i < 7; i++) {
            if (!read(kSources[i].path, f[i])) throw Fail{ std::string(kSources[i].path) + " cannot be read" };
            need(f[i].size() == kSources[i].size, "a source file is not the expected size");
        }
        const Bytes &cpf = f[0], &anm = f[1], &pos = f[2], &none = f[3], &courts = f[4], &rencmn = f[5], &slus = f[6];
        Bytes &o = out;

        /* PCR2: the person's mesh, its 12 atlases, its clips and frames, the 476 seats */
        person(slus, cpf, o);
        for (int a = 0; a < 12; a++) {
            char name[8]; std::snprintf(name, sizeof name, "oc%02d", a);
            Image im = ssh(none, name, false);
            need(im.found && im.w == 64 && im.h == 64, "a crowd texture is missing");
            bgra(o, im);
        }
        need(anm.size() >= 16 + 19 * 900 + 876 * 219, "the crowd's animation is damaged");
        o.insert(o.end(), anm.begin() + 16, anm.begin() + 16 + 19 * 900 + 876 * 219);
        for (int i = 0; i < 476; i++) {
            size_t p = 16 + (size_t)i * 96;
            need(p + 82 <= pos.size(), "the seat file is damaged");
            o.insert(o.end(), pos.begin() + p, pos.begin() + p + 12);
            o.push_back(pos[p + 80]); o.push_back(pos[p + 81]); put16(o, 0);
        }

        /* the chairs: every "tchr" chunk of the PS2 arena model */
        auto es = viv(rencmn);
        Model st = e3x(member(rencmn, es, "xstadium.e3x"));
        std::vector<Vert> cv; std::vector<int> ci;
        geometry(st, "tchr", cv, ci);
        /* two more corner rows on the far side (asked for in the tuning, 17 Dec 2026): copies of the third corner row, each 3 back
           and 1.01 up */
        auto corner_top = [](const Vert &v) { double x = std::fabs((double)v.x), zpc = -(double)v.z; return 48.4 < x && x < 65 && 45.3 < zpc && zpc < 47.6; };
        std::vector<int> sel;
        for (size_t t = 0; t < ci.size(); t += 3)
            if (corner_top(cv[ci[t]]) && corner_top(cv[ci[t + 1]]) && corner_top(cv[ci[t + 2]])) sel.insert(sel.end(), { ci[t], ci[t + 1], ci[t + 2] });
        std::set<int> used(sel.begin(), sel.end());
        for (int r = 1; r <= 2; r++) {
            std::map<int, int> mp;
            for (int k : used) {
                Vert v = cv[k]; mp[k] = (int)cv.size();
                v.y = (float)((double)v.y + 1.01 * r); v.z = (float)((double)v.z - 3.0 * r);
                cv.push_back(v);
            }
            for (int k : sel) ci.push_back(mp[k]);
        }
        put32(o, (uint32_t)cv.size()); put32(o, (uint32_t)(ci.size() / 3));
        put_geometry(o, cv, ci);

        /* the chair textures of each court */
        auto ces = viv(courts);
        std::vector<std::pair<std::string, Image>> cs;
        for (const Entry &e : ces) {
            if (e.name.size() < 9 || e.name.compare(e.name.size() - 9, 9, "court.ssh") != 0) continue;
            Image im = ssh(member(courts, ces, e.name.c_str()), "tchr", false);
            if (im.found && im.w == 128 && im.h == 64 && im.px.size() == 128 * 64) cs.push_back({ e.name.substr(1, 2), im });
        }
        put32(o, (uint32_t)cs.size());
        for (auto &c : cs) { puts(o, c.first.c_str()); o.push_back(0); o.push_back(0); bgra(o, c.second); }

        /* TBL1: the officials' and media table's people and top, textures from xstadium.ssh */
        Bytes stssh = member(rencmn, es, "xstadium.ssh");
        static const char *parts[] = { "tmda", "tmdb", "tmdc", "tmdd", "tmde", "otbl" };
        puts(o, "TBL1"); put32(o, 6);
        for (const char *m : parts) {
            Image im = ssh(stssh, m, true);
            need(im.found, "an officials' table texture is missing");
            std::vector<Vert> v; std::vector<int> t;
            geometry(st, m, v, t);
            puts(o, m); put32(o, im.w); put32(o, im.h); put32(o, (uint32_t)v.size()); put32(o, (uint32_t)(t.size() / 3));
            bgra(o, im); put_geometry(o, v, t);
        }

        /* ANM1: the PS2 crowd's playback rules from SLUS_201.02 (0x1294A0 update, 0x128978 setup): frame step per
           sim tick (gp-0x7FA0), start delay step (gp-0x7F98) and the 17 behaviour groups (0x3B2A10) */
        const uint32_t gp = 0x4A0000 - 0x2B10;
        auto word = [&](uint32_t va) { return u32(slus, elf_off(slus, va)); };
        puts(o, "ANM1"); put32(o, word(gp - 0x7FA0)); put32(o, word(gp - 0x7F98)); put32(o, 800); put32(o, 17);
        for (int g = 0; g < 17; g++) {
            uint32_t va = 0x3B2A10 + g * 20, lst = word(va + 4), wts = word(va + 8);
            put32(o, word(lst)); put32(o, word(lst + 4));
            for (int i = 0; i < 8; i++) put32(o, word(wts + i * 4));
        }

        /* SEX1: seats for the two added corner rows (raw PS2 seat units); atlases turned on so the rows differ */
        Bytes ex; uint32_t n_ex = 0;
        for (int i = 0; i < 476; i++) {
            size_t p = 16 + (size_t)i * 96;
            double x = f32(pos, p), y = f32(pos, p + 4), z = f32(pos, p + 8);
            double X = x * .85, Ypc = -z * .85;
            if (!(48.4 < std::fabs(X) && std::fabs(X) < 65 && 45.3 < Ypc && Ypc < 46.0)) continue;
            uint8_t t0 = pos[p + 80], sh = pos[p + 81];
            for (int r = 1; r <= 2; r++) {
                uint8_t t = (uint8_t)(((((t0 >> 4) + 5 * r) % 12) << 4) | (t0 & 15));
                putf(ex, x); putf(ex, y + 1.01 * r / .85); putf(ex, z - 3.0 * r / .85);
                ex.push_back(t); ex.push_back(sh); put16(ex, 0); n_ex++;
            }
        }
        puts(o, "SEX1"); put32(o, n_ex); o.insert(o.end(), ex.begin(), ex.end());
        return true;
    } catch (const Fail &f) {
        err = f.why; out.clear(); return false;
    }
}

}
