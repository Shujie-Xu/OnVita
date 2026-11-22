#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace krkrvita::evb {

struct Entry {
    std::u16string path;
    uint64_t offset;
    uint32_t stored_size;
    uint32_t size;
    bool game_relative;

    bool compressed() const { return stored_size != size; }
};

enum class Layout { none, package, embedded, legacy };

struct Index {
    Layout layout = Layout::none;
    uint64_t build_date = 0;
    std::vector<Entry> entries;
};

// Non-EVB files return an empty index; malformed or unsupported containers throw.
Index index(const std::string& filename);

class Stream {
public:
    Stream(const std::string& filename, const Entry& entry);
    ~Stream();

    // Read up to count bytes at offset; malformed data or I/O errors throw.
    size_t read(uint64_t offset, void* output, size_t count);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace krkrvita::evb
