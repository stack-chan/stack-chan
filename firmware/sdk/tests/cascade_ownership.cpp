#include "stackchan/cascaded_conversation.hpp"
#include <cassert>
#include <cstring>

using namespace stackchan;
using namespace stackchan::voice;
namespace {
unsigned leases, releases, drains;
struct Capture : STT, Transcription, AudioSink {
    Callback<Transcript> callback{};
    unsigned closes{};
    ProviderResult<Transcription*> open(const Options& options) override {
        callback = options.onTranscript;
        return ProviderResult<Transcription*>::ok(this);
    }
    PcmFormat format() const override { return {16000, 1}; }
    AudioSink& input() override { return *this; }
    ProviderStatus write(View<int16_t>) override { return ProviderStatus::ok({}); }
    ProviderStatus finish() override { return ProviderStatus::ok({}); }
    void close() override {
        ++closes;
        callback({"same", "late from close", true});
    }
};
struct Model : Agent {
    unsigned runs{};
    OutputContent content{OutputContent::Type::outputText, "hello"};
    OutputItem item{OutputMessage{{}, Phase::finalAnswer, {&content, 1}}};
    AgentResult run(const AgentRequest&, const AgentOptions&) override {
        ++runs;
        return {{{}, ModelResponse::Status::completed, {&item, 1}}, {}};
    }
};
struct Speech : TTS, Synthesis, AudioSource {
    unsigned closes{};
    Capabilities capabilities() const override { return {}; }
    ProviderResult<Synthesis*> open(const Options&) override { return ProviderResult<Synthesis*>::ok(this); }
    AudioSource& output() override { return *this; }
    PcmFormat format() const override { return {16000, 1}; }
    ProviderStatus write(Text) override { return ProviderStatus::ok({}); }
    ProviderStatus flush() override { return ProviderStatus::ok({}); }
    ProviderStatus endInput() override { return ProviderStatus::ok({}); }
    ProviderResult<uint32_t> read(int16_t*, uint32_t) override { return ProviderResult<uint32_t>::ok(0); }
    void close() override { ++closes; }
};
} // namespace
extern "C" int32_t stackchan_call(uint32_t op, void*, uint32_t) {
    if (op == SC_AUDIO_ACQUIRE)
        ++leases;
    if (op == SC_AUDIO_RELEASE)
        ++releases;
    if (op == SC_AUDIO_DRAIN)
        ++drains;
    return SC_OK;
}
int main() {
    Capture capture;
    Model model;
    Speech speech;
    CascadedConversation conversation(capture, model, speech);
    using Pipeline = ConversationPipeline<CascadedConversation>;
    unsigned transcripts{};
    Listener listener{&transcripts, [](void* value, const ConversationEvent& event) {
                          if (event.type == ConversationEvent::Type::inputTranscript)
                              ++*static_cast<unsigned*>(value);
                      }};
    const PipelineOptions<CascadedConversation> options{{}, {}, conversation, {}, false, {}, listener};
    auto first = Pipeline::create(options);
    assert(first.start().isOk());
    assert(conversation.beginSpeech("same", {16000}).isOk());
    const auto stale = capture.callback;
    assert(first.interrupt().isOk());
    assert(!transcripts && capture.closes == 1);
    auto second = Pipeline::create(options);
    assert(second.start().isOk());
    assert(conversation.beginSpeech("same", {16000}).isOk());
    assert(conversation.finishInput().isOk());
    stale({"same", "yesterday", true});
    assert(!transcripts);
    capture.callback({"same", "today", true});
    const auto text = conversation.endSpeech();
    assert(text.isOk() && text.value().size == 5 && !std::memcmp(text.value().data, "today", 5));
    assert(transcripts == 1 && capture.closes == 2);
    InputContent content{InputContent::Type::text, text.value()};
    auto oldSubmission = second.submit({Role::user, {&content, 1}}).value();
    assert(second.interrupt().isOk());
    assert(oldSubmission.done().value().status == TurnStatus::interrupted);
    auto third = Pipeline::create(options);
    assert(third.start().isOk());
    auto submission = third.submit({Role::user, {&content, 1}}).value();
    conversation.prepareAgent();
    assert(conversation.collectAgent(oldSubmission.id).isErr() && !model.runs);
    assert(conversation.collectAgent(submission.id).isOk() && model.runs == 1);
    assert(conversation.openReply("voice", {16000}).isOk());
    assert(conversation.writeReply().isOk());
    assert(conversation.sealReply().isOk());
    int16_t sample;
    assert(!conversation.readReply(&sample, 1).value());
    assert(conversation.drainTurn(oldSubmission.id).isErr() && !drains);
    assert(third.close({CloseOptions::Mode::drain}).isOk());
    conversation.confirmPlayback(oldSubmission.id);
    assert(submission.done().isErr());
    conversation.confirmPlayback(submission.id);
    assert(submission.done().value().status == TurnStatus::completed);
    assert(speech.closes == 1 && leases == 3 && releases == leases && transcripts == 1);
}
