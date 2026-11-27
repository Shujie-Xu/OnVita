// AJPM is the container the AlphaMovie.dll Kirikiri plug-in plays: video with
// a per-pixel alpha plane, used for effects that have to sit over the scene.
// Nothing documents it, so include/krkrvita/ajpm.hpp records a layout read out
// of shipped files and this test is what keeps that reading honest.
//
// Synthetic fixtures pin the structural contract and the fail-closed paths.
// An explicitly configured external corpus can also walk shipped frames, which
// proves that the layout is right rather than merely self-consistent.

#include "krkrvita/ajpm.hpp"
#include "krkrvita/phase1_filter.hpp"
#include "krkrvita/xp3_archive.hpp"
#include "krkrvita/xp3_filter_vm.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace krkrvita;

int failures = 0;

void require(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

void write_le16(std::vector<std::uint8_t>& bytes, std::size_t at,
                std::uint16_t value) {
    bytes[at] = static_cast<std::uint8_t>(value);
    bytes[at + 1] = static_cast<std::uint8_t>(value >> 8);
}

void write_le32(std::vector<std::uint8_t>& bytes, std::size_t at,
                std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i)
        bytes[at + i] = static_cast<std::uint8_t>(value >> (i * 8));
}

std::vector<std::uint8_t> deflate_bytes(const std::vector<std::uint8_t>& input) {
    uLongf bound = ::compressBound(static_cast<uLong>(input.size()));
    std::vector<std::uint8_t> out(bound);
    if (::compress(out.data(), &bound, input.data(),
                   static_cast<uLong>(input.size())) != Z_OK) {
        throw std::runtime_error("test fixture could not deflate");
    }
    out.resize(bound);
    return out;
}

struct FrameSpec {
    std::uint16_t width;
    std::uint16_t height;
    std::vector<std::uint8_t> alpha;
    std::vector<std::uint8_t> entropy;
    std::int16_t left = 0;
    std::int16_t top = 0;
};

// Build a well-formed AJPM file so the parser is exercised without needing an
// installed game. Both quantisation tables are `quantiser` throughout.
std::vector<std::uint8_t> build_ajpm(const std::vector<FrameSpec>& frames,
                                     std::uint32_t fps = 30,
                                     std::uint8_t quantiser = 8) {
    std::vector<std::uint8_t> bytes(168, 0);
    bytes[0] = 'A'; bytes[1] = 'J'; bytes[2] = 'P'; bytes[3] = 'M';
    write_le32(bytes, 0x0c, 168);
    write_le32(bytes, 0x14, static_cast<std::uint32_t>(frames.size()));
    write_le32(bytes, 0x18, 1);
    write_le32(bytes, 0x1c, fps);
    write_le16(bytes, 0x20, 1280);
    write_le16(bytes, 0x22, 720);
    write_le32(bytes, 0x24, 2);
    for (std::size_t i = 0; i < 128; ++i) bytes[0x28 + i] = quantiser;

    std::uint32_t index = 0;
    for (const auto& frame : frames) {
        const auto compressed = deflate_bytes(frame.alpha);
        std::vector<std::uint8_t> body(16, 0);
        write_le32(body, 0x00, index++);
        write_le16(body, 0x04, static_cast<std::uint16_t>(frame.left));
        write_le16(body, 0x06, static_cast<std::uint16_t>(frame.top));
        write_le16(body, 0x08, frame.width);
        write_le16(body, 0x0a, frame.height);
        write_le32(body, 0x0c, static_cast<std::uint32_t>(compressed.size()));
        body.insert(body.end(), compressed.begin(), compressed.end());
        body.insert(body.end(), frame.entropy.begin(), frame.entropy.end());

        const auto at = bytes.size();
        bytes.resize(at + 8);
        bytes[at] = 'F'; bytes[at + 1] = 'R'; bytes[at + 2] = 'A';
        bytes[at + 3] = 'M';
        write_le32(bytes, at + 4, static_cast<std::uint32_t>(body.size()));
        bytes.insert(bytes.end(), body.begin(), body.end());
    }
    write_le32(bytes, 0x04, static_cast<std::uint32_t>(bytes.size()));
    return bytes;
}

AjpmBytes view(const std::vector<std::uint8_t>& bytes) {
    return {bytes.data(), bytes.size()};
}

