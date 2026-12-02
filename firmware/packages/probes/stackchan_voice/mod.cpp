#include "stackchan/stackchan_voice_tts.hpp"

namespace {
using namespace stackchan;
voice::StackchanVoiceTTS provider;
voice::Synthesis* session{};
bool leased{};
Status stop(StackchanContext& ctx) {
    if (session) session->close();
    session = nullptr;
    if (!leased) return Status::ok({});
    leased = false;
    return ctx.audio.speaker.runtime.release();
}
Status touch(StackchanContext& ctx) {
    if (leased) return Status::ok({});
    auto status = ctx.audio.speaker.runtime.acquire({100, 2048});
    if (status.isErr()) return status;
    leased = true;
    auto opened = provider.open({"cute", {24000, 1}});
    if (opened.isOk()) session = opened.value();
    if (!session || session->write("こんにちは、スタックチャンです。今日は晴れです。").isErr() ||
        session->endInput().isErr()) status = Status::err(SC_IO);
    else status = ctx.lifecycle.schedule(1);
    if (status.isErr()) stop(ctx);
    return status;
}
Status pump(StackchanContext& ctx) {
    if (!session) return Status::ok({});
    voice::MonoPcm<768> frame;
    frame.sampleRate = 24000;
    auto read = session->output().read(frame.samples, 768);
    if (read.isOk() && !read.value()) return stop(ctx);
    auto status = read.isOk() ? ctx.audio.speaker.write(frame, read.value()) : Status::err(SC_IO);
    if (status.isOk()) status = ctx.lifecycle.schedule(1);
    if (status.isErr()) stop(ctx);
    return status;
}
constexpr Mod mod{nullptr, nullptr, touch, stop, nullptr, pump};
}
STACKCHAN_MOD(mod)
