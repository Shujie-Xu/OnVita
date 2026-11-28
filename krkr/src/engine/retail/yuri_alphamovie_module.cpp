#include "tjsCommHead.h"

#include "LayerBitmapIntf.h"
#include "LayerIntf.h"
#include "MsgIntf.h"
#include "RenderManager.h"
#include "StorageIntf.h"
#include "ThreadImpl.h"
#include "krkrvita/ajpm.hpp"
#include "krkrvita/image_scale.hpp"
#include "krkrvita/vita_thread_policy.hpp"
#include "ncbind/ncbind.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// A native AlphaMovie.dll: the Kirikiri plug-in that plays AJPM movies (see
// krkrvita/ajpm.hpp) into a layer, one frame per showNextImage call. Scripts
// derive their movie classes from it, so this is an ordinary native class.
//
// Frames are read and decoded ahead on worker threads, at the resolution the
// layer's pixels are stored at, and copied straight into those pixels.
//
// Members a script may use that are not here (isPlaying, clear, setPosition,
// setNextMovieFile, nextLoop, preloadSamples) are left out until a game shows
// what they do.

#define NCB_MODULE_NAME TJS_W("AlphaMovie.dll")

// The physical pixels behind a layer bitmap; see src/engine/vita/logical_texture.inc.
extern "C" bool krkrvita_yuri_get_software_surface(iTVPTexture2D* texture, const void** pixels,
                                                   int* pitch, int* width, int* height);

namespace {

// One decoded frame: premultiplied B, G, R, A pixels, 2^shift times smaller
// than the frame in each direction.
struct Picture {
    std::vector<std::uint8_t> body; // the frame chunk the picture came from
    std::vector<std::uint8_t> pixels;
    krkrvita::AjpmFrame frame;
    unsigned shift = 0;
    int width() const { return frame.width >> shift; }
    int height() const { return frame.height >> shift; }
};

// The reduction a frame is decoded at so that it matches bitmaps created now,
// or 0 when their scale is not a power of two and the bitmap reduces it.
unsigned decode_shift(const krkrvita::AjpmFrame& frame) {
    const auto scale = krkrvita::bitmap_scale();
    for (unsigned shift = 3; shift > 0; --shift)
        if (scale.size(frame.width) == frame.width >> shift &&
            scale.size(frame.height) == frame.height >> shift)
            return shift;
    return 0;
}

// Reads and decodes frames ahead of the one being shown. Positions count up
// without wrapping; position p shows frame p % frame_count.
//
// Scripts play a movie by time: once per frame time they show the next frame
// and, when frames were skipped, seek to the frame the time calls for. When
// decoding is slower than that, waiting for each frame asked for would hold
// up the game and throw away the decodes still running. Instead each decode
// aims at the position the movie will have reached by the time it is done,
// each show takes the newest frame ready up to the current position, and when
// none is ready yet the last frame stays up. Only the first frame after
// opening or a seek back is waited for. Playback that keeps up gets exactly
// the frames it asks for.
class Decoder {
public:
    Decoder(std::unique_ptr<tTJSBinaryStream> stream, krkrvita::AjpmMovie movie, bool loop)
        : stream_(std::move(stream)), movie_(std::move(movie)), loop_(loop) {
        for (auto& worker : workers_) worker = std::thread(&Decoder::work, this);
    }

    ~Decoder() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        changed_.notify_all();
        for (auto& worker : workers_) worker.join();
    }

