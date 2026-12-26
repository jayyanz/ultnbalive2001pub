/*
 * mpeg2dec: a small MPEG-2 video decoder for the PS2 intro movies (Release 8.1, item 2). See mpeg2dec.h.
 * Written for this project from ISO/IEC 13818-2 (sections and tables named below); CC0.
 */
#include "mpeg2dec.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace mpeg2 {
namespace {

// ---------------------------------------------------------------------------------------------- bits
struct Bits {
    const uint8_t* p;
    const uint8_t* end;
    uint64_t cache = 0;
    int n = 0;
    Bits(const uint8_t* b, const uint8_t* e) : p(b), end(e) {}
    void Fill() {
        while (n <= 56) {
            uint64_t byte = p < end ? *p++ : 0;
            cache |= byte << (56 - n);
            n += 8;
        }
    }
    uint32_t Peek(int k) { if (n < 32) Fill(); return uint32_t(cache >> (64 - k)); }
    void Skip(int k) { if (n < k) Fill(); cache <<= k; n -= k; }   /* k <= 32; refilled first, so n never goes negative */
    uint32_t Get(int k) { uint32_t v = Peek(k); Skip(k); return v; }
    bool Done() const { return p >= end && cache == 0; }  // only zero bits left
};

// ---------------------------------------------------------------------------------------------- VLC tables
struct Entry { int16_t a, b; uint8_t len; };  // a, b: value(s); len 0 = no such code

struct Code { const char* bits; int a; int b = 0; };

template <int N>
struct Table {
    Entry e[1 << N];
    explicit Table(const Code* codes) {
        memset(e, 0, sizeof e);
        for (const Code* c = codes; c->bits; ++c) {
            int len = 0;
            uint32_t v = 0;
            for (const char* s = c->bits; *s; ++s)
                if (*s == '0' || *s == '1') { v = v * 2 + uint32_t(*s - '0'); ++len; }
            uint32_t first = v << (N - len), count = 1u << (N - len);
            for (uint32_t i = 0; i < count; ++i) e[first + i] = Entry{int16_t(c->a), int16_t(c->b), uint8_t(len)};
        }
    }
    const Entry* Read(Bits& b) const {
        const Entry& x = e[b.Peek(N)];
        if (!x.len) return nullptr;
        b.Skip(x.len);
        return &x;
    }
};

enum { QUANT = 1, MF = 2, MB = 4, PATTERN = 8, INTRA = 16 };
constexpr int ESC = 100, EOB = 101;

// Table B-1, macroblock_address_increment (escape handled separately)
const Code kMbAddr[] = {
    {"1", 1}, {"011", 2}, {"010", 3}, {"0011", 4}, {"0010", 5}, {"00011", 6}, {"00010", 7}, {"0000111", 8},
    {"0000110", 9}, {"00001011", 10}, {"00001010", 11}, {"00001001", 12}, {"00001000", 13}, {"00000111", 14},
    {"00000110", 15}, {"0000010111", 16}, {"0000010110", 17}, {"0000010101", 18}, {"0000010100", 19},
    {"0000010011", 20}, {"0000010010", 21}, {"00000100011", 22}, {"00000100010", 23}, {"00000100001", 24},
    {"00000100000", 25}, {"00000011111", 26}, {"00000011110", 27}, {"00000011101", 28}, {"00000011100", 29},
    {"00000011011", 30}, {"00000011010", 31}, {"00000011001", 32}, {"00000011000", 33}, {nullptr, 0}};
// Tables B-2, B-3, B-4, macroblock_type
const Code kTypeI[] = {{"1", INTRA}, {"01", QUANT | INTRA}, {nullptr, 0}};
const Code kTypeP[] = {{"1", MF | PATTERN}, {"01", PATTERN}, {"001", MF}, {"00011", INTRA},
                       {"00010", QUANT | MF | PATTERN}, {"00001", QUANT | PATTERN}, {"000001", QUANT | INTRA},
                       {nullptr, 0}};
const Code kTypeB[] = {{"10", MF | MB}, {"11", MF | MB | PATTERN}, {"010", MB}, {"011", MB | PATTERN},
                       {"0010", MF}, {"0011", MF | PATTERN}, {"00011", INTRA},
                       {"00010", QUANT | MF | MB | PATTERN}, {"000011", QUANT | MF | PATTERN},
                       {"000010", QUANT | MB | PATTERN}, {"000001", QUANT | INTRA}, {nullptr, 0}};
// Table B-9, coded_block_pattern
const Code kCbp[] = {
    {"111", 60}, {"1101", 4}, {"1100", 8}, {"1011", 16}, {"1010", 32}, {"10011", 12}, {"10010", 48},
    {"10001", 20}, {"10000", 40}, {"01111", 28}, {"01110", 44}, {"01101", 52}, {"01100", 56}, {"01011", 1},
    {"01010", 61}, {"01001", 2}, {"01000", 62}, {"001111", 24}, {"001110", 36}, {"001101", 3}, {"001100", 63},
    {"0010111", 5}, {"0010110", 9}, {"0010101", 17}, {"0010100", 33}, {"0010011", 6}, {"0010010", 10},
    {"0010001", 18}, {"0010000", 34}, {"00011111", 7}, {"00011110", 11}, {"00011101", 19}, {"00011100", 35},
    {"00011011", 13}, {"00011010", 49}, {"00011001", 21}, {"00011000", 41}, {"00010111", 14}, {"00010110", 50},
    {"00010101", 22}, {"00010100", 42}, {"00010011", 15}, {"00010010", 51}, {"00010001", 23}, {"00010000", 43},
    {"00001111", 25}, {"00001110", 37}, {"00001101", 26}, {"00001100", 38}, {"00001011", 29}, {"00001010", 45},
    {"00001001", 53}, {"00001000", 57}, {"00000111", 30}, {"00000110", 46}, {"00000101", 54}, {"00000100", 58},
    {"000000111", 31}, {"000000110", 47}, {"000000101", 55}, {"000000100", 59}, {"000000011", 27},
    {"000000010", 39}, {"000000001", 0}, {nullptr, 0}};
// Table B-10, motion_code (magnitude; the sign bit follows)
const Code kMotion[] = {
    {"1", 0}, {"01", 1}, {"001", 2}, {"0001", 3}, {"000011", 4}, {"0000101", 5}, {"0000100", 6}, {"0000011", 7},
    {"000001011", 8}, {"000001010", 9}, {"000001001", 10}, {"0000010001", 11}, {"0000010000", 12},
    {"0000001111", 13}, {"0000001110", 14}, {"0000001101", 15}, {"0000001100", 16}, {nullptr, 0}};
// Tables B-12, B-13, dct_dc_size
const Code kDcLuma[] = {{"100", 0}, {"00", 1}, {"01", 2}, {"101", 3}, {"110", 4}, {"1110", 5}, {"11110", 6},
                        {"111110", 7}, {"1111110", 8}, {"11111110", 9}, {"111111110", 10}, {"111111111", 11},
                        {nullptr, 0}};
const Code kDcChroma[] = {{"00", 0}, {"01", 1}, {"10", 2}, {"110", 3}, {"1110", 4}, {"11110", 5},
                          {"111110", 6}, {"1111110", 7}, {"11111110", 8}, {"111111110", 9},
                          {"1111111110", 10}, {"1111111111", 11}, {nullptr, 0}};

// Codes of 12 bits and more, the same in tables B-14 and B-15 (except where B-15 lists its own, below)
#define LONG_CODES                                                                                               \
    {"000000011101", 0, 8}, {"000000011000", 0, 9}, {"000000010011", 0, 10}, {"000000010000", 0, 11},           \
    {"000000011011", 1, 5}, {"000000010100", 2, 4}, {"000000011100", 3, 3}, {"000000010010", 4, 3},             \
    {"000000011110", 6, 2}, {"000000010101", 7, 2}, {"000000010001", 8, 2}, {"000000011111", 17, 1},            \
    {"000000011010", 18, 1}, {"000000011001", 19, 1}, {"000000010111", 20, 1}, {"000000010110", 21, 1},         \
    {"0000000010110", 1, 6}, {"0000000010101", 1, 7}, {"0000000010100", 2, 5}, {"0000000010011", 3, 4},         \
    {"0000000010010", 5, 3}, {"0000000010001", 9, 2}, {"0000000010000", 10, 2}, {"0000000011111", 22, 1},       \
    {"0000000011110", 23, 1}, {"0000000011101", 24, 1}, {"0000000011100", 25, 1}, {"0000000011011", 26, 1},     \
    {"00000000011111", 0, 16}, {"00000000011110", 0, 17}, {"00000000011101", 0, 18}, {"00000000011100", 0, 19}, \
    {"00000000011011", 0, 20}, {"00000000011010", 0, 21}, {"00000000011001", 0, 22}, {"00000000011000", 0, 23}, \
    {"00000000010111", 0, 24}, {"00000000010110", 0, 25}, {"00000000010101", 0, 26}, {"00000000010100", 0, 27}, \
    {"00000000010011", 0, 28}, {"00000000010010", 0, 29}, {"00000000010001", 0, 30}, {"00000000010000", 0, 31}, \
    {"000000000011000", 0, 32}, {"000000000010111", 0, 33}, {"000000000010110", 0, 34},                         \
    {"000000000010101", 0, 35}, {"000000000010100", 0, 36}, {"000000000010011", 0, 37},                         \
    {"000000000010010", 0, 38}, {"000000000010001", 0, 39}, {"000000000010000", 0, 40},                         \
    {"000000000011111", 1, 8}, {"000000000011110", 1, 9}, {"000000000011101", 1, 10},                           \
    {"000000000011100", 1, 11}, {"000000000011011", 1, 12}, {"000000000011010", 1, 13},                         \
    {"000000000011001", 1, 14}, {"0000000000010011", 1, 15}, {"0000000000010010", 1, 16},                       \
    {"0000000000010001", 1, 17}, {"0000000000010000", 1, 18}, {"0000000000010100", 6, 3},                       \
    {"0000000000011010", 11, 2}, {"0000000000011001", 12, 2}, {"0000000000011000", 13, 2},                      \
    {"0000000000010111", 14, 2}, {"0000000000010110", 15, 2}, {"0000000000010101", 16, 2},                      \
    {"0000000000011111", 27, 1}, {"0000000000011110", 28, 1}, {"0000000000011101", 29, 1},                      \
    {"0000000000011100", 30, 1}, {"0000000000011011", 31, 1}

// Table B-14 (run, level); "10" is end of block, "11" is (0,1) except as the first coefficient of a non-intra block
const Code kDct0[] = {
    {"10", EOB, 0}, {"11", 0, 1}, {"011", 1, 1}, {"0100", 0, 2}, {"0101", 2, 1}, {"00101", 0, 3},
    {"00111", 3, 1}, {"00110", 4, 1}, {"000110", 1, 2}, {"000111", 5, 1}, {"000101", 6, 1}, {"000100", 7, 1},
    {"0000110", 0, 4}, {"0000100", 2, 2}, {"0000111", 8, 1}, {"0000101", 9, 1}, {"000001", ESC, 0},
    {"00100110", 0, 5}, {"00100001", 0, 6}, {"00100101", 1, 3}, {"00100100", 3, 2}, {"00100111", 10, 1},
    {"00100011", 11, 1}, {"00100010", 12, 1}, {"00100000", 13, 1}, {"0000001010", 0, 7}, {"0000001100", 1, 4},
    {"0000001011", 2, 3}, {"0000001111", 4, 2}, {"0000001001", 5, 2}, {"0000001110", 14, 1},
    {"0000001101", 15, 1}, {"0000001000", 16, 1}, {"0000000011010", 0, 12}, {"0000000011001", 0, 13},
    {"0000000011000", 0, 14}, {"0000000010111", 0, 15}, LONG_CODES, {nullptr, 0, 0}};
// Table B-15 (intra_vlc_format = 1)
const Code kDct1[] = {
    {"0110", EOB, 0}, {"10", 0, 1}, {"010", 1, 1}, {"110", 0, 2}, {"00101", 2, 1}, {"0111", 0, 3},
    {"00111", 3, 1}, {"000110", 4, 1}, {"00110", 1, 2}, {"000111", 5, 1}, {"0000110", 6, 1}, {"0000100", 7, 1},
    {"11100", 0, 4}, {"0000111", 2, 2}, {"0000101", 8, 1}, {"1111000", 9, 1}, {"000001", ESC, 0},
    {"11101", 0, 5}, {"000101", 0, 6}, {"1111001", 1, 3}, {"00100110", 3, 2}, {"1111010", 10, 1},
    {"00100001", 11, 1}, {"00100101", 12, 1}, {"00100100", 13, 1}, {"000100", 0, 7}, {"00100111", 1, 4},
    {"11111100", 2, 3}, {"11111101", 4, 2}, {"000000100", 5, 2}, {"000000101", 14, 1}, {"000000111", 15, 1},
    {"0000001101", 16, 1}, {"1111011", 0, 8}, {"1111100", 0, 9}, {"00100011", 0, 10}, {"00100010", 0, 11},
    {"00100000", 1, 5}, {"0000001100", 2, 4}, {"11111010", 0, 12}, {"11111011", 0, 13}, {"11111110", 0, 14},
    {"11111111", 0, 15}, LONG_CODES, {nullptr, 0, 0}};

// B-15 lists (2,4) once more at 0000 0011 00; the 12-bit LONG_CODES entry for (2,4) is the B-14 one and is
// harmless here (a valid B-15 stream never sends it).

const Table<11> tMbAddr(kMbAddr);
const Table<2> tTypeI(kTypeI);
const Table<6> tTypeP(kTypeP);
const Table<6> tTypeB(kTypeB);
const Table<9> tCbp(kCbp);
const Table<10> tMotion(kMotion);
const Table<9> tDcLuma(kDcLuma);
const Table<10> tDcChroma(kDcChroma);
const Table<16> tDct0(kDct0);
const Table<16> tDct1(kDct1);

const uint8_t kZigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                             12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                             35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                             58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
const uint8_t kDefaultIntra[64] = {8,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37,
                                   19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
                                   22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58,
                                   26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83};
const uint8_t kNonLinearQ[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  10, 12, 14, 16,  18,  20,  22,
                                 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 104, 112};

// ---------------------------------------------------------------------------------------------- IDCT
// Separable 8x8 inverse DCT in floating point (accurate to IEEE 1180), rows with no coefficients skipped.
struct Idct {
    float c[8][8];  // c[u][x] = C(u)/2 cos((2x+1)u pi/16)
    Idct() {
        for (int u = 0; u < 8; ++u)
            for (int x = 0; x < 8; ++x)
                c[u][x] = float((u ? 0.5 : 0.5 / std::sqrt(2.0)) * std::cos((2 * x + 1) * u * 3.14159265358979323846 / 16));
    }
    // in: 64 coefficients (row-major, v*8+u); out: 64 values rounded and limited to -256..255
    void Run(const int* in, int* out) const {
        float tmp[8][8];
        bool row[8];
        for (int v = 0; v < 8; ++v) {
            const int* f = in + v * 8;
            row[v] = f[0] | f[1] | f[2] | f[3] | f[4] | f[5] | f[6] | f[7];
            if (!row[v]) continue;
            for (int x = 0; x < 8; ++x) {
                float s = 0;
                for (int u = 0; u < 8; ++u) s += c[u][x] * float(f[u]);
                tmp[v][x] = s;
            }
        }
        for (int y = 0; y < 8; ++y) {
            float s[8] = {};
            for (int v = 0; v < 8; ++v)
                if (row[v])
                    for (int x = 0; x < 8; ++x) s[x] += c[v][y] * tmp[v][x];
            for (int x = 0; x < 8; ++x) {
                int r = int(std::floor(s[x] + 0.5f));
                out[y * 8 + x] = r < -256 ? -256 : r > 255 ? 255 : r;
            }
        }
    }
};
const Idct gIdct;

inline uint8_t Clip(int v) { return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); }

