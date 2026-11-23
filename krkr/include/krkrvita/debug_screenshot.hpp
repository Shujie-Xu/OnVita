#pragma once

#include <png.h>
#include <sys/stat.h>

#include <cstdint>
#include <cstdio>
#include <vector>

namespace krkrvita {

class DebugScreenshot {
public:
    static constexpr int width = 960, height = 544;

    bool requested(std::uint64_t now_us, const char* request_path) {
        if (now_us < next_check_us_) return false;
        next_check_us_ = now_us + 500000;
        struct stat status;
        return ::stat(request_path, &status) == 0 && std::remove(request_path) == 0;
    }

    template <typename ReadPixels, typename Report>
    void poll(std::uint64_t now_us, const char* request_path,
              const char* output_path, ReadPixels read_pixels, Report report) {
        if (requested(now_us, request_path)) report(write(output_path, read_pixels));
    }

    template <typename ReadPixels>
    static bool write(const char* output_path, ReadPixels read_pixels) noexcept {
        try {
            std::vector<std::uint8_t> pixels(width * height * 4);
            if (!read_pixels(pixels.data())) return false;
            for (std::size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
            png_image image{};
            image.version = PNG_IMAGE_VERSION;
            image.width = width;
            image.height = height;
            image.format = PNG_FORMAT_RGBA;
            const bool saved = png_image_write_to_file(
                &image, output_path, 0, pixels.data(), width * 4, nullptr) != 0;
            png_image_free(&image);
            if (!saved) std::remove(output_path);
            return saved;
        } catch (...) {
            return false;
        }
    }

private:
    std::uint64_t next_check_us_ = 0;
};

} // namespace krkrvita