FrameSpec simple_frame(std::uint16_t width, std::uint16_t height,
                       std::vector<std::uint8_t> entropy) {
    FrameSpec frame{width, height, {}, std::move(entropy)};
    frame.alpha.resize(static_cast<std::size_t>(width) * height);
    for (std::size_t i = 0; i < frame.alpha.size(); ++i)
        frame.alpha[i] = static_cast<std::uint8_t>(i * 7);
    return frame;
}

std::optional<AjpmFrame> frame_at(const AjpmMovie& movie,
                                  const std::vector<std::uint8_t>& file,
                                  std::size_t index, std::string* error) {
    const AjpmBytes body{file.data() + movie.frame_offset(index),
                         movie.frame_size(index)};
    return AjpmMovie::parse_frame(body, error);
}

void test_header_and_frames() {
    auto second_spec = simple_frame(32, 16, {4, 5, 6, 7});
    second_spec.left = -8;
    second_spec.top = 24;
    const auto bytes = build_ajpm({simple_frame(16, 16, {1, 2, 3}),
                                   second_spec}, 24);
    std::string error;
    const auto movie = AjpmMovie::open(view(bytes), &error);
    require(movie.has_value(), "well-formed AJPM opens: " + error);
    if (!movie) return;
    require(movie->frame_count() == 2, "both frames are found");
    require(movie->frames_per_second() == 24, "the declared frame rate is read");
    require(movie->screen_width() == 1280 && movie->screen_height() == 720,
            "the movie's screen size is read");

    const auto first = frame_at(*movie, bytes, 0, &error);
    require(first.has_value(), "the first frame parses: " + error);
    if (!first) return;
    require(first->index == 0, "the frame carries its own index");
    require(first->width == 16 && first->height == 16, "frame size is read");
    require(first->colour.size == 3 && first->colour.data[0] == 1,
            "the colour plane starts right after the alpha stream");
    std::vector<std::uint8_t> alpha;
    require(inflate_alpha(*first, alpha, &error), "the alpha plane inflates: " + error);
    require(alpha.size() == 16u * 16 && alpha[3] == 21,
            "alpha bytes survive the round trip");

    const auto second = frame_at(*movie, bytes, 1, &error);
    require(second.has_value(), "the second frame parses: " + error);
    if (second) {
        require(second->index == 1, "frame indices advance");
        require(second->left == -8 && second->top == 24,
                "the frame's place on the screen is signed");
    }

    // Opening through a reader finds the same frames as opening the bytes.
    const auto read = AjpmMovie::open(
        bytes.size(),
        [&](std::uint64_t offset, std::uint8_t* out, std::size_t size) {
            if (offset + size > bytes.size()) return false;
            std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(offset), size, out);
            return true;
        },
        &error);
    require(read.has_value() && read->frame_count() == 2 &&
                read->frame_offset(1) == movie->frame_offset(1) &&
                read->frame_size(1) == movie->frame_size(1),
            "a reader sees the same frames: " + error);
}

// One 16x16 macroblock whose blocks carry only DC terms, with both tables'
// DC quantiser at 8, coded with the Annex K tables in AJPM's block order:
//   Cb  DC category 5, +16 (11110 10000), AC end of block (00)
//   Cr  DC difference 0 (00) from Cb's predictor, AC end of block (00)
//   Y   four times DC difference 0 (00), AC end of block (1010)
// Cb = Cr = 128 + 16 * 8 / 8 = 144 and Y = 128 everywhere, so the pixel is
// R 150, G 111, B 156. A Cr predicted from zero rather than from Cb, or luma
// read before chroma, gives other colours.
const std::vector<std::uint8_t> kFlatMacroblock = {0xf4, 0x00, 0x28, 0xa2, 0x8a};

