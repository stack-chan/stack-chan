#include "workflow.hpp"
#include "../../components/voice/tests/test_ports.hpp"
#include <cassert>

using namespace stackchan;
using namespace voice::test;
using namespace minimal_voice;

struct TranscriptBackend : Backend {
    bool interruptTurn = false;
    std::vector<std::string> completed;
    voice::Outcome<voice::ConversationSubmission> submit(const voice::InputMessage& message) override {
        const std::string text = std::get<voice::InputText>(message.content.at(0)).text;
        return voice::PlaybackSubmission{"turn", [this, text]() -> voice::Outcome<voice::TurnResult> {
            completed.push_back(text);
            return voice::TurnResult{"turn", interruptTurn ? voice::TurnStatus::interrupted : voice::TurnStatus::completed};
        }};
    }
};

int main() {
    Runtime device;
    TranscriptBackend backend;
    {
        auto pipeline = voice::ConversationPipeline::create({{device}, {device}, backend});
        auto result = runTextConversation(pipeline, {"Hello.", "What did I just say?"});
        assert(result.isOk() && result.value().reason == voice::CloseResult::Reason::drained);
        assert((backend.completed == std::vector<std::string>{"Hello.", "What did I just say?"}));
        assert(backend.closes == 1 && device.leases == 0 && !device.enabled.back());
    }
    {
        backend.interruptTurn = true;
        auto pipeline = voice::ConversationPipeline::create({{device}, {device}, backend});
        auto result = runTextConversation(pipeline, {"Stop.", "unreachable"});
        assert(result.isErr() && std::holds_alternative<TurnIncomplete>(std::get<TurnError>(result.error())));
        assert(backend.completed.back() == "Stop." && backend.lastClose.mode == voice::CloseOptions::Mode::abort);
    }
    {
        backend.closeFails = true;
        auto pipeline = voice::ConversationPipeline::create({{device}, {device}, backend});
        auto result = runTextConversation(pipeline, {"Stop."});
        const auto& error = std::get<CloseFailed>(result.error());
        assert(error.cause == voice::Failure::cancelled_unconfirmed);
        assert(error.previous && std::holds_alternative<TurnIncomplete>(*error.previous));
    }
    {
        Runtime other;
        backend.caps.submitCompletion = voice::SubmitCompletion::unavailable;
        auto pipeline = voice::ConversationPipeline::create({{other}, {other}, backend});
        auto result = runTextConversation(pipeline, {"unreachable"});
        assert(std::holds_alternative<PlaybackUnsupported>(std::get<TurnError>(result.error())));
        assert(other.leases == 0);
    }
}
