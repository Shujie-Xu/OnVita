#include "krkrvita/vitagl_presenter.hpp"
#include "krkrvita/debug_screenshot.hpp"
#include "krkrvita/frame_probe.hpp"
#include "krkrvita/retail_bootstrap.hpp"
#include "krkrvita/vita_video_frame.hpp"

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <vector>

namespace {
constexpr int kScreenWidth = 960;
constexpr int kScreenHeight = 544;
SDL_Window* window = nullptr;
SDL_Renderer* renderer = nullptr;
SDL_Texture* texture = nullptr;
int surface_width = 0;
int surface_height = 0;
bool has_frame = false;
bool contentful = false;
bool cursor_visible = false;
int cursor_x = 0;
int cursor_y = 0;
std::uint32_t presented_frames = 0;
std::uint32_t contentful_frames = 0;
std::uint32_t uploaded_frames = 0;
std::uint32_t full_uploads = 0;
std::uint32_t partial_uploads = 0;
std::uint64_t uploaded_pixels = 0;

struct VideoOverlay {
    std::mutex mutex;
    std::vector<std::uint8_t> rgba;
    SDL_Texture* texture = nullptr;
    int width = 0;
    int height = 0;
    int texture_width = 0;
    int texture_height = 0;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    std::uint64_t serial = 0;
    std::uint64_t uploaded_serial = 0;
    float alpha = 1.0f;
    bool visible = false;
} video;

void shutdown() {
    SDL_DestroyTexture(video.texture);
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    video.texture = nullptr;
    texture = nullptr;
    renderer = nullptr;
    window = nullptr;
}

bool report_error() {
    char message[256];
    std::snprintf(message, sizeof message, "SDL presentation failed: %s", SDL_GetError());
    krkrvita_report_launch_error(message);
    return false;
}

void draw_video(const SDL_Rect& fit, float scale) {
    std::lock_guard<std::mutex> lock(video.mutex);
    if (!video.visible || video.rgba.empty()) return;
    if (!video.texture || video.texture_width != video.width ||
        video.texture_height != video.height) {
        SDL_Texture* next = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888,
            SDL_TEXTUREACCESS_STREAMING, video.width, video.height);
        if (!next) return;
        SDL_SetTextureBlendMode(next, SDL_BLENDMODE_BLEND);
        SDL_DestroyTexture(video.texture);
        video.texture = next;
        video.texture_width = video.width;
        video.texture_height = video.height;
        video.uploaded_serial = 0;
    }
    if (video.uploaded_serial != video.serial) {
        if (SDL_UpdateTexture(video.texture, nullptr, video.rgba.data(), video.width * 4) < 0)
            return;
        video.uploaded_serial = video.serial;
    }
    SDL_SetTextureAlphaMod(video.texture, static_cast<Uint8>(video.alpha * 255));
    const int width = video.right > video.left ? video.right - video.left : video.width;
    const int height = video.bottom > video.top ? video.bottom - video.top : video.height;
    const SDL_Rect destination{
        fit.x + static_cast<int>(video.left * scale),
        fit.y + static_cast<int>(video.top * scale),
        static_cast<int>(width * scale),
        static_cast<int>(height * scale)};
    SDL_RenderCopy(renderer, video.texture, nullptr, &destination);
}
}

bool krkrvita_vitagl_initialize() {
    if (renderer) return true;
    SDL_SetMainReady();
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) < 0) return report_error();
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "VITA gxm");
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    window = SDL_CreateWindow("Kirikiri Vita", SDL_WINDOWPOS_UNDEFINED,
        SDL_WINDOWPOS_UNDEFINED, kScreenWidth, kScreenHeight, SDL_WINDOW_SHOWN);
    if (window) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
    if (!renderer) {
        report_error();
        shutdown();
        return false;
    }
    std::atexit(shutdown);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    SDL_RenderPresent(renderer);
    krkrvita_boot_trace("sdl-presenter-initialized");
    return true;
}

bool krkrvita_vitagl_resize(int width, int height) {
    if (width <= 0 || height <= 0 || !krkrvita_vitagl_initialize()) return false;
    if (texture && width == surface_width && height == surface_height) return true;
    SDL_Texture* next = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888,
        SDL_TEXTUREACCESS_STREAMING, width, height);
    if (!next) return report_error();
    SDL_SetTextureBlendMode(next, SDL_BLENDMODE_NONE);
    SDL_DestroyTexture(texture);
    texture = next;
    surface_width = width;
    surface_height = height;
    has_frame = false;
    krkrvita_boot_trace("sdl-presentation-texture-ready");
    return true;
}

