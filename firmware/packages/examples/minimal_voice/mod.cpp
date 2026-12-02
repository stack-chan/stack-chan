#include "stackchan/cascaded_conversation.hpp"
#include "stackchan/openai_speech_tts.hpp"
#include "stackchan/preferences.hpp"
#include "stackchan/responses_model.hpp"
#include "stackchan/tool_agent.hpp"
#include "stackchan/whisper_stt.hpp"

namespace {
using namespace stackchan;
using namespace stackchan::voice;
constexpr Text questions[]{"Hello.", "What did I just say?"};
struct NoTools final : ToolSet {
    View<FunctionDefinition> definitions() const override { return {}; }
    ProviderResult<FunctionOutput> execute(const FunctionCall&, const ToolContext&) override {
        return ProviderResult<FunctionOutput>::err({Failure::Code::toolFailed, "Unknown tool"});
    }
};
class ScheduledAgent final : public Agent {
  public:
    ToolAgent<> turns;
    ScheduledAgent(LLM& model, ToolSet& tools) : turns(model, tools, "Reply in one short sentence.", 1) {}
    AgentResult run(const AgentRequest&, const AgentOptions&) override { return turns.result(); }
};
template <size_t N> Text setting(Text name, PreferenceBuffer<N>& storage, Text fallback = {}) {
    if (Preference::get("ai", name, storage).isOk() && storage.header.kind == SC_PREF_TEXT &&
        storage.header.length)
        return storage.text();
    return fallback;
}
#ifndef STACKCHAN_MINIMAL_FIXTURE_ORIGIN
constexpr Text modelUrl = "https://api.openai.com/v1/responses",
               speechUrl = "https://api.openai.com/v1/audio/speech";
#else
constexpr Text modelUrl = STACKCHAN_MINIMAL_FIXTURE_ORIGIN "/v1/responses",
               speechUrl = STACKCHAN_MINIMAL_FIXTURE_ORIGIN "/v1/audio/speech";
#endif
class App {
    using Pipeline = ConversationPipeline<CascadedConversation>;
    enum class Step : uint8_t { submit, begin, model, answer, synthesize, play, drain };
    ResponsesModel::Workspace ws_;
    ResponsesModel model_;
    NoTools tools_;
    ScheduledAgent agent_;
    WhisperSTT<320> stt_;
    OpenAISpeechTTS tts_;
    CascadedConversation conversation_;
    Pipeline pipeline_;
    Step step_ = Step::submit;
    unsigned turn_{};
    ConversationSubmission pending_{};
    InputContent message_[2]{{InputContent::Type::text, questions[0]},
                             {InputContent::Type::text, questions[1]}};
    web::Buffer<32768> saved_{web::ReserveBuffer{}};
    InputItem history_[2]{InputMessage{}, InputMessage{}};
    MonoPcm<960> pcm_{24000, {}};
    bool finished_{};
    Status saveHistory() {
        auto result = agent_.turns.result();
        saved_.clear();
        for (uint32_t i = 0; i < result.appended.size; ++i) {
            if (i)
                saved_.byte(',');
            if (!voice::responses::item(saved_, result.appended.data[i], model_.identity()) || !saved_.good())
                return Status::err(SC_LIMIT);
        }
        history_[0] = InputMessage{Role::user, {message_, 1}};
        history_[1] = ProviderItem{{}, model_.identity(), saved_.text(), true};
        return conversation_.setHistory({history_, saved_.text().size ? 2u : 1u});
    }

