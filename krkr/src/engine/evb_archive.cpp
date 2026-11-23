#include "krkrvita/evb_archive.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#elif defined(_WIN32)
#define fseeko _fseeki64
#define ftello _ftelli64
#endif

namespace krkrvita::evb {
namespace {

void require(bool valid, const char* reason) {
    if (!valid) throw std::runtime_error(reason);
}

uint32_t le(const uint8_t* bytes, unsigned size) {
    uint32_t result = 0;
    for (unsigned i = 0; i < size; ++i) result |= uint32_t(bytes[i]) << (8 * i);
    return result;
}

class File {
public:
    explicit File(const std::string& filename) {
#ifdef __vita__
        handle_ = sceIoOpen(filename.c_str(), SCE_O_RDONLY, 0);
        require(handle_ >= 0, "cannot open container");
        const auto end = sceIoLseek(handle_, 0, SCE_SEEK_END);
        if (end < 0) sceIoClose(handle_);
#else
        handle_ = std::fopen(filename.c_str(), "rb");
        require(handle_, "cannot open container");
        const auto end = fseeko(handle_, 0, SEEK_END) == 0 ? ftello(handle_) : -1;
        if (end < 0) std::fclose(handle_);
#endif
        require(end >= 0, "cannot size container");
        size = position_ = end;
    }

    ~File() {
#ifdef __vita__
        sceIoClose(handle_);
#else
        std::fclose(handle_);
#endif
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    void read(uint64_t position, void* buffer, size_t count) {
        require(position <= size && count <= size - position, "truncated container");
        if (position != position_) {
#ifdef __vita__
            require(sceIoLseek(handle_, position, SCE_SEEK_SET) >= 0, "cannot seek container");
#else
            require(fseeko(handle_, position, SEEK_SET) == 0, "cannot seek container");
#endif
            position_ = position;
        }
        auto* bytes = static_cast<uint8_t*>(buffer);
        while (count) {
#ifdef __vita__
            const int got = sceIoRead(handle_, bytes, std::min<size_t>(count, 1 << 20));
            require(got > 0, "cannot read container");
#else
            const auto got = std::fread(bytes, 1, count, handle_);
            require(got != 0, "cannot read container");
#endif
            position_ += got;
            bytes += got;
            count -= got;
        }
    }

    uint64_t size;

private:
#ifdef __vita__
    SceUID handle_;
#else
    std::FILE* handle_;
#endif
    uint64_t position_;
};

bool magic(const uint8_t* bytes) {
    return std::memcmp(bytes, "EVB\0", 4) == 0;
}

struct Location {
    uint64_t begin = 0;
    uint64_t end = 0;
};

Location locate(File& file) {
    if (file.size < 4) return {};
    std::array<uint8_t, 64> header;
    file.read(0, header.data(), 4);
    if (magic(header.data())) return {0, file.size};
    if (std::memcmp(header.data(), "MZ", 2) || file.size < header.size()) return {};
    file.read(0, header.data(), header.size());
    const uint64_t pe = le(header.data() + 60, 4);
    if (pe > file.size || file.size - pe < 24) return {};
    file.read(pe, header.data(), 24);
    if (std::memcmp(header.data(), "PE\0\0", 4)) return {};
    const auto sections = le(header.data() + 6, 2);
    const uint64_t table = pe + 24 + le(header.data() + 20, 2);
    if (table > file.size || uint64_t(sections) * 40 > file.size - table) return {};
    for (unsigned i = 0; i < sections; ++i) {
        file.read(table + i * 40, header.data(), 40);
        if (std::memcmp(header.data(), ".enigma1", 8)) continue;
        const uint64_t length = le(header.data() + 16, 4);
        const uint64_t start = le(header.data() + 20, 4);
        require(start <= file.size && length <= file.size - start, "truncated .enigma1 section");
        std::array<uint8_t, 4096> prefix;
        const auto scan = std::min<uint64_t>(prefix.size(), length);
        file.read(start, prefix.data(), scan);
        for (size_t j = 0; j + 4 <= scan; ++j)
            if (magic(prefix.data() + j)) return {start + j, start + length};
        throw std::runtime_error("EVB header not found in .enigma1");
    }
    return {};
}

class Tree {
public:
    Tree(File& file, Location where) : file_(file), end_(where.end),
        pos_(where.begin + 64) {}

    void parse(bool legacy, std::vector<Entry>& entries) {
        const uint64_t root = pos_;
        const auto length = number(4);
        skip(8);
        const auto children = number(legacy ? 4 : 3);
        legacy_ = legacy;
        if (legacy) {
            require(length == 15 && number(2) == 0 && number(1) == 0,
                    "unsupported inline EVB root");
        } else {
            payload_ = root + 4 + length;
            require(payload_ >= pos_ && payload_ <= end_, "invalid EVB table length");
            end_of_table_ = payload_;
        }
        nodes(children, {}, 0, false, entries);
        if (!legacy) {
            require(end_of_table_ - pos_ <= 4, "EVB file table has trailing records");
            while (pos_ < end_of_table_) require(number(1) == 0, "invalid EVB table terminator");
        }
    }

private:
    void skip(uint64_t count) {
        require(pos_ <= end_of_table_ && count <= end_of_table_ - pos_, "truncated EVB tree");
        pos_ += count;
    }