bool krkrvita_vitagl_redraw() {
    if (!renderer || !texture || !has_frame) return false;
    const float scale = std::min(static_cast<float>(kScreenWidth) / surface_width,
                                 static_cast<float>(kScreenHeight) / surface_height);
    const int width = static_cast<int>(surface_width * scale);
    const int height = static_cast<int>(surface_height * scale);
    const SDL_Rect fit{(kScreenWidth - width) / 2, (kScreenHeight - height) / 2, width, height};
    SDL_PumpEvents();
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    if (SDL_RenderClear(renderer) < 0 || SDL_RenderCopy(renderer, texture, nullptr, &fit) < 0)
        return report_error();
    draw_video(fit, scale);
    if (cursor_visible) {
        const int x = fit.x + static_cast<int>(cursor_x * scale);
        const int y = fit.y + static_cast<int>(cursor_y * scale);
        const SDL_Point arrow[] = {{x, y}, {x + 2, y + 23}, {x + 16, y + 15}, {x, y}};
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderDrawLines(renderer, arrow, 4);
        SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
        SDL_RenderDrawLine(renderer, x + 2, y + 3, x + 4, y + 18);
        SDL_RenderDrawLine(renderer, x + 4, y + 18, x + 12, y + 14);
    }
    SDL_RenderPresent(renderer);
    static krkrvita::DebugScreenshot screenshot;
    if (screenshot.requested(sceKernelGetProcessTimeWide(),
                             "ux0:data/krkrvita/screenshot.req")) {
        const bool saved = screenshot.write("ux0:data/krkrvita/screenshot.png",
            [](std::uint8_t* pixels) {
                if (sceGxmDisplayQueueFinish() < 0) return false;
                return SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ABGR8888,
                                            pixels, kScreenWidth * 4) == 0;
            });
        krkrvita_boot_trace(saved ? "screenshot-saved" : "screenshot-failed");
    }
    if (!presented_frames) krkrvita_boot_trace("sdl-first-game-frame-presented");
    ++presented_frames;
    if (contentful) ++contentful_frames;
    return true;
}

bool krkrvita_vitagl_present_damage(const void* pixels, int pitch, int width, int height,
                                   const krkrvita::FrameDamageRegion& damage) {
    if (!pixels || width <= 0 || height <= 0 || pitch / 4 < width || damage.empty() ||
        damage.surface_width() != width || damage.surface_height() != height ||
        !krkrvita_vitagl_resize(width, height)) return false;
    const auto rect = has_frame ? damage.rect() : krkrvita::FrameDamageRect{0, 0, width, height};
    const SDL_Rect update{rect.left, rect.top, rect.width(), rect.height()};
    const auto* source = static_cast<const std::uint8_t*>(pixels) +
        static_cast<std::size_t>(rect.top) * pitch + static_cast<std::size_t>(rect.left) * 4;
    if (SDL_UpdateTexture(texture, &update, source, pitch) < 0) return report_error();
    has_frame = true;
    if (!contentful) contentful = krkrvita::probe_rgba_frame(pixels, pitch, width, height).has_visible_color();
    if (update.w == width && update.h == height) ++full_uploads;
    else ++partial_uploads;
    uploaded_pixels += static_cast<std::uint64_t>(update.w) * update.h;
    ++uploaded_frames;
    return krkrvita_vitagl_redraw();
}

bool krkrvita_vitagl_present(const void* pixels, int pitch, int width, int height) {
    krkrvita::FrameDamageRegion damage;
    damage.mark_full(width, height);
    return krkrvita_vitagl_present_damage(pixels, pitch, width, height, damage);
}

void krkrvita_vitagl_set_cursor(int x, int y, bool visible) {
    cursor_x = std::max(0, x);
    cursor_y = std::max(0, y);
    cursor_visible = visible;
}

std::uint32_t krkrvita_vitagl_presented_frames() { return presented_frames; }
std::uint32_t krkrvita_vitagl_contentful_frames() { return contentful_frames; }
std::uint32_t krkrvita_vitagl_uploaded_frames() { return uploaded_frames; }
std::uint32_t krkrvita_vitagl_full_uploads() { return full_uploads; }
std::uint32_t krkrvita_vitagl_partial_uploads() { return partial_uploads; }
std::uint64_t krkrvita_vitagl_uploaded_pixels() { return uploaded_pixels; }

bool krkrvita_vitagl_submit_video_frame(const void* rgba, int pitch, int width,
                                       int height, std::uint64_t serial) {
    if (!rgba || width <= 0 || height <= 0 || pitch / 4 < width) return false;
    const std::size_t row_bytes = static_cast<std::size_t>(width) * 4;
    if (row_bytes > static_cast<std::size_t>(-1) / static_cast<std::size_t>(height)) return false;
    std::lock_guard<std::mutex> lock(video.mutex);
    try {
        video.rgba.resize(row_bytes * static_cast<std::size_t>(height));
    } catch (const std::bad_alloc&) {
        return false;
    }
    for (int y = 0; y < height; ++y)
        std::memcpy(video.rgba.data() + static_cast<std::size_t>(y) * row_bytes,
            static_cast<const std::uint8_t*>(rgba) + static_cast<std::size_t>(y) * pitch, row_bytes);
    video.width = width;
    video.height = height;
    video.serial = serial ? serial : video.serial + 1;
    return true;
}

void krkrvita_vitagl_set_video_rect(int left, int top, int right, int bottom) {
    std::lock_guard<std::mutex> lock(video.mutex);
    video.left = left;
    video.top = top;
    video.right = right;
    video.bottom = bottom;
}

void krkrvita_vitagl_set_video_visible(bool visible) {
    std::lock_guard<std::mutex> lock(video.mutex);
    video.visible = visible;
}

void krkrvita_vitagl_set_video_alpha(float alpha) {
    std::lock_guard<std::mutex> lock(video.mutex);
    video.alpha = std::clamp(alpha, 0.0f, 1.0f);
}

void krkrvita_vitagl_clear_video() {
    std::lock_guard<std::mutex> lock(video.mutex);
    video.visible = false;
    video.rgba.clear();
    video.serial = 0;
    video.uploaded_serial = 0;
}

bool krkrvita_vitagl_video_active() {
    std::lock_guard<std::mutex> lock(video.mutex);
    return video.visible && !video.rgba.empty();
}
