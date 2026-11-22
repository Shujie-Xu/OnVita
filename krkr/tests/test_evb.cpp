#include "krkrvita/evb_archive.hpp"
#include "krkrvita/evb_overlay.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string_view>

namespace {

namespace evb = krkrvita::evb;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void patch32(Bytes& data, size_t at, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) data.at(at + i) = value >> (8 * i);
}

void u32(Bytes& data, uint32_t value) {
    data.resize(data.size() + 4);
    patch32(data, data.size() - 4, value);
}

void zeros(Bytes& data, size_t size) { data.resize(data.size() + size); }

void append(Bytes& data, const Bytes& bytes) {
    data.insert(data.end(), bytes.begin(), bytes.end());
}

void node(Bytes& tree, std::u16string_view name, uint8_t type, uint32_t children,
          bool inline_layout, uint32_t plain_size = 0, const Bytes& stored = {}) {
    const auto begin = tree.size();
    u32(tree, 0);
    u32(tree, type == 2 ? 2 : 1);
    u32(tree, type == 2 ? 2 : 1);
    u32(tree, children);
    for (const auto ch : name) {
        tree.push_back(ch & 255);
        tree.push_back(ch >> 8);
    }
    zeros(tree, 2);
    tree.push_back(type);
    if (type == 3) {
        zeros(tree, inline_layout ? 29 : 25);
    } else {
        zeros(tree, 2);
        u32(tree, plain_size);
        zeros(tree, inline_layout ? 35 : 43);
        u32(tree, stored.size());
        if (inline_layout) zeros(tree, 4);
    }
    if (inline_layout) {
        patch32(tree, begin, tree.size() - begin - 4);
        append(tree, stored);
    }
}

Bytes repeated_block(uint8_t value, unsigned size) {
    Bytes block{value};
    unsigned remaining = 0;
    size_t tag = 0;
    auto bit = [&](bool flag) {
        if (!remaining) {
            tag = block.size();
            block.push_back(0);
            remaining = 8;
        }
        if (flag) block[tag] |= 1 << (remaining - 1);
        --remaining;
    };
    auto gamma = [&](unsigned n) {
        unsigned mask = 1;
        while (mask <= n / 2) mask *= 2;
        for (mask /= 2; mask; mask /= 2) {
            bit((n & mask) != 0);
            bit(mask != 1);
        }
    };
    bit(1);
    bit(0);
    gamma(3);
    block.push_back(1);
    gamma(size - 3);
    bit(1);
    bit(1);
    bit(0);
    block.push_back(0);
    return block;
}

constexpr unsigned block_size = 65536;
constexpr unsigned block_count = 81;
constexpr uint32_t large_size = block_size * block_count;
constexpr std::u16string_view nested = u"Scenario/翻訳-\U0001F319.ks";
const Bytes text{'t', 'r', 'a', 'n', 's', 'l', 'a', 't', 'e', 'd'};

Bytes compressed_file() {
    Bytes result;
    u32(result, 12 * block_count);
    u32(result, 0);
    Bytes chunks;
    for (unsigned i = 0; i < block_count; ++i) {
        const auto block = repeated_block(i + 1, block_size);
        u32(result, block.size());
        append(chunks, block);
        if (i + 1 != block_count) {
            u32(result, 12 * block_count + chunks.size());
            u32(result, 0);
        }
    }
    append(result, chunks);
    return result;
}

Bytes container(bool embedded, bool legacy, const Bytes& packed) {
    Bytes tree{'E', 'V', 'B', 0};
    u32(tree, 64);
    u32(tree, 0x8b7b75a2);
    u32(tree, 0x40e6a19b);
    zeros(tree, 48);
    u32(tree, legacy ? 15 : 0);
    zeros(tree, 8);
    tree.push_back(2);
    zeros(tree, legacy ? 6 : 2);
    node(tree, u"%DEFAULT FOLDER%", 3, 3, legacy);
    node(tree, u"Scenario", 3, 1, legacy);
    node(tree, nested.substr(9), 2, 0, legacy, text.size(), text);
    node(tree, u"empty.txt", 2, 0, legacy);
    node(tree, u"large.bin", 2, 0, legacy, large_size, packed);
    node(tree, u"%WINDOWS FOLDER%", 3, 1, legacy);
    node(tree, u"other.txt", 2, 0, legacy, text.size(), text);
    if (!legacy) {
        zeros(tree, 4);
        patch32(tree, 64, tree.size() - 68);
        append(tree, text);
        append(tree, packed);
        append(tree, text);
    }
    if (!embedded) return tree;

    constexpr uint32_t raw = 0x200;
    Bytes exe(raw, 0);
    exe[0] = 'M';
    exe[1] = 'Z';
    patch32(exe, 60, 0x80);
    exe[0x80] = 'P';
    exe[0x81] = 'E';
    exe[0x86] = 2;
    exe[0x94] = 0xe0;
    constexpr size_t section = 0x80 + 24 + 0xe0;
    std::copy_n(".enigma1", 8, exe.begin() + section);
    std::copy_n(".enigma2", 8, exe.begin() + section + 40);
    patch32(exe, section + 16, tree.size() + 0xa0);
    patch32(exe, section + 20, raw);
    zeros(exe, 0xa0);
    append(exe, tree);
    return exe;
}

