#include "stackchan/cascaded_conversation.hpp"
#include "stackchan/openai_speech_tts.hpp"
#include "stackchan/whisper_stt.hpp"

namespace {
using namespace stackchan;
using namespace stackchan::voice;
class FixtureAgent final : public Agent {
    char mutableAnswer_[6]{'a', 'n', 's', 'w', 'e', 'r'};
    OutputContent note_{OutputContent::Type::outputText, "commentary"};
    OutputContent answer_[2]{{OutputContent::Type::outputText, {mutableAnswer_, 6}},
                             {OutputContent::Type::refusal, "!"}};
    OutputItem items_[3]{OutputMessage{{}, Phase::commentary, {&note_, 1}}, FunctionCall{},
                         OutputMessage{{}, Phase::finalAnswer, {answer_, 2}}};

  public:
    void reuse() { mutableAnswer_[0] = 'X'; }
    AgentResult run(const AgentRequest& request, const AgentOptions&) override {
        const auto item = request.input.data[0].input.content.data[0].text;
        if (item.size != 5 || __builtin_memcmp(item.data, "hello", 5))
            return {Failure{Failure::Code::providerFailed, "fixture transcript mismatch"}, {}};
        mutableAnswer_[0] = 'a';
        return {ModelResponse{{}, ModelResponse::Status::completed, {items_, 3}, nullptr}, {}};
    }
};
WhisperSTT<512> stt("fixture");
FixtureAgent agent;
OpenAISpeechTTS tts("fixture");
CascadedConversation conversation(stt, agent, tts);
InputContent input{};
Status start(StackchanContext&) {
    return conversation.open({});
}
Status turn(StackchanContext&) {
    static constexpr int16_t microphone[]{100, -200, 300};
    if (conversation.setInputEnabled(true).isErr() || conversation.beginSpeech("u", {16000, 1}).isErr() ||
        conversation.appendSpeech({microphone, 3}).isErr())
        return Status::err(SC_IO);
    auto spoken = conversation.endSpeech();
    if (spoken.isErr())
        return Status::err(spoken.error());
    input = {InputContent::Type::text, spoken.value()};
    if (conversation.submit({Role::user, {&input, 1}}).isErr())
        return Status::err(SC_BUSY);
    conversation.prepareAgent();
    if (conversation.collectAgent().isErr())
        return Status::err(SC_IO);
    agent.reuse();
    if (conversation.openReply("alloy", {24000, 1}).isErr() || conversation.writeReply().isErr() ||
        conversation.sealReply().isErr())
        return Status::err(SC_IO);
    int16_t audio[4]{};
    auto first = conversation.readReply(audio, 4);
    if (first.isErr() || first.value() != 1 || audio[0] != 0x1234)
        return Status::err(SC_IO);
    auto end = conversation.readReply(audio, 4);
    return end.isOk() && !end.value() ? conversation.drainTurn() : Status::err(SC_IO);
}
Status close(StackchanContext&) {
    return conversation.close({}).map([](CloseResult) { return Unit{}; });
}
constexpr Mod test{nullptr, start, nullptr, close, nullptr, turn};
} // namespace
STACKCHAN_MOD(test)
