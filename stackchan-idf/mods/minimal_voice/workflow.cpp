#include "workflow.hpp"

namespace stackchan::minimal_voice {
namespace {
using Step = Result<Unit, TurnError>;

Step started(voice::Status status) {
    if (const auto* failure = std::get_if<voice::Failure>(&status))
        return Step::err(StartupFailed{*failure});
    return Step::ok({});
}

Step play(voice::ConversationPipeline& pipeline, std::string text) {
    auto accepted = pipeline.submit({voice::Role::user, {voice::InputText{text}}});
    if (const auto* failure = std::get_if<voice::Failure>(&accepted))
        return Step::err(SubmitFailed{std::move(text), *failure});
    auto* playback = std::get_if<voice::PlaybackSubmission>(&std::get<voice::ConversationSubmission>(accepted));
    if (!playback) return Step::err(PlaybackUnsupported{});
    auto completed = playback->done();
    if (const auto* failure = std::get_if<voice::Failure>(&completed))
        return Step::err(SubmitFailed{std::move(text), *failure});
    auto turn = std::get<voice::TurnResult>(std::move(completed));
    if (turn.status != voice::TurnStatus::completed) return Step::err(TurnIncomplete{std::move(turn)});
    return Step::ok({});
}
}

WorkflowResult runTextConversation(voice::ConversationPipeline& pipeline,
                                   std::initializer_list<std::string_view> prompts) {
    auto supported = pipeline.capabilities().submitCompletion == voice::SubmitCompletion::playback
        ? Step::ok({}) : Step::err(PlaybackUnsupported{});
    auto turns = supported.andThen([&](Unit) { return started(pipeline.setMicrophoneMuted(true)); })
        .andThen([&](Unit) { return started(pipeline.start()); })
        .andThen([&](Unit) {
            for (const auto prompt : prompts) {
                auto result = play(pipeline, std::string(prompt));
                if (result.isErr()) return result;
            }
            return Step::ok({});
        });
    const voice::CloseOptions drain{voice::CloseOptions::Mode::drain, 5000};
    auto closed = pipeline.close(turns.isOk() ? drain : voice::CloseOptions{});
    if (const auto* failure = std::get_if<voice::Failure>(&closed)) {
        std::optional<TurnError> previous;
        if (turns.isErr()) previous = turns.error();
        return WorkflowResult::err(CloseFailed{*failure, std::move(previous)});
    }
    if (turns.isErr()) return WorkflowResult::err(turns.error());
    return WorkflowResult::ok(std::get<voice::CloseResult>(closed));
}
}
