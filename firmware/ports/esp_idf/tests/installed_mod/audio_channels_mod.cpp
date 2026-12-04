#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

AudioLease speech;
uint32_t speaking{};
Status release(StackchanContext&) {
    return speech.close();
}
Status tap(StackchanContext& ctx) {
    if (speaking)
        return speech.abort();

    auto opened = ctx.audio.acquire(AudioChannel::speech);
    if (opened.isErr())
        return Status::err(opened.error());
    speech = opened.value();
    auto started = speech.startSay("こんにちは");
    if (started.isErr())
        return Status::err(started.error());
    speaking = started.value();
    return ctx.face.setEmotion(Emotion::sleepy);
}
Status ended(StackchanContext& ctx, SpeechEnded event) {
    if (!speaking || event.id != speaking || event.reason == SpeechEndReason::failed || event.status != SC_OK)
        return Status::err(SC_IO);
    speaking = 0;
    auto closed = speech.close();
    if (closed.isErr())
        return closed;
    return ctx.face.setEmotion(event.reason == SpeechEndReason::completed ? Emotion::happy : Emotion::sad);
}

constexpr Mod mod{.onLaunch = nullptr,
                  .onContextCreated = nullptr,
                  .onTouchEnded = tap,
                  .onClose = release,
                  .onSpeechEnded = ended};
} // namespace
STACKCHAN_MOD(mod)
