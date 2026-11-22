#include "krkrvita/psb.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace krkrvita {
namespace {

constexpr std::size_t kMaxPsbBytes = 256u * 1024u * 1024u;
constexpr std::size_t kMaxPsbItems = 4u * 1024u * 1024u;
constexpr unsigned kMaxPsbDepth = 256;

void set_error(std::string* output, const std::string& message) {
    if (output) *output = message;
}

bool add_size(std::size_t left, std::size_t right, std::size_t& result) {
    if (right > std::numeric_limits<std::size_t>::max() - left) return false;
    result = left + right;
    return true;
}

class Parser {
public:
    Parser(const std::uint8_t* bytes, std::size_t size, PsbSink& sink,
           std::string* error)
        : bytes_(bytes), size_(size), sink_(sink), error_(error) {}

    std::uint16_t version() const { return version_; }

    bool parse() {
        if (!bytes_ || size_ < 40 || size_ > kMaxPsbBytes ||
            std::memcmp(bytes_, "PSB\0", 4) != 0) {
            return fail("Not a supported PSB file");
        }
        if (!read_u16(4, version_) || !read_u16(6, encryption_) ||
            version_ < 2 || version_ > 4 || encryption_ != 0) {
            return fail("Unsupported or encrypted PSB header");
        }
        if (!read_u32(12, names_offset_) ||
            !read_u32(16, strings_offset_) ||
            !read_u32(20, string_data_offset_) ||
            !read_u32(24, chunk_offsets_offset_) ||
            !read_u32(28, chunk_lengths_offset_) ||
            !read_u32(32, chunk_data_offset_) ||
            !read_u32(36, entries_offset_)) {
            return fail("Truncated PSB header");
        }
        if (version_ >= 4) {
            if (size_ < 56 || !read_u32(44, extra_offsets_offset_) ||
                !read_u32(48, extra_lengths_offset_) ||
                !read_u32(52, extra_data_offset_)) {
                return fail("Truncated PSB v4 header");
            }
        }
        // Tables are read starting with a type byte, so their offset must
        // address a real byte.
        const std::uint32_t table_offsets[] = {
            names_offset_, strings_offset_, chunk_offsets_offset_,
            chunk_lengths_offset_, entries_offset_};
        for (const auto offset : table_offsets) {
            if (offset >= size_) return fail("PSB table offset is out of range");
        }
        // The string and resource payload regions are bases that entries index
        // into, not tables. An empty region legitimately begins one past the
        // last byte, which is how some retail scene states are encoded:
        // no embedded resources, so offsetChunkData == the document size.
        // Individual reads are still bounds-checked against the payload.
        const std::uint32_t data_offsets[] = {
            string_data_offset_, chunk_data_offset_};
        for (const auto offset : data_offsets) {
            if (offset > size_) return fail("PSB data offset is out of range");
        }
        std::size_t cursor = names_offset_;
        if (!read_array(cursor, charset_) || !read_array(cursor, names_data_) ||
            !read_array(cursor, name_indexes_) || !decode_names()) {
            return false;
        }
        cursor = strings_offset_;
        if (!read_array(cursor, string_offsets_)) return false;
        cursor = chunk_offsets_offset_;
        if (!read_array(cursor, chunk_offsets_)) return false;
        cursor = chunk_lengths_offset_;
        if (!read_array(cursor, chunk_lengths_) ||
            chunk_offsets_.size() != chunk_lengths_.size()) {
            return fail("PSB resource tables disagree");
        }
        if (version_ >= 4) {
            if (extra_offsets_offset_ >= size_ ||
                extra_lengths_offset_ >= size_) {
                return fail("PSB extra resource offset is out of range");
            }
            // Same rule as chunk data: an empty extra payload starts at the end.
            if (extra_data_offset_ > size_) {
                return fail("PSB extra resource offset is out of range");
            }
            cursor = extra_offsets_offset_;
            if (!read_array(cursor, extra_offsets_)) return false;
            cursor = extra_lengths_offset_;
            if (!read_array(cursor, extra_lengths_) ||
                extra_offsets_.size() != extra_lengths_.size()) {
                return fail("PSB extra resource tables disagree");
            }
        }
        cursor = entries_offset_;
        return read_value(cursor, 0);
    }

private:
    bool fail(const std::string& message) {
        set_error(error_, message);
        return false;
    }

    bool available(std::size_t offset, std::size_t amount) const {
        return offset <= size_ && amount <= size_ - offset;
    }

    bool read_u16(std::size_t offset, std::uint16_t& value) const {
        if (!available(offset, 2)) return false;
        value = static_cast<std::uint16_t>(bytes_[offset]) |
                static_cast<std::uint16_t>(bytes_[offset + 1]) << 8;
        return true;
    }

