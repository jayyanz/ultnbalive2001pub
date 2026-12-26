/* Release 8.3 (CC0): builds the PS2 crowd file on Linux from an unpacked PS2 disc folder, as the installer does, and
   writes it out for comparing with the workspace tools' file. Nothing of EA's here.
   Build: g++ -std=c++17 -O2 -I../installer_game -o ps2crowd_test ps2crowd_test.cpp ../installer_game/ps2crowd.cpp
   Run:   ps2crowd_test <disc folder> <out file> */
#include "ps2crowd.h"
#include <cstdio>
#include <string>

int main(int argc, char **argv)
{
    if (argc < 3) { std::fprintf(stderr, "usage: ps2crowd_test <disc folder> <out file>\n"); return 2; }
    std::string root = argv[1];
    auto read = [&](const char *path, std::vector<uint8_t> &out) {
        std::string p = root + "/" + path;
        for (char &c : p) if (c == '\\') c = '/';
        FILE *f = std::fopen(p.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END); long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
        out.resize((size_t)n);
        bool ok = std::fread(out.data(), 1, (size_t)n, f) == (size_t)n;
        std::fclose(f);
        return ok;
    };
    std::vector<uint8_t> out;
    std::string err;
    if (!ps2crowd::build(read, out, err)) { std::fprintf(stderr, "not made: %s\n", err.c_str()); return 1; }
    FILE *f = std::fopen(argv[2], "wb");
    if (!f || std::fwrite(out.data(), 1, out.size(), f) != out.size()) return 3;
    std::fclose(f);
    std::printf("%zu bytes (expected %llu)\n", out.size(), (unsigned long long)ps2crowd::kSize);
    return 0;
}
