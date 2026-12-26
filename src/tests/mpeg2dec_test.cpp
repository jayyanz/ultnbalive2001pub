/*
 * Spike S8.1 / item 2 test: decodes an .m2v with mpeg2dec and compares every frame with a reference
 * yuv420p file (made by ffmpeg from the same stream, in the workspace only). Reports frames, the largest
 * sample difference and the lowest PSNR, then times a decode-only pass. CC0.
 *   i686-w64-mingw32-g++ -O2 -msse2 -mfpmath=sse -static -o mpeg2dec_test.exe src/tests/mpeg2dec_test.cpp src/core/mpeg2dec.cpp
 *   ffmpeg -idct faani -f mpegvideo -i movie.m2v -f rawvideo -pix_fmt yuv420p movie.ref.yuv   (workspace only)
 *   wine mpeg2dec_test.exe movie.m2v movie.ref.yuv
 * Limits (S8.1): every picture, at most 2 per sample, at least 50 dB per frame.
 */
#include "../core/mpeg2dec.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

static std::vector<uint8_t> Load(const char* path) {
    std::vector<uint8_t> d;
    FILE* f = fopen(path, "rb");
    if (!f) return d;
    fseek(f, 0, SEEK_END);
    d.resize(size_t(ftell(f)));
    fseek(f, 0, SEEK_SET);
    if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
    fclose(f);
    return d;
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: mpeg2dec_test movie.m2v [reference.yuv]\n"); return 2; }
    std::vector<uint8_t> es = Load(argv[1]);
    FILE* ref = argc > 2 ? fopen(argv[2], "rb") : nullptr;
    mpeg2::Decoder d;
    if (!d.Open(es.data(), es.size())) { printf("open: %s\n", d.Error()); return 1; }
    int w = d.Width(), h = d.Height(), pics = d.PictureCount();
    printf("%dx%d, %d/%d fps, %d pictures\n", w, h, d.FrameRateNum(), d.FrameRateDen(), pics);
    std::vector<uint8_t> rf(size_t(w) * h * 3 / 2);
    int frames = 0, maxDiff = 0, worstFrame = -1, badFrames = 0;
    double minPsnr = 1e9;
    mpeg2::Frame f;
    while (d.Next(&f)) {
        if (ref) {
            if (fread(rf.data(), 1, rf.size(), ref) != rf.size()) { printf("reference ends at frame %d\n", frames); break; }
            long long se = 0;
            int fd = 0;
            const uint8_t* planes[3] = {f.y, f.u, f.v};
            int strides[3] = {f.ystride, f.cstride, f.cstride};
            size_t off = 0;
            for (int p = 0; p < 3; ++p) {
                int pw = p ? w / 2 : w, ph = p ? h / 2 : h;
                for (int y = 0; y < ph; ++y)
                    for (int x = 0; x < pw; ++x) {
                        int e = int(planes[p][y * strides[p] + x]) - int(rf[off + size_t(y) * pw + x]);
                        se += e * e;
                        if (std::abs(e) > fd) fd = std::abs(e);
                    }
                off += size_t(pw) * ph;
            }
            double mse = double(se) / double(rf.size());
            double psnr = mse == 0 ? 99.0 : 10 * std::log10(255.0 * 255.0 / mse);
            if (psnr < minPsnr) minPsnr = psnr;
            if (fd > maxDiff) { maxDiff = fd; worstFrame = frames; }
            if (fd > 2 || psnr < 50) {
                if (badFrames < 5) printf("frame %d: max diff %d, PSNR %.2f dB\n", frames, fd, psnr);
                ++badFrames;
            }
        }
        ++frames;
    }
    if (d.Error()) printf("stopped: %s\n", d.Error());
    printf("decoded %d frames", frames);
    if (ref) printf("; largest difference %d (frame %d), lowest PSNR %.2f dB, frames over the limit %d", maxDiff,
                    worstFrame, minPsnr, badFrames);
    printf("\n");
    // speed: decode only, three passes, best
    double best = 1e9;
    for (int pass = 0; pass < 3; ++pass) {
        d.Rewind();
        auto t0 = std::chrono::steady_clock::now();
        int n = 0;
        while (d.Next(&f)) ++n;
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (s < best) best = s;
    }
    printf("speed: %.0f fps on one core\n", frames / best);
    bool ok = !d.Error() && frames == pics && (!ref || (maxDiff <= 2 && minPsnr >= 50));
    printf("%s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
