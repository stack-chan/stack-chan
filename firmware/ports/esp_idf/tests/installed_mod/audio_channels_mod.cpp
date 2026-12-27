#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

AudioLease speech;
uint32_t speaking{};
bool checkedTransport{};

Status verifyDock(StackchanContext& ctx) {
    auto media = ctx.audio.acquire(AudioChannel::media);
    if (ctx.conversation.say("こんにちは").isErr() || media.isErr() ||
        media.value().startMedia({40, 2048}).isErr() || ctx.conversation.say("こんにちは").isErr() ||
        media.value().close().isErr())
        return Status::err(SC_IO);
    constexpr uint32_t operations[]{SC_USB_DOCK_START, SC_REMOTE_ACTIVATE};
    for (const auto op : operations) {
        sc_budget budget{40, 2048};
        if (stackchan_call(op, nullptr, 0) != SC_OK ||
            stackchan_call(SC_AUDIO_ACQUIRE, &budget, sizeof(budget)) != SC_OK ||
            stackchan_call(SC_USB_DOCK_POLL, nullptr, 0) != SC_BUSY ||
            stackchan_call(SC_AUDIO_RELEASE, nullptr, 0) != SC_OK ||
            stackchan_call(SC_USB_DOCK_POLL, nullptr, 0) != SC_OK ||
            stackchan_call(SC_AUDIO_ACQUIRE, &budget, sizeof(budget)) != SC_BUSY ||
            stackchan_call(SC_USB_DOCK_CLOSE, nullptr, 0) != SC_OK)
            return Status::err(SC_IO);
    }
    return Status::ok({});
}
Status release(StackchanContext& ctx) {
    const auto sfx = ctx.audio.acquire(AudioChannel::sfx);
    if (sfx.isOk()) {
        sfx.value().playSfx({440, 100});
        return Status::err(SC_IO);
    }
    if (sfx.error() != SC_BUSY || stackchan_call(SC_USB_DOCK_START, nullptr, 0) != SC_BUSY ||
        stackchan_call(SC_REMOTE_ACTIVATE, nullptr, 0) != SC_BUSY)
        return Status::err(SC_IO);
    return speech.close();
}
Status tap(StackchanContext& ctx) {
    if (speaking)
        return speech.abort();
    if (!checkedTransport) {
        const auto checked = verifyDock(ctx);
        if (checked.isErr())
            return checked;
        checkedTransport = true;
    }

    auto opened = ctx.audio.acquire(AudioChannel::speech);
    if (opened.isErr())
        return Status::err(opened.error());
    speech = opened.value();
    auto started = speech.startSay("こんにちは");
    if (started.isErr())
        return Status::err(started.error());
    speaking = started.value();
    if (stackchan_call(SC_USB_DOCK_START, nullptr, 0) != SC_BUSY ||
        stackchan_call(SC_REMOTE_ACTIVATE, nullptr, 0) != SC_BUSY)
        return Status::err(SC_IO);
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
