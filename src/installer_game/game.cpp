#include <game.h>
#include <bcrypt.h>
#include <cstring>
#include "ps2crowd.h"
/* nothing after the copy: no registry (the core answers the game's keys), no DirectX, no 3DSetup, no shortcuts */
bool game::after_copy(Context &, std::wstring &) { return true; }

/*
 * The PS2 movies (Release 8.1, item 1; our notes on the PS2 movie format). From the PS2 disc's
 * NET\MOVIES\XPS2INT.MPC (the intro) and XPS2EAS.MPC (the EA Sports logo), whose SHA-256 decides: the MPCh chunks
 * joined are an MPEG-2 video stream (.m2v); the SCDl chunks are EA ADPCM R1 sound, decoded to a 48 kHz 16-bit stereo
 * .wav. Both outputs are the same on every PC, so each is checked against its SHA-256 before it is kept. Written as
 * .part files and renamed, ps2movies.ini last: the core plays them only when the manifest is there. The disc's
 * SYSTEM.CNF only gives a clearer message for another region's disc. Our own code from the formats; no EA data here,
 * only sizes and hashes.
 */
namespace {

struct Mpc { const wchar_t *disc; uint64_t size; const char *sha256; const wchar_t *stem; uint64_t m2v_size; const char *m2v_sha; uint64_t wav_size; const char *wav_sha; };
const Mpc kMpc[2] = {
    { L"NET\\MOVIES\\XPS2EAS.MPC", 2329216, "5f9a4a2bd6b48948f70f811f56eeac7c9507ca12d7a1d8dc93fa185bd0e3123c", L"ealogo",
      2069840, "d668f477cda6df55ef24b1658fa744b8d648afe29b87310999b80457fe535994", 921644, "39a3c8d09b2d26a5d83c31e4d85f7d3181e57a045cc84c18a14dc75a220ac958" },
    { L"NET\\MOVIES\\XPS2INT.MPC", 36908288, "a544879a944ea5c23affa1fe0d99f1c9fe5221bef6cd458deac972a180907d6e", L"intro",
      34032496, "2bfdcd92a5cba31a9b03fd401ddb57144e0dcf7c38ad341099af51ef39d856a0", 10233644, "dbd072d2466efd8243ca3e37e342cd5d8f359d379afad92f64bc44d8a6c40ff7" },
};
std::vector<uint8_t> g_mpc[2];                 /* read by second_check, used by second_make */
std::string g_serial;

std::string sha256(const uint8_t *p, size_t n)
{
    BCRYPT_ALG_HANDLE a = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    UCHAR d[32] = {};
    BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0);
    while (n) { ULONG k = n > (1u << 30) ? 1u << 30 : (ULONG)n; BCryptHashData(h, (PUCHAR)p, k, 0); p += k; n -= k; }
    BCryptFinishHash(h, d, 32, 0);
    BCryptDestroyHash(h); BCryptCloseAlgorithmProvider(a, 0);
    std::string s;
    for (UCHAR c : d) { s += "0123456789abcdef"[c >> 4]; s += "0123456789abcdef"[c & 15]; }
    return s;
}
std::wstring wide(const std::string &s) { return std::wstring(s.begin(), s.end()); }
uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
void put32(std::vector<uint8_t> &v, uint32_t x) { for (int i = 0; i < 4; i++) v.push_back((uint8_t)(x >> (8 * i))); }
void put16(std::vector<uint8_t> &v, uint16_t x) { v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); }