  public:
    App(StackchanContext& ctx, Text key, Text model)
        : model_(key, model, ws_, modelUrl), agent_(model_, tools_), stt_(key), tts_(key, "tts-1", speechUrl),
          conversation_(stt_, agent_, tts_),
          pipeline_(Pipeline::create(
              {ctx.audio.microphone, ctx.audio.speaker, conversation_, {250, 24000}, true})) {}
    Status start() {
        if (pipeline_.capabilities().submitCompletion != Capabilities::SubmitCompletion::playback)
            return Status::err(SC_UNAVAILABLE);
        auto muted = pipeline_.setMicrophoneMuted(true);
        return muted.isErr() ? muted : pipeline_.start();
    }
    Status stop(CloseOptions options = {}) {
        auto result = pipeline_.close(options);
        finished_ = true;
        return result.isOk() ? Status::ok({}) : Status::err(result.error());
    }
    bool finished() const { return finished_; }
    Status next(StackchanContext& ctx) {
        switch (step_) {
        case Step::submit: {
            auto submission = pipeline_.submit({Role::user, {message_ + turn_, 1}});
            if (submission.isErr())
                return Status::err(submission.error());
            pending_ = submission.value();
            if (pending_.completion != ConversationSubmission::Completion::playback)
                return Status::err(SC_UNAVAILABLE);
            step_ = Step::begin;
            break;
        }
        case Step::begin:
            agent_.turns.begin(conversation_.prepareAgent(), {});
            step_ = Step::model;
            break;
        case Step::model:
            if (agent_.turns.advance())
                step_ = Step::answer;
            break;
        case Step::answer: {
            auto status = conversation_.collectAgent(pending_.id);
            if (status.isErr())
                return status;
            step_ = Step::synthesize;
            break;
        }
        case Step::synthesize: {
            auto status = conversation_.openReply("alloy", {24000, 1});
            if (status.isOk())
                status = conversation_.writeReply();
            if (status.isOk())
                status = conversation_.sealReply();
            if (status.isErr())
                return status;
            step_ = Step::play;
            break;
        }
        case Step::play: {
            auto read = conversation_.readReply(pcm_.samples, 960);
            if (read.isErr())
                return Status::err(read.error());
            if (read.value())
                return ctx.audio.speaker.write(pcm_, read.value());
            step_ = Step::drain;
            break;
        }
        case Step::drain: {
            auto drained = conversation_.drainTurn(pending_.id);
            if (drained.isErr())
                return drained;
            auto done = pending_.done();
            if (done.isErr() || done.value().status != TurnStatus::completed)
                return Status::err(SC_IO);
            if (++turn_ == 2)
                return stop({CloseOptions::Mode::drain, 5000});
            auto saved = saveHistory();
            if (saved.isErr())
                return saved;
            step_ = Step::submit;
            break;
        }
        }
        return Status::ok({});
    }
};
alignas(App) uint8_t storage[sizeof(App)];
App* app{};
PreferenceBuffer<1024> keyStorage;
PreferenceBuffer<128> modelStorage;
Status close(StackchanContext&) {
    if (!app)
        return Status::ok({});
    auto status = app->stop();
    app->~App();
    app = nullptr;
    return status;
}
Status create(StackchanContext& ctx) {
    if (app)
        return Status::err(SC_BUSY);
#ifdef STACKCHAN_MINIMAL_FIXTURE_ORIGIN
    Text key = "fixture", model = "fixture-model";
#else
    auto key = setting("token", keyStorage), model = setting("model", modelStorage, "gpt-4o-mini");
#endif
    if (!key.size)
        return Status::err(SC_INVALID);
    auto network = ctx.connectivity.wait(20000);
    if (network.isErr() || network.value() != NetworkState::connected)
        return Status::err(SC_UNAVAILABLE);
    app = new (ResponsesPlacement{storage}) App(ctx, key, model);
    auto result = app->start();
    if (result.isOk())
        result = ctx.lifecycle.schedule(1);
    if (result.isErr())
        close(ctx);
    return result;
}
Status tick(StackchanContext& ctx) {
    if (!app)
        return Status::ok({});
    auto result = app->next(ctx);
    if (result.isOk() && !app->finished())
        result = ctx.lifecycle.schedule(1);
    if (result.isErr() || app->finished())
        close(ctx);
    return result;
}
constexpr Mod mod{.onContextCreated = create, .onClose = close, .onTimer = tick};
} // namespace
STACKCHAN_MOD(mod)
