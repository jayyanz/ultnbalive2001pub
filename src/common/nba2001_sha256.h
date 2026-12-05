/*
 * SHA-256 (FIPS 180-4), our own small version from ultnbalive99's launcher: no new
 * imports. Used to recognise the game's exe by size and hash (never by its bytes).
 * Include after <windows.h> and <string.h>. C++ style level 1 (Release 3): class nba2001::Sha256.
 */
#ifndef NBA2001_SHA256_H
#define NBA2001_SHA256_H

namespace nba2001 {
/* An unnamed namespace: the class's functions and tables then have internal linkage. The core has
   no .def file, so the linker exports every global name it holds; without this, three names of
   this class joined its export table. */
namespace {

/* of_file's read buffer: at namespace scope with internal linkage so it stays out of the file
   (a static inside an inline member function is written into the file as initialised data) */
static unsigned char g_sha256_file_buf[65536];

class Sha256 {
public:
    Sha256() : len_(0), n_(0)
    {
        static constexpr unsigned int iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
        memcpy(h_, iv, sizeof iv);
    }

    void update(const unsigned char *p, size_t n)
    {
        len_ += n;
        while (n) {
            size_t k = 64 - n_ < n ? 64 - n_ : n;
            memcpy(buf_ + n_, p, k); n_ += (unsigned int)k; p += k; n -= k;
            if (n_ == 64) { block(buf_); n_ = 0; }
        }
    }

    /* ends the hash and writes it as 64 lower-case hex digits */
    void final(char hex[65])
    {
        unsigned long long bits = len_ * 8;
        unsigned char pad = 0x80, z = 0, l[8];
        int i;
        update(&pad, 1);
        while (n_ != 56) update(&z, 1);
        for (i = 0; i < 8; i++) l[i] = (unsigned char)(bits >> (56 - 8 * i));
        update(l, 8);
        for (i = 0; i < 8; i++) _snprintf(hex + 8 * i, 9, "%08x", h_[i]);
        hex[64] = 0;
    }

    /* size and SHA-256 of a file; false if it cannot be read */
    static bool of_file(const char *path, DWORD *size, char hex[65])
    {
        HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        unsigned char *const buf = g_sha256_file_buf;
        Sha256 c;
        DWORD rd;
        if (f == INVALID_HANDLE_VALUE) return false;
        *size = GetFileSize(f, NULL);
        while (ReadFile(f, buf, sizeof g_sha256_file_buf, &rd, NULL) && rd) c.update(buf, rd);
        CloseHandle(f);
        c.final(hex);
        return true;
    }

private:
    static constexpr unsigned int rotr(unsigned int x, int n) { return (x >> n) | (x << (32 - n)); }

    void block(const unsigned char *p)
    {
        static constexpr unsigned int k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
        unsigned int w[64], a, b, d, e, f, g, h, cc, t1, t2;
        int i;
        for (i = 0; i < 16; i++) w[i] = (unsigned int)p[4 * i] << 24 | (unsigned int)p[4 * i + 1] << 16 | (unsigned int)p[4 * i + 2] << 8 | p[4 * i + 3];
        for (i = 16; i < 64; i++)
            w[i] = (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10)) + w[i - 7] +
                   (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 16];
        a = h_[0]; b = h_[1]; cc = h_[2]; d = h_[3]; e = h_[4]; f = h_[5]; g = h_[6]; h = h_[7];
        for (i = 0; i < 64; i++) {
            t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
            h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
        }
        h_[0] += a; h_[1] += b; h_[2] += cc; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
    }

    unsigned int h_[8];
    unsigned char buf_[64];
    unsigned long long len_;
    unsigned int n_;
};

}  /* unnamed namespace */
}  /* namespace nba2001 */

#endif