void write_file(const fs::path& path, const Bytes& fixture) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(fixture.data()), fixture.size());
    check(bool(file), "cannot write EVB fixture");
}

template<class Callback>
void malformed(Callback callback) {
    try {
        callback();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("invalid EVB input was accepted");
}

struct TestDirectory {
    const fs::path path = fs::temp_directory_path() /
        ("krkrvita-evb-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TestDirectory() { check(fs::create_directory(path), "cannot create EVB fixture directory"); }
    ~TestDirectory() { std::error_code ignored; fs::remove_all(path, ignored); }
};

void test_patch_root() {
    TestDirectory temp;
    const auto file = temp.path / "patch.pck";
    Bytes tree{'E', 'V', 'B', 0};
    u32(tree, 64);
    zeros(tree, 56);
    u32(tree, 0);
    zeros(tree, 8);
    tree.push_back(1);
    zeros(tree, 2);
    node(tree, u"%DEFAULT FOLDER%", 3, 3, false);
    node(tree, u"KrkrPatch.dll", 2, 0, false);
    node(tree, u"scenario", 3, 1, false);
    node(tree, u"intro.ks", 2, 0, false);
    node(tree, u"Project", 3, 3, false);
    node(tree, u"New.KS", 2, 0, false);
    node(tree, u"INTRO.KS", 2, 0, false, 1, Bytes{'p'});
    node(tree, u"system", 3, 2, false);
    node(tree, u"intro.ks", 2, 0, false);
    node(tree, u"title.tlg", 2, 0, false);
    zeros(tree, 4);
    patch32(tree, 64, tree.size() - 68);
    tree.push_back('p');
    write_file(file, tree);

    auto index = evb::index(file.string());
    std::map<std::u16string, evb::Entry, std::less<>> entries;
    for (auto& entry : index.entries) {
        check(entry.game_relative, "patch fixture outside game root");
        auto key = std::move(entry.path);
        evb::fold_path(key);
        entries.emplace(std::move(key), std::move(entry));
    }
    evb::OverlayPaths paths(u"file://./game/");
    auto find = [&](std::u16string_view name) { return paths.find(entries, name, u'>'); };
    paths.detect_patch_root(entries);
    check(find(u"file://./game/new.ks") == u"project/new.ks", "EVB-only patch not resolved");
    const auto override = find(u"file://./game/scn.xp3>scenario/Intro.KS");
    check(override == u"project/intro.ks", "patch basename did not shadow subfolder XP3 entry");
    check(find(u"file://./game/data.xp3>system/intro.ks") == override,
          "nested Project file took precedence over the patch basename");
    evb::Stream stream(file.string(), entries.find(override)->second);
    char value = 0;
    check(stream.read(0, &value, 1) == 1 && value == 'p', "wrong patch payload");
    check(find(u"file://./game/data.xp3>system/title.tlg").empty(),
          "ordinary request incorrectly used the full path under Project");
    check(find(u"psb://system.pimg/title.tlg") == u"project/system/title.tlg",
          "PIMG resource did not retain its resource folder");
    check(find(u"file://./game/krkrpatch.dll") == u"krkrpatch.dll", "lost default EVB root");
    check(find(u"evb://./project/system/intro.ks").empty(), "resolved EVB path was redirected");

    for (auto directory : {u"file://./game/scenario/", u"file://./game/scn.xp3>scenario/"}) {
        std::vector<std::u16string_view> names;
        paths.list_project(entries, directory, u'>', [&](auto leaf) { names.push_back(leaf); });
        check(std::find(names.begin(), names.end(), u"new.ks") != names.end(),
              "EVB-only patch not listed on auto path");
        check(std::find(names.begin(), names.end(), u"title.tlg") == names.end(),
              "PIMG file incorrectly listed on ordinary auto path");
    }

    entries.erase(u"krkrpatch.dll");
    paths.detect_patch_root(entries);
    check(find(u"file://./game/new.ks").empty(), "plain Project folder activated patch lookup");
    check(find(u"file://./game/scn.xp3>scenario/intro.ks") == u"scenario/intro.ks",
          "plain EVB overlay did not retain exact-path lookup");
}

void test_reader() {
    TestDirectory temp;
    const auto file = temp.path / "game.pck";
    const auto name = file.string();
    const auto compressed = compressed_file();
    for (const auto format : {evb::Layout::package, evb::Layout::embedded, evb::Layout::legacy}) {
        auto data = container(format != evb::Layout::package, format == evb::Layout::legacy, compressed);
        write_file(file, data);
        const auto index = evb::index(name);
        const auto& entries = index.entries;
        check(index.layout == format && entries.size() == 4, "incorrect EVB layout or file count");
        check(index.build_date == 0x40e6a19b8b7b75a2ULL, "incorrect EVB build date");
        check(entries[0].path == nested && entries[0].game_relative && !entries[0].compressed(),
              "incorrect nested UTF-16 name or stored flag");
        check(entries[1].path == u"empty.txt" && entries[1].size == 0, "incorrect empty entry");
        check(entries[2].path == u"large.bin" && entries[2].size == large_size &&
              entries[2].stored_size == compressed.size() && entries[2].compressed(),
              "incorrect compressed entry");
        check(entries[3].path == u"%WINDOWS FOLDER%/other.txt" && !entries[3].game_relative,
              "lost non-game root");
        {
            evb::Stream stored(name, entries[0]);
            Bytes bytes(text.size(), 0);
            check(stored.read(3, bytes.data(), bytes.size()) == text.size() - 3 &&
                  std::equal(text.begin() + 3, text.end(), bytes.begin()), "incorrect stored read");
            check(stored.read(text.size(), bytes.data(), 1) == 0, "incorrect stored EOF");
        }
        {
            evb::Stream stream(name, entries[2]);
            std::array<uint8_t, 4093> bytes;
            auto verify = [&](uint32_t at) {
                const auto got = stream.read(at, bytes.data(), bytes.size());
                check(got == std::min<size_t>(bytes.size(), large_size - at), "incorrect compressed read size");
                for (size_t i = 0; i < got; ++i)
                    check(bytes[i] == (at + i) / block_size + 1, "incorrect decompressed bytes");
            };
            verify(large_size - 118);
            for (uint32_t at = 0; at < large_size; at += bytes.size()) verify(at);
            verify(large_size);
        }
        data.pop_back();
        write_file(file, data);
        malformed([&] { evb::index(name); });
    }

    auto corrupt = compressed;
    patch32(corrupt, 8, UINT32_MAX);
    write_file(file, container(false, false, corrupt));
    const auto index = evb::index(name);
    malformed([&] { evb::Stream bad(name, index.entries[2]); });

    corrupt = compressed;
    corrupt.back() = 2;
    write_file(file, container(false, false, corrupt));
    const auto bad_payload = evb::index(name);
    malformed([&] {
        evb::Stream bad(name, bad_payload.entries[2]);
        uint8_t last;
        bad.read(large_size - 1, &last, 1);
    });

    auto corrupt_tree = container(false, false, compressed);
    corrupt_tree[76] = 255;
    write_file(file, corrupt_tree);
    malformed([&] { evb::index(name); });

    Bytes unrelated{'M', 'Z', 'x', 'x', 'E', 'V', 'B', 0};
    write_file(file, unrelated);
    check(evb::index(name).layout == evb::Layout::none, "unrelated executable recognized as EVB");
}

void verify_file(const char* filename, const char* path, const char* expected) {
    const auto index = evb::index(filename);
    const auto& entries = index.entries;
    const auto wanted = fs::u8path(path).u16string();
    const auto entry = std::find_if(entries.begin(), entries.end(),
        [&](const auto& candidate) { return candidate.path == wanted; });
    check(entry != entries.end(), "expected entry not found");
    std::ifstream original(expected, std::ios::binary);
    check(bool(original), "cannot open expected file");
    evb::Stream stream(filename, *entry);
    std::array<char, 8192> actual, reference;
    uint64_t offset = 0;
    while (const auto got = stream.read(offset, actual.data(), actual.size())) {
        original.read(reference.data(), got);
        check(static_cast<size_t>(original.gcount()) == got &&
              std::equal(actual.begin(), actual.begin() + got, reference.begin()),
              "entry differs from expected file");
        offset += got;
    }
    check(original.peek() == EOF, "entry is shorter than expected file");
    std::cout << "Verified " << offset << " bytes: " << path << '\n';
}

} // namespace

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--self-test") {
        test_reader();
        test_patch_root();
        std::cout << "EVB reader tests passed\n";
    } else if (argc == 5 && std::string_view(argv[1]) == "--verify") {
        verify_file(argv[2], argv[3], argv[4]);
    } else if (argc == 2) {
        const auto index = evb::index(argv[1]);
        check(index.layout != evb::Layout::none, "not an EVB container");
        std::cout << "Path\tOffset\tStored bytes\tOriginal bytes\tEncoding\n";
        for (const auto& entry : index.entries) {
            const auto path = fs::path(entry.path).u8string();
            std::cout.write(reinterpret_cast<const char*>(path.data()), path.size());
            std::cout << '\t' << entry.offset << '\t' << entry.stored_size << '\t' << entry.size
                      << '\t' << (entry.compressed() ? "aPLib" : "stored") << '\n';
        }
    } else {
        std::cerr << "Usage: krkrvita-evb CONTAINER\n";
        return 2;
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "EVB: " << error.what() << '\n';
    return 1;
}
