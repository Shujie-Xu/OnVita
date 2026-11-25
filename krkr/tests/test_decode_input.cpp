#undef NDEBUG
#include "krkrvita/decode_read_buffer.hpp"
#include "krkrvita/tlg_compose.hpp"
#include <cassert>
#include <cstdio>
#include <stdexcept>
#include <vector>

struct Stream {
    std::vector<std::uint8_t> data;
    std::uint64_t pos = 0;
    unsigned reads = 0;
    bool seek_error = false;
    bool filtered = false;
    std::uint64_t GetPosition() const { return pos; }
    std::uint64_t GetSize() const { return data.size(); }
    void SetPosition(std::uint64_t p) {
        if (seek_error || p > data.size()) throw std::runtime_error("seek");
        pos = p;
    }
    void ReadBuffer(void* output, unsigned size) {
        ++reads;
        if (size > data.size() - pos) throw std::runtime_error("truncated");
        std::memcpy(output, data.data() + pos, size);
        if (filtered) for (unsigned i = 0; i < size; ++i)
            static_cast<std::uint8_t*>(output)[i] ^= std::uint8_t((pos + i) * 13 + 91);
        pos += size;
    }
};

int main() {
    auto rgb = +[](std::uint8_t*, const std::uint8_t*, std::uint8_t* const*, int) {};
    auto rgba = rgb;
    const auto fallback = rgb;
    krkrvita::select_tlg5_compose(false, rgb, rgba);
    assert(rgb == fallback && rgba == fallback);
    krkrvita::select_tlg5_compose(true, rgb, rgba);
    assert(rgb == krkrvita::compose_tlg5<3> && rgba == krkrvita::compose_tlg5<4>);
    std::puts("TLG_COMPOSE_DISPATCH_PASS NEON-disabled-preserves-fallback/NEON-enabled-selects-kernels");
    unsigned random = 13, cases = 0;
    for (bool filtered : {false, true})
    for (unsigned length : {0u, 1u, 3u, 65535u, 65536u, 65537u, 200003u}) {
        Stream stream; stream.data.resize(length);
        for (auto& v : stream.data) { random = random * 1664525 + 1013904223; v = random >> 24; }
        const auto expected = stream.data;
        stream.filtered = filtered;
        if (filtered) for (unsigned i = 0; i < length; ++i)
            stream.data[i] ^= std::uint8_t(i * 13 + 91);
        std::vector<std::uint8_t> output(length + 2, 0x6d);
        {
            krkrvita::DecodeReadBuffer<Stream> input(stream);
            input.ReadBuffer(nullptr, 0);
            unsigned offset = 0;
            while (offset < length) {
                random = random * 1664525 + 1013904223;
                const unsigned n = std::min(length - offset, 1 + random % 90000);
                input.ReadBuffer(output.data() + 1 + offset, n); offset += n;
                assert(input.GetPosition() == offset);
            }
            assert(std::equal(expected.begin(), expected.end(), output.begin() + 1));
            assert(output.front() == 0x6d && output.back() == 0x6d);
            bool failed = false;
            try { std::uint8_t byte; input.ReadBuffer(&byte, 1); }
            catch (const std::runtime_error&) { failed = true; }
            assert(failed);
            input.Finish();
        }
        ++cases;
    }
    Stream stream; stream.data.resize(200000);
    for (unsigned i = 0; i < stream.data.size(); ++i) stream.data[i] = i;
    {
        krkrvita::DecodeReadBuffer<Stream> input(stream);
        for (int i = 0; i < 10000; ++i) {
            std::uint8_t byte; input.ReadBuffer(&byte, 1); assert(byte == std::uint8_t(i));
        }
        assert(stream.reads == 1);
        input.SetPosition(5); assert(input.ReadI32LE() == 0x08070605);
        input.SetPosition(100000); assert(input.ReadI32LE() == 0xa3a2a1a0);
        input.Finish(); assert(stream.pos == 100004);
    }
    stream.SetPosition(7);
    try {
        krkrvita::DecodeReadBuffer<Stream> input(stream);
        std::uint8_t byte; input.ReadBuffer(&byte, 1);
        throw std::runtime_error("unwind");
    } catch (const std::runtime_error&) {}
    assert(stream.pos == 8);
    {
        krkrvita::DecodeReadBuffer<Stream> input(stream);
        std::uint8_t byte; input.ReadBuffer(&byte, 1);
        stream.seek_error = true;
        bool failed = false;
        try { input.Finish(); } catch (const std::runtime_error&) { failed = true; }
        assert(failed);
    }
    std::printf("DECODE_INPUT_PASS cases=%u tiny/large/EOF/empty/guards/seek/endian/finish/unwind/seek-error/offset-filter 10000-reads-to-1\n", cases);
    for (int channels : {3, 4}) for (int width = 0; width <= 257; ++width)
        for (int offset : {0, 1, 3}) {
            std::vector<std::uint8_t> planes[4], upper(width * 4 + 8), actual(width * 4 + 8, 0x6d), expected = actual;
            std::uint8_t* pointers[4];
            for (int c = 0; c < 4; ++c) {
                planes[c].resize(width + 8);
                for (auto& v : planes[c]) { random = random * 1664525 + 1013904223; v = random >> 24; }
                pointers[c] = planes[c].data() + offset;
            }
            for (auto& v : upper) { random = random * 1664525 + 1013904223; v = random >> 24; }
            unsigned carry[4]{};
            for (int x = 0; x < width; ++x) {
                const unsigned delta[4] = {unsigned(pointers[2][x]) + pointers[1][x], pointers[1][x],
                    unsigned(pointers[0][x]) + pointers[1][x], pointers[3][x]};
                for (int c = 0; c < channels; ++c) {
                    carry[c] = (carry[c] + delta[c]) & 255;
                    expected[offset + x * 4 + c] = std::uint8_t(carry[c] + upper[offset + x * 4 + c]);
                }
                if (channels == 3) expected[offset + x * 4 + 3] = 255;
            }
            if (channels == 3) krkrvita::compose_tlg5<3>(actual.data() + offset, upper.data() + offset, pointers, width);
            else krkrvita::compose_tlg5<4>(actual.data() + offset, upper.data() + offset, pointers, width);
            assert(actual == expected);
        }
    std::puts("TLG_COMPOSE_PASS cases=1548 RGB/RGBA/zero-width/vector-boundaries/tails/unaligned/guards max_byte_difference=0");
}