    bool read_u32(std::size_t offset, std::uint32_t& value) const {
        if (!available(offset, 4)) return false;
        value = static_cast<std::uint32_t>(bytes_[offset]) |
                static_cast<std::uint32_t>(bytes_[offset + 1]) << 8 |
                static_cast<std::uint32_t>(bytes_[offset + 2]) << 16 |
                static_cast<std::uint32_t>(bytes_[offset + 3]) << 24;
        return true;
    }

    bool read_uint(std::size_t& cursor, unsigned width, std::uint64_t& value) {
        if (width > 8 || !available(cursor, width))
            return fail("Truncated PSB integer");
        value = 0;
        for (unsigned index = 0; index < width; ++index)
            value |= static_cast<std::uint64_t>(bytes_[cursor + index]) <<
                     (index * 8);
        cursor += width;
        return true;
    }

    bool read_array(std::size_t& cursor, std::vector<std::uint32_t>& output) {
        if (!available(cursor, 1)) return fail("Truncated PSB array type");
        const auto type = bytes_[cursor++];
        if (type < 0x0d || type > 0x14)
            return fail("Invalid PSB array type");
        const unsigned count_width = type - 0x0c;
        std::uint64_t count64 = 0;
        if (!read_uint(cursor, count_width, count64) ||
            count64 > kMaxPsbItems) {
            return fail("PSB array is too large");
        }
        if (!available(cursor, 1)) return fail("Truncated PSB array width");
        const auto width_type = bytes_[cursor++];
        if (width_type < 0x0c || width_type > 0x14)
            return fail("Invalid PSB array entry width");
        const unsigned entry_width = width_type - 0x0c;
        const auto count = static_cast<std::size_t>(count64);
        if (entry_width != 0 && count > (size_ - cursor) / entry_width)
            return fail("Truncated PSB array data");
        output.clear();
        output.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            std::uint64_t value = 0;
            if (!read_uint(cursor, entry_width, value) ||
                value > std::numeric_limits<std::uint32_t>::max()) {
                return fail("PSB array value is out of range");
            }
            output.push_back(static_cast<std::uint32_t>(value));
        }
        return true;
    }

    bool decode_names() {
        names_.clear();
        names_.reserve(name_indexes_.size());
        for (const auto index : name_indexes_) {
            if (index >= names_data_.size())
                return fail("PSB name index is out of range");
            std::vector<std::uint8_t> reversed;
            std::uint32_t character = names_data_[index];
            for (std::size_t steps = 0; character != 0; ++steps) {
                if (steps >= names_data_.size() || character >= names_data_.size())
                    return fail("PSB name trie contains a cycle");
                const auto code = names_data_[character];
                if (code >= charset_.size() || charset_[code] > character)
                    return fail("PSB name trie is invalid");
                const auto byte = character - charset_[code];
                if (byte > 0xff) return fail("PSB name byte is invalid");
                reversed.push_back(static_cast<std::uint8_t>(byte));
                character = code;
            }
            std::reverse(reversed.begin(), reversed.end());
            if (reversed.empty()) {
                names_.emplace_back();
            } else {
                names_.emplace_back(
                    reinterpret_cast<const char*>(reversed.data()), reversed.size());
            }
        }
        return true;
    }

    bool count_item() {
        return ++items_ <= kMaxPsbItems || fail("PSB object graph is too large");
    }

    static std::int64_t signed_integer(std::uint64_t bits, unsigned width) {
        if (width == 4 && bits > 0x7fffffffULL)
            return -1 - static_cast<std::int64_t>((~bits) & 0xffffffffULL);
        if (width == 8 && bits > 0x7fffffffffffffffULL)
            return -1 - static_cast<std::int64_t>(~bits);
        return static_cast<std::int64_t>(bits);
    }

    bool read_c_string(std::size_t offset, std::string_view& output) {
        if (offset >= size_) return fail("PSB string offset is out of range");
        const auto* begin = bytes_ + offset;
        const auto* end = static_cast<const std::uint8_t*>(
            std::memchr(begin, 0, size_ - offset));
        if (!end) return fail("Unterminated PSB string");
        output = std::string_view(reinterpret_cast<const char*>(begin),
                                  static_cast<std::size_t>(end - begin));
        return true;
    }

