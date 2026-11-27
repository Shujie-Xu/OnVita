#include "krkrvita/ajpm.hpp"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace krkrvita {
namespace {

constexpr std::size_t kHeaderSize = 168;
constexpr std::size_t kLuminanceQuantisationOffset = 0x28;
constexpr std::size_t kChrominanceQuantisationOffset = 0x68;
constexpr std::size_t kFrameHeaderSize = 16;
// A frame's alpha plane is one byte per pixel. Refuse a declared size that
// could not describe an image before allocating for it.
constexpr std::size_t kMaximumFramePixels = 8192u * 8192u;

// The JPEG standard's example Huffman tables (ITU-T T.81 Annex K). AJPM does
// not store Huffman tables, so the encoder must have used these; a frame that
// decodes cleanly with them, as every shipped frame does, confirms it.
constexpr std::array<std::uint8_t, 16> kDcLuminanceBits = {
    0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
constexpr std::array<std::uint8_t, 12> kDcLuminanceValues = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
constexpr std::array<std::uint8_t, 16> kDcChrominanceBits = {
    0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
constexpr std::array<std::uint8_t, 12> kDcChrominanceValues = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
constexpr std::array<std::uint8_t, 16> kAcLuminanceBits = {
    0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
constexpr std::array<std::uint8_t, 162> kAcLuminanceValues = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06,
    0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08,
    0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72,
    0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45,
    0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
    0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75,
    0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3,
    0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
    0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9,
    0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4,
    0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
constexpr std::array<std::uint8_t, 16> kAcChrominanceBits = {
    0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
constexpr std::array<std::uint8_t, 162> kAcChrominanceValues = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41,
    0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91,
    0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1,
    0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44,
    0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
    0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74,
    0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a,
    0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
    0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7,
    0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4,
    0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};

void fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
}

std::uint16_t read_le16(const std::uint8_t* bytes) {
    return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
}

std::uint32_t read_le32(const std::uint8_t* bytes) {
    return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
           (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

// Canonical Huffman decoding with a 9-bit first-level table; longer codes,
// rare in practice, fall back to a bit-by-bit walk.
class HuffmanTable {
public:
    template <std::size_t N>
    HuffmanTable(const std::array<std::uint8_t, 16>& bits,
                 const std::array<std::uint8_t, N>& values) {
        std::copy(values.begin(), values.end(), values_.begin());
        int code = 0, k = 0;
        for (int length = 1; length <= 16; ++length) {
            offset_[length] = k - code;
            for (int i = 0; i < bits[length - 1]; ++i, ++k, ++code) {
                if (length <= kLookupBits) {
                    const int shift = kLookupBits - length;
                    for (int fill = 0; fill < (1 << shift); ++fill)
                        lookup_[(code << shift) | fill] = static_cast<std::uint16_t>(
                            (length << 8) | values[k]);
                }
            }
            max_code_[length] = bits[length - 1] ? code - 1 : -1;
            code <<= 1;
        }
    }

    static constexpr int kLookupBits = 9;

    // `peek` holds the next 16 bits, most significant first; returns
    // (length << 8) | symbol, or 0 for a code the table does not contain.
    int decode(std::uint32_t peek) const {
        if (const int hit = lookup_[peek >> (16 - kLookupBits)]) return hit;
        for (int length = kLookupBits + 1; length <= 16; ++length) {
            const int code = static_cast<int>(peek >> (16 - length));
            if (code <= max_code_[length])
                return (length << 8) | values_[code + offset_[length]];
        }
        return 0;
    }

private:
    std::array<std::uint16_t, 1 << kLookupBits> lookup_{};
    std::array<int, 17> max_code_{};
    std::array<int, 17> offset_{};
    std::array<std::uint8_t, 162> values_{};
};

const HuffmanTable& dc_luminance() {
    static const HuffmanTable table(kDcLuminanceBits, kDcLuminanceValues);
    return table;
}
const HuffmanTable& dc_chrominance() {
    static const HuffmanTable table(kDcChrominanceBits, kDcChrominanceValues);
    return table;
}
const HuffmanTable& ac_luminance() {
    static const HuffmanTable table(kAcLuminanceBits, kAcLuminanceValues);
    return table;
}
const HuffmanTable& ac_chrominance() {
    static const HuffmanTable table(kAcChrominanceBits, kAcChrominanceValues);
    return table;
}

// Most significant bit first, with no byte stuffing. Past the end it reads
// zero bits, and overrun() reports that the stream was shorter than its data.
// The buffer is 32 bits wide because the Vita's CPU is.
class BitReader {
public:
    explicit BitReader(AjpmBytes bytes)
        : at_(bytes.data), end_(bytes.data + bytes.size),
          total_bits_(static_cast<std::uint64_t>(bytes.size) * 8) {}

    // At least 16 valid bits, for a Huffman code.
    std::uint32_t peek16() {
        if (count_ < 16) refill();
        return buffer_ >> 16;
    }
    // Consumes bits already peeked.
    void skip(int bits) {
        buffer_ <<= bits;
        count_ -= bits;
    }
    void drop(int bits) {
        if (count_ < bits) refill();
        skip(bits);
    }
    // The JPEG "receive and extend" of a `size`-bit signed magnitude.
    int receive(int size) {
        if (!size) return 0;
        if (count_ < size) refill();
        const int value = static_cast<int>(buffer_ >> (32 - size));
        skip(size);
        return value < (1 << (size - 1)) ? value - (1 << size) + 1 : value;
    }
    bool overrun() const { return loaded_bits_ - count_ > total_bits_; }

private:
    void refill() {
        while (count_ <= 24) {
            const std::uint32_t byte = at_ < end_ ? *at_++ : 0;
            buffer_ |= byte << (24 - count_);
            count_ += 8;
            loaded_bits_ += 8;
        }
    }

    const std::uint8_t* at_;
    const std::uint8_t* end_;
    std::uint64_t total_bits_;
    std::uint64_t loaded_bits_ = 0;
    std::uint32_t buffer_ = 0;
    int count_ = 0;
};

constexpr std::array<std::uint8_t, 64> kZigZag = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

// The n-point inverse DCT of the first n coefficients of an 8-point DCT, for
// n = 8, 4, 2, 1: an n x n block approximating the 8 x 8 one averaged down.
// Fixed point with 10 fractional bits.
struct IdctTables {
    std::array<std::array<std::array<std::int32_t, 8>, 8>, 4> basis{};
    IdctTables() {
        for (int shift = 0; shift < 4; ++shift) {
            const int n = 8 >> shift;
            for (int x = 0; x < n; ++x)
                for (int u = 0; u < n; ++u) {
                    const double c = u ? 1.0 : std::sqrt(0.5);
                    basis[shift][x][u] = static_cast<std::int32_t>(std::lround(
                        c * std::cos((2 * x + 1) * u * 3.14159265358979323846 / (2 * n)) * 1024));
                }
        }
    }
};

const IdctTables& idct_tables() {
    static const IdctTables tables;
    return tables;
}

// One block's coefficients, rows of 8 in natural order. A reduced decode
// keeps only the n x n low-frequency corner it transforms.
struct Block {
    std::array<std::int32_t, 64> coefficients{};
    bool ac = false; // an AC coefficient inside the corner is set
};

// Decodes one block; the DC value is relative to `predictor`, which it
// updates. Dequantised coefficients are clamped to the range of 8-bit JPEG
// so that corrupt data cannot overflow the transform.
bool decode_block(BitReader& reader, const HuffmanTable& dc,
                  const HuffmanTable& ac, const std::array<std::uint8_t, 64>& q,
                  int n, int& predictor, Block& block) {
    for (int v = 0; v < n; ++v)
        std::memset(&block.coefficients[v * 8], 0, n * sizeof(std::int32_t));
    block.ac = false;
    int symbol = dc.decode(reader.peek16());
    if (!symbol) return false;
    reader.skip(symbol >> 8);
    predictor += reader.receive(symbol & 15);
    block.coefficients[0] = std::clamp(predictor * q[0], -2048, 2047);
    for (int k = 1; k < 64;) {
        symbol = ac.decode(reader.peek16());
        if (!symbol) return false;
        reader.skip(symbol >> 8);
        const int run = (symbol >> 4) & 15, size = symbol & 15;
        if (!size) {
            if (run != 15) break;
            k += 16;
            continue;
        }
        k += run;
        if (k > 63) return false;
        const int at = kZigZag[k];
        if ((at & 7) < n && (at >> 3) < n) {
            block.coefficients[at] =
                std::clamp(reader.receive(size) * q[k], -2048, 2047);
            block.ac = true;
        } else {
            reader.drop(size);
        }
        ++k;
    }
    return !reader.overrun();
}

std::uint8_t sample(std::int32_t sum) {
    // The transform's 1/4 and its 2 + 10 fractional bits, then the level shift.
    return static_cast<std::uint8_t>(std::clamp(((sum + (1 << 13)) >> 14) + 128, 0, 255));
}

// The 4-point case of the transform below, factored into even and odd halves.
void idct4(std::int32_t f0, std::int32_t f1, std::int32_t f2, std::int32_t f3,
           std::int32_t* out, int step) {
    const std::int32_t even0 = 724 * (f0 + f2), even1 = 724 * (f0 - f2);
    const std::int32_t odd0 = 946 * f1 + 392 * f3, odd1 = 392 * f1 - 946 * f3;
    out[0] = even0 + odd0;
    out[step] = even1 + odd1;
    out[2 * step] = even1 - odd1;
    out[3 * step] = even0 - odd0;
}

// Writes the block's n x n samples into `out`.
void inverse_transform(const Block& block, unsigned shift, std::uint8_t* out,
                       int stride) {
    const int n = 8 >> shift;
    const std::int32_t* f = block.coefficients.data();
    if (!block.ac) {
        // (DC / 8) + 128, rounded.
        const int value = std::clamp(((f[0] + 4) >> 3) + 128, 0, 255);
        for (int y = 0; y < n; ++y) std::memset(out + y * stride, value, n);
        return;
    }
    // Rows: 8 x 2^10 x 2^11 fits 32 bits; keep 2 fractional bits.
    std::array<std::int32_t, 64> rows{};
    if (n == 4) {
        for (int v = 0; v < 4; ++v) {
            const std::int32_t* r = f + v * 8;
            idct4(r[0], r[1], r[2], r[3], &rows[v * 8], 1);
            for (int x = 0; x < 4; ++x) rows[v * 8 + x] >>= 8;
        }
        std::array<std::int32_t, 4> column{};
        for (int x = 0; x < 4; ++x) {
            idct4(rows[x], rows[8 + x], rows[16 + x], rows[24 + x], column.data(), 1);
            for (int y = 0; y < 4; ++y) out[y * stride + x] = sample(column[y]);
        }
        return;
    }
    const auto& basis = idct_tables().basis[shift];
    for (int v = 0; v < n; ++v)
        for (int x = 0; x < n; ++x) {
            std::int32_t sum = 0;
            for (int u = 0; u < n; ++u) sum += basis[x][u] * f[v * 8 + u];
            rows[v * 8 + x] = sum >> 8;
        }
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            std::int32_t sum = 0;
            for (int v = 0; v < n; ++v) sum += basis[y][v] * rows[v * 8 + x];
            out[y * stride + x] = sample(sum);
        }
}

// BT.601 full-range chroma contributions with 16 fractional bits, rounded.
// Because a sample's luma has no fraction, adding a rounded term to it gives
// exactly the rounded sum.
struct ColourTables {
    std::array<std::int16_t, 256> cr_r{}, cb_b{};
    std::array<std::int32_t, 256> cb_g{}, cr_g{};
    ColourTables() {
        for (int i = 0; i < 256; ++i) {
            const int c = i - 128;
            cr_r[i] = static_cast<std::int16_t>((91881 * c + 32768) >> 16);
            cb_b[i] = static_cast<std::int16_t>((116130 * c + 32768) >> 16);
            cb_g[i] = -22554 * c;
            cr_g[i] = -46802 * c + 32768;
        }
    }
};

const ColourTables& colour_tables() {
    static const ColourTables tables;
    return tables;
}

// One row of chroma, as the terms each colour channel adds to luma.
struct ChromaTerms {
    std::vector<std::int16_t> r, g, b;
};

void chroma_terms(const std::uint8_t* cb, const std::uint8_t* cr, int width,
                  ChromaTerms& terms) {
    const auto& tables = colour_tables();
    terms.r.resize(width);
    terms.g.resize(width);
    terms.b.resize(width);
    for (int x = 0; x < width; ++x) {
        terms.r[x] = tables.cr_r[cr[x]];
        terms.g[x] = static_cast<std::int16_t>((tables.cb_g[cb[x]] + tables.cr_g[cr[x]]) >> 16);
        terms.b[x] = tables.cb_b[cb[x]];
    }
}

std::uint8_t saturate(int value) {
    return static_cast<std::uint8_t>(std::clamp(value, 0, 255));
}

// Writes `width` premultiplied pixels (B, G, R, A). Each chroma term covers
// two pixels. Colour never exceeds its alpha: transform ringing past a
// shape's edge would otherwise add light.
void convert_row(const std::uint8_t* luma, const ChromaTerms& terms,
                 const std::uint8_t* alpha, int width, std::uint8_t* out) {
    int x = 0;
#if defined(__ARM_NEON)
    for (; x + 16 <= width; x += 16) {
        const uint8x16_t y = vld1q_u8(luma + x);
        const uint8x16_t a = vld1q_u8(alpha + x);
        const int16x8x2_t r = vzipq_s16(vld1q_s16(&terms.r[x / 2]), vld1q_s16(&terms.r[x / 2]));
        const int16x8x2_t g = vzipq_s16(vld1q_s16(&terms.g[x / 2]), vld1q_s16(&terms.g[x / 2]));
        const int16x8x2_t b = vzipq_s16(vld1q_s16(&terms.b[x / 2]), vld1q_s16(&terms.b[x / 2]));
        const int16x8_t low = vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(y)));
        const int16x8_t high = vreinterpretq_s16_u16(vmovl_u8(vget_high_u8(y)));
        uint8x16x4_t pixel;
        pixel.val[0] = vminq_u8(vcombine_u8(vqmovun_s16(vaddq_s16(low, b.val[0])),
                                            vqmovun_s16(vaddq_s16(high, b.val[1]))), a);
        pixel.val[1] = vminq_u8(vcombine_u8(vqmovun_s16(vaddq_s16(low, g.val[0])),
                                            vqmovun_s16(vaddq_s16(high, g.val[1]))), a);
        pixel.val[2] = vminq_u8(vcombine_u8(vqmovun_s16(vaddq_s16(low, r.val[0])),
                                            vqmovun_s16(vaddq_s16(high, r.val[1]))), a);
        pixel.val[3] = a;
        vst4q_u8(out + x * 4, pixel);
    }
#endif
    for (; x < width; ++x) {
        const int y = luma[x], c = x >> 1;
        std::uint8_t* p = out + x * 4;
        p[0] = std::min(saturate(y + terms.b[c]), alpha[x]);
        p[1] = std::min(saturate(y + terms.g[c]), alpha[x]);
        p[2] = std::min(saturate(y + terms.r[c]), alpha[x]);
        p[3] = alpha[x];
    }
}

// Averages 2^shift x 2^shift source alpha into one output row.
void reduce_alpha(const std::uint8_t* source, int source_width, unsigned shift,
                  std::uint8_t* out) {
    const int width = source_width >> shift;
    if (!shift) {
        std::memcpy(out, source, width);
        return;
    }
    int x = 0;
    if (shift == 1) {
        const std::uint8_t* next = source + source_width;
#if defined(__ARM_NEON)
        for (; x + 8 <= width; x += 8) {
            const uint16x8_t sum = vaddq_u16(vpaddlq_u8(vld1q_u8(source + 2 * x)),
                                             vpaddlq_u8(vld1q_u8(next + 2 * x)));
            vst1_u8(out + x, vrshrn_n_u16(sum, 2));
        }
#endif
        for (; x < width; ++x)
            out[x] = static_cast<std::uint8_t>(
                (source[2 * x] + source[2 * x + 1] + next[2 * x] + next[2 * x + 1] + 2) >> 2);
        return;
    }
    const int side = 1 << shift;
    for (; x < width; ++x) {
        int sum = 0;
        for (int dy = 0; dy < side; ++dy)
            for (int dx = 0; dx < side; ++dx)
                sum += source[dy * source_width + x * side + dx];
        out[x] = static_cast<std::uint8_t>((sum + side * side / 2) >> (2 * shift));
    }
}

} // namespace

std::optional<AjpmMovie> AjpmMovie::open(std::uint64_t size, const Reader& read,
                                         std::string* error) {
    std::array<std::uint8_t, kHeaderSize> header{};
    if (size < kHeaderSize || !read(0, header.data(), header.size())) {
        fail(error, "AJPM file is shorter than its header");
        return std::nullopt;
    }
    if (std::memcmp(header.data(), "AJPM", 4)) {
        fail(error, "not an AJPM file");
        return std::nullopt;
    }

    AjpmMovie movie;
    const auto declared_size = read_le32(&header[0x04]);
    const auto data_offset = read_le32(&header[0x0c]);
    const auto declared_frames = read_le32(&header[0x14]);
    movie.fps_ = read_le32(&header[0x1c]);
    movie.screen_width_ = read_le16(&header[0x20]);
    movie.screen_height_ = read_le16(&header[0x22]);

    if (declared_size != size) {
        fail(error, "AJPM header declares " + std::to_string(declared_size) +
                        " bytes but the file holds " + std::to_string(size));
        return std::nullopt;
    }
    if (data_offset != kHeaderSize) {
        fail(error, "AJPM frame data starts at " + std::to_string(data_offset) +
                        " rather than " + std::to_string(kHeaderSize));
        return std::nullopt;
    }
    if (!movie.fps_) {
        fail(error, "AJPM header declares no frame rate");
        return std::nullopt;
    }
    std::copy_n(&header[kLuminanceQuantisationOffset], 64,
                movie.luminance_quantisation_.begin());
    std::copy_n(&header[kChrominanceQuantisationOffset], 64,
                movie.chrominance_quantisation_.begin());

    std::uint64_t at = kHeaderSize;
    while (at + 8 <= size) {
        std::array<std::uint8_t, 8> chunk{};
        if (!read(at, chunk.data(), chunk.size()) || std::memcmp(chunk.data(), "FRAM", 4)) {
            fail(error, "unrecognized AJPM chunk at offset " + std::to_string(at));
            return std::nullopt;
        }
        const std::size_t body = read_le32(&chunk[4]);
        if (body < kFrameHeaderSize || at + 8 + body > size) {
            fail(error, "AJPM frame at offset " + std::to_string(at) +
                            " runs past the end of the file");
            return std::nullopt;
        }
        movie.frames_.push_back({at + 8, body});
        at += 8 + body;
    }
    if (at != size) {
        fail(error, "AJPM frame chunks leave " + std::to_string(size - at) +
                        " trailing bytes");
        return std::nullopt;
    }
    if (movie.frames_.size() != declared_frames) {
        fail(error, "AJPM header declares " + std::to_string(declared_frames) +
                        " frames but the file holds " +
                        std::to_string(movie.frames_.size()));
        return std::nullopt;
    }
    return movie;
}

std::optional<AjpmMovie> AjpmMovie::open(AjpmBytes bytes, std::string* error) {
    return open(bytes.size, [bytes](std::uint64_t offset, std::uint8_t* out, std::size_t size) {
        if (offset > bytes.size || size > bytes.size - offset) return false;
        std::memcpy(out, bytes.data + offset, size);
        return true;
    }, error);
}

std::optional<AjpmFrame> AjpmMovie::parse_frame(AjpmBytes body, std::string* error) {
    if (body.size < kFrameHeaderSize) {
        fail(error, "AJPM frame is shorter than its header");
        return std::nullopt;
    }
    AjpmFrame frame;
    frame.index = read_le32(body.data + 0x00);
    frame.left = static_cast<std::int16_t>(read_le16(body.data + 0x04));
    frame.top = static_cast<std::int16_t>(read_le16(body.data + 0x06));
    frame.width = read_le16(body.data + 0x08);
    frame.height = read_le16(body.data + 0x0a);
    const std::size_t alpha_compressed = read_le32(body.data + 0x0c);

    if (!frame.width || !frame.height || frame.width % 16 || frame.height % 16) {
        fail(error, "AJPM frame is not made of whole macroblocks");
        return std::nullopt;
    }
    if (static_cast<std::size_t>(frame.width) * frame.height > kMaximumFramePixels) {
        fail(error, "AJPM frame is implausibly large");
        return std::nullopt;
    }
    if (alpha_compressed >= body.size - kFrameHeaderSize) {
        fail(error, "AJPM frame carries no colour plane");
        return std::nullopt;
    }
    frame.alpha = {body.data + kFrameHeaderSize, alpha_compressed};
    frame.colour = {body.data + kFrameHeaderSize + alpha_compressed,
                    body.size - kFrameHeaderSize - alpha_compressed};
    return frame;
}

bool inflate_alpha(const AjpmFrame& frame, std::vector<std::uint8_t>& alpha,
                   std::string* error) {
    const std::size_t pixels = static_cast<std::size_t>(frame.width) * frame.height;
    alpha.resize(pixels);
    uLongf produced = static_cast<uLongf>(pixels);
    if (::uncompress(alpha.data(), &produced, frame.alpha.data,
                     static_cast<uLong>(frame.alpha.size)) != Z_OK ||
        produced != pixels) {
        fail(error, "AJPM alpha plane does not inflate to " +
                        std::to_string(pixels) + " bytes");
        return false;
    }
    return true;
}

bool decode_frame(const AjpmMovie& movie, const AjpmFrame& frame, unsigned shift,
                  std::uint8_t* pixels, std::ptrdiff_t pitch, std::string* error) {
    if (shift > 3) {
        fail(error, "AJPM decode scale is out of range");
        return false;
    }
    const int n = 8 >> shift;          // samples per block side
    const int mcu = 2 * n;             // output pixels per macroblock side
    const int columns = frame.width / 16, rows = frame.height / 16;
    const int out_width = frame.width >> shift, chroma_width = out_width / 2;
    // One macroblock row of luma and chroma at the output scale.
    thread_local std::vector<std::uint8_t> luma, cb, cr;
    thread_local ChromaTerms terms;
    luma.resize(static_cast<std::size_t>(out_width) * mcu);
    cb.resize(static_cast<std::size_t>(chroma_width) * n);
    cr.resize(cb.size());

    // The alpha plane at the output scale. Inflating it is a large part of a
    // frame's cost, and many movies repeat one plane in every frame, so a
    // plane whose compressed bytes match the previous frame's is reused.
    thread_local std::vector<std::uint8_t> opacity, opacity_key, source;
    thread_local unsigned opacity_shift = 0;
    const bool reuse = opacity_shift == shift &&
        opacity.size() == static_cast<std::size_t>(out_width) * (frame.height >> shift) &&
        opacity_key.size() == frame.alpha.size &&
        std::equal(opacity_key.begin(), opacity_key.end(), frame.alpha.data);
    z_stream inflater{};
    struct End {
        z_stream* stream = nullptr;
        ~End() { if (stream) inflateEnd(stream); }
    } end;
    if (!reuse) {
        opacity_key.clear();
        opacity.resize(static_cast<std::size_t>(out_width) * (frame.height >> shift));
        source.resize(static_cast<std::size_t>(frame.width) * 16);
        if (inflateInit(&inflater) != Z_OK) {
            fail(error, "AJPM alpha inflater cannot start");
            return false;
        }
        end.stream = &inflater;
        inflater.next_in = const_cast<Bytef*>(frame.alpha.data);
        inflater.avail_in = static_cast<uInt>(frame.alpha.size);
    }

    BitReader reader(frame.colour);
    const auto& qy = movie.luminance_quantisation();
    const auto& qc = movie.chrominance_quantisation();
    int luma_predictor = 0, chroma_predictor = 0;
    Block block;
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            bool ok = decode_block(reader, dc_chrominance(), ac_chrominance(), qc, n,
                                   chroma_predictor, block);
            if (ok) inverse_transform(block, shift, &cb[column * n], chroma_width);
            ok = ok && decode_block(reader, dc_chrominance(), ac_chrominance(), qc, n,
                                    chroma_predictor, block);
            if (ok) inverse_transform(block, shift, &cr[column * n], chroma_width);
            for (int k = 0; ok && k < 4; ++k) {
                ok = decode_block(reader, dc_luminance(), ac_luminance(), qy, n,
                                  luma_predictor, block);
                if (ok)
                    inverse_transform(block, shift,
                                      &luma[(k >> 1) * n * out_width + column * mcu + (k & 1) * n],
                                      out_width);
            }
            if (!ok) {
                fail(error, "AJPM colour plane is corrupt");
                return false;
            }
        }
        std::uint8_t* row_opacity = &opacity[static_cast<std::size_t>(row) * mcu * out_width];
        if (!reuse) {
            inflater.next_out = source.data();
            inflater.avail_out = static_cast<uInt>(source.size());
            const int status = inflate(&inflater, Z_SYNC_FLUSH);
            if (inflater.avail_out || (status != Z_OK && status != Z_STREAM_END) ||
                (status == Z_STREAM_END) != (row == rows - 1)) {
                fail(error, "AJPM alpha plane does not inflate to the frame's size");
                return false;
            }
            for (int y = 0; y < mcu; ++y)
                reduce_alpha(&source[(y << shift) * frame.width], frame.width, shift,
                             row_opacity + y * out_width);
        }
        for (int y = 0; y < mcu; ++y) {
            if (!(y & 1))
                chroma_terms(&cb[(y >> 1) * chroma_width], &cr[(y >> 1) * chroma_width],
                             chroma_width, terms);
            convert_row(&luma[y * out_width], terms, row_opacity + y * out_width, out_width,
                        pixels + (static_cast<std::ptrdiff_t>(row) * mcu + y) * pitch);
        }
    }
    if (!reuse) {
        opacity_key.assign(frame.alpha.data, frame.alpha.data + frame.alpha.size);
        opacity_shift = shift;
    }
    return true;
}

} // namespace krkrvita
