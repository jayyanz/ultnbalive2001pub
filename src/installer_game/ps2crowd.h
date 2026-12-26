/* Release 8.3: the PS2 3D crowd's data file, built at install time from the player's own NBA Live 2001 PS2 disc (USA,
   SLUS-201.02). Our own code from the formats (investigations 13); no EA data in this source, only file names, sizes,
   hashes and the places in the disc's files where things are. Portable C++17 (no Windows): the installer and the
   Linux test (src/tests/ps2crowd_test.cpp) both use it. */
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ps2crowd {

/* one disc file, by its path from the disc's root with backslashes; false = it could not be read */
using ReadFn = std::function<bool(const char *path, std::vector<uint8_t> &out)>;

/* the disc files the crowd is made from, with their sizes and SHA-256 (checked by the caller) */
struct Source { const char *path; uint64_t size; const char *sha256; };
extern const Source kSources[7];

/* the file it makes, which the caller checks before keeping it */
constexpr uint64_t kSize = 1813686;
extern const char kSha256[];

/* builds the file (sections PCR2, TBL1, ANM1, SEX1; the format the core reads); false with a reason in err */
bool build(const ReadFn &read, std::vector<uint8_t> &out, std::string &err);

}
