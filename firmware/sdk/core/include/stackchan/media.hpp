#pragma once
#include "media_get.hpp"
#include "mod.hpp"
#include "stackchan/media_abi.h"

namespace stackchan::media {
enum class Mode { live, finite };
enum class State { idle, connecting, buffering, playing, paused, retrying, ended, error };
struct Source {
    Text url;
    Mode mode;
    bool reconnect = true;
    double duration = 0;
};
struct Progress {
    double position, duration;
    bool estimated, seekable;
};
struct LivePrebuffer {
    uint8_t bytes[8 * SC_MEDIA_CHUNK];
};
using Prebuffer = LivePrebuffer;
class MediaPlayer {
    Http http_;
    Get get_;
    voice::Speaker speaker_;
    AudioLease media_;
    Http::Request<2048> request_{};
    Http::Chunk<SC_MEDIA_CHUNK> input_{};
    char url_[2048];
    uint32_t length_{};
    Mode mode_ = Mode::finite;
    State state_ = State::idle;
    bool reconnect_{}, httpOpen_{}, decoder_{}, leased_{}, channelled_{}, interrupted_{};
    double position_{}, duration_{}, seekTo_{}, decoded_{};
    float volume_ = 1;
    LivePrebuffer* prebuffer_{};
    Mode bufferedMode_ = Mode::live;
    uint32_t filled_{}, consumed_{};
    bool priming_{}, inputEnded_{};
    static Status command(unsigned op, void* data = nullptr, uint32_t size = 0) {
        int code = stackchan_call(op, data, size);
        return code == SC_OK ? Status::ok({}) : Status::err(static_cast<sc_status>(code));
    }
    Status release() {
        get_.reset();
        if (httpOpen_) http_.close();
        if (decoder_) command(SC_MP3_CLOSE);
        httpOpen_ = decoder_ = false;
        return releaseSpeaker();
    }
    Status releaseSpeaker() {
        interrupted_ = false;
        if (!leased_) return Status::ok({});
        leased_ = false;
        return channelled_ ? media_.close() : speaker_.runtime.release();
    }
    Status acquireSpeaker() {
        const auto channel = AudioLease::open(AudioChannel::media);
        channelled_ = channel.isOk();
        if (!channelled_ && channel.error() != SC_UNAVAILABLE)
            return Status::err(channel.error());
        if (channelled_)
            media_ = channel.value();
        constexpr sc_budget budget{250, 16384};
        auto got = channelled_ ? media_.startMedia(budget) : speaker_.runtime.acquire(budget);
        if (got.isErr()) {
            if (channelled_)
                media_.close();
            return got;
        }
        leased_ = true;
        return setVolume(volume_);
    }
    Status prime() {
        auto chunk = http_.read(input_);
        if (chunk.isErr())
            return Status::err(chunk.error());
        const auto bytes = chunk.value();
        __builtin_memcpy(prebuffer_->bytes + filled_, bytes.data, bytes.size);
        filled_ += bytes.size;
        inputEnded_ = !bytes.size;
        priming_ = !inputEnded_ && sizeof(prebuffer_->bytes) - filled_ >= SC_MEDIA_CHUNK;
        return Status::ok({});
    }
    Result<Bytes> readCompressed() {
        if (consumed_ == filled_)
            return inputEnded_ ? Result<Bytes>::ok({}) : http_.read(input_);
        const uint32_t remaining = filled_ - consumed_;
        const uint32_t count = remaining < SC_MEDIA_CHUNK ? remaining : SC_MEDIA_CHUNK;
        Bytes slice{prebuffer_->bytes + consumed_, count};
        consumed_ += count;
        return Result<Bytes>::ok(slice);
    }
    Status connect() {
        filled_ = consumed_ = 0;
        priming_ = !seekTo_ && mode_ == bufferedMode_ && prebuffer_;
        inputEnded_ = false;
        if (!decoder_) {
            auto started = command(SC_MP3_OPEN);
            if (started.isErr())
                return started;
            decoder_ = true;
        }
        auto opened = get_.openHop(http_, request_, {url_, length_});
        if (opened.isErr()) return Status::err(opened.error());
        if (!opened.value())
            return Status::ok({});
        httpOpen_ = true;
        if (opened.value() != 200) return Status::err(SC_IO);
        return acquireSpeaker();
    }
    Result<uint32_t> fail(sc_status code) {
        auto cleanup = release();
        if (mode_ == Mode::live && reconnect_ && code == SC_IO && cleanup.isOk()) {
            state_ = State::retrying;
            return Result<uint32_t>::ok(1000);
        }
        state_ = State::error;
        return Result<uint32_t>::err(cleanup.isErr() ? cleanup.error() : code);
    }
public:
    MediaPlayer() = default;
    constexpr explicit MediaPlayer(Prebuffer& buffer, Mode mode = Mode::live, Get::Accept accept = nullptr)
        : get_(accept), url_{}, prebuffer_(&buffer), bufferedMode_(mode) {}
    MediaPlayer(const MediaPlayer&) = delete;
    State state() const { return state_; }
    bool interrupted() const { return interrupted_; }
    Progress progress() const { return {position_, duration_, true, mode_ == Mode::finite && length_ != 0}; }
    Status open(Source source, float volume = 1) {
        if (length_) return Status::err(SC_BUSY);
        if (!source.url.size || !source.url.data || source.url.size > sizeof(url_) ||
            !(volume >= 0 && volume <= 1) || !(source.duration >= 0)) return Status::err(SC_INVALID);
        detail::copy(url_, source.url.data, source.url.size);
        length_ = source.url.size;
        mode_ = source.mode;
        reconnect_ = source.reconnect;
        duration_ = source.duration;
        decoded_ = seekTo_ = position_ = 0;
        volume_ = volume;
        state_ = State::connecting;
        return Status::ok({});
    }
    Status setVolume(float volume) {
        if (!(volume >= 0 && volume <= 1)) return Status::err(SC_INVALID);
        volume_ = volume;
        if (!leased_)
            return Status::ok({});
        return channelled_ ? media_.setMediaGain(volume) : speaker_.runtime.setVolume(volume);
    }
    Status stop() {
        auto done = release();
        state_ = State::idle;
        length_ = 0;
        decoded_ = seekTo_ = position_ = 0;
        return done;
    }
    Status pause() {
        if (state_ == State::paused) return Status::ok({});
        if (mode_ != Mode::finite || (state_ != State::playing && state_ != State::buffering))
            return Status::err(SC_UNAVAILABLE);
        seekTo_ = position_;
        decoded_ = 0;
        auto done = release();
        if (done.isErr()) { fail(done.error()); return done; }
        state_ = State::paused;
        return done;
    }
    Status resume() {
        if (state_ != State::paused) return Status::err(SC_UNAVAILABLE);
        state_ = State::connecting;
        return Status::ok({});
    }
    // Finite sources can always restart a GET. Scan complete decoded frames to the target.
    Status seek(double seconds) {
        if (mode_ != Mode::finite || !length_ || !(seconds >= 0 && seconds < 4294967296.0))
            return Status::err(SC_INVALID);
        auto done = release();
        if (done.isErr()) { state_ = State::error; return done; }
        seekTo_ = duration_ > 0 && seconds > duration_ ? duration_ : seconds;
        position_ = seekTo_;
        decoded_ = 0;
        if (state_ != State::paused) state_ = State::connecting;
        return Status::ok({});
    }
    // Schedule the next pump after the returned milliseconds. Zero ends scheduling.
    Result<uint32_t> pump() {
        using Next = Result<uint32_t>;
        if (state_ == State::connecting || state_ == State::retrying) {
            auto opened = connect();
            if (opened.isErr()) return fail(opened.error());
            state_ = httpOpen_ ? State::buffering : State::connecting;
            return Next::ok(1);
        }
        if (state_ != State::buffering && state_ != State::playing) return Next::ok(0);
        if (channelled_) {
            const auto paused = media_.mediaPaused();
            if (paused.isErr())
                return fail(paused.error());
            interrupted_ = paused.value();
            if (interrupted_)
                return Next::ok(20);
        }
        if (priming_) {
            const auto primed = prime();
            return primed.isErr() ? fail(primed.error()) : Next::ok(1);
        }
        for (unsigned work = 0; work < 6; ++work) {
            sc_media_frame frame{0,0,0,uint32_t(decoded_ < seekTo_)};
            auto got = command(SC_MP3_PUMP, &frame, sizeof(frame));
            if (got.isErr()) return fail(got.error());
            if (frame.state == SC_MEDIA_NEED_INPUT) {
                auto chunk = readCompressed();
                if (chunk.isErr()) return fail(chunk.error());
                const auto bytes = chunk.value();
                auto fed = command(SC_MP3_FEED, const_cast<uint8_t*>(bytes.data), bytes.size);
                if (fed.isErr()) return fail(fed.error());
            } else if (frame.state == SC_MEDIA_FRAME) {
                if (!frame.sample_rate) return fail(SC_IO);
                decoded_ += double(frame.frames) / frame.sample_rate;
                if (decoded_ > position_) position_ = decoded_;
                if (frame.discard && decoded_ >= seekTo_ && mode_ == bufferedMode_ && prebuffer_)
                    priming_ = true;
                if (!frame.discard) state_ = State::playing;
                return Next::ok(1);
            } else if (frame.state == SC_MEDIA_ENDED) {
                if (mode_ == Mode::live) return fail(SC_IO);
                auto done = release();
                if (done.isErr()) return fail(done.error());
                position_ = decoded_;
                state_ = State::ended;
                return Next::ok(0);
            }
        }
        return Next::ok(1);
    }
};
}
