#include "krkrvita/read_ahead.hpp"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {

// A stream with tTJSBinaryStream's Seek/Read contract that counts its reads.
struct FakeStream {
    std::vector<std::uint8_t> data;
    std::uint64_t position = 0;
    unsigned reads = 0;
    bool fail_seeks = false;

    std::uint64_t Seek(std::int64_t offset, int whence) {
        const std::int64_t base = whence == 1 ? static_cast<std::int64_t>(position) : 0;
        const std::int64_t target = base + offset;
        if (!fail_seeks && target >= 0 && target <= static_cast<std::int64_t>(data.size()))
            position = static_cast<std::uint64_t>(target);
        return position;
    }
    std::uint32_t Read(void* out, std::uint32_t size) {
        ++reads;
        const auto count = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(size, data.size() - position));
        std::memcpy(out, data.data() + position, count);
        position += count;
        return count;
    }
};

int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}

} // namespace

int main() {
    std::mt19937 random(7);
    FakeStream stream;
    stream.data.resize(1000003);
    for (auto& byte : stream.data) byte = static_cast<std::uint8_t>(random());

    // Small sequential reads, as a decoder does: one stream read per block.
    {
        krkrvita::ReadAhead<FakeStream> ahead(stream, stream.data.size());
        std::vector<std::uint8_t> out(stream.data.size());
        std::uint64_t at = 0;
        while (at < out.size()) {
            const auto count = ahead.read(out.data() + at, 1 + random() % 300);
            if (!count) break;
            at += count;
        }
        check(at == out.size() && out == stream.data, "sequential bytes");
        check(stream.reads == (stream.data.size() + krkrvita::ReadAhead<FakeStream>::capacity - 1) /
                                  krkrvita::ReadAhead<FakeStream>::capacity, "sequential read count");
        std::uint8_t byte;
        check(ahead.read(&byte, 1) == 0, "read at end");
    }

    // Random seeks and reads of every size against the data itself.
    unsigned cases = 0;
    for (int round = 0; round < 20; ++round) {
        stream.position = 0;
        krkrvita::ReadAhead<FakeStream> ahead(stream, stream.data.size());
        for (int i = 0; i < 2000; ++i, ++cases) {
            const std::uint64_t at = random() % (stream.data.size() + 1);
            const std::uint32_t size = random() % 4 == 0 ? random() % 200000 : random() % 100;
            ahead.seek(at);
            std::vector<std::uint8_t> out(size);
            const auto count = ahead.read(out.data(), size);
            const auto expected = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(size, stream.data.size() - at));
            check(count == expected, "random count");
            check(std::equal(out.begin(), out.begin() + count, stream.data.begin() + at), "random bytes");
            check(ahead.position() == at + count, "random position");
        }
    }

    // A stream that starts mid-way, and one whose seek fails.
    {
        stream.position = 5000;
        stream.reads = 0;
        krkrvita::ReadAhead<FakeStream> ahead(stream, stream.data.size());
        std::uint8_t byte = 0;
        check(ahead.position() == 5000 && ahead.read(&byte, 1) == 1 && byte == stream.data[5000],
              "initial position");
        stream.fail_seeks = true;
        ahead.seek(900000);
        check(ahead.read(&byte, 1) == 0, "failed seek reads nothing");
        stream.fail_seeks = false;
    }

    // Empty stream.
    {
        FakeStream empty;
        krkrvita::ReadAhead<FakeStream> ahead(empty, 0);
        std::uint8_t byte;
        check(ahead.read(&byte, 1) == 0 && empty.reads == 0, "empty stream");
    }

    if (failures) return EXIT_FAILURE;
    std::printf("READ_AHEAD_PASS cases=%u sequential/random/large/end/initial-position/failed-seek/empty\n", cases);
    return 0;
}