void test_dc_only_decode() {
    FrameSpec spec{16, 16, std::vector<std::uint8_t>(256, 255), kFlatMacroblock};
    const auto bytes = build_ajpm({spec});
    std::string error;
    const auto movie = AjpmMovie::open(view(bytes), &error);
    require(movie.has_value(), "fixture opens: " + error);
    if (!movie) return;
    const auto frame = frame_at(*movie, bytes, 0, &error);
    require(frame.has_value(), "fixture frame parses: " + error);
    if (!frame) return;

    const auto near = [](int value, int expected) {
        return value >= expected - 1 && value <= expected + 1;
    };
    for (unsigned shift = 0; shift <= 3; ++shift) {
        const int side = 16 >> shift;
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(side) * side * 4, 0);
        require(decode_frame(*movie, *frame, shift, pixels.data(), side * 4, &error),
                "the macroblock decodes at shift " + std::to_string(shift) + ": " + error);
        bool flat = true;
        for (std::size_t i = 0; i < pixels.size(); i += 4)
            flat = flat && near(pixels[i], 156) && near(pixels[i + 1], 111) &&
                   near(pixels[i + 2], 150) && pixels[i + 3] == 255;
        require(flat, "every pixel is B 156, G 111, R 150, A 255 at shift " +
                          std::to_string(shift));
    }

    // Colour is premultiplied, so no channel may exceed the pixel's alpha.
    spec.alpha.assign(256, 100);
    const auto faint = build_ajpm({spec});
    const auto faint_movie = AjpmMovie::open(view(faint), &error);
    const auto faint_frame =
        faint_movie ? frame_at(*faint_movie, faint, 0, &error) : std::nullopt;
    require(faint_frame.has_value(), "the faint fixture parses: " + error);
    if (!faint_frame) return;
    std::vector<std::uint8_t> pixels(16 * 16 * 4, 0);
    require(decode_frame(*faint_movie, *faint_frame, 0, pixels.data(), 16 * 4, &error),
            "the faint macroblock decodes: " + error);
    require(std::all_of(pixels.begin(), pixels.end(),
                        [](std::uint8_t value) { return value == 100; }),
            "colour is clamped to a lower alpha");

    // Entropy data that ends inside the macroblock is refused.
    spec.entropy.resize(2);
    const auto cut = build_ajpm({spec});
    const auto cut_movie = AjpmMovie::open(view(cut), &error);
    const auto cut_frame = cut_movie ? frame_at(*cut_movie, cut, 0, &error) : std::nullopt;
    require(cut_frame.has_value(), "the truncated fixture parses: " + error);
    if (cut_frame)
        require(!decode_frame(*cut_movie, *cut_frame, 0, pixels.data(), 16 * 4, &error),
                "a colour plane that ends early is refused");
}

void test_malformed_files_fail_closed() {
    std::string error;
    const auto good = build_ajpm({simple_frame(16, 16, {1, 2, 3})});

    auto wrong_magic = good;
    wrong_magic[1] = 'X';
    require(!AjpmMovie::open(view(wrong_magic), &error).has_value(),
            "a file without the AJPM magic is refused");

    auto short_file = good;
    short_file.resize(64);
    require(!AjpmMovie::open(view(short_file), &error).has_value(),
            "a file shorter than the header is refused");

    auto wrong_size = good;
    write_le32(wrong_size, 0x04, static_cast<std::uint32_t>(good.size() + 1));
    require(!AjpmMovie::open(view(wrong_size), &error).has_value(),
            "a declared size that disagrees with the file is refused");

    auto wrong_count = good;
    write_le32(wrong_count, 0x14, 5);
    require(!AjpmMovie::open(view(wrong_count), &error).has_value(),
            "a declared frame count that disagrees with the file is refused");

    auto no_fps = good;
    write_le32(no_fps, 0x1c, 0);
    require(!AjpmMovie::open(view(no_fps), &error).has_value(),
            "a file with no frame rate is refused");

    auto truncated = good;
    truncated.resize(truncated.size() - 4);
    write_le32(truncated, 0x04, static_cast<std::uint32_t>(truncated.size()));
    require(!AjpmMovie::open(view(truncated), &error).has_value(),
            "a frame that runs past the end of the file is refused");

    auto bad_chunk = good;
    bad_chunk[168] = 'X';
    require(!AjpmMovie::open(view(bad_chunk), &error).has_value(),
            "an unrecognized chunk tag is refused");

    // A frame whose alpha plane does not inflate to width * height is a
    // misread layout, not a decodable frame.
    auto wrong_alpha = good;
    write_le16(wrong_alpha, 168 + 8 + 0x08, 64); // claim a wider frame
    const auto movie = AjpmMovie::open(view(wrong_alpha), &error);
    require(movie.has_value(), "the container still parses");
    if (!movie) return;
    const auto frame = frame_at(*movie, wrong_alpha, 0, &error);
    std::vector<std::uint8_t> alpha;
    require(!frame || !inflate_alpha(*frame, alpha, &error),
            "an alpha plane of the wrong size is refused");

    auto odd_size = good;
    write_le16(odd_size, 168 + 8 + 0x0a, 8);
    const auto odd = AjpmMovie::open(view(odd_size), &error);
    require(odd && !frame_at(*odd, odd_size, 0, &error),
            "a frame that is not whole macroblocks is refused");
}

