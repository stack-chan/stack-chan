#pragma once
#include "stackchan/mod.hpp"
namespace default_behavior {
using namespace stackchan;
class AudioTest {
    // Narrowing leaves sizeof(AudioTest) unchanged because the PCM fields need alignment.
    // NOLINTNEXTLINE(performance-enum-size)
    enum Mode : uint32_t { idle, tone, capture, playback } mode_ = idle;
    static constexpr unsigned block = 320, blocks = 100;
    int16_t recorded_[block * blocks]{};
    voice::MonoPcm<block> pcm_{16000, {}};
    unsigned index_{}, phase_{};
    bool owned_{};
    Text pending_{};
    void notify(StackchanContext&, Text msg) { pending_ = msg; }

  public:
    bool feedback(StackchanContext& ctx) {
        if (!pending_.size)
            return false;
        auto msg = pending_;
        pending_ = {};
        ctx.ui.showBalloon(msg);
        return true;
    }
    bool busy() const { return mode_ != idle; }
    void close(StackchanContext& ctx) {
        if (owned_)
            ctx.audio.speaker.runtime.release();
        mode_ = idle;
        owned_ = false;
    }
    void start(StackchanContext& ctx, bool recording) {
        if (busy())
            return;
        auto& io = ctx.audio.speaker.runtime;
        if (io.acquire({7000, 24000}).isErr()) {
            notify(ctx, "audio error");
            return;
        }
        owned_ = true;
        if (io.setInputEnabled(recording).isErr()) {
            close(ctx);
            notify(ctx, "audio error");
            return;
        }
        index_ = phase_ = 0;
        mode_ = recording ? capture : tone;
        notify(ctx, recording ? Text("recording...") : Text("playing tone..."));
    }
    bool tick(StackchanContext& ctx) {
        if (!busy())
            return false;
        Status status = Status::ok({});
        if (mode_ == tone) {
            constexpr int16_t wave[]{0,      2237,   4389,   6371,  8110,  9536,  10594,  11242,
                                     11468,  11242,  10594,  9536,  8110,  6371,  4389,   2237,
                                     0,      -2237,  -4389,  -6371, -8110, -9536, -10594, -11242,
                                     -11468, -11242, -10594, -9536, -8110, -6371, -4389,  -2237};
            for (auto& v : pcm_.samples) {
                v = wave[phase_ >> 27];
                phase_ += 236223201u;
            }
            status = ctx.audio.speaker.write(pcm_);
        } else if (mode_ == capture) {
            status = ctx.audio.microphone.read(pcm_);
            if (status.isOk())
                detail::copy(recorded_ + index_ * block, pcm_.samples, sizeof(pcm_.samples));
        } else {
            detail::copy(pcm_.samples, recorded_ + index_ * block, sizeof(pcm_.samples));
            status = ctx.audio.speaker.write(pcm_);
        }
        if (status.isErr()) {
            close(ctx);
            notify(ctx, "audio error");
            return true;
        }
        if (++index_ != (mode_ == tone ? 20u : blocks))
            return false;
        if (mode_ == capture) {
            if (ctx.audio.speaker.runtime.setInputEnabled(false).isErr()) {
                close(ctx);
                notify(ctx, "audio error");
                return true;
            }
            mode_ = playback;
            index_ = 0;
            notify(ctx, "playing...");
            return false;
        }
        auto ok = ctx.audio.speaker.runtime.drainPlayback().isOk();
        auto text = mode_ == tone ? Text("tone complete") : Text("playback complete");
        close(ctx);
        notify(ctx, ok ? text : Text("audio error"));
        return true;
    }
};
} // namespace default_behavior