    const krkrvita::AjpmMovie& movie() const { return movie_; }
    std::uint64_t position() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return target_;
    }
    bool ended() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return !loop_ && target_ >= movie_.frame_count();
    }

    void set_loop(bool loop) {
        std::lock_guard<std::mutex> lock(mutex_);
        loop_ = loop;
        changed_.notify_all();
    }

    // Shows `frame` next, seeking forward (wrapping for a looped movie).
    void seek(std::size_t frame) {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::uint64_t count = movie_.frame_count();
        const std::uint64_t target = target_ + (frame + count - target_ % count) % count;
        if (!loop_ && target >= count) {
            // Back to an earlier frame of a movie that does not loop.
            target_ = done_ = frame;
            restart();
        } else {
            target_ = target;
        }
        changed_.notify_all();
    }

    // Hands the newest frame ready between the last one shown and the
    // current position to `use` and returns true, or returns false when none
    // is ready, leaving the last one up. Either way the position moves on. A
    // frame decoded for a bitmap scale that has changed since is decoded again.
    template <typename Use>
    bool show(Use&& use) {
        std::unique_lock<std::mutex> lock(mutex_);
        Slot* slot = nullptr;
        for (;;) {
            slot = nullptr;
            // The last frame of a movie that does not loop is waited for, as
            // the movie stays on it.
            const bool last = !loop_ && target_ + 1 >= movie_.frame_count();
            // Frames well over a decode behind are too old to show.
            const std::uint64_t behind = 2 * lead() + 2;
            const std::uint64_t lowest =
                last ? target_ : std::max(done_, target_ > behind ? target_ - behind : 0);
            bool coming = false;
            for (auto& candidate : slots_) {
                if (candidate.state == Slot::Empty || candidate.generation != generation_)
                    continue;
                if (candidate.position < lowest && candidate.state != Slot::Busy) {
                    // Too far behind to be shown. Holding it could leave no
                    // slot for a frame being waited for.
                    candidate.state = Slot::Empty;
                    changed_.notify_all();
                    continue;
                }
                if (candidate.position < lowest || candidate.position > target_)
                    continue;
                if (candidate.state == Slot::Busy)
                    coming = true;
                else if (!slot || candidate.position > slot->position)
                    slot = &candidate;
            }
            if (slot) {
                if (slot->state == Slot::Failed) {
                    const std::string error = slot->error;
                    done_ = target_;
                    restart();
                    TVPThrowExceptionMessage(ttstr(error.c_str()).c_str());
                }
                if (slot->picture.shift == decode_shift(slot->picture.frame))
                    break;
                slot->state = Slot::Empty;
                changed_.notify_all();
                continue;
            }
            if (shown_any_ && !last) {
                ++target_;
                return false;
            }
            // Nothing on its way: decode exactly the frame asked for.
            if (!coming) restart();
            changed_.wait(lock);
        }
        // Workers only reuse a slot once it is emptied here.
        lock.unlock();
        use(slot->picture);
        lock.lock();
        shown_any_ = true;
        done_ = slot->position + 1;
        ++target_;
        for (auto& stale : slots_)
            if (stale.state != Slot::Busy && stale.position < done_) stale.state = Slot::Empty;
        changed_.notify_all();
        return true;
    }