/* the MPC chunk stream (prework 2): tag, little-endian size with the 8-byte header, payload */
bool split(const std::vector<uint8_t> &mpc, std::vector<uint8_t> &m2v, std::vector<uint8_t> &wav, std::wstring &err)
{
    static const int kT[8] = { 0, 240, 460, 392, 0, 0, -208, -220 };
    std::vector<int16_t> pcm;
    size_t pos = 0;
    m2v.clear();
    while (pos + 8 <= mpc.size()) {
        uint32_t size = le32(&mpc[pos + 4]);
        if (size < 8 || pos + size > mpc.size()) { err = L"the movie file's chunks are damaged"; return false; }
        const uint8_t *body = &mpc[pos + 8];
        size_t n = size - 8;
        if (!memcmp(&mpc[pos], "MPCh", 4)) m2v.insert(m2v.end(), body, body + n);
        else if (!memcmp(&mpc[pos], "SCDl", 4)) {          /* EA ADPCM R1, 2 channels (prework 3.1) */
            if (n < 16) { err = L"a sound block is damaged"; return false; }
            uint32_t count = le32(body);
            size_t base = pcm.size();
            pcm.resize(base + (size_t)count * 2);
            for (int ch = 0; ch < 2; ch++) {
                size_t p = 12 + le32(body + 4 + 4 * ch);
                if (p + 4 > n) { err = L"a sound block is damaged"; return false; }
                int cur = (int16_t)(body[p] | body[p + 1] << 8), prev = (int16_t)(body[p + 2] | body[p + 3] << 8);
                p += 4;
                for (uint32_t got = 0; got < count; p += 15) {
                    if (p + 15 > n) { err = L"a sound block is damaged"; return false; }
                    int c1 = kT[body[p] >> 4 & 3], c2 = kT[(body[p] >> 4 & 3) + 4], sh = 20 - (body[p] & 15);
                    if ((body[p] >> 4) > 3) { err = L"an unknown sound filter"; return false; }
                    for (int i = 0; i < 28 && got < count; i++) {
                        int nib = body[p + 1 + i / 2] >> (i & 1 ? 0 : 4) & 15;
                        int s = nib & 8 ? nib - 16 : nib;
                        int v = ((s << sh) + cur * c1 + prev * c2) >> 8;
                        v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
                        prev = cur; cur = v;
                        pcm[base + (size_t)got++ * 2 + ch] = (int16_t)v;
                    }
                }
            }
        }
        pos += size;
    }
    if (pos != mpc.size()) { err = L"the movie file ends inside a chunk"; return false; }
    uint32_t bytes = (uint32_t)(pcm.size() * 2);
    wav.clear();
    wav.insert(wav.end(), { 'R', 'I', 'F', 'F' }); put32(wav, 36 + bytes);
    wav.insert(wav.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' }); put32(wav, 16);
    put16(wav, 1); put16(wav, 2); put32(wav, 48000); put32(wav, 192000); put16(wav, 4); put16(wav, 16);
    wav.insert(wav.end(), { 'd', 'a', 't', 'a' }); put32(wav, bytes);
    const uint8_t *b = (const uint8_t *)pcm.data();
    wav.insert(wav.end(), b, b + bytes);
    return true;
}

/* written as <file>.part, read back and compared, then moved into place */
bool write_checked(const std::wstring &path, const std::vector<uint8_t> &d, std::wstring &err)
{
    std::wstring tmp = path + L".part";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD put = 0;
    bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, d.data(), (DWORD)d.size(), &put, nullptr) && put == d.size();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (ok) {
        std::vector<uint8_t> back(d.size());
        h = CreateFileW(tmp.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        DWORD got = 0;
        ok = h != INVALID_HANDLE_VALUE && ReadFile(h, back.data(), (DWORD)back.size(), &got, nullptr) && got == d.size() && back == d;
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    if (ok) { SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL); ok = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0; }
    if (!ok) { DeleteFileW(tmp.c_str()); err = L"cannot write " + path; }
    return ok;
}

/* Release 8.3: the PS2 3D crowd's data (ps2crowd.cpp), built from seven of the disc's files, each checked first */
bool g_movies_ok = false, g_crowd_ok = false;
std::vector<uint8_t> g_crowd;
bool make_crowd(Disc &d, Context &c, std::wstring &why)
{
    std::wstring e;
    auto read = [&](const char *path, std::vector<uint8_t> &out) {
        std::wstring w = wide(path);
        out.clear();
        uint64_t want = 0; const char *sha = "";
        for (auto &s : ps2crowd::kSources) if (!std::strcmp(s.path, path)) { want = s.size; sha = s.sha256; }
        if (!d.read_file(w, [&](const uint8_t *p, size_t n) { out.insert(out.end(), p, p + n); return out.size() <= want && !c.cancel; }, e)) {
            why = w + L" cannot be read: " + e; return false;
        }
        std::string h = out.size() == want ? sha256(out.data(), out.size()) : "";
        c.log(L"PS2 crowd: " + w + L" " + std::to_wstring(out.size()) + L" bytes" + (h == sha ? L": matches" : L": does NOT match"));
        if (h != sha) { why = w + L" does not match the known file (a bad copy of the disc, or a printing not known yet)"; return false; }
        return true;
    };
    std::string err;
    if (!ps2crowd::build(read, g_crowd, err)) { if (why.empty()) why = L"it could not be made: " + wide(err); return false; }
    std::string h = sha256(g_crowd.data(), g_crowd.size());
    bool ok = g_crowd.size() == ps2crowd::kSize && h == ps2crowd::kSha256;
    c.log(L"PS2 crowd: made " + std::to_wstring(g_crowd.size()) + L" bytes" + (ok ? L": matches" : L": does NOT match"));
    if (!ok) { why = L"the crowd file made does not match what it should be"; return false; }
    return true;
}

} // namespace