const uint8_t* NextCode(const uint8_t* p, const uint8_t* end) {
    for (; p + 3 < end; ++p)
        if (p[0] == 0 && p[1] == 0 && p[2] == 1) return p;
    return end;
}

// Motion-compensated prediction of a w x h block (16 or 8) from plane ref at half-sample vector (vx, vy).
void Predict(const uint8_t* ref, int stride, int pw, int ph, int x, int y, int vx, int vy, int w, int h,
             uint8_t* dst) {
    int ix = x + (vx >> 1), iy = y + (vy >> 1), hx = vx & 1, hy = vy & 1;
    bool inside = ix >= 0 && iy >= 0 && ix + w + hx <= pw && iy + h + hy <= ph;
    auto at = [&](int xx, int yy) -> int {
        if (!inside) { xx = xx < 0 ? 0 : xx >= pw ? pw - 1 : xx; yy = yy < 0 ? 0 : yy >= ph ? ph - 1 : yy; }
        return ref[yy * stride + xx];
    };
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            int X = ix + i, Y = iy + j, v;
            if (!hx && !hy) v = at(X, Y);
            else if (hx && !hy) v = (at(X, Y) + at(X + 1, Y) + 1) >> 1;
            else if (!hx && hy) v = (at(X, Y) + at(X, Y + 1) + 1) >> 1;
            else v = (at(X, Y) + at(X + 1, Y) + at(X, Y + 1) + at(X + 1, Y + 1) + 2) >> 2;
            dst[j * w + i] = uint8_t(v);
        }
}

}  // namespace