private:
    using Clock = std::chrono::steady_clock;

    struct Slot {
        enum State { Empty, Busy, Ready, Failed } state = Empty;
        std::uint64_t position = 0;
        unsigned generation = 0;
        Picture picture;
        std::string error;
    };

    // How far the position moves while one frame is read and decoded.
    std::uint64_t lead() const {
        return static_cast<std::uint64_t>(decode_us_ * movie_.frames_per_second() / 1e6);
    }

    // Starts decoding again from the current position, and waits for its frame.
    void restart() {
        ++generation_;
        next_ = target_;
        exact_ = true;
        shown_any_ = false;
        for (auto& slot : slots_)
            if (slot.state != Slot::Busy) slot.state = Slot::Empty;
        changed_.notify_all();
    }

    void work() {
        krkrvita::apply_vita_background_worker_policy();
        run();
        // What engine threads do on exit: per-thread state such as the XP3
        // filter's script engine goes back to the engine for reuse.
        TVPOnThreadExited();
    }

    // The position to decode next: after the last one claimed, and no earlier
    // than where the movie will be when it is done, though not past the last
    // frame of a movie that does not loop.
    std::uint64_t claim_position() const {
        if (exact_) return next_;
        std::uint64_t position = std::max(next_, target_ + lead());
        if (!loop_) position = std::min(position, std::max<std::uint64_t>(next_, movie_.frame_count() - 1));
        return position;
    }

    Slot* claimable() {
        if (!loop_ && claim_position() >= movie_.frame_count()) return nullptr;
        for (auto& slot : slots_)
            if (slot.state == Slot::Empty) return &slot;
        return nullptr;
    }

    void run() {
        std::unique_lock<std::mutex> lock(mutex_);
        for (;;) {
            Slot* slot = nullptr;
            changed_.wait(lock, [&] { return stopping_ || (slot = claimable()); });
            if (stopping_) return;
            const std::uint64_t position = claim_position();
            next_ = position + 1;
            exact_ = false;
            slot->state = Slot::Busy;
            slot->position = position;
            slot->generation = generation_;
            lock.unlock();

            std::string error;
            const auto started = Clock::now();
            const bool decoded = decode(position % movie_.frame_count(), slot->picture, error);
            const double us = std::chrono::duration<double, std::micro>(Clock::now() - started).count();

            lock.lock();
            decode_us_ += (us - decode_us_) / 4;
            if (slot->generation != generation_ || position < done_) {
                slot->state = Slot::Empty;
            } else if (decoded) {
                slot->state = Slot::Ready;
            } else {
                slot->state = Slot::Failed;
                slot->error = error;
            }
            changed_.notify_all();
        }
    }

    bool decode(std::size_t index, Picture& picture, std::string& error) {
        try {
            picture.body.resize(movie_.frame_size(index));
            {
                std::lock_guard<std::mutex> lock(stream_mutex_);
                stream_->SetPosition(movie_.frame_offset(index));
                stream_->ReadBuffer(picture.body.data(),
                                    static_cast<tjs_uint>(picture.body.size()));
            }
            auto frame = krkrvita::AjpmMovie::parse_frame(
                {picture.body.data(), picture.body.size()}, &error);
            if (!frame) return false;
            picture.frame = *frame;
            picture.shift = decode_shift(*frame);
            picture.pixels.resize(static_cast<std::size_t>(picture.width()) * picture.height() * 4);
            return krkrvita::decode_frame(movie_, *frame, picture.shift, picture.pixels.data(),
                                          static_cast<std::ptrdiff_t>(picture.width()) * 4, &error);
        } catch (...) {
            error = "AlphaMovie cannot read frame " + std::to_string(index);
            return false;
        }
    }

    std::unique_ptr<tTJSBinaryStream> stream_;
    std::mutex stream_mutex_;
    const krkrvita::AjpmMovie movie_;

    mutable std::mutex mutex_;
    std::condition_variable changed_;
    bool loop_;
    bool stopping_ = false;
    unsigned generation_ = 0;
    // target_ is the position to show next; positions before done_ are past.
    // Workers decode next_ or later; exact_ holds them to it.
    std::uint64_t target_ = 0, done_ = 0, next_ = 0;
    bool exact_ = true, shown_any_ = false;
    // How long reading and decoding a frame takes, averaged.
    double decode_us_ = 0;
    std::array<Slot, 5> slots_;
    std::array<std::thread, 3> workers_;
};

// Copies a decoded frame into a layer and moves the layer to the frame's
// place on the movie's screen.
void present(tTJSNI_BaseLayer& layer, const Picture& picture) {
    const auto& frame = picture.frame;
    if (layer.GetImageWidth() != frame.width || layer.GetImageHeight() != frame.height)
        layer.SetImageSize(frame.width, frame.height);
    if (layer.GetWidth() != frame.width || layer.GetHeight() != frame.height)
        layer.SetSize(frame.width, frame.height);
    layer.SetPosition(frame.left, frame.top);

    const tTVPRect area(0, 0, frame.width, frame.height);
    iTVPTexture2D* texture = layer.GetMainImage()->GetTextureForRender(false, &area);
    const void* pixels = nullptr;
    int pitch = 0, width = 0, height = 0;
    if (picture.shift == 0) {
        // A full-size frame; the bitmap reduces it to its own scale.
        texture->Update(picture.pixels.data(), TVPTextureFormat::RGBA, picture.width() * 4, area);
    } else if (krkrvita_yuri_get_software_surface(texture, &pixels, &pitch, &width, &height) &&
               width == picture.width() && height == picture.height()) {
        const std::size_t row = static_cast<std::size_t>(width) * 4;
        for (int y = 0; y < height; ++y)
            std::memcpy(static_cast<std::uint8_t*>(const_cast<void*>(pixels)) +
                            static_cast<std::ptrdiff_t>(y) * pitch,
                        picture.pixels.data() + y * row, row);
    } else {
        TVPThrowExceptionMessage(TJS_W("AlphaMovie frame does not match the layer's resolution"));
    }
    layer.SetImageModified(true);
    layer.Update(area);
}

class NativeAlphaMovie {
public:
    NativeAlphaMovie() = default;

