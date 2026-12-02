#include "stackchan/cascaded_conversation.hpp"
#include "stackchan/openai_speech_tts.hpp"
#include "stackchan/whisper_stt.hpp"
#include <cassert>
#include <cstring>
using namespace stackchan;
using namespace stackchan::voice;
extern "C" int32_t stackchan_call(uint32_t, void*, uint32_t) {
    return SC_UNAVAILABLE;
}
struct FixtureAgent final : Agent {
    OutputContent content[2]{};
    OutputItem message{OutputMessage{}};
    AgentResult run(const AgentRequest&, const AgentOptions&) override {
        return {ModelResponse{{}, ModelResponse::Status::completed, {&message, 1}, nullptr}, {}};
    }
};
int main() {
    OutputContent note[]{{OutputContent::Type::outputText, "private commentary"}};
    OutputContent answer[]{{OutputContent::Type::outputText, "Hello"}, {OutputContent::Type::refusal, "!"}};
    OutputItem items[]{OutputMessage{"a", Phase::commentary, {note, 1}}, FunctionCall{},
                       OutputMessage{"b", Phase::finalAnswer, {answer, 2}}};
    ModelResponse response{{}, ModelResponse::Status::completed, {items, 3}, nullptr};
    char buf[6];
    auto ready = outputText(response, buf, sizeof(buf));
    assert(ready.isOk() && ready.value().size == 6 && !memcmp(buf, "Hello!", 6));
    assert(outputText(response, buf, 5).isErr());
    char unchanged[4] = "old";
    assert(outputText(response, unchanged, sizeof(unchanged)).isErr() && !std::strcmp(unchanged, "old"));
    OutputItem hidden[]{OutputMessage{"a", Phase::commentary, {note, 1}}};
    response.output = {hidden, 1};
    assert(outputText(response, nullptr, 0).value().size == 0);
    response.output = {nullptr, 1};
    assert(outputText(response, buf, sizeof(buf)).isErr());

    FixtureAgent agent;
    WhisperSTT<64> stt("fixture");
    OpenAISpeechTTS tts("fixture");
    static char source[9000], owned[9000];
    std::memset(source, 'x', sizeof(source));
    agent.content[0] = {OutputContent::Type::outputText, {source, sizeof(source)}};
    agent.message = OutputItem(OutputMessage{"a", Phase::unspecified, {agent.content, 1}});
    CascadedConversation legacy(stt, agent, tts), copying(stt, agent, tts, owned);
    auto collect = [](CascadedConversation& dialog) {
        InputContent word{InputContent::Type::text, "next"};
        assert(dialog.close({}).isOk() && dialog.open({}).isOk());
        assert(dialog.submit({Role::user, {&word, 1}}).isOk());
        dialog.prepareAgent();
        return dialog.collectAgent();
    };
    assert(collect(legacy).isOk() && legacy.reply().size == sizeof(source) && legacy.reply().data == source);
    assert(collect(copying).isOk() && copying.reply().size == sizeof(owned) && copying.reply().data == owned);
    source[50] = 'z';
    assert(copying.reply().data[50] == 'x');
    agent.content[0] = {OutputContent::Type::outputText, {source, 6000}};
    agent.content[1] = {OutputContent::Type::refusal, {source + 6000, 3000}};
    agent.message = OutputItem(OutputMessage{"b", Phase::finalAnswer, {agent.content, 2}});
    assert(collect(legacy).isErr() && !legacy.reply().size);
    assert(collect(copying).isOk() && !std::memcmp(owned, source, sizeof(owned)));
    agent.content[1].text = {source, 3001};
    assert(collect(copying).isErr() && !copying.reply().size);
}
