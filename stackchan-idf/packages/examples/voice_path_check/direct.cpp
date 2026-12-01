#include "controller.hpp"
#include "stackchan/cascaded_conversation.hpp"
#include "stackchan/openai_speech_tts.hpp"
#include "stackchan/responses_model.hpp"
#include "stackchan/tool_agent.hpp"
#include "stackchan/whisper_stt.hpp"

#ifndef STACKCHAN_PATH_SPEECH_KEY
#define STACKCHAN_PATH_SPEECH_KEY ""
#define STACKCHAN_PATH_LLM_KEY ""
#define STACKCHAN_PATH_MODEL ""
#define STACKCHAN_PATH_VOICE "alloy"
#define STACKCHAN_PATH_STT_URL "https://api.openai.com/v1/audio/transcriptions"
#define STACKCHAN_PATH_MODEL_URL "https://api.openai.com/v1/responses"
#define STACKCHAN_PATH_TTS_URL "https://api.openai.com/v1/audio/speech"
#endif
#ifdef STACKCHAN_PATH_CHAT
#include "chat_text.hpp"
#endif

namespace {
using namespace stackchan;
using namespace stackchan::voice;
using Whisper = WhisperSTT<192000>;
union Media {
    Whisper stt;
    ResponsesModel::Workspace model;
#ifdef STACKCHAN_PATH_CHAT
    voice_path::ChatText chat;
#endif
    OpenAISpeechTTS tts;
    Media() {}
};
class Direct final : public STT, public TTS, public Agent {
    struct EmptyTools final : ToolSet {
        View<FunctionDefinition> definitions() const override { return {}; }
        ProviderResult<FunctionOutput> execute(const FunctionCall&, const ToolContext&) override {
            return ProviderResult<FunctionOutput>::err(
                {Failure::Code::unsupportedCapability, "Empty tool set"});
        }
    } tools_;
    Media media_;
    using OneRound = ToolAgent<16, 16, 4096>;
    alignas(OneRound) uint8_t agentStorage_[sizeof(OneRound)];
    alignas(ResponsesModel) uint8_t modelStorage_[sizeof(ResponsesModel)];
    OneRound* agent_{};