    bool read_value(std::size_t& cursor, unsigned depth) {
        if (depth > kMaxPsbDepth || !available(cursor, 1)) {
            return fail(depth > kMaxPsbDepth ? "PSB object nesting is too deep"
                                            : "Truncated PSB value");
        }
        if (!count_item()) return false;
        const auto type = bytes_[cursor++];
        if (type == 0x01) {
            sink_.null_value();
            return true;
        }
        if (type == 0x02 || type == 0x03) {
            sink_.boolean(type == 0x03);
            return true;
        }
        if (type >= 0x04 && type <= 0x0c) {
            const unsigned width = type - 0x04;
            std::uint64_t bits = 0;
            if (!read_uint(cursor, width, bits)) return false;
            sink_.integer(signed_integer(bits, width));
            return true;
        }
        if (type >= 0x0d && type <= 0x14) {
            --cursor;
            std::vector<std::uint32_t> array;
            if (!read_array(cursor, array)) return false;
            sink_.begin_array(array.size());
            for (const auto item : array) {
                if (!count_item()) return false;
                sink_.integer(item);
            }
            sink_.end_array();
            return true;
        }
        if (type >= 0x15 && type <= 0x18) {
            std::uint64_t index = 0;
            if (!read_uint(cursor, type - 0x14, index) ||
                index >= string_offsets_.size()) {
                return fail("PSB string index is out of range");
            }
            std::size_t position = 0;
            if (!add_size(string_data_offset_, string_offsets_[index], position))
                return fail("PSB string offset overflow");
            std::string_view text;
            if (!read_c_string(position, text)) return false;
            sink_.string(text);
            return true;
        }
        if ((type >= 0x19 && type <= 0x1c) ||
            (type >= 0x22 && type <= 0x25)) {
            const bool extra = type >= 0x22;
            std::uint64_t index = 0;
            const unsigned width = type - (extra ? 0x21 : 0x18);
            const auto& offsets = extra ? extra_offsets_ : chunk_offsets_;
            const auto& lengths = extra ? extra_lengths_ : chunk_lengths_;
            if (!read_uint(cursor, width, index) || index >= offsets.size())
                return fail("PSB resource index is out of range");
            std::size_t position = 0;
            if (!add_size(extra ? extra_data_offset_ : chunk_data_offset_,
                          offsets[index], position) ||
                !available(position, lengths[index])) {
                return fail("PSB resource bytes are out of range");
            }
            sink_.binary(bytes_ + position, lengths[index], position);
            return true;
        }
        if (type == 0x1d) {
            sink_.real(0.0);
            return true;
        }
        if (type == 0x1e || type == 0x1f) {
            const unsigned width = type == 0x1e ? 4 : 8;
            std::uint64_t bits = 0;
            if (!read_uint(cursor, width, bits)) return false;
            if (width == 4) {
                const auto word = static_cast<std::uint32_t>(bits);
                float number = 0;
                std::memcpy(&number, &word, sizeof(number));
                sink_.real(number);
            } else {
                double number = 0;
                std::memcpy(&number, &bits, sizeof(number));
                sink_.real(number);
            }
            return true;
        }
        if (type == 0x20) {
            std::vector<std::uint32_t> offsets;
            if (!read_array(cursor, offsets)) return false;
            const auto base = cursor;
            sink_.begin_array(offsets.size());
            for (const auto offset : offsets) {
                std::size_t child_cursor = 0;
                if (!add_size(base, offset, child_cursor) || child_cursor >= size_)
                    return fail("PSB list offset is out of range");
                if (!read_value(child_cursor, depth + 1)) return false;
            }
            sink_.end_array();
            return true;
        }
        if (type == 0x21) {
            std::vector<std::uint32_t> name_indexes;
            std::vector<std::uint32_t> offsets;
            if (!read_array(cursor, name_indexes) ||
                !read_array(cursor, offsets) ||
                name_indexes.size() != offsets.size()) {
                return fail("PSB object tables disagree");
            }
            const auto base = cursor;
            sink_.begin_object(offsets.size());
            for (std::size_t index = 0; index < offsets.size(); ++index) {
                if (name_indexes[index] >= names_.size())
                    return fail("PSB object name is out of range");
                std::size_t child_cursor = 0;
                if (!add_size(base, offsets[index], child_cursor) ||
                    child_cursor >= size_) {
                    return fail("PSB object offset is out of range");
                }
                sink_.key(names_[name_indexes[index]]);
                if (!read_value(child_cursor, depth + 1)) return false;
            }
            sink_.end_object();
            return true;
        }
        return fail("Unknown PSB value type");
    }

