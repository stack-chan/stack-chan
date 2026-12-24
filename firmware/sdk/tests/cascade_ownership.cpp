#include "stackchan/cascaded_conversation.hpp"
#include <cassert>
#include <cstring>

using namespace stackchan;
using namespace stackchan::voice;
namespace {
unsigned leases, releases, drains;
CascadedConversation* active{};
enum class CancelAt : uint8_t { none, open, read, drain } cancelAt{};
void cancel(CancelAt where) {
    if (cancelAt == where) {
        cancelAt = CancelAt::none;
        assert(active->interrupt().isOk());
    }
}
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
    ProviderResult<Synthesis*> open(const Options&) override {
        cancel(CancelAt::open);
        return ProviderResult<Synthesis*>::ok(this);
    }
    AudioSource& output() override { return *this; }
    PcmFormat format() const override { return {16000, 1}; }
    ProviderStatus write(Text) override { return ProviderStatus::ok({}); }
    ProviderStatus flush() override { return ProviderStatus::ok({}); }
    ProviderStatus endInput() override { return ProviderStatus::ok({}); }
    ProviderResult<uint32_t> read(int16_t*, uint32_t) override {
        cancel(CancelAt::read);
        return ProviderResult<uint32_t>::ok(0);
    }
    void close() override { ++closes; }
};
} // namespace
extern "C" int32_t stackchan_call(uint32_t op, void*, uint32_t) {
    if (op == SC_AUDIO_ACQUIRE)
        ++leases;
    if (op == SC_AUDIO_RELEASE)
        ++releases;
    if (op == SC_AUDIO_DRAIN) {
        ++drains;
        cancel(CancelAt::drain);
    }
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

    active = &conversation;
    const CancelAt interruptions[] = {CancelAt::open, CancelAt::read, CancelAt::drain};
    for (auto step : interruptions) {
        auto pipeline = Pipeline::create(options);
        assert(pipeline.start().isOk());
        auto pending = pipeline.submit({Role::user, {&content, 1}}).value();
        conversation.prepareAgent();
        assert(conversation.collectAgent(pending.id).isOk());
        const auto closes = speech.closes;
        cancelAt = step;
        auto opened = conversation.openReply("voice", {16000});
        if (step == CancelAt::open)
            assert(opened.isErr());
        else {
            assert(opened.isOk() && conversation.writeReply().isOk() && conversation.sealReply().isOk());
            auto read = conversation.readReply(&sample, 1);
            if (step == CancelAt::read)
                assert(read.isErr());
            else {
                assert(read.isOk() && !read.value());
                assert(conversation.drainTurn(pending.id).isErr());
            }
        }
        assert(pending.done().value().status == TurnStatus::interrupted);
        assert(!conversation.reply().size);
        assert(pipeline.close().isOk());
        assert(speech.closes == closes + 1 && leases == releases);
    }
}