// ---------------------------------------------------------------------------------------------- stream
bool Decoder::Open(const uint8_t* data, size_t size) {
    data_ = data;
    end_ = data + size;
    error_ = nullptr;
    width_ = height_ = 0;
    for (Buf& f : bufs_) f.y.clear();
    const uint8_t* p = NextCode(data_, end_);
    if (p == end_ || p[3] != 0xB3) { Fail("the stream does not start with a sequence header"); return false; }
    if (!SequenceHeader(p + 4, NextCode(p + 4, end_))) return false;
    Rewind();
    return true;
}

void Decoder::Rewind() {
    pos_ = data_;
    fwd_ = bwd_ = -1;
    flushed_ = false;
}

int Decoder::PictureCount() {
    int n = 0;
    for (const uint8_t* p = NextCode(data_, end_); p < end_; p = NextCode(p + 3, end_))
        if (p[3] == 0x00) ++n;
    return n;
}

Frame Decoder::Make(int i) const {
    const Buf& b = bufs_[i];
    return Frame{b.y.data(), b.u.data(), b.v.data(), width_, height_, mbw_ * 16, mbw_ * 8};
}

bool Decoder::SequenceHeader(const uint8_t* p, const uint8_t* end) {
    Bits b(p, end);
    int w = int(b.Get(12)), h = int(b.Get(12));
    b.Skip(4);  // aspect ratio
    int rate = int(b.Get(4));
    b.Skip(18 + 1 + 10 + 1);  // bit rate, marker, vbv buffer size, constrained parameters
    if (b.Get(1)) for (int i = 0; i < 64; ++i) intraQ_[kZigzag[i]] = uint8_t(b.Get(8));
    else memcpy(intraQ_, kDefaultIntra, 64);
    if (b.Get(1)) for (int i = 0; i < 64; ++i) interQ_[kZigzag[i]] = uint8_t(b.Get(8));
    else memset(interQ_, 16, 64);
    static const int kNum[9] = {0, 24000, 24, 25, 30000, 30, 50, 60000, 60};
    static const int kDen[9] = {1, 1001, 1, 1, 1001, 1, 1, 1001, 1};
    if (w < 16 || h < 16 || w > 4096 || h > 4096) { Fail("picture size outside 16 to 4096"); return false; }
    if (rate < 1 || rate > 8) { Fail("unknown frame rate code"); return false; }
    if (width_ && (w != width_ || h != height_)) { Fail("the picture size changes inside the stream"); return false; }
    width_ = w;
    height_ = h;
    rateNum_ = kNum[rate];
    rateDen_ = kDen[rate];
    mbw_ = (w + 15) / 16;
    mbh_ = (h + 15) / 16;
    if (!bufs_[0].y.empty()) return true;  // a repeated sequence header: keep the reference pictures
    for (Buf& f : bufs_) {
        f.y.assign(size_t(mbw_) * 16 * mbh_ * 16, 0);
        f.u.assign(size_t(mbw_) * 8 * mbh_ * 8, 128);
        f.v.assign(size_t(mbw_) * 8 * mbh_ * 8, 128);
    }
    return true;
}

