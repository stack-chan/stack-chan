#include "stackchan/voicevox.hpp"

#ifndef STACKCHAN_VOICEVOX_ENGINE
#define STACKCHAN_VOICEVOX_ENGINE "http://voicevox.local:50021"
#endif
#ifndef STACKCHAN_VOICEVOX_STYLE
#define STACKCHAN_VOICEVOX_STYLE 1
#endif
#ifndef STACKCHAN_VOICEVOX_TEXT
#define STACKCHAN_VOICEVOX_TEXT "こんにちは、スタックチャンです。"
#endif

namespace {
using namespace stackchan;
voicevox::VoicevoxTTS provider(STACKCHAN_VOICEVOX_ENGINE, STACKCHAN_VOICEVOX_STYLE);
voice::Synthesis* session = nullptr;
bool leased = false;

Status close(StackchanContext& ctx) {
    if (session) session->close();
    session = nullptr;
    if (!leased) return Status::ok({});
    leased = false;
    return ctx.audio.speaker.runtime.release();
}
Status finish(StackchanContext& ctx, bool ok) {
    auto released = close(ctx);
    if (released.isErr()) return released;
    return ctx.face.setEmotion(ok ? Emotion::neutral : Emotion::sad);
}
Status touch(StackchanContext& ctx) {
    if (session) return Status::ok({});
    auto opened = provider.open({"default", {24000,1}});
    if (opened.isErr()) return finish(ctx, false);
    session = opened.value();
    auto produced = session->write(STACKCHAN_VOICEVOX_TEXT).andThen([](Unit) { return session->endInput(); });
    auto status = produced.isOk() ? ctx.audio.speaker.runtime.acquire({100,2048}) : Status::err(SC_IO);
    leased = status.isOk();
    if (leased) status = ctx.lifecycle.schedule(1);
    return status.isErr() ? finish(ctx, false) : status;
}
Status pump(StackchanContext& ctx) {
    if (!session) return Status::ok({});
    voice::MonoPcm<1024> pcm;
    pcm.sampleRate = 24000;
    auto next = session->output().read(pcm.samples, 1024);
    if (next.isOk() && !next.value()) return finish(ctx, true);
    auto status = next.isOk() ? ctx.audio.speaker.write(pcm, next.value()) : Status::err(SC_IO);
    if (status.isOk()) status = ctx.lifecycle.schedule(1);
    return status.isErr() ? finish(ctx, false) : status;
}
constexpr Mod mod{nullptr, nullptr, touch, close, nullptr, pump};
}
STACKCHAN_MOD(mod)