    uint8_t byte() {
        const auto at = pos_;
        skip(1);
        if (at < buffer_start_ || at - buffer_start_ >= buffer_size_) {
            buffer_start_ = at;
            buffer_size_ = std::min<uint64_t>(buffer_.size(), end_of_table_ - at);
            file_.read(at, buffer_.data(), buffer_size_);
        }
        return buffer_[at - buffer_start_];
    }

    uint32_t number(unsigned length) {
        uint8_t bytes[4];
        for (unsigned i = 0; i < length; ++i) bytes[i] = byte();
        return le(bytes, length);
    }

    std::u16string name() {
        std::u16string result;
        bool lead = false;
        for (auto c = number(2); c; c = number(2)) {
            require(result.size() < 255 && c >= 32 && c != '/' && c != '\\' &&
                    c != ':' && c != '>' && c != '<' && c != '*' && c != '?' &&
                    c != '"' && c != '|', "invalid EVB path component");
            require(lead == (c >= 0xdc00 && c <= 0xdfff), "invalid EVB UTF-16 name");
            lead = c >= 0xd800 && c <= 0xdbff;
            result.push_back(static_cast<char16_t>(c));
        }
        require(!lead && !result.empty() && result != u"." && result != u"..",
                "invalid EVB path component");
        return result;
    }

    void nodes(uint32_t count, const std::u16string& prefix, unsigned depth,
               bool game_relative, std::vector<Entry>& entries) {
        require(depth <= 64 && pos_ <= end_of_table_ &&
                count <= (end_of_table_ - pos_) / 19, "invalid EVB child count");
        while (count--) {
            const auto start = pos_;
            const auto field = number(4);
            skip(8);
            const auto children = number(4);
            const auto component = name();
            const auto type = number(1);
            if (type == 3) {
                const bool game_root = depth == 0 && component == u"%DEFAULT FOLDER%";
                skip(25);
                if (legacy_) {
                    require(pos_ + 4 == start + 4 + field, "invalid inline EVB folder");
                    skip(4);
                }
                nodes(children, game_root ? prefix : prefix + component + u"/",
                      depth + 1, game_relative || game_root, entries);
            } else {
                require(type == 2 && children == 0, "unsupported EVB node");
                skip(2);
                const auto size = number(4);
                skip(legacy_ ? 35 : 43);
                const auto stored = number(4);
                if (legacy_) {
                    skip(4);
                    require(pos_ == start + 4 + field, "invalid inline EVB file");
                }
                const auto offset = legacy_ ? pos_ : payload_;
                require(stored <= end_ - offset && (stored != 0 || size == 0),
                        "invalid EVB payload range");
                entries.push_back({prefix + component, offset, stored, size, game_relative});
                if (legacy_) skip(stored);
                else payload_ += stored;
            }
        }
    }

    File& file_;
    const uint64_t end_;
    uint64_t end_of_table_ = end_;
    uint64_t pos_;
    uint64_t payload_ = 0;
    std::array<uint8_t, 4096> buffer_;
    uint64_t buffer_start_ = 0;
    size_t buffer_size_ = 0;
    bool legacy_ = false;
};

class Aplib {
public:
    explicit Aplib(const std::vector<uint8_t>& input) : input_(input) {}

    void decode(std::vector<uint8_t>& output, size_t limit) {
        output.clear();
        require(limit != 0, "empty EVB compressed block");
        output.push_back(byte());
        uint32_t last = 0;
        bool match = false;
        auto copy = [&](uint32_t distance, uint64_t length) {
            require(distance != 0 && distance <= output.size() &&
                    length <= limit - output.size(), "invalid aPLib match");
            while (length--) output.push_back(output[output.size() - distance]);
        };
        while (true) {
            if (!bit()) {
                require(output.size() < limit, "oversize aPLib literal");
                output.push_back(byte());
                match = false;
            } else if (!bit()) {
                uint32_t distance = gamma();
                if (!match && distance == 2) {
                    copy(last, gamma());
                } else {
                    const unsigned bias = match ? 2 : 3;
                    require(distance >= bias && distance - bias <= 0xffffff, "invalid aPLib distance");
                    distance = ((distance - bias) << 8) | byte();
                    const uint64_t length = gamma();
                    copy(distance, length + (distance >= 32000) + (distance >= 1280) +
                         2 * (distance < 128));
                    last = distance;
                }
                match = true;
            } else if (!bit()) {
                const auto code = byte();
                if (code < 2) break;
                last = code >> 1;
                copy(last, 2 + (code & 1));
                match = true;
            } else {
                unsigned distance = 0;
                for (int i = 0; i < 4; ++i) distance = (distance << 1) | bit();
                if (distance) copy(distance, 1);
                else {
                    require(output.size() < limit, "oversize aPLib literal");
                    output.push_back(0);
                }
                match = false;
            }
        }
        require(pos_ == input_.size(), "aPLib block has trailing bytes");
    }

private:
    uint8_t byte() {
        require(pos_ < input_.size(), "truncated aPLib block");
        return input_[pos_++];
    }