    const std::uint8_t* bytes_ = nullptr;
    std::size_t size_ = 0;
    PsbSink& sink_;
    std::string* error_ = nullptr;
    std::uint16_t version_ = 0;
    std::uint16_t encryption_ = 0;
    std::uint32_t names_offset_ = 0;
    std::uint32_t strings_offset_ = 0;
    std::uint32_t string_data_offset_ = 0;
    std::uint32_t chunk_offsets_offset_ = 0;
    std::uint32_t chunk_lengths_offset_ = 0;
    std::uint32_t chunk_data_offset_ = 0;
    std::uint32_t entries_offset_ = 0;
    std::uint32_t extra_offsets_offset_ = 0;
    std::uint32_t extra_lengths_offset_ = 0;
    std::uint32_t extra_data_offset_ = 0;
    std::vector<std::uint32_t> charset_;
    std::vector<std::uint32_t> names_data_;
    std::vector<std::uint32_t> name_indexes_;
    std::vector<std::string> names_;
    std::vector<std::uint32_t> string_offsets_;
    std::vector<std::uint32_t> chunk_offsets_;
    std::vector<std::uint32_t> chunk_lengths_;
    std::vector<std::uint32_t> extra_offsets_;
    std::vector<std::uint32_t> extra_lengths_;
    std::size_t items_ = 0;
};

class TreeSink final : public PsbSink {
public:
    PsbValuePtr root;

    void null_value() override { add(PsbValue::Type::null_value); }
    void boolean(bool value) override {
        add(PsbValue::Type::boolean)->boolean = value;
    }
    void integer(std::int64_t value) override {
        add(PsbValue::Type::integer)->integer = value;
    }
    void real(double value) override { add(PsbValue::Type::real)->real = value; }
    void string(std::string_view value) override {
        add(PsbValue::Type::string)->string = value;
    }
    void binary(const std::uint8_t* data, std::size_t size,
                std::size_t) override {
        add(PsbValue::Type::binary)->binary =
            std::make_shared<const std::vector<std::uint8_t>>(data, data + size);
    }
    void begin_array(std::size_t count) override {
        open_.push_back(add(PsbValue::Type::array));
        open_.back()->array.reserve(count);
    }
    void end_array() override { open_.pop_back(); }
    void begin_object(std::size_t count) override {
        open_.push_back(add(PsbValue::Type::object));
        open_.back()->object.reserve(count);
    }
    void key(std::string_view name) override { key_ = name; }
    void end_object() override { open_.pop_back(); }

private:
    PsbValuePtr add(PsbValue::Type type) {
        auto value = std::make_shared<PsbValue>();
        value->type = type;
        if (open_.empty()) root = value;
        else if (open_.back()->type == PsbValue::Type::array)
            open_.back()->array.push_back(value);
        else open_.back()->object.emplace_back(key_, value);
        return value;
    }

    std::vector<PsbValuePtr> open_;
    std::string key_;
};

} // namespace

bool is_mdf(const std::uint8_t* bytes, std::size_t size) {
    return bytes && size >= 8 && std::memcmp(bytes, "mdf\0", 4) == 0;
}

bool unpack_mdf(const std::uint8_t* bytes, std::size_t size,
                std::vector<std::uint8_t>& unpacked, std::string* error) {
    if (!is_mdf(bytes, size) || size > kMaxPsbBytes) {
        set_error(error, "Invalid MDF input");
        return false;
    }
    const std::uint32_t output_size =
        static_cast<std::uint32_t>(bytes[4]) |
        static_cast<std::uint32_t>(bytes[5]) << 8 |
        static_cast<std::uint32_t>(bytes[6]) << 16 |
        static_cast<std::uint32_t>(bytes[7]) << 24;
    if (output_size < 40 || output_size > kMaxPsbBytes) {
        set_error(error, "Invalid MDF decompressed size");
        return false;
    }
    unpacked.resize(output_size);
    uLongf actual = output_size;
    const int result = uncompress(unpacked.data(), &actual, bytes + 8,
                                  static_cast<uLong>(size - 8));
    if (result != Z_OK || actual != output_size) {
        set_error(error, "Cannot decompress MDF PSB payload");
        return false;
    }
    return true;
}

bool parse_psb(const std::uint8_t* bytes, std::size_t size,
               PsbDocument& document, std::string* error) {
    document = {};
    TreeSink sink;
    std::vector<std::uint8_t> unpacked;
    if (is_mdf(bytes, size)) {
        if (!unpack_mdf(bytes, size, unpacked, error)) return false;
        bytes = unpacked.data();
        size = unpacked.size();
        document.mdf_compressed = true;
    }
    if (!parse_psb(bytes, size, sink, error, &document.version)) {
        document = {};
        return false;
    }
    document.root = std::move(sink.root);
    return true;
}

bool parse_psb(const std::uint8_t* bytes, std::size_t size, PsbSink& sink,
               std::string* error, std::uint16_t* version) {
    if (!bytes || size < 4 || size > kMaxPsbBytes) {
        set_error(error, "Invalid PSB input size");
        return false;
    }
    Parser parser(bytes, size, sink, error);
    if (!parser.parse()) return false;
    if (version) *version = parser.version();
    return true;
}

} // namespace krkrvita
