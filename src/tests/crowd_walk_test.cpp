/* Release 8.3 spike S7 (CC0): rebuild the PS2 crowd person's triangles at install time from the user's own disc.
   The triangle list is not in the model file (SS/XCROWD.CPF): the PS2 draws the person with a VU1 program written for
   it, which loads each position (VU qword 13 to 85) and stores it into fixed slots of two triangle strips (qwords 91
   to 387 and 392 to 402, every other qword). Walking that program and following which position reaches which slot
   gives the list; the strips' UVs and "do not close a triangle here" bits come from the model file. Nothing of EA's
   is in this source: the program is read from SLUS_201.02 on the user's disc.
   Build: g++ -std=c++17 -O2 -o crowd_walk_test crowd_walk_test.cpp
   Run:   crowd_walk_test <SLUS_201.02> <XCROWD.CPF>   prints the counts and one line per triangle. */
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include <map>
#include <set>
#include <string>

namespace {

std::vector<uint8_t> load(const char *path)
{
    std::vector<uint8_t> d;
    FILE *f = std::fopen(path, "rb");
    if (!f) return d;
    std::fseek(f, 0, SEEK_END); long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
    d.resize((size_t)n);
    if (n > 0 && std::fread(d.data(), 1, (size_t)n, f) != (size_t)n) d.clear();
    std::fclose(f);
    return d;
}
uint32_t u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Register tags: -1 = carries no position (matrix rows, constants), otherwise the position's number 0..72. */
struct Walk {
    int vf[32], acc = -1, q = -1;
    std::map<int, int> stored;          /* VU qword -> position */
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
            if (op2 == 0x2F || op2 == 0x1F) ;                                     /* NOP, CLIP */
            else if ((op2 >= 0x10 && op2 <= 0x17) || op2 == 0x1D) { if (ft) vf[ft] = vf[fs]; }   /* ITOF, FTOI, ABS */
            else {                                                                 /* the ...A forms write the accumulator */
                bool acc_in = (op2 >= 0x08 && op2 <= 0x0F) || op2 == 0x21 || op2 == 0x23 || op2 == 0x25 || op2 == 0x27 || op2 == 0x29 || op2 == 0x2D;
                bool q_in = op2 == 0x1C || op2 == 0x20 || op2 == 0x21 || op2 == 0x24 || op2 == 0x25;
                acc = merge({ vf[fs], vf[ft], acc_in ? acc : -1, q_in ? q : -1 });
            }
        }
        if (up & 0x80000000u) return;                                             /* I bit: the lower word is a constant */
        int o7 = (int)(lo >> 25), lft = (lo >> 16) & 31, lfs = (lo >> 11) & 31, imm = (int)(lo & 0x7FF);
        if (imm & 0x400) imm -= 0x800;
        if (o7 == 0x00) { if (lft) vf[lft] = imm >= 13 && imm <= 85 ? imm - 13 : -1; }          /* LQ */
        else if (o7 == 0x01) { if (vf[lfs] >= 0) stored[imm] = vf[lfs]; }                        /* SQ */
        else if (o7 == 0x40 && (lo & 0x3F) >= 0x3C) {
            int f2 = (int)(((lo & 0x7C0) >> 4) | (lo & 3));
            if (f2 == 0x38) q = merge({ vf[lfs], vf[lft] });                                    /* DIV */
            else if ((f2 == 0x30 || f2 == 0x31) && lft) vf[lft] = vf[lfs];                     /* MOVE, MR32 */
        }
    }
};

}  // namespace

int main(int argc, char **argv)
{
    if (argc < 3) { std::fprintf(stderr, "usage: crowd_walk_test <SLUS_201.02> <XCROWD.CPF>\n"); return 2; }
    std::vector<uint8_t> slus = load(argv[1]), cpf = load(argv[2]);
    /* the program's three parts in SLUS_201.02 (file offset, bytes); the installer checks the file's SHA-256 first */
    static const struct { uint32_t off, size; } code[] = { { 0x394D78, 0x800 }, { 0x395580, 0x800 }, { 0x395D88, 0x410 } };
    if (slus.size() < 0x396198 || cpf.size() != 6496) { std::fprintf(stderr, "unexpected file sizes\n"); return 3; }
    Walk w;
    for (auto &c : code) for (uint32_t p = c.off; p < c.off + c.size; p += 8) w.pair(u32(&slus[p]), u32(&slus[p + 4]));
    if (w.mixed) { std::fprintf(stderr, "two positions met in one register: not the expected program\n"); return 4; }
    auto qw = [&](int i) { return &cpf[0x20 + (size_t)i * 16]; };
    struct V { int pos; float u, v; int part; };
    std::vector<V> verts;
    std::vector<int> tris;
    std::set<int> used;
    static const struct { int uv0, xyz0, n; } strips[] = { { 90, 91, 149 }, { 391, 392, 6 } };
    for (int s = 0; s < 2; s++) {
        std::vector<std::pair<int, int>> idx;
        for (int k = 0; k < strips[s].n; k++) {
            int slot = strips[s].xyz0 + 2 * k;
            auto it = w.stored.find(slot);
            if (it == w.stored.end()) { std::fprintf(stderr, "slot %d never stored\n", slot); return 5; }
            const uint8_t *uv = qw(strips[s].uv0 + 2 * k), *xyz = qw(slot);
            int adc = (int)(u32(xyz + 12) >> 15) & 1;
            verts.push_back({ it->second, (u32(uv) & 0x3FFF) / 1024.0f, (u32(uv + 4) & 0x3FFF) / 1024.0f, s });
            used.insert(it->second);
            idx.push_back({ (int)verts.size() - 1, adc });
        }
        for (int i = 2; i < (int)idx.size(); i++) {
            if (idx[i].second) continue;
            int a = idx[i - 2].first, b = idx[i - 1].first, c = idx[i].first;
            if (i % 2) std::swap(a, b);
            tris.insert(tris.end(), { a, b, c });
        }
    }
    int body = 0;
    for (size_t t = 0; t < tris.size(); t += 3) body += verts[tris[t]].part == 0;
    std::printf("strip vertices %zu, triangles %zu (body %d, sign %zu), positions used %zu of 73\n", verts.size(), tris.size() / 3, body,
                tris.size() / 3 - body, used.size());
    for (size_t t = 0; t < tris.size(); t += 3) {
        for (int k = 0; k < 3; k++) { const V &v = verts[tris[t + k]]; std::printf("%d %.5f %.5f%s", v.pos, v.u, v.v, k < 2 ? " | " : "\n"); }
    }
    return 0;
}
