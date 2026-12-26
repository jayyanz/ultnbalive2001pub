/*
 * mpeg2dec: a small MPEG-2 video decoder for the PS2 intro movies (Release 8.1, item 2).
 * Written for this project from ISO/IEC 13818-2; no code from any other decoder. CC0 like the rest of the
 * repository.
 *
 * It decodes the subset the two PS2 movies use and refuses
 * anything else: Main profile 4:2:0, progressive frame pictures, frame prediction and frame DCT only, no
 * concealment vectors, linear quantiser scale, zigzag scan. 8 to 10-bit DC precision, both intra VLC tables,
 * loaded matrices, any f_code and any picture size up to 4096x4096 are handled too.
 *
 * Use: Open() on the whole elementary stream (kept by the caller), then Next() until it returns false.
 * Frames come out in display order. Error() says why decoding stopped early.
 */
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mpeg2 {

struct Frame {
    const uint8_t* y;
    const uint8_t* u;
    const uint8_t* v;
    int width, height;  // luma; chroma is half of each
    int ystride, cstride;
};

class Decoder {
public:
    bool Open(const uint8_t* data, size_t size);  // reads the sequence header
    bool Next(Frame* out);                          // the next frame in display order
    void Rewind();
    int Width() const { return width_; }
    int Height() const { return height_; }
    int FrameRateNum() const { return rateNum_; }   // 30000 and 1001 for 29.97
    int FrameRateDen() const { return rateDen_; }
    int PictureCount();                              // pictures in the stream (one scan of start codes)
    const char* Error() const { return error_; }

private:
    struct Buf { std::vector<uint8_t> y, u, v; };
    bool DecodePicture(const uint8_t* p, const uint8_t* end, const uint8_t** next);
    bool SequenceHeader(const uint8_t* p, const uint8_t* end);
    bool Extension(const uint8_t* p, const uint8_t* end);
    bool Slice(int row, const uint8_t* p, const uint8_t* end);
    void Fail(const char* why) { if (!error_) error_ = why; }

    const uint8_t* data_ = nullptr;
    const uint8_t* end_ = nullptr;
    const uint8_t* pos_ = nullptr;
    const char* error_ = nullptr;
    int width_ = 0, height_ = 0, mbw_ = 0, mbh_ = 0, rateNum_ = 0, rateDen_ = 1;
    uint8_t intraQ_[64], interQ_[64];
    // picture state
    int type_ = 0, fcode_[2][2] = {}, dcPrec_ = 0, intraVlc_ = 0, qtype_ = 0;
    // three buffers: two references and the B picture
    Buf bufs_[3];
    int fwd_ = -1, bwd_ = -1, cur_ = 0;   // indices of the forward and backward references
    bool flushed_ = false;
    Frame Make(int i) const;
};

}  // namespace mpeg2
