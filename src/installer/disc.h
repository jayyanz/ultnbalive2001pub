/* Where the game comes from: a CD in a drive, a folder (a copied or mounted disc), or an image file
   (.iso, .cue with its .bin, or a raw .bin / .img). Audio and cue code from ultdaytonausa (CC0). */
#pragma once
#include <windows.h>
#include <stdint.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

constexpr int kRawSector = 2352;   /* bytes per CD audio sector (44,100 Hz, 16-bit, stereo) */

struct Track {
    int number;
    bool audio;
    uint32_t start;    /* first sector (INDEX 01), without the 150-sector lead-in */
    uint32_t length;   /* sectors, to the next track's INDEX 01 or the end of the disc */
};
struct DiscFile { std::wstring path; uint64_t size; };            /* path with backslashes, from the disc's root */
using ChunkFn = std::function<bool(const uint8_t *data, size_t n)>; /* false stops the read */

class Disc {
public:
    virtual ~Disc() {}
    const std::vector<Track> &tracks() const { return tracks_; }
    int audio_tracks() const { int n = 0; for (auto &t : tracks_) n += t.audio && t.length; return n; }
    virtual std::wstring describe() const = 0;
    virtual bool files(std::vector<DiscFile> &out, std::wstring &err) = 0;     /* every file on the data track */
    virtual bool read_file(const std::wstring &path, const ChunkFn &fn, std::wstring &err) = 0;
    virtual bool exists(const std::wstring &path) = 0;
    virtual bool read_audio(uint32_t, uint32_t, uint8_t *, std::wstring &err) { err = L"this source has no CD audio"; return false; }
    virtual bool needs_double_read() const { return false; }     /* a real drive: audio is read twice and compared */
protected:
    std::vector<Track> tracks_;
};

/* a drive ("D:"), a folder (local, mapped or \\server\share) or an image file */
std::unique_ptr<Disc> open_source(const std::wstring &source, std::wstring &err);
std::vector<wchar_t> cd_drives();
bool is_dir(const std::wstring &p);
bool is_file(const std::wstring &p);
std::wstring lower(std::wstring s);
