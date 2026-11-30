#pragma once

#include "stackchan/result.hpp"
#include "stackchan/voice.hpp"

#include <initializer_list>
#include <string_view>

namespace stackchan::minimal_voice {

struct PlaybackUnsupported {};
struct StartupFailed { voice::Failure cause; };
struct SubmitFailed { std::string text; voice::Failure cause; };
struct TurnIncomplete { voice::TurnResult turn; };
using TurnError = std::variant<PlaybackUnsupported, StartupFailed, SubmitFailed, TurnIncomplete>;
struct CloseFailed { voice::Failure cause; std::optional<TurnError> previous; };
using WorkflowError = std::variant<TurnError, CloseFailed>;
using WorkflowResult = Result<voice::CloseResult, WorkflowError>;

WorkflowResult runTextConversation(voice::ConversationPipeline& pipeline,
                                   std::initializer_list<std::string_view> prompts);
}