bool Decoder::Extension(const uint8_t* p, const uint8_t* end) {
    Bits b(p, end);
    int id = int(b.Get(4));
    if (id == 1) {  // sequence extension
        b.Skip(8);  // profile and level
        b.Skip(1);  // progressive_sequence: frame pictures are checked one by one below
        if (b.Get(2) != 1) { Fail("not 4:2:0"); return false; }
        if (b.Get(2) || b.Get(2)) { Fail("picture size extension"); return false; }
        b.Skip(12 + 1 + 8 + 1);
        int n = int(b.Get(2)), d = int(b.Get(5));
        rateNum_ *= n + 1;
        rateDen_ *= d + 1;
    } else if (id == 3) {  // quant matrix extension (4:2:0 uses the first two)
        if (b.Get(1)) for (int i = 0; i < 64; ++i) intraQ_[kZigzag[i]] = uint8_t(b.Get(8));
        if (b.Get(1)) for (int i = 0; i < 64; ++i) interQ_[kZigzag[i]] = uint8_t(b.Get(8));
    } else if (id == 8) {  // picture coding extension
        fcode_[0][0] = int(b.Get(4));
        fcode_[0][1] = int(b.Get(4));
        fcode_[1][0] = int(b.Get(4));
        fcode_[1][1] = int(b.Get(4));
        dcPrec_ = int(b.Get(2));
        int structure = int(b.Get(2));
        b.Skip(1);  // top_field_first
        int framePredDct = int(b.Get(1)), conceal = int(b.Get(1));
        qtype_ = int(b.Get(1));
        intraVlc_ = int(b.Get(1));
        int altScan = int(b.Get(1));
        if (structure != 3) { Fail("field pictures"); return false; }
        if (!framePredDct) { Fail("field prediction or field DCT"); return false; }
        if (conceal) { Fail("concealment motion vectors"); return false; }
        if (altScan) { Fail("alternate scan"); return false; }
        if (dcPrec_ == 3) { Fail("11-bit DC precision"); return false; }
    }  // 2 (sequence display) and the rest: nothing we need
    return true;
}