    void open(ttstr name) {
        decoder_.reset();
        shown_ = -1;
        const ttstr path = TVPSearchPlacedPath(name);
        std::unique_ptr<tTJSBinaryStream> stream(TVPCreateStream(path, TJS_BS_READ));
        auto* source = stream.get();
        std::string error;
        auto movie = krkrvita::AjpmMovie::open(
            source->GetSize(),
            [source](std::uint64_t offset, std::uint8_t* out, std::size_t size) {
                source->SetPosition(offset);
                return source->Read(out, static_cast<tjs_uint>(size)) == size;
            },
            &error);
        if (!movie || movie->frame_count() == 0)
            TVPThrowExceptionMessage((TJS_W("Cannot open AlphaMovie ") + path + TJS_W(": ") +
                                      ttstr(error.c_str())).c_str());
        decoder_.reset(new Decoder(std::move(stream), std::move(*movie), loop_));
    }

    void play() { playing_ = true; }
    void stop() { playing_ = false; }

    // Shows the next frame in `layer` and returns its number, or -1 when
    // nothing is playing. While the next frame is not decoded yet, the last
    // one stays and its number is returned again.
    static tjs_error TJS_INTF_METHOD showNextImage(tTJSVariant* result, tjs_int count,
                                                    tTJSVariant** args, NativeAlphaMovie* self) {
        if (count < 1) return TJS_E_BADPARAMCOUNT;
        tTJSNI_BaseLayer* layer = nullptr;
        iTJSDispatch2* object = args[0]->AsObjectNoAddRef();
        if (!object || TJS_FAILED(object->NativeInstanceSupport(
                           TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
                           reinterpret_cast<iTJSNativeInstance**>(&layer))))
            TVPThrowExceptionMessage(TVPSpecifyLayer);

        tjs_int shown = -1;
        auto* decoder = self->decoder_.get();
        if (self->playing_ && decoder && !decoder->ended()) {
            decoder->show([&](const Picture& picture) {
                present(*layer, picture);
                self->shown_ = static_cast<tjs_int>(picture.frame.index);
            });
            shown = self->shown_;
        }
        if (result) *result = shown;
        return TJS_S_OK;
    }

    tjs_int getFrame() const {
        return decoder_ ? static_cast<tjs_int>(decoder_->position() % decoder_->movie().frame_count())
                        : 0;
    }
    void setFrame(tjs_int frame) {
        if (decoder_ && frame >= 0 && frame < getNumOfFrame())
            decoder_->seek(static_cast<std::size_t>(frame));
    }
    tjs_int getNumOfFrame() const {
        return decoder_ ? static_cast<tjs_int>(decoder_->movie().frame_count()) : 0;
    }
    bool getLoop() const { return loop_; }
    void setLoop(bool loop) {
        loop_ = loop;
        if (decoder_) decoder_->set_loop(loop);
    }
    tjs_int getFPSRate() const {
        return decoder_ ? static_cast<tjs_int>(decoder_->movie().frames_per_second()) : 0;
    }
    tjs_int getFPSScale() const { return 1; }
    tjs_int getScreenWidth() const { return decoder_ ? decoder_->movie().screen_width() : 0; }
    tjs_int getScreenHeight() const { return decoder_ ? decoder_->movie().screen_height() : 0; }

private:
    std::unique_ptr<Decoder> decoder_;
    tjs_int shown_ = -1;
    bool loop_ = false;
    bool playing_ = false;
};

} // namespace

NCB_REGISTER_CLASS_DIFFER(AlphaMovie, NativeAlphaMovie) {
    NCB_CONSTRUCTOR(());
    NCB_METHOD(open);
    NCB_METHOD(play);
    NCB_METHOD(stop);
    NCB_METHOD_RAW_CALLBACK(showNextImage, &NativeAlphaMovie::showNextImage, 0);
    NCB_PROPERTY(frame, getFrame, setFrame);
    NCB_PROPERTY_RO(numOfFrame, getNumOfFrame);
    NCB_PROPERTY(loop, getLoop, setLoop);
    NCB_PROPERTY_RO(FPSRate, getFPSRate);
    NCB_PROPERTY_RO(FPSScale, getFPSScale);
    NCB_PROPERTY_RO(screenWidth, getScreenWidth);
    NCB_PROPERTY_RO(screenHeight, getScreenHeight);
}