  public:
    ProviderResult<Transcription*> open(const STT::Options& opts) override {
        auto* stt = new (ResponsesPlacement{&media_.stt})
            Whisper(STACKCHAN_PATH_SPEECH_KEY, "whisper-1", "ja", STACKCHAN_PATH_STT_URL);
        return stt->open(opts);
    }
    ProviderResult<Synthesis*> open(const TTS::Options& opts) override {
        auto* tts = new (ResponsesPlacement{&media_.tts})
            OpenAISpeechTTS(STACKCHAN_PATH_SPEECH_KEY, "tts-1", STACKCHAN_PATH_TTS_URL);
        return tts->open(opts);
    }
    TTS::Capabilities capabilities() const override {
        return {TTS::Capabilities::Input::segmented, TTS::Capabilities::Output::streaming};
    }
    void begin(const AgentRequest& req) {
#ifdef STACKCHAN_PATH_CHAT
        auto* model = new (ResponsesPlacement{&media_.chat})
            voice_path::ChatText(STACKCHAN_PATH_MODEL, STACKCHAN_PATH_MODEL_URL, STACKCHAN_PATH_LLM_KEY);
#else
        auto* workspace = new (ResponsesPlacement{&media_.model}) ResponsesModel::Workspace;
        auto* model = new (ResponsesPlacement{modelStorage_}) ResponsesModel(
            STACKCHAN_PATH_LLM_KEY, STACKCHAN_PATH_MODEL, *workspace, STACKCHAN_PATH_MODEL_URL, true);
#endif
        agent_ = new (ResponsesPlacement{agentStorage_})
            OneRound(*model, tools_, "Reply in one short sentence. This is an audio path test.", 1);
        agent_->begin(req, {});
    }
    bool advance() { return agent_->advance(); }
    AgentResult run(const AgentRequest&, const AgentOptions&) override { return agent_->result(); }
};
struct Route {
    enum class Step : uint8_t { ready, capture, transcribe, prepare, respond, collect, synthesize, play };
    using Pipeline = ConversationPipeline<CascadedConversation>;
    inline static Step step{};
    inline static uint32_t samples{}, turn{};
    alignas(Direct) inline static uint8_t directMemory[sizeof(Direct)];
    alignas(Pipeline) inline static uint8_t pipelineMemory[sizeof(Pipeline)];
    alignas(CascadedConversation) inline static uint8_t conversationMemory[sizeof(CascadedConversation)];
    inline static Pipeline* pipeline{};
    inline static Direct* provider{};
    inline static CascadedConversation* conversation{};
    inline static MonoPcm<320> input{16000, {}};
    inline static MonoPcm<960> output{24000, {}};
    inline static InputContent user{};
    struct PastTurn {
        char question[1536], answer[4096];
        InputContent input{};
        OutputContent output{};
    };
    static PastTurn history[4];
    inline static InputItem items[8];
    inline static unsigned head{}, count{};
    static Status remember() {
        const auto index = (head + count) % 4;
        auto& past = history[index];
        const auto answer = conversation->reply();
        if (user.text.size > sizeof(past.question) || answer.size > sizeof(past.answer))
            return Status::err(SC_LIMIT);
        detail::copy(past.question, user.text.data, user.text.size);
        detail::copy(past.answer, answer.data, answer.size);
        past.input = {InputContent::Type::text, {past.question, user.text.size}};
        past.output = {OutputContent::Type::outputText, {past.answer, answer.size}};
        if (count == 4)
            head = (head + 1) % 4;
        else
            ++count;
        for (unsigned i = 0; i < count; ++i) {
            auto& turn = history[(head + i) % 4];
            items[2 * i] = InputMessage{Role::user, {&turn.input, 1}};
            items[2 * i + 1] = OutputMessage{{}, Phase::finalAnswer, {&turn.output, 1}};
        }
        return conversation->setHistory({items, 2 * count});
    }
    static uint32_t delay() { return step == Step::ready ? 40 : 1; }
    static Status open(StackchanContext& ctx) {
        if (!Text(STACKCHAN_PATH_SPEECH_KEY).size || !Text(STACKCHAN_PATH_LLM_KEY).size ||
            !Text(STACKCHAN_PATH_MODEL).size)
            return Status::err(SC_UNAVAILABLE);
        head = count = 0;
        provider = new (ResponsesPlacement{directMemory}) Direct;
        conversation = new (ResponsesPlacement{conversationMemory})
            CascadedConversation(*provider, *provider, *provider);
        pipeline = new (ResponsesPlacement{pipelineMemory}) Pipeline(Pipeline::create(
            {ctx.audio.microphone, ctx.audio.speaker, *conversation, voice_path::mediaBudget, true}));
        auto result = pipeline->setVolume(voice_path::volume);
        if (result.isOk())
            result = pipeline->start();
        step = Step::ready;
        if (result.isOk())
            ctx.ui.showBalloon("Audio test: ready: record/send");
        return result;
    }
    static Status close(StackchanContext&) {
        if (!pipeline)
            return Status::ok({});
        auto result = pipeline->close({CloseOptions::Mode::abort});
        pipeline->~Pipeline();
        pipeline = nullptr;
        conversation->~CascadedConversation();
        conversation = nullptr;
        return result.isOk() && result.value().remoteFinalization != CloseResult::Finalization::unknown
                   ? Status::ok({})
                   : Status::err(SC_IO);
    }
    static Status record(StackchanContext& ctx) {
        if (step == Step::ready) {
            auto s = pipeline->setMicrophoneMuted(false);
            if (s.isOk())
                s = conversation->beginSpeech("ptt", {16000, 1});
            if (s.isOk()) {
                step = Step::capture;
                samples = 0;
                ctx.ui.showBalloon("Audio test: recording");
            }
            return s;
        }
        if (step == Step::capture) {
            auto s = pipeline->setMicrophoneMuted(true);
            if (s.isOk())
                s = conversation->finishInput();
            if (s.isOk()) {
                step = Step::transcribe;
                ctx.ui.showBalloon("Audio test: processing");
            }
            return s;
        }
        return Status::ok({});
    }
    static Status tick(StackchanContext& ctx) {
        switch (step) {
        case Step::ready:
            return Status::ok({});
        case Step::capture: {
            if (samples == 96000)
                return record(ctx);
            auto read = ctx.audio.microphone.read(input);
            if (read.isErr())
                return read;
            samples += 320;
            return conversation->appendSpeech({input.samples, 320});
        }
        case Step::transcribe: {
            auto text = conversation->endSpeech();
            if (text.isErr())
                return Status::err(text.error());
            user = {InputContent::Type::text, text.value()};
            auto submit = pipeline->submit({Role::user, {&user, 1}});
            if (submit.isErr())
                return Status::err(submit.error());
            turn = submit.value().id;
            step = Step::prepare;
            return Status::ok({});
        }
        case Step::prepare:
            provider->begin(conversation->prepareAgent());
            step = Step::respond;
            return Status::ok({});
        case Step::respond:
            if (provider->advance())
                step = Step::collect;
            return Status::ok({});
        case Step::collect:
            step = Step::synthesize;
            return conversation->collectAgent(turn);
        case Step::synthesize: {
            auto s = conversation->openReply(STACKCHAN_PATH_VOICE, {24000, 1});
            if (s.isOk())
                s = conversation->writeReply();
            if (s.isOk())
                s = conversation->sealReply();
            step = Step::play;
            return s;
        }
        case Step::play: {
            auto frames = conversation->readReply(output.samples, 960);
            if (frames.isErr())
                return Status::err(frames.error());
            if (frames.value())
                return ctx.audio.speaker.write(output, frames.value());
            auto done = conversation->drainTurn(turn);
            if (done.isOk())
                done = remember();
            if (done.isOk())
                ctx.ui.showBalloon("Audio test: turn completed");
            step = Step::ready;
            return done;
        }
        }
        return Status::err(SC_INVALID);
    }
};
Route::PastTurn Route::history[4]{};
} // namespace
STACKCHAN_MOD(voice_path::Controller<Route>::definition)
