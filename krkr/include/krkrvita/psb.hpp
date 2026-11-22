#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace krkrvita {

struct PsbValue;
using PsbValuePtr = std::shared_ptr<PsbValue>;

struct PsbValue {
    enum class Type {
        null_value,
        boolean,
        integer,
        real,
        string,
        binary,
        array,
        object,
    };

    Type type = Type::null_value;
    bool boolean = false;
    std::int64_t integer = 0;
    double real = 0.0;
    std::string string;
    std::shared_ptr<const std::vector<std::uint8_t>> binary;
    std::vector<PsbValuePtr> array;
    std::vector<std::pair<std::string, PsbValuePtr>> object;
};

struct PsbDocument {
    std::uint16_t version = 0;
    bool mdf_compressed = false;
    PsbValuePtr root;
};

// Parses PSB v2-v4 values and the common MDF/zlib envelope produced by the
// original psbfile.dll toolchain. All table offsets, array widths, recursion,
// and decompressed sizes are fail-closed before any allocation or dereference.
bool parse_psb(const std::uint8_t* bytes, std::size_t size,
               PsbDocument& document, std::string* error = nullptr);

// Receives the values of a PSB in document order, so a caller can build its
// own representation without the intermediate PsbValue tree.
struct PsbSink {
    virtual ~PsbSink() = default;
    virtual void null_value() = 0;
    virtual void boolean(bool value) = 0;
    virtual void integer(std::int64_t value) = 0;
    virtual void real(double value) = 0;
    virtual void string(std::string_view value) = 0;
    // `offset` counts from the start of the PSB, after MDF decompression.
    virtual void binary(const std::uint8_t* data, std::size_t size,
                        std::size_t offset) = 0;
    virtual void begin_array(std::size_t count) = 0;
    virtual void end_array() = 0;
    virtual void begin_object(std::size_t count) = 0;
    // Precedes the value of each object member.
    virtual void key(std::string_view name) = 0;
    virtual void end_object() = 0;
};

// Takes a bare PSB; an MDF envelope has to be removed with unpack_mdf first.
bool parse_psb(const std::uint8_t* bytes, std::size_t size, PsbSink& sink,
               std::string* error = nullptr, std::uint16_t* version = nullptr);

bool is_mdf(const std::uint8_t* bytes, std::size_t size);
bool unpack_mdf(const std::uint8_t* bytes, std::size_t size,
                std::vector<std::uint8_t>& unpacked,
                std::string* error = nullptr);

} // namespace krkrvita
