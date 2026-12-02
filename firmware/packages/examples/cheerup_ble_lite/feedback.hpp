#pragma once
#include "clips.hpp"
#include "stackchan/json_view.hpp"
#include "stackchan/mod.hpp"

namespace cheerup {
using namespace stackchan;
struct Target {
    float yaw{}, pitch{};
    bool cheer{};
    int emotion = -1;
};
struct Playback {
    cheerup::Clip clip{};
    uint32_t offset{};
    voice::MonoPcm<882> chunk{44100, {}};
    void stop(StackchanContext& ctx, bool drain) {
        if (!clip.bytes)
            return;
        auto& audio = ctx.audio.speaker.runtime;
        if (drain)
            audio.drainPlayback();
        else
            audio.abortPlayback();
        audio.release();
        clip = {};
        offset = 0;
    }
    void start(StackchanContext& ctx) {
        auto clock = ctx.audio.speaker.runtime.timing();
        if (clock.isErr())
            return;
        auto data = cheerup::pcm(cheerup::recordings[(clock.value().now_us / 31) % 5]);
        if (data.bytes && ctx.audio.speaker.runtime.acquire({120, 10584}).isOk()) {
            clip = data;
            offset = 0;
        }
    }
    void pump(StackchanContext& ctx) {
        if (!clip.bytes)
            return;
        constexpr uint32_t leadFrames = 44100 * 80 / 1000;
        auto stats = ctx.audio.speaker.runtime.playbackStats();
        uint32_t target = offset / 2 + 2 * 882;
        if (stats.isOk()) {
            auto meter = stats.value();
            const uint32_t played =
                meter.output_sample_rate
                    ? uint32_t(uint64_t(meter.output_frames) * 44100 / meter.output_sample_rate)
                    : 0;
            target = played + leadFrames;
        }
        while (offset < clip.size && offset / 2 < target) {
            unsigned bytes = clip.size - offset;
            if (bytes > sizeof(chunk.samples))
                bytes = sizeof(chunk.samples);
            detail::copy(chunk.samples, clip.bytes + offset, bytes);
            if (ctx.audio.speaker.write(chunk, bytes / 2).isErr()) {
                stop(ctx, false);
                return;
            }
            offset += bytes;
        }
        if (offset == clip.size)
            stop(ctx, true);
    }
};
inline int emotion(JsonView value) {
    float code{};
    if (value.number(code) && code >= 0 && code < 8 && code == int(code))
        return int(code);
    constexpr const char* names[]{"neutral", "angry", "sad", "happy", "sleepy", "doubtful", "cold", "hot"};
    for (int i = 0; i < 8; ++i)
        if (value.identifierEqualsIgnoreCase(names[i]))
            return i;
    return -1;
}
} // namespace cheerup