bool Decoder::Next(Frame* out) {
    while (!error_) {
        // find the next picture, reading headers on the way
        const uint8_t* p = NextCode(pos_, end_);
        bool picture = false;
        while (p < end_) {
            uint8_t code = p[3];
            const uint8_t* next = NextCode(p + 4, end_);
            if (code == 0xB3 && !SequenceHeader(p + 4, next)) return false;
            if (code == 0xB5 && !Extension(p + 4, next)) return false;
            if (code == 0x00) { picture = true; break; }
            p = next;
        }
        if (!picture) {
            pos_ = end_;
            if (bwd_ >= 0 && !flushed_) { flushed_ = true; *out = Make(bwd_); return true; }
            return false;
        }
        const uint8_t* after = nullptr;
        if (!DecodePicture(p + 4, end_, &after)) return false;
        pos_ = after;
        if (type_ == 3) { *out = Make(2); return true; }
        if (fwd_ >= 0) { *out = Make(fwd_); return true; }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------- pictures
bool Decoder::DecodePicture(const uint8_t* p, const uint8_t* end, const uint8_t** next) {
    const uint8_t* hdrEnd = NextCode(p, end);
    {
        Bits b(p, hdrEnd);
        b.Skip(10);  // temporal reference
        type_ = int(b.Get(3));
    }
    if (type_ < 1 || type_ > 3) { Fail("D pictures or a bad picture type"); return false; }
    bool hadExt = false;
    // the picture coding extension and user data follow the header, then the slices
    const uint8_t* q = hdrEnd;
    int target;
    if (type_ == 2 && bwd_ < 0) { Fail("P picture without a reference"); return false; }
    if (type_ == 3) {
        if (bwd_ < 0) { Fail("B picture without a reference"); return false; }
        if (fwd_ < 0) fwd_ = bwd_;  // a leading B of an open GOP at the start: both from the one we have
        target = 2;
    } else {
        target = bwd_ == 0 ? 1 : 0;
        fwd_ = bwd_;
        bwd_ = target;
    }
    cur_ = target;
    while (q < end) {
        uint8_t code = q[3];
        const uint8_t* n = NextCode(q + 4, end);
        if (code == 0xB5) {
            if (!Extension(q + 4, n)) return false;
            if (((q[4] >> 4) & 15) == 8) hadExt = true;
        } else if (code == 0xB2) {
            // user data
        } else if (code >= 0x01 && code <= 0xAF) {
            if (!hadExt) { Fail("MPEG-1 stream (no picture coding extension)"); return false; }
            if (!Slice(code - 1, q + 4, n)) return false;
        } else {
            break;
        }
        q = n;
    }
    if (!hadExt) { Fail("MPEG-1 stream (no picture coding extension)"); return false; }
    *next = q;
    return true;
}

bool Decoder::Slice(int row, const uint8_t* p, const uint8_t* end) {
    if (row >= mbh_) { Fail("slice below the picture"); return false; }
    Bits b(p, end);
    auto qscale = [&](int code) { return qtype_ ? int(kNonLinearQ[code]) : code * 2; };
    int qs = qscale(int(b.Get(5)));
    if (b.Peek(1)) { b.Skip(9); while (b.Get(1)) b.Skip(8); }
    else b.Skip(1);

    const int reset = 1 << (7 + dcPrec_);
    int dc[3] = {reset, reset, reset};
    int pmv[2][2] = {};
    int lastMode = 0;  // MF and MB of the previous macroblock (B pictures)
    Buf& out = bufs_[cur_];
    const int ys = mbw_ * 16, cs = mbw_ * 8, pw = mbw_ * 16, ph = mbh_ * 16;
    const uint8_t* W[2] = {intraQ_, interQ_};
    const Table<16>& intraTab = intraVlc_ ? tDct1 : tDct0;

    auto vector = [&](int s) {
        for (int t = 0; t < 2; ++t) {
            const Entry* e = tMotion.Read(b);
            if (!e) return false;
            int code = e->a;
            if (code && b.Get(1)) code = -code;
            int rsize = fcode_[s][t] - 1;
            if (rsize < 0 || rsize > 8) { Fail("bad f_code"); return false; }
            int f = 1 << rsize, delta = 0;
            if (code) {
                int r = rsize ? int(b.Get(rsize)) : 0;
                delta = (std::abs(code) - 1) * f + r + 1;
                if (code < 0) delta = -delta;
            }
            int v = pmv[s][t] + delta, low = -16 * f, high = 16 * f - 1;
            if (v < low) v += 32 * f;
            if (v > high) v -= 32 * f;
            pmv[s][t] = v;
        }
        return true;
    };

    uint8_t pred[384], pred2[384];
    auto motion = [&](int mbx, int mby, int mode) {
        for (int s = 0; s < 2; ++s) {
            if (!(mode & (s ? MB : MF))) continue;
            const Buf& r = bufs_[type_ == 3 && s ? bwd_ : fwd_];
            uint8_t* d = (mode & MF) && (mode & MB) && s ? pred2 : pred;
            int vx = pmv[s][0], vy = pmv[s][1], cvx = vx / 2, cvy = vy / 2;
            Predict(r.y.data(), ys, pw, ph, mbx * 16, mby * 16, vx, vy, 16, 16, d);
            Predict(r.u.data(), cs, pw / 2, ph / 2, mbx * 8, mby * 8, cvx, cvy, 8, 8, d + 256);
            Predict(r.v.data(), cs, pw / 2, ph / 2, mbx * 8, mby * 8, cvx, cvy, 8, 8, d + 320);
        }
        if ((mode & MF) && (mode & MB))
            for (int i = 0; i < 384; ++i) pred[i] = uint8_t((pred[i] + pred2[i] + 1) >> 1);
    };
    auto plane = [&](int blk, int mbx, int mby, uint8_t** dst, int* stride) {
        if (blk < 4) {
            *dst = out.y.data() + (mby * 16 + (blk >> 1) * 8) * ys + mbx * 16 + (blk & 1) * 8;
            *stride = ys;
        } else {
            *dst = (blk == 4 ? out.u.data() : out.v.data()) + mby * 8 * cs + mbx * 8;
            *stride = cs;
        }
    };
    auto predBlock = [&](int blk) -> const uint8_t* {
        return blk < 4 ? pred + (blk >> 1) * 128 + (blk & 1) * 8 : pred + (blk == 4 ? 256 : 320);
    };
    auto put = [&](int blk, int mbx, int mby, const uint8_t* src, int sstride) {  // prediction only
        uint8_t* d;
        int st;
        plane(blk, mbx, mby, &d, &st);
        for (int j = 0; j < 8; ++j) memcpy(d + j * st, src + j * sstride, 8);
    };

    // one block: coefficients, dequantise, mismatch control, IDCT
    int F[64], R[64];
    auto block = [&](int blk, bool intra) -> bool {
        memset(F, 0, sizeof F);
        const uint8_t* w = W[intra ? 0 : 1];
        int i;
        if (intra) {
            int cc = blk < 4 ? 0 : blk - 3;
            const Entry* e = cc ? tDcChroma.Read(b) : tDcLuma.Read(b);
            if (!e) { Fail("bad DC size code"); return false; }
            int size = e->a, diff = 0;
            if (size) {
                int v = int(b.Get(size));
                diff = v < (1 << (size - 1)) ? v - (1 << size) + 1 : v;
            }
            dc[cc] += diff;
            F[0] = dc[cc] * (8 >> dcPrec_);
            i = 0;
        } else {
            i = -1;
            if (b.Peek(1)) {  // first coefficient: "1s" is (0, 1)
                b.Skip(1);
                int level = b.Get(1) ? -1 : 1;
                i = 0;
                F[0] = ((level * 2 + level) * w[0] * qs) / 32;
            }
        }
        const Table<16>& tab = intra ? intraTab : tDct0;
        for (;;) {
            const Entry* e = tab.Read(b);
            if (!e) { Fail("bad DCT coefficient code"); return false; }
            if (e->a == EOB) break;
            int run, level;
            if (e->a == ESC) {
                run = int(b.Get(6));
                level = int(b.Get(12));
                if (level & 0x800) level -= 4096;
                if (level == 0 || level == -2048) { Fail("forbidden escape level"); return false; }
            } else {
                run = e->a;
                level = e->b;
                if (b.Get(1)) level = -level;
            }
            i += run + 1;
            if (i > 63) { Fail("more than 64 coefficients in a block"); return false; }
            int pos = kZigzag[i];
            int sign = level > 0 ? 1 : -1;
            F[pos] = intra ? (level * w[pos] * qs * 2) / 32 : ((level * 2 + sign) * w[pos] * qs) / 32;
        }
        int sum = 0;
        for (int k = 0; k < 64; ++k) {
            F[k] = F[k] > 2047 ? 2047 : F[k] < -2048 ? -2048 : F[k];
            sum += F[k];
        }
        if (!(sum & 1)) F[63] += (F[63] & 1) ? -1 : 1;
        gIdct.Run(F, R);
        return true;
    };

    int addr = row * mbw_ - 1;
    bool first = true;
    do {
        int inc = 0;
        for (;;) {
            uint32_t v = b.Peek(11);
            if (v == 0x008) { b.Skip(11); inc += 33; }      // macroblock_escape
            else if (v == 0x00F) b.Skip(11);                // stuffing (MPEG-1)
            else break;
        }
        const Entry* e = tMbAddr.Read(b);
        if (!e) { Fail("bad macroblock address increment"); return false; }
        inc += e->a;
        if (inc > mbw_) { Fail("macroblock address increment past the slice row"); return false; }
        if (first) {
            addr = row * mbw_ + inc - 1;
            first = false;
        } else {
            for (int k = 1; k < inc; ++k) {  // skipped macroblocks
                int a = addr + k, mbx = a % mbw_, mby = a / mbw_;
                if (a >= mbw_ * mbh_ || mby != row) { Fail("skipped macroblocks past the slice row"); return false; }
                if (type_ == 1) { Fail("skipped macroblock in an I picture"); return false; }
                dc[0] = dc[1] = dc[2] = reset;
                int mode;
                if (type_ == 2) { pmv[0][0] = pmv[0][1] = 0; mode = MF; }
                else mode = lastMode;
                motion(mbx, mby, mode);
                for (int blk = 0; blk < 6; ++blk) put(blk, mbx, mby, predBlock(blk), blk < 4 ? 16 : 8);
            }
            addr += inc;
        }
        if (addr >= mbw_ * mbh_ || addr / mbw_ != row) { Fail("macroblock outside its slice row"); return false; }
        int mbx = addr % mbw_, mby = addr / mbw_;
        const Entry* t = type_ == 1 ? tTypeI.Read(b) : type_ == 2 ? tTypeP.Read(b) : tTypeB.Read(b);
        if (!t) { Fail("bad macroblock type"); return false; }
        int flags = t->a;
        if (flags & QUANT) qs = qscale(int(b.Get(5)));
        if (flags & INTRA) {
            pmv[0][0] = pmv[0][1] = pmv[1][0] = pmv[1][1] = 0;
            for (int blk = 0; blk < 6; ++blk) {
                if (!block(blk, true)) return false;
                uint8_t* d;
                int st;
                plane(blk, mbx, mby, &d, &st);
                for (int j = 0; j < 8; ++j)
                    for (int k = 0; k < 8; ++k) d[j * st + k] = Clip(R[j * 8 + k]);
            }
            lastMode = 0;
        } else {
            dc[0] = dc[1] = dc[2] = reset;
            int mode = flags & (MF | MB);
            if (flags & MF) { if (!vector(0)) return false; }
            if (flags & MB) { if (!vector(1)) return false; }
            if (type_ == 2 && !(flags & MF)) { pmv[0][0] = pmv[0][1] = 0; mode = MF; }
            if (type_ == 3) lastMode = mode;
            motion(mbx, mby, mode);
            int cbp = 0;
            if (flags & PATTERN) {
                const Entry* c = tCbp.Read(b);
                if (!c) { Fail("bad coded block pattern"); return false; }
                cbp = c->a;
            }
            for (int blk = 0; blk < 6; ++blk) {
                const uint8_t* src = predBlock(blk);
                int sst = blk < 4 ? 16 : 8;
                if (!(cbp & (32 >> blk))) { put(blk, mbx, mby, src, sst); continue; }
                if (!block(blk, false)) return false;
                uint8_t* d;
                int st;
                plane(blk, mbx, mby, &d, &st);
                for (int j = 0; j < 8; ++j)
                    for (int k = 0; k < 8; ++k) d[j * st + k] = Clip(src[j * sst + k] + R[j * 8 + k]);
            }
        }
    } while (b.Peek(23) != 0);
    return true;
}

}  // namespace mpeg2
