#pragma once

#include <cstddef>
#include <cstdint>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace krkrvita {

// AJPM ("AlphaMovie") is the container written by the AlphaMovie.dll Kirikiri
// plug-in: a sequence of frames that each carry an 8-bit alpha plane and a
// colour plane, so a game can play video with per-pixel transparency over its
// layers.
//
// The layout is not documented anywhere. It was recovered from shipped files
// and RIDDLE JOKER's AlphaMovie.dll; tests/test_ajpm.cpp pins it:
//
//   header, 168 bytes
//     0x00  "AJPM"
//     0x04  u32  total file size
//     0x08  u32  zero
//     0x0c  u32  offset of the first frame (168; a variant with a third
//                quantisation table starts at 192 and is refused)
//     0x10  u32  per-file identifier; differs between files, unused here
//     0x14  u32  frame count
//     0x18  u32  version (1)
//     0x1c  u32  frames per second
//     0x20  u16  screen width the movie was made for
//     0x22  u16  screen height
//     0x24  u32  mode (2: zlib alpha)
//     0x28  64   luminance quantisation table, zig-zag order
//     0x68  64   chrominance quantisation table, zig-zag order
//
//   frame chunk
//     0x00  "FRAM"
//     0x04  u32  body size
//     body:
//       0x00  u32  frame index
//       0x04  s16  left of the frame on the movie's screen
//       0x06  s16  top
//       0x08  u16  width, a multiple of 16
//       0x0a  u16  height, a multiple of 16
//       0x0c  u32  size of the compressed alpha plane
//       then  zlib stream, inflating to exactly width * height alpha bytes
//       then  the colour plane, read to the end of the body
//
// The colour plane is JPEG-like 4:2:0 entropy data with the header's
// quantisation tables and the standard Annex K Huffman tables, but not a JPEG
// scan: there is no byte stuffing, and each 16x16 macroblock stores its two
// chroma blocks (Cb, then Cr) before its four luma blocks, with Cb and Cr
// sharing one DC predictor. The colour is premultiplied by the alpha plane.

// Bytes inside a buffer the caller keeps alive; the engine side builds as
// C++17, so this stands in for std::span.
struct AjpmBytes {
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;
};

struct AjpmFrame {
    std::uint32_t index = 0;
    std::int16_t left = 0;
    std::int16_t top = 0;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    // Both point into the frame body the frame was parsed from.
    AjpmBytes alpha; // zlib stream
    AjpmBytes colour;
};

class AjpmMovie {
public:
    // Fills `out` with `size` of the file's bytes at `offset`; false when it
    // cannot.
    using Reader = std::function<bool(std::uint64_t offset, std::uint8_t* out,
                                      std::size_t size)>;

    // Reads the header and walks the frame chunks; frame bodies are read
    // later, one at a time, because a single movie can hold 90 MB of frames.
    static std::optional<AjpmMovie> open(std::uint64_t size, const Reader& read,
                                         std::string* error = nullptr);
    static std::optional<AjpmMovie> open(AjpmBytes bytes,
                                         std::string* error = nullptr);

    std::size_t frame_count() const { return frames_.size(); }
    std::uint32_t frames_per_second() const { return fps_; }
    std::uint16_t screen_width() const { return screen_width_; }
    std::uint16_t screen_height() const { return screen_height_; }

    // Where frame `index`'s body lies in the file.
    std::uint64_t frame_offset(std::size_t index) const {
        return frames_[index].offset;
    }
    std::size_t frame_size(std::size_t index) const {
        return frames_[index].size;
    }
    // Parses a body read from frame_offset(); the frame points into `body`.
    static std::optional<AjpmFrame> parse_frame(AjpmBytes body,
                                                std::string* error = nullptr);

    // The two 64-entry tables from the file header, in zig-zag order.
    const std::array<std::uint8_t, 64>& luminance_quantisation() const {
        return luminance_quantisation_;
    }
    const std::array<std::uint8_t, 64>& chrominance_quantisation() const {
        return chrominance_quantisation_;
    }

private:
    struct FrameRecord {
        std::uint64_t offset = 0; // start of the frame body
        std::size_t size = 0;     // body size
    };

    std::vector<FrameRecord> frames_;
    std::uint32_t fps_ = 0;
    std::uint16_t screen_width_ = 0;
    std::uint16_t screen_height_ = 0;
    std::array<std::uint8_t, 64> luminance_quantisation_{};
    std::array<std::uint8_t, 64> chrominance_quantisation_{};
};

// The frame's alpha plane, width * height bytes from the top left.
bool inflate_alpha(const AjpmFrame& frame, std::vector<std::uint8_t>& alpha,
                   std::string* error = nullptr);

// Decodes a frame into premultiplied 32-bit pixels laid out as Kirikiri
// stores them (bytes B, G, R, A), 2^shift times smaller in each direction
// (shift 0 to 3): (width >> shift) x (height >> shift) pixels, `pitch` bytes
// apart. A reduced decode transforms only the low-frequency coefficients and
// averages the alpha plane, so it costs a fraction of a full one.
bool decode_frame(const AjpmMovie& movie, const AjpmFrame& frame,
                  unsigned shift, std::uint8_t* pixels, std::ptrdiff_t pitch,
                  std::string* error = nullptr);

} // namespace krkrvita