bool game::second_check(Disc &d, Context &c, std::wstring &err)
{
    std::string cnf;
    g_serial.clear();
    if (d.read_file(L"SYSTEM.CNF", [&](const uint8_t *p, size_t n) { cnf.append((const char *)p, n); return cnf.size() < 4096; }, err)) {
        size_t at = cnf.find("cdrom0:\\");
        if (at != std::string::npos) { g_serial = cnf.substr(at + 8, 11); }
    }
    if (g_serial.empty()) { err = L"this is not a PlayStation 2 disc (no SYSTEM.CNF). Choose your NBA Live 2001 PS2 disc (USA), its folder or an image of it."; return false; }
    c.log(L"PS2 extras: SYSTEM.CNF boots " + wide(g_serial));
    if (g_serial != "SLUS_201.02") { err = L"this disc is " + wide(g_serial) + L", not NBA Live 2001 for the PS2 in the USA (SLUS-201.02), the only one supported."; return false; }
    /* each extra on its own: a missing or different file skips that one with the reason, and the other is still made */
    std::wstring why_movies, why_crowd;
    g_movies_ok = true;
    for (int i = 0; i < 2 && g_movies_ok; i++) {
        const Mpc &m = kMpc[i];
        std::vector<uint8_t> &v = g_mpc[i];
        v.clear(); v.reserve(m.size);
        std::wstring e;
        if (!d.read_file(m.disc, [&](const uint8_t *p, size_t n) { v.insert(v.end(), p, p + n); return v.size() <= m.size && !c.cancel; }, e)) {
            why_movies = std::wstring(m.disc) + L" cannot be read: " + e; g_movies_ok = false; break;
        }
        std::string h = v.size() == m.size ? sha256(v.data(), v.size()) : "";
        c.log(L"PS2 movies: " + std::wstring(m.disc) + L" " + std::to_wstring(v.size()) + L" bytes" + (h == m.sha256 ? L": matches" : L": does NOT match"));
        if (h != m.sha256) { why_movies = std::wstring(m.disc) + L" does not match the known file (a bad copy of the disc, or a printing not known yet)"; g_movies_ok = false; }
    }
    if (!g_movies_ok) { for (auto &v : g_mpc) std::vector<uint8_t>().swap(v); c.log(L"PS2 movies: skipped, " + why_movies + L". The game plays its own."); }
    if (c.cancel) { err = L"stopped."; return false; }
    g_crowd_ok = make_crowd(d, c, why_crowd);
    if (!g_crowd_ok) { std::vector<uint8_t>().swap(g_crowd); c.log(L"PS2 crowd: skipped, " + why_crowd + L". The game keeps its own crowd."); }
    if (!g_movies_ok && !g_crowd_ok) { err = L"neither extra can be made. Movies: " + why_movies + L". Crowd: " + why_crowd + L"."; return false; }
    return true;
}

