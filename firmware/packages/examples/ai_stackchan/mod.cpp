#include "../../default_behavior/behavior.hpp"
#include "history.hpp"
#include "presentation.hpp"
#include "speech.hpp"
#include "stackchan/cascaded_conversation.hpp"

namespace ai_stackchan {
namespace defaults = default_behavior::app;
constexpr uint16_t endId = 219;
constexpr Text endKey = "ai-end-conversation";
#ifdef STACKCHAN_AI_PTT_FIXTURE_ORIGIN
constexpr Text sttUrl = STACKCHAN_AI_PTT_FIXTURE_ORIGIN "/v1/audio/transcriptions";
constexpr Text modelUrl = STACKCHAN_AI_PTT_FIXTURE_ORIGIN "/v1/responses";
constexpr Text ttsUrl = STACKCHAN_AI_PTT_FIXTURE_ORIGIN "/v1/audio/speech";
#else
constexpr Text sttUrl = "https://api.openai.com/v1/audio/transcriptions";
constexpr Text modelUrl = "https://api.openai.com/v1/responses";
constexpr Text ttsUrl = "https://api.openai.com/v1/audio/speech";
#endif
struct Settings {
    PreferenceBuffer<1024> token;
    PreferenceBuffer<128> model, voice, type;
    template <size_t N>
    static Text get(Text domain, Text name, PreferenceBuffer<N>& storage, Text fallback = {}) {
        if (Preference::get(domain, name, storage).isOk() && storage.header.kind == SC_PREF_TEXT &&
            storage.header.length)
            return storage.text();
        return fallback;
    }
};
struct FaceUi {
    StackchanContext& ctx;
    bool motion() const {
        auto enabled = ctx.ui.faceMotionEnabled();
        return enabled.isOk() && enabled.value();
    }
    void motion(bool enabled) { ctx.ui.setFaceMotionEnabled(enabled); }
    void mouth(bool open) { ctx.face.setMouthOpen(open ? .7f : 0); }
    void heart(bool enabled) {
        if (enabled)
            ctx.ui.addEffect("heart", {20, 20, 32, 32});
        else
            ctx.ui.removeEffect();
    }
    void hideBalloon() { ctx.ui.hideBalloon(); }
    void doubtful() { ctx.face.setEmotion(Emotion::doubtful); }
    void neutral() { ctx.face.setEmotion(Emotion::neutral); }
    void happy() { ctx.face.setEmotion(Emotion::happy); }
};
class App {
    using Pipeline = ConversationPipeline<CascadedConversation>;
    enum class Step : uint8_t {
        idle,
        opening,
        recording,
        recognize,
        thinking,
        agentStep,
        answer,
        synthesize,
        play,
        drain
    };
    StackchanContext& ctx_;
    Settings settings_;
    Text key_, modelName_, voice_;
    bool local_, hasButton_{}, held_{}, heardFinal_{}, hadText_{}, closed_{}, providerNext_{};
    MediaWorkspace workspace_;
    SpeechProviders speech_;
    ResponsesModel model_;
    RobotTools tools_;
    DialogueAgent agent_;
    char reply_[8192];
    CascadedConversation conversation_;
    alignas(Pipeline) uint8_t storage_[sizeof(Pipeline)];
    Pipeline* pipeline_{};
    FaceUi ui_;
    Presentation<FaceUi> view_;
    Step step_{};
    uint64_t defaultAt_{}, now_{};
    uint32_t token_{}, samples_{}, turn_{};
    MonoPcm<320> mic_{16000, {}};
    MonoPcm<960> pcm_{24000, {}};
    InputListener originalButton_{};
    InputContent user_{};
    static bool available(const Result<bool>& r) { return r.isOk() && r.value(); }
    uint64_t clock() {
        auto t = ctx_.audio.speaker.runtime.timing();
        return t.isOk() ? t.value().now_us / 1000 : now_;
    }
    Status arm() {
        if (closed_)
            return Status::ok({});
        uint64_t delay = defaultAt_ && defaultAt_ > now_ ? defaultAt_ - now_ : (defaultAt_ ? 1 : 60000);
        if (step_ != Step::idle)
            delay = 1;
        return ctx_.lifecycle.schedule(uint32_t(delay));
    }
    static void event(void* owner, const ConversationEvent& e) {
        auto& a = *static_cast<App*>(owner);
        auto generation = a.view_.generation();
        if (e.type == ConversationEvent::Type::inputTranscript && e.final) {
            a.heardFinal_ = true;
            a.hadText_ = false;
            for (uint32_t i = 0; i < e.text.size; ++i)
                if (uint8_t(e.text.data[i]) > 32) {
                    a.hadText_ = true;
                    break;
                }
            a.view_.transcript(generation, a.hadText_);
        } else if (e.type == ConversationEvent::Type::turnStarted)
            a.view_.started(generation, e.turnId);
        else if (e.type == ConversationEvent::Type::turnEnded)
            a.view_.ended(generation, e.turnId);
    }
    Status closePipeline() {
        Status status = Status::ok({});
        if (pipeline_) {
            auto closed = pipeline_->close({CloseOptions::Mode::abort});
            if (closed.isErr())
                status = Status::err(closed.error());
            pipeline_->~Pipeline();
            pipeline_ = nullptr;
        }
        turn_ = 0;
        return status;
    }
    void error(Text message) {
        closePipeline();
        held_ = false;
        step_ = Step::idle;
        view_.reset();
        ctx_.ui.showBalloon(message);
    }
    Status ensurePipeline() {
        if (!pipeline_) {
            pipeline_ = new (ResponsesPlacement{storage_}) Pipeline(Pipeline::create({ctx_.audio.microphone,
                                                                                      ctx_.audio.speaker,
                                                                                      conversation_,
                                                                                      {250, 24000},
                                                                                      true,
                                                                                      {},
                                                                                      {this, event}}));
            return pipeline_->start();
        }
        return Status::ok({});
    }
    Status record() {
        if (!held_) {
            view_.reset();
            step_ = Step::idle;
            return Status::ok({});
        }
        auto opened = ensurePipeline();
        if (opened.isErr())
            return opened;
        auto status = pipeline_->setMicrophoneMuted(false);
        if (status.isOk())
            status = conversation_.beginSpeech("ptt", {16000, 1});
        if (status.isOk()) {
            samples_ = 0;
            heardFinal_ = hadText_ = false;
            view_.press();
            step_ = Step::recording;
        }
        return status;
    }
    Status advance() {
        switch (step_) {
        case Step::idle:
            return Status::ok({});
        case Step::opening:
            return record();
        case Step::recording: {
            if (samples_ >= 96000) {
                error("6秒以内で話してね");
                return Status::ok({});
            }
            auto status = ctx_.audio.microphone.read(mic_);
            if (status.isOk())
                status = conversation_.appendSpeech({mic_.samples, 320});
            samples_ += 320;
            return status;
        }
        case Step::recognize: {
            auto text = conversation_.endSpeech();
            if (heardFinal_ && !hadText_) {
                step_ = Step::idle;
                return Status::ok({});
            }
            if (text.isErr())
                return Status::err(text.error());
            user_ = {InputContent::Type::text, text.value()};
            auto accepted = pipeline_->submit({Role::user, {&user_, 1}});
            if (accepted.isErr())
                return Status::err(accepted.error());
            turn_ = accepted.value().id;
            step_ = Step::thinking;
            break;
        }
        case Step::thinking: {
            speech_.beginModel();
            auto status = agent_.begin(conversation_.prepareAgent(), {});
            step_ = Step::agentStep;
            return status;
        }
        case Step::agentStep:
            if (agent_.advance())
                step_ = Step::answer;
            break;
        case Step::answer: {
            auto status = conversation_.collectAgent(turn_);
            if (status.isErr())
                return status;
            step_ = Step::synthesize;
            break;
        }
        case Step::synthesize: {
            auto status = conversation_.openReply(local_ ? Text("default") : voice_, {24000, 1});
            if (status.isOk())
                status = conversation_.writeReply();
            if (status.isOk()) {
                view_.synthesis(view_.generation(), turn_, clock());
                status = conversation_.sealReply();
            }
            step_ = Step::play;
            return status;
        }
        case Step::play: {
            auto result = conversation_.readReply(pcm_.samples, 960);
            if (result.isErr())
                return Status::err(result.error());
            if (result.value())
                return ctx_.audio.speaker.write(pcm_, result.value());
            step_ = Step::drain;
            break;
        }
        case Step::drain: {
            auto status = conversation_.drainTurn(turn_);
            if (status.isErr())
                return status;
            agent_.played();
            step_ = Step::idle;
            turn_ = 0;
            break;
        }
        }
        return Status::ok({});
    }

