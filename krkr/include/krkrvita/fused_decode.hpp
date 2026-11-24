#pragma once

#include "image_scale.hpp"
#include <stdexcept>

namespace krkrvita {

enum class FusedFormat { None, PNG, TLG5 };

template<class Stream>
FusedFormat fused_format(Stream& stream, BitmapScale scale) {
    if (scale.num <= 0 || !scale.reduced() ||
        std::int64_t(scale.den) > 32 * std::int64_t(scale.num)) return FusedFormat::None;
    const auto position = stream.GetPosition();
    unsigned char header[64]{};
    const auto count = stream.Read(header, sizeof(header));
    stream.SetPosition(position);
    const auto be32 = [](const unsigned char* p) {
        return (unsigned(p[0]) << 24) | (unsigned(p[1]) << 16) | (unsigned(p[2]) << 8) | p[3];
    };
    const auto le32 = [](const unsigned char* p) {
        return unsigned(p[0]) | (unsigned(p[1]) << 8) | (unsigned(p[2]) << 16) | (unsigned(p[3]) << 24);
    };
    const auto valid = [](unsigned w, unsigned h) { return w && h && w <= 65535 && h <= 65535; };
    if (count >= 33 && !std::memcmp(header, "\x89PNG\r\n\x1a\n", 8) &&
        !std::memcmp(header + 12, "IHDR", 4) && valid(be32(header + 16), be32(header + 20))) {
        if (header[28] != 0) return FusedFormat::None;
        return FusedFormat::PNG;
    }
    const unsigned offset = count >= 15 && !std::memcmp(header, "TLG0.0\x00sds\x1a", 11) ? 15 : 0;
    if (count >= offset + 11 && !std::memcmp(header + offset, "TLG6.0\x00raw\x1a", 11))
        return FusedFormat::None;
    if (count >= offset + 24 && !std::memcmp(header + offset, "TLG5.0\x00raw\x1a", 11) &&
        valid(le32(header + offset + 12), le32(header + offset + 16))) {
        if (!le32(header + offset + 20) || le32(header + offset + 20) > 16)
            return FusedFormat::None;
        return FusedFormat::TLG5;
    }
    return FusedFormat::None;
}

class ReducedScanlines {
    struct alignas(16) RowStorage { std::uint8_t bytes[16]; };
    BitmapScale scale_;
    int width_, height_, bytes_, pitch_, output_pitch_, rows_, slot_ = 0;
    bool preserve_previous_;
    int next_ = 0, first_ = 0;
    void* output_;
    std::vector<RowStorage> pixels_;
    std::vector<std::array<int, 2>> columns_;

public:
    ReducedScanlines(int width, int height, int bytes, BitmapScale scale,
                     void* output, int output_pitch, bool preserve_previous)
        : scale_(scale), width_(width), height_(height), bytes_(bytes), pitch_((width * bytes + 15) & ~15),
          output_pitch_(output_pitch), rows_(std::min(height, scale.left(1))),
          preserve_previous_(preserve_previous), output_(output),
          pixels_(std::size_t(pitch_ / 16) * (rows_ + (preserve_previous && scale.den < 2LL*scale.num))),
          columns_(scale.size(width)) {
        for (int x = 0; x < int(columns_.size()); ++x)
            columns_[x] = {{scale.left(x), std::min(width, scale.left(x + 1))}};
    }

    void* row(int y) {
        if (y != next_ || y >= height_) throw std::runtime_error("non-sequential image rows");
        return reinterpret_cast<std::uint8_t*>(pixels_.data()) + std::size_t(slot_ + y - first_) * pitch_;
    }

    void complete() {
        if (next_ >= height_) throw std::runtime_error("too many image rows");
        ++next_;
        if (next_ == height_ || scale_.floor(next_) != scale_.floor(first_)) {
            reduce_pixels_prepared(reinterpret_cast<std::uint8_t*>(pixels_.data()) + std::size_t(slot_) * pitch_,
                pitch_, bytes_, 0, first_, width_, next_, output_, output_pitch_, scale_, columns_);
            const int previous_slot = slot_ + next_ - first_ - 1;
            slot_ = preserve_previous_ && previous_slot == 0 ? 1 : 0;
            first_ = next_;
        }
    }

    void finish() const {
        if (next_ != height_) throw std::runtime_error("incomplete image rows");
    }
    int pitch() const { return pitch_; }
    std::size_t scratch_bytes() const { return pixels_.size() * sizeof(RowStorage) + columns_.size() * sizeof(columns_[0]); }
};

}
