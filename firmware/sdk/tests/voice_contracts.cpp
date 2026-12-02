#include "stackchan/voice.hpp"

namespace {
using namespace stackchan;
using namespace stackchan::voice;

bool same(Text left, Text right) {
    if (left.size != right.size) return false;
    for (uint32_t i=0; i<left.size; ++i) if (left.data[i] != right.data[i]) return false;
    return true;
}

class SpeechFixture final : public STT, public Transcription, public AudioSink {
    STT::Options options_{};
    bool heard_{};
public:
    ProviderResult<Transcription*> open(const STT::Options& o) override {
        options_ = o;
        return ProviderResult<Transcription*>::ok(this);
    }
    AudioSink& input() override { return *this; }
    PcmFormat format() const override { return options_.format; }
    ProviderStatus write(View<int16_t> samples) override {
        heard_ = samples.size == 1 && samples.data[0] == 7;
        return ProviderStatus::ok({});
    }
    ProviderStatus finish() override {
        if (!heard_) return ProviderStatus::err({Failure::Code::inputOverrun, "missing evidence"});
        options_.onTranscript({options_.utteranceId, "seven", true});
        return ProviderStatus::ok({});
    }
    void close() override { heard_ = false; }
};
class SynthesisFixture final : public TTS, public Synthesis, public AudioSource {
    bool written_{}, sealed_{}, ready_{};
public:
    TTS::Capabilities capabilities() const override {
        return {TTS::Capabilities::Input::streaming, TTS::Capabilities::Output::streaming};
    }
    ProviderResult<Synthesis*> open(const TTS::Options&) override { return ProviderResult<Synthesis*>::ok(this); }
    AudioSource& output() override { return *this; }
    PcmFormat format() const override { return {16000,1}; }
    ProviderStatus write(Text text) override {
        if (sealed_) return ProviderStatus::err({Failure::Code::cancelled,"sealed"});
        written_ = same(text,"seven");
        return ProviderStatus::ok({});
    }
    ProviderStatus flush() override { ready_ = written_; return ProviderStatus::ok({}); }
    ProviderStatus endInput() override { sealed_ = true; return flush(); }
    ProviderResult<uint32_t> read(int16_t* output, uint32_t capacity) override {
        if (!capacity || !ready_) return ProviderResult<uint32_t>::ok(0);
        output[0] = 7;
        ready_ = false;
        return ProviderResult<uint32_t>::ok(1);
    }
    void close() override { ready_ = written_ = sealed_ = false; }
};
class AgentFixture final : public Agent {
public:
    AgentResult run(const AgentRequest& request, const AgentOptions& options) override {
        auto items = request.input;
        if (items.size != 5 || items.data[0].type != InputItem::Type::inputMessage ||
            items.data[1].type != InputItem::Type::outputMessage ||
            items.data[2].type != InputItem::Type::functionCall ||
            items.data[3].type != InputItem::Type::functionOutput ||
            items.data[4].type != InputItem::Type::providerItem)
            return {Failure{Failure::Code::providerFailed,"history"}, {}};
        auto rgb = items.data[0].input.content.data[0];
        if (rgb.type != InputContent::Type::rgb565be || rgb.width != 1 || rgb.height != 1 ||
            rgb.image.size != 2 || rgb.detail != ImageDetail::high)
            return {Failure{Failure::Code::unsupportedCapability,"image"}, {}};
        if (items.data[1].output.content.data[0].type != OutputContent::Type::refusal ||
            !same(items.data[2].call.callId,items.data[3].functionOutput.callId) ||
            !same(items.data[4].provider.valueJson,"{}"))
            return {Failure{Failure::Code::toolFailed,"tool"}, {}};
        options.onEvent({ResponseEvent::Type::outputTextDelta, "answer", "seven", Phase::finalAnswer});
        return {ModelResponse{"response", ModelResponse::Status::completed, {}}, items};
    }
};

Status run(StackchanContext& ctx) {
    SpeechFixture recognizer;
    SynthesisFixture synth;
    AgentFixture reasoning;
    STT& stt = recognizer;
    TTS& tts = synth;
    Agent& agent = reasoning;

    Text transcript;
    auto session = stt.open({"utterance", {16000,1}, {&transcript, [](void* p,const Transcript& t) {
        if (t.final && same(t.utteranceId,"utterance")) *static_cast<Text*>(p) = t.text;
    }}});
    if (session.isErr()) return Status::err(SC_IO);
    int16_t sample=7;
    auto* capture = session.value();
    auto captured = capture->input().write({&sample,1}).andThen([&](Unit){ return capture->finish(); });
    capture->close();
    if (captured.isErr() || !same(transcript,"seven")) return Status::err(SC_IO);

    constexpr uint8_t pixels[] = {0xfe,0xed};
    InputContent rgb{InputContent::Type::rgb565be, {}, {pixels,2}, 1, 1, ImageDetail::high};
    OutputContent reply{OutputContent::Type::refusal, "no"};
    InputItem history[] = {
        InputMessage{Role::user,{&rgb,1}},
        OutputMessage{"o", Phase::commentary, {&reply,1}},
        FunctionCall{"i","call","sample","{}"}, FunctionOutput{"call","7"}, ProviderItem{"p","test","{}"}
    };
    Text replyText;
    auto response = agent.run({{history,5},"session","turn"}, {{},{&replyText,[](void* dest,const ResponseEvent& e) {
        if (e.phase == Phase::finalAnswer) *static_cast<Text*>(dest) = e.delta;
    }}});
    if (response.status != AgentResult::Status::completed || response.appended.size != 5) return Status::err(SC_IO);
    auto playback = tts.open({"test",{16000,1}});
    auto* stream = playback.value();
    auto flushed = stream->write(replyText).andThen([&](Unit){ return stream->flush(); });
    int16_t played{};
    auto count = stream->output().read(&played,1);
    if (flushed.isErr() || count.isErr() || count.value()!=1 || played!=7) return Status::err(SC_IO);
    stream->endInput();
    auto sealed = stream->write("late");
    stream->close();
    if (!sealed.isErr() || sealed.error().code != Failure::Code::cancelled) return Status::err(SC_IO);
    return ctx.ui.addEffect("heart");
}
constexpr Mod mod{nullptr,run,nullptr,nullptr};
}
STACKCHAN_MOD(mod)
