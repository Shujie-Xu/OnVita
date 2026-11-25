#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>

namespace krkrvita {

// Serves reads of a seekable stream from one 64 KiB block, so a per-read cost
// of the stream (a storage call, an archive's decryption filter) is paid once
// per block instead of once per small read. Reads of a block or more go
// straight to the stream. Stream needs Seek(offset, whence) returning the new
// position (0: from the start, 1: from the current position) and
// Read(buffer, size) returning the count read, as tTJSBinaryStream has.
template<class Stream> class ReadAhead {
public:
    ReadAhead(Stream& stream, std::uint64_t size)
        : stream_(stream), size_(size), position_(stream.Seek(0, 1)), inner_(position_) {}
    ReadAhead(const ReadAhead&) = delete;
    ReadAhead& operator=(const ReadAhead&) = delete;

    std::uint64_t position() const { return position_; }
    std::uint64_t size() const { return size_; }
    void seek(std::uint64_t position) { position_ = position; }

    std::uint32_t read(void* output, std::uint32_t size) {
        auto* out = static_cast<std::uint8_t*>(output);
        std::uint32_t done = 0;
        while (done < size) {
            if (position_ >= begin_ && position_ < end_) {
                const auto count = static_cast<std::uint32_t>(
                    std::min<std::uint64_t>(size - done, end_ - position_));
                std::memcpy(out + done, buffer_.get() + (position_ - begin_), count);
                position_ += count;
                done += count;
                continue;
            }
            if (position_ >= size_) break;
            if (inner_ != position_) {
                inner_ = stream_.Seek(static_cast<std::int64_t>(position_), 0);
                if (inner_ != position_) break;
            }
            if (size - done >= capacity) {
                const std::uint32_t count = stream_.Read(out + done, size - done);
                inner_ += count;
                position_ += count;
                done += count;
                break;
            }
            if (!buffer_) buffer_.reset(new std::uint8_t[capacity]);
            const std::uint32_t count = stream_.Read(buffer_.get(),
                static_cast<std::uint32_t>(std::min<std::uint64_t>(capacity, size_ - position_)));
            inner_ += count;
            begin_ = position_;
            end_ = position_ + count;
            if (!count) break;
        }
        return done;
    }

    static constexpr std::uint32_t capacity = 64 * 1024;

private:
    Stream& stream_;
    std::uint64_t size_, position_, inner_, begin_ = 0, end_ = 0;
    std::unique_ptr<std::uint8_t[]> buffer_;
};

} // namespace krkrvita