  public:
    static App* current;
    App(StackchanContext& ctx)
        : ctx_(ctx),
#ifdef STACKCHAN_AI_PTT_FIXTURE_ORIGIN
          key_("fixture"), modelName_("fixture-model"), voice_("alloy"), local_(false),
#else
          key_(Settings::get("ai", "token", settings_.token)),
          modelName_(Settings::get("ai", "model", settings_.model, "gpt-4o-mini")),
          voice_(Settings::get("ai", "voice", settings_.voice, "alloy")),
          local_(responses::same(Settings::get("tts", "type", settings_.type), "sanotts")),
#endif
          speech_(workspace_, key_, local_, sttUrl, ttsUrl),
          model_(key_, modelName_, workspace_.agent.model, modelUrl),
          tools_(ctx_, model_, available(ctx_.camera.available()), workspace_.agent.image),
          agent_(model_, tools_, model_.identity()),
          conversation_(speech_, agent_, speech_, reply_, CascadedConversation::RuntimeStorage{}), ui_{ctx},
          view_(ui_) {
    }
    static Status scheduleDefault(uint32_t delay) {
        auto& a = *current;
        a.now_ = a.clock();
        a.defaultAt_ = a.now_ + delay;
        return a.arm();
    }
    static void buttonEvent(const InputEvent& e) {
        if (current)
            current->press(e.pressed);
    }
    Status open() {
        current = this;
        closed_ = false;
        now_ = clock();
        defaults::scheduler = scheduleDefault;
        defaults::motion.setFaceOverride(
            [] { return current && (current->held_ || current->step_ != Step::idle); });
        auto status = defaults::behavior.onContextCreated(ctx_);
        if (status.isErr())
            return status;
        hasButton_ = available(ctx_.input.button.a.available());
        if (hasButton_) {
            originalButton_ = ctx_.input.button.a.listener;
            status = ctx_.input.button.a.onEvent(buttonEvent);
        } else {
            auto handle = ctx_.ui.addFaceButton({0, 88, 168, 144, 40, 0x21a8, 0x134e, 0xffff, "押して話す"});
            if (handle.isErr())
                return Status::err(handle.error());
            token_ = handle.value();
        }
        if (status.isOk())
            status = ctx_.ui.addDrawerButton({endId, "ai-end-conversation", "会話を終了", {}});
        return status;
    }
    Status press(bool down) {
        if (closed_ || down == held_)
            return Status::ok({});
        held_ = down;
        if (down) {
            if (step_ != Step::idle) {
                auto stopped = closePipeline();
                if (stopped.isErr()) {
                    error("音声対話: cleanup_failed");
                    return arm();
                }
                view_.supersede();
            }
            step_ = Step::opening;
        } else if (step_ == Step::recording) {
            auto status = pipeline_->setMicrophoneMuted(true);
            if (status.isOk())
                status = conversation_.finishInput();
            if (status.isErr())
                error("音声対話: input_failed");
            else {
                view_.release();
                step_ = Step::recognize;
            }
        }
        return arm();
    }
    Status touch(uint32_t token, bool down) {
        return token_ && token == token_ ? press(down) : Status::ok({});
    }
    Status tick() {
        now_ = clock();
        if (!providerNext_ && defaultAt_ && now_ >= defaultAt_) {
            defaultAt_ = 0;
            auto status = defaults::behavior.onTimer(ctx_);
            if (status.isErr())
                return status;
            if (hasButton_ && ctx_.input.button.a.listener != buttonEvent) {
                originalButton_ = ctx_.input.button.a.listener;
                ctx_.input.button.a.onEvent(buttonEvent);
            }
            if (step_ >= Step::recognize && step_ <= Step::synthesize) {
                providerNext_ = true;
                view_.tick(now_);
                return arm();
            }
        }
        providerNext_ = false;
        view_.tick(now_);
        auto status = advance();
        if (status.isErr())
            error("音声対話: provider_failed");
        return arm();
    }
    Status end() {
        held_ = false;
        auto status = closePipeline();
        view_.reset();
        agent_.reset();
        step_ = Step::idle;
        auto scheduled = arm();
        if (status.isErr())
            ctx_.ui.showBalloon("音声対話: cleanup_failed");
        return status.isErr() ? status : scheduled;
    }
    Status close() {
        closed_ = true;
        if (hasButton_)
            ctx_.input.button.a.onEvent(originalButton_);
        if (token_)
            ctx_.ui.removeFaceButton(token_);
        ctx_.ui.removeDrawerButton(endKey);
        auto stopped = end();
        tools_.close();
        defaults::scheduler = nullptr;
        defaults::motion.setFaceOverride(nullptr);
        current = nullptr;
        auto released = defaults::behavior.onClose(ctx_);
        return stopped.isErr() ? stopped : released;
    }
};
App* App::current{};
Status create(StackchanContext& ctx) {
    static App app(ctx);
    return app.open();
}
Status close(StackchanContext&) {
    return App::current ? App::current->close() : Status::ok({});
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (id != endId)
        return defaults::behavior.onDrawerAction(ctx, id);
    ctx.ui.closeDrawer();
    return App::current->end();
}
Status tick(StackchanContext&) {
    return App::current->tick();
}
Status touch(StackchanContext&, uint32_t id, bool down) {
    return App::current->touch(id, down);
}
constexpr Mod mod{.onContextCreated = create,
                  .onClose = close,
                  .onDrawerAction = action,
                  .onTimer = tick,
                  .onDrawerSelection = defaults::behavior.onDrawerSelection,
                  .onFaceButton = touch};
} // namespace ai_stackchan
STACKCHAN_MOD(ai_stackchan::mod)