// Everything above proves the decoder is self-consistent; an optional external
// corpus proves the layout matches what AlphaMovie.dll actually wrote.
void test_external_corpus() {
    const char* corpus = std::getenv("KRKRVITA_TEST_AJPM_GAME_DIR");
    if (!corpus || !*corpus) {
        std::cout << "external corpus not configured; structural checks only\n";
        return;
    }
    const std::string game = corpus;
    require(std::filesystem::is_directory(game),
            "external AJPM corpus directory is missing");
    std::string error;
    const auto phase1 = infer_phase1_filter(game, &error);
    require(phase1.has_value(), "the game's extraction filter is recovered: " +
                                    error);
    if (!phase1) return;

    Xp3FilterVm filter;
    require(filter.load(phase1->script, &error),
            "the recovered filter script loads: " + error);

    auto archive = Xp3Archive::open(game + "/data.xp3", &error);
    require(archive.has_value(), "the archive opens: " + error);
    if (!archive) return;

    // Decoding every frame in the set takes minutes, which is too slow for a
    // test that runs on every build. Cover every movie's opening frames by
    // default -- enough to catch a layout error anywhere in the corpus -- and
    // walk all of them on request.
    const bool exhaustive = std::getenv("KRKRVITA_AJPM_EXHAUSTIVE") != nullptr;
    constexpr std::size_t kFramesPerMovie = 6;

    std::size_t movies = 0;
    std::size_t frames = 0;
    for (const auto& entry : archive->entries()) {
        const auto& name = entry.name;
        if (name.size() < 4 ||
            name.compare(name.size() - 4, 4, ".amv") != 0) continue;
        const auto bytes = archive->read(entry, 256u * 1024u * 1024u, &filter,
                                         &error);
        require(bytes.has_value(), name + " extracts: " + error);
        if (!bytes) continue;

        const auto movie = AjpmMovie::open(view(*bytes), &error);
        require(movie.has_value(), name + " parses as AJPM: " + error);
        if (!movie) continue;
        ++movies;
        const auto limit = exhaustive
            ? movie->frame_count()
            : std::min<std::size_t>(movie->frame_count(), kFramesPerMovie);
        std::vector<std::uint8_t> pixels;
        for (std::size_t index = 0; index < limit; ++index) {
            const auto frame = frame_at(*movie, *bytes, index, &error);
            require(frame.has_value(), name + " frame " +
                                           std::to_string(index) + ": " + error);
            if (!frame) break;
            require(frame->index == index, name + " frame indices are ordered");
            // A reduced decode still reads every entropy-coded symbol, so it
            // proves the colour plane's layout as well as a full one.
            const int width = frame->width >> 3, height = frame->height >> 3;
            pixels.resize(static_cast<std::size_t>(width) * height * 4);
            require(decode_frame(*movie, *frame, 3, pixels.data(), width * 4, &error),
                    name + " frame " + std::to_string(index) + " decodes: " + error);
            ++frames;
        }
    }
    require(movies > 0, "the archive holds AJPM movies");
    std::cout << "installed corpus: " << movies << " movies, " << frames
              << " frames decoded" << (exhaustive ? " (exhaustive)" : "") << '\n';
}

} // namespace

int main() {
    try {
        test_header_and_frames();
        test_dc_only_decode();
        test_malformed_files_fail_closed();
        test_external_corpus();
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: unexpected exception: " << exception.what() << '\n';
        ++failures;
    }
    if (failures) {
        std::cerr << failures << " AJPM check(s) failed\n";
        return 1;
    }
    std::cout << "AJPM checks passed\n";
    return 0;
}