    unsigned bit() {
        if (!mask_) {
            tag_ = byte();
            mask_ = 128;
        }
        const bool set = (tag_ & mask_) != 0;
        mask_ >>= 1;
        return set;
    }

    uint32_t gamma() {
        uint32_t value = 1;
        do {
            require(value <= UINT32_MAX / 2, "invalid aPLib code");
            value = value * 2 + bit();
        } while (bit());
        return value;
    }

    const std::vector<uint8_t>& input_;
    size_t pos_ = 0;
    unsigned tag_ = 0;
    unsigned mask_ = 0;
};

} // namespace

Index index(const std::string& filename) {
    File file(filename);
    const auto where = locate(file);
    if (!where.end) return {};
    require(where.end - where.begin >= 79, "truncated EVB header");
    uint8_t header[12];
    file.read(where.begin + 4, header, sizeof(header));
    require(le(header, 4) == 64, "unsupported EVB header");
    // The positive IEEE-754 Delphi date sorts in chronological order as bits.
    const uint64_t date = (uint64_t(le(header + 8, 4)) << 32) | le(header + 4, 4);
    uint8_t root_size[4];
    file.read(where.begin + 64, root_size, sizeof(root_size));
    const bool legacy = where.begin != 0 && le(root_size, 4) == 15;
    Index result{legacy ? Layout::legacy : where.begin ? Layout::embedded : Layout::package,
                 date < 0x7ff0000000000000ULL ? date : 0, {}};
    Tree(file, where).parse(legacy, result.entries);
    return result;
}

struct Stream::State {
    static constexpr uint32_t max_block = 8 * 1024 * 1024;

    File file;
    const uint64_t start;
    const uint32_t size;
    const uint32_t stored;
    struct Block {
        uint32_t packed;
        uint32_t plain;
    };
    std::vector<Block> blocks;
    std::vector<uint8_t> packed;
    std::vector<uint8_t> plain;
    size_t loaded = SIZE_MAX;
    size_t known = 1;

    State(const std::string& name, const Entry& entry) :
        file(name), start(entry.offset), size(entry.size), stored(entry.stored_size) {
        require(start <= file.size && stored <= file.size - start, "truncated EVB entry");
        if (!entry.compressed()) return;
        uint8_t word[4];
        require(stored >= 12, "missing EVB chunk table");
        file.read(start, word, sizeof(word));
        const auto header = le(word, 4);
        require(header >= 12 && header < stored && (header - 12) % 12 == 0 &&
                (header / 12) <= size && header / 12 <= 65536, "invalid EVB chunk table");
        uint32_t offset = header;
        for (uint32_t i = 8; i < header; i += 12) {
            file.read(start + i, word, sizeof(word));
            const auto length = le(word, 4);
            require(length != 0 && length <= max_block && length <= stored - offset,
                    "invalid EVB compressed chunk size");
            blocks.push_back({offset, 0});
            offset += length;
        }
        require(offset == stored, "invalid EVB compressed payload size");
        blocks.push_back({stored, 0});
    }

    void load(size_t i) {
        if (loaded == i) return;
        loaded = SIZE_MAX;
        const auto& block = blocks[i];
        auto& next = blocks[i + 1];
        packed.resize(next.packed - block.packed);
        file.read(start + block.packed, packed.data(), packed.size());
        Aplib(packed).decode(plain, std::min(max_block, size - block.plain));
        const uint32_t end = block.plain + plain.size();
        require((i + 2 == blocks.size()) == (end == size), "invalid EVB decoded size");
        if (known == i + 1) {
            next.plain = end;
            ++known;
        } else require(next.plain == end, "EVB chunk decoded size changed");
        loaded = i;
    }
};

Stream::Stream(const std::string& filename, const Entry& entry) :
    state_(std::make_unique<State>(filename, entry)) {}
Stream::~Stream() = default;

size_t Stream::read(uint64_t offset, void* output, size_t count) {
    auto& s = *state_;
    if (offset >= s.size || !count) return 0;
    count = std::min<uint64_t>(count, s.size - offset);
    if (s.size == s.stored) {
        s.file.read(s.start + offset, output, count);
        return count;
    }
    auto* dest = static_cast<uint8_t*>(output);
    const auto block = std::upper_bound(s.blocks.begin(), s.blocks.begin() + s.known, offset,
        [](uint64_t pos, const auto& item) { return pos < item.plain; });
    for (size_t i = block - s.blocks.begin() - 1; dest != static_cast<uint8_t*>(output) + count; ++i) {
        s.load(i);
        const auto end = s.blocks[i + 1].plain;
        if (offset >= end) continue;
        const auto take = std::min<uint64_t>(end - offset, static_cast<uint8_t*>(output) + count - dest);
        std::memcpy(dest, s.plain.data() + (offset - s.blocks[i].plain), take);
        dest += take;
        offset += take;
    }
    return count;
}

} // namespace krkrvita::evb