static bool make_movies(Context &c, std::wstring &err);
static bool write_crowd(Context &c, std::wstring &err);
bool game::second_make(Disc &, Context &c, std::wstring &err)
{
    std::wstring e1, e2;
    bool m = !g_movies_ok || make_movies(c, e1), k = !g_crowd_ok || write_crowd(c, e2);
    if (!m) e1 += L" The PS2 movies are off until this step is run again (the game plays its own).";
    if (!k) e2 += L" The PS2 crowd is off until this step is run again (the game keeps its own).";
    err = e1 + (e1.empty() || e2.empty() ? L"" : L" ") + e2;
    return m && k;
}
static bool make_movies(Context &c, std::wstring &err)
{
    std::wstring dir = c.o.dest + L"\\ps2movies";
    std::string ini = "; made by the NBA Live 2001 fixes installer from your own PS2 disc; not part of the game\r\n[ps2movies]\r\nVersion=1\r\n";
    CreateDirectoryW(dir.c_str(), nullptr);
    DeleteFileW((dir + L"\\ps2movies.ini").c_str());           /* the core plays nothing until the new set is complete */
    ini += "SourceSerial=" + g_serial + "\r\n";
    for (int i = 0; i < 2; i++) {
        const Mpc &m = kMpc[i];
        std::vector<uint8_t> m2v, wav;
        if (g_mpc[i].size() != m.size) { err = L"the disc was not read"; return false; }
        if (!split(g_mpc[i], m2v, wav, err)) return false;
        std::string hm = sha256(m2v.data(), m2v.size()), hw = sha256(wav.data(), wav.size());
        bool ok = m2v.size() == m.m2v_size && hm == m.m2v_sha && wav.size() == m.wav_size && hw == m.wav_sha;
        c.log(L"PS2 movies: " + std::wstring(m.stem) + L".m2v " + std::to_wstring(m2v.size()) + L" bytes, " + m.stem + L".wav " +
              std::to_wstring(wav.size()) + L" bytes: " + (ok ? L"both match" : L"do NOT match"));
        if (!ok) { err = std::wstring(L"the converted ") + m.stem + L" does not match what it should be. Nothing was kept."; return false; }
        if (!write_checked(dir + L"\\" + m.stem + L".m2v", m2v, err) || !write_checked(dir + L"\\" + m.stem + L".wav", wav, err)) return false;
        ini += std::string(m.stem, m.stem + wcslen(m.stem)) + ".m2v=" + std::to_string(m2v.size()) + " " + hm + "\r\n";
        ini += std::string(m.stem, m.stem + wcslen(m.stem)) + ".wav=" + std::to_string(wav.size()) + " " + hw + "\r\n";
        std::vector<uint8_t>().swap(g_mpc[i]);
        c.progress(0.96 + 0.02 * (i + 1));
    }
    if (!write_checked(dir + L"\\ps2movies.ini", std::vector<uint8_t>(ini.begin(), ini.end()), err)) return false;
    c.log(L"PS2 movies: made in ps2movies\\ (47 MB); the game plays them in place of its own (Enhancements, Start and Exit: PS2 Movies)");
    return true;
}
static bool write_crowd(Context &c, std::wstring &err)
{
    std::wstring dir = c.o.dest + L"\\ps2crowd";
    CreateDirectoryW(dir.c_str(), nullptr);
    if (!write_checked(dir + L"\\ps2crowd.bin", g_crowd, err)) return false;
    std::vector<uint8_t>().swap(g_crowd);
    c.log(L"PS2 crowd: made in ps2crowd\\ (1.8 MB); the game draws it in arenas with crowd rows (Enhancements, Start and Exit: PS2 3D Crowd)");
    return true;
}
