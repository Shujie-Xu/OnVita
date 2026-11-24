#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>

namespace krkrvita {

template<class Stream> class DecodeReadBuffer {
public:
    explicit DecodeReadBuffer(Stream& stream)
        : stream_(stream), position_(stream.GetPosition()), begin_(position_),
          end_(position_), size_(stream.GetSize()) {}
    ~DecodeReadBuffer() { try { Finish(); } catch (...) {} }
    DecodeReadBuffer(const DecodeReadBuffer&) = delete;
    DecodeReadBuffer& operator=(const DecodeReadBuffer&) = delete;

    std::uint64_t GetPosition() const { return position_; }
    std::uint64_t GetSize() const { return size_; }
    void SetPosition(std::uint64_t position) {
        if (position >= begin_ && position <= end_) { position_ = position; return; }
        stream_.SetPosition(position);
        position_ = begin_ = end_ = position;
    }
    void Finish() {
        if (position_ != end_) stream_.SetPosition(position_);
        begin_ = end_ = position_;
    }
    void ReadBuffer(void* output, std::uint32_t size) {
        auto* out = static_cast<std::uint8_t*>(output);
        while (size) {
            const auto available = static_cast<std::uint32_t>(end_ - position_);
            if (available) {
                const auto count = std::min(size, available);
                std::memcpy(out, buffer_.get() + (position_ - begin_), count);
                position_ += count; out += count; size -= count;
                continue;
            }
            const auto remaining = position_ < size_ ? size_ - position_ : 0;
            if (size >= capacity || !remaining) {
                stream_.ReadBuffer(out, size);
                position_ += size; begin_ = end_ = position_;
                return;
            }
            if (!buffer_) buffer_.reset(new std::uint8_t[capacity]);
            const auto count = static_cast<std::uint32_t>(std::min<std::uint64_t>(capacity, remaining));
            stream_.ReadBuffer(buffer_.get(), count);
            begin_ = position_; end_ = begin_ + count;
        }
    }
    std::uint32_t ReadI32LE() {
        std::uint8_t v[4]; ReadBuffer(v, 4);
        return unsigned(v[0]) | unsigned(v[1]) << 8 |
               unsigned(v[2]) << 16 | unsigned(v[3]) << 24;
    }

    static constexpr std::uint32_t capacity = 64 * 1024;

private:
    Stream& stream_;
    std::uint64_t position_, begin_, end_, size_;
    std::unique_ptr<std::uint8_t[]> buffer_;
};

}
