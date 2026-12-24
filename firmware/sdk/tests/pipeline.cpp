#include "stackchan/webrtc_conversation.hpp"
#include <cassert>
#include <cstdio>
#include <string>

using namespace stackchan;
using namespace stackchan::voice;
namespace {
std::string trace;
int openError = SC_OK;
sc_live_status state{};
struct Provider {
    bool fail{};
    Listener events{};
    Status open(SessionOptions options) {
        trace += "O";
        events = options.onEvent;
        events({ConversationEvent::Type::turnStarted, 1});
        return Status::ok({});
    }
    Status setInputEnabled(bool enabled) {
        trace += enabled ? "P" : "p";
        return Status::ok({});
    }
    Result<CloseResult> close(CloseOptions) {
        trace += "C";
        events({ConversationEvent::Type::turnStarted, 2});
        return fail ? Result<CloseResult>::err(SC_IO) : Result<CloseResult>::ok({});
    }
};
} // namespace
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t) {
    switch (op) {
    case SC_AUDIO_ACQUIRE:
        trace += "A";
        break;
    case SC_AUDIO_INPUT:
        trace += *static_cast<uint32_t*>(data) ? "I" : "i";
        break;
    case SC_AUDIO_RELEASE:
        trace += "R";
        break;
    case SC_LIVE_OPEN:
        trace += "L";
        return openError;
    case SC_LIVE_CLOSE:
        trace += "X";
        break;
    case SC_LIVE_MUTE:
        trace += "M";
        break;
    case SC_LIVE_STATUS:
        *static_cast<sc_live_status*>(data) = state;
        break;
    default:
        assert(false);
    }
    return SC_OK;
}
int main() {
    using Pipeline = ConversationPipeline<Provider>;
    for (int scenario = 0; scenario < 4; ++scenario) {
        trace.clear();
        Provider provider{scenario == 2};
        Pipeline* duringOpen{};
        Listener listener{&duringOpen, [](void* p, const ConversationEvent& event) {
                              if (event.type != ConversationEvent::Type::turnStarted)
                                  return;
                              trace += "E";
                              auto pipeline = *static_cast<Pipeline**>(p);
                              if (pipeline)
                                  assert(pipeline->close().isErr());
                          }};
        auto pipeline = Pipeline::create({{}, {}, provider, {}, true, {}, listener});
        if (scenario == 1)
            duringOpen = &pipeline;
        bool cancelled{};
        assert(pipeline.start({&cancelled}).isErr() == (scenario == 1));
        assert(pipeline.start().isErr());
        if (!scenario)
            assert(pipeline.setMicrophoneMuted(false).isOk());
        if (scenario == 3) {
            cancelled = true;
            assert(pipeline.check().isErr());
        }
        assert(pipeline.close().isErr() == provider.fail);
        assert(pipeline.close().isErr() == provider.fail);
        provider.events({ConversationEvent::Type::turnStarted, 3});
        const char* expected[] = {"AiOEipiPICR", "AiOECR", "AiOEipC", "AiOEipCR"};
        assert(trace == expected[scenario]);
        std::puts(trace.c_str());
    }
    trace.clear();
    Provider failed{true};
    PipelineSlot<Provider> slot;
    assert(slot.start({{}, {}, failed}).isOk());
    assert(slot.close().isErr() && !slot);
    failed.events({ConversationEvent::Type::turnStarted, 4});
    assert(slot.start({{}, {}, failed}).isErr());
    assert(trace == "AOiPIC");
    trace.clear();
    Provider fatal{};
    auto fault = Pipeline::create({{}, {}, fatal});
    assert(fault.start().isOk());
    fatal.events(ConversationEvent::failed({}, true));
    assert(fault.check().isErr() && trace == "AOiPICR");
    trace.clear();
    constexpr sc_live_options options{};
    LiveConversation provider{options};
    using Live = ConversationPipeline<decltype(provider)>;
    auto muted = Live::create({{}, {}, provider, {}, true});
    assert(muted.start().isErr() && trace.empty());
    openError = SC_BUSY;
    LiveSession session{options};
    assert(session.start().isErr() && session.close().isOk() && trace == "L");
    openError = SC_OK;
    assert(session.start().isOk() && session.mute(true).isOk());
    assert(session.status().isOk() && session.close().isOk() && trace == "LLM");
    auto pipeline = Live::create({{}, {}, provider});
    assert(pipeline.start().isOk());
    assert(pipeline.submit({Role::user, {}}).isErr());
    auto stop = pipeline.interrupt();
    assert(stop.isOk() && stop.value().history == Interruption::History::restartRequired);
    assert(pipeline.close().value().remoteFinalization == CloseResult::Finalization::unknown);
    assert(trace == "LLMLX");
}
