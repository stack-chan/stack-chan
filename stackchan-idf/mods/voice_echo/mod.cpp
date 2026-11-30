#include "stackchan/context.hpp"
#include "stackchan/mod_host.hpp"

#include <memory>
#include <new>

namespace {
using namespace stackchan;
using AudioResult = Result<Unit, voice::Failure>;
constexpr voice::PcmFormat format{16000, 1};
constexpr size_t samplesPerBlock = 1600;
constexpr size_t blocks = 8;

AudioResult checked(voice::Status status) {
    if (const auto* error = std::get_if<voice::Failure>(&status)) return AudioResult::err(*error);
    return AudioResult::ok({});
}

AudioResult echo(StackchanContext& ctx) {
    auto& runtime = ctx.audio.microphone.runtime;
    if (&runtime != &ctx.audio.speaker.runtime) return AudioResult::err(voice::Failure::unsupported_capability);
    auto pcm = std::unique_ptr<int16_t[]>(new (std::nothrow) int16_t[samplesPerBlock * blocks]);
    if (!pcm) return AudioResult::err(voice::Failure::resource_exhausted);

    auto acquired = checked(runtime.acquire({100, samplesPerBlock * sizeof(int16_t)}));
    if (acquired.isErr()) return acquired;
    ctx.face.setEmotion(Emotion::doubtful);
    auto result = checked(runtime.setInputEnabled(true)).andThen([&](Unit) {
            for (size_t i = 0; i < blocks; ++i) {
                auto read = checked(ctx.audio.microphone.read(format, pcm.get() + i * samplesPerBlock, samplesPerBlock));
                if (read.isErr()) return read;
            }
            return checked(runtime.setInputEnabled(false));
        }).andThen([&](Unit) {
            ctx.face.setEmotion(Emotion::happy);
            for (size_t i = 0; i < blocks; ++i) {
                auto played = checked(ctx.audio.speaker.write(format, pcm.get() + i * samplesPerBlock, samplesPerBlock));
                if (played.isErr()) return played;
            }
            return AudioResult::ok({});
        });
    auto released = checked(runtime.release());
    return result.isErr() ? result : released;
}
}

stackchan::Mod<stackchan::StackchanContext> stackchan_selected_mod() {
    using namespace stackchan;
    return {nullptr, [](StackchanContext& ctx, ModScope& scope) {
        ctx.input.touch.onTouchEnded = [&ctx] {
            auto result = echo(ctx);
            ctx.face.setEmotion(result.isOk() ? Emotion::neutral : Emotion::sad);
        };
        scope.own([&ctx] {
            ctx.input.touch.onTouchEnded = {};
            ctx.face.setEmotion(Emotion::neutral);
        });
        return ModResult::ok({});
    }};
}
