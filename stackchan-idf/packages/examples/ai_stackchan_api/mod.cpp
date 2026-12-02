#include "stackchan/koe.hpp"
#include "stackchan/responses_text.hpp"
#include "stackchan/web_json.hpp"

namespace {
using namespace stackchan;
using namespace stackchan::web;
#ifdef STACKCHAN_AI_LAN_FIXTURE
HttpServerService<12> server;
#else
HttpServerService<11> server;
#endif
ai::ResponsesTextSession session;
char form[4096 * 3];
StackchanContext* robot;
constexpr Text failed = "問題が発生しました";
constexpr Text instructions =
    R"PROMPT(You are "スタックちゃん(Stack-chan)", the palm sized super kawaii companion robot baby. You must response in a short sentense.
ぼく、スタックちゃん！ねえ、お話しようよ！)PROMPT";
#ifdef STACKCHAN_AI_LAN_FIXTURE
constexpr Text providerUrl = STACKCHAN_AI_LAN_FIXTURE;
#endif
Text chat(StackchanContext& ctx, Text input) {
    ctx.ui.showBalloon("Now thinking...");
#ifdef STACKCHAN_AI_LAN_FIXTURE
    auto answer = session.runLocal(ctx, providerUrl, instructions, input);
#else
    auto answer = session.run(ctx, instructions, input);
#endif
    ctx.ui.hideBalloon();
    if (answer.isOk() && voice::speakJapanese(ctx.audio.speaker, answer.value()).isOk())
        return answer.value();
    voice::speakJapanese(ctx.audio.speaker, "わかりません！");
    return failed;
}
Response handle(StackchanContext& ctx, const Request& req) {
    auto path = req.pathname();
    if (equal(path, "/"))
        return Response::text("Hello! Stach-chan web server.");
    if (equal(path, "/face")) {
        if (req.method == SC_POST) {
            Text value;
            if (!formValue(req.body, "expression", form, sizeof(form), value))
                value = {};
            int index = 0;
            bool negative = value.size && value.data[0] == '-';
            for (unsigned i = negative ? 1 : 0; i < value.size; ++i) {
                if (value.data[i] < '0' || value.data[i] > '9' || index > 99) {
                    index = 100;
                    break;
                }
                index = index * 10 + value.data[i] - '0';
            }
            if (negative && index)
                index = 8 - index;
            const Emotion emotions[] = {Emotion::neutral, Emotion::happy, Emotion::sleepy, Emotion::doubtful,
                                        Emotion::sad,     Emotion::angry, Emotion::cold,   Emotion::hot};
            const Text effects[] = {{}, "heart", "sleepy", "sweat", "tear", "angry", {}, {}};
            ctx.ui.removeEffect();
            if (index >= 0 && index < 8) {
                ctx.face.setEmotion(emotions[index]);
                if (effects[index].size)
                    ctx.ui.addEffect(effects[index], index == 2   ? sc_effect_rect{10, 20, 50, 60}
                                                     : index == 3 ? sc_effect_rect{20, 20, 72, 100}
                                                     : index == 4 ? sc_effect_rect{20, 20, 200, 60}
                                                                  : sc_effect_rect{20, 20, 40, 40});
            }
        }
        return Response::text("OK");
    }
    bool speech = equal(path, "/speech");
    if (speech || equal(path, "/chat")) {
        Text text;
        if (!formValue(req.body, speech ? Text("say") : Text("text"), form, sizeof(form), text) || !text.size)
            return Response::text("Invalid form data", 400);
        if (speech)
            return voice::speakJapanese(ctx.audio.speaker, text).isOk()
                       ? Response::text("OK")
                       : Response::text("Internal Server Error", 500);
        return Response::text(chat(ctx, text));
    }
    return Response::text("Not Implemented", 501);
}
void buttonA(const InputEvent& e) {
    if (!robot || !e.pressed)
        return;
    robot->ui.showBalloon("TTS test...");
    voice::speakJapanese(robot->audio.speaker, "TTSテスト。TTSテスト");
    robot->ui.hideBalloon();
}
void buttonB(const InputEvent& e) {
    if (robot && e.pressed && server.reserve(true).isOk()) {
        chat(*robot, "おはようございます");
        server.reserve(false);
    }
}
unsigned registeredButtons{};
Status close(StackchanContext& ctx);
Status start(StackchanContext& ctx) {
    robot = &ctx;
    session.reset();
    const Text get[]{"/", "/face", "/apikey", "/apikey_set", "/role_get", "/setting"};
    const Text post[]{"/face", "/speech", "/chat", "/role_set", "/setting"};
    for (auto path : get)
        server.route(SC_GET, path, handle);
    for (auto path : post)
        server.route(SC_POST, path, handle);
#ifdef STACKCHAN_AI_LAN_FIXTURE
    server.route(SC_GET, "/__fixture", [](StackchanContext& ctx, const Request& request) {
        if (equal(request.uri, "/__fixture?audio=1")) {
            auto measured = ctx.audio.speaker.runtime.playbackStats();
            if (measured.isErr()) return Response::text("No playback statistics", 503);
            static sc_audio_stats report;
            report = measured.value();
            return Response::text({reinterpret_cast<const char*>(&report), sizeof(report)});
        }
        return Response::text(providerUrl);
    });
#endif
    auto opened = server.openWithBusyReply(8080, SC_POST, "/chat", "お話中です");
    if (opened.isErr()) {
        robot = nullptr;
        return opened;
    }
    ButtonInput* buttons[]{&ctx.input.button.a, &ctx.input.button.b};
    InputListener listeners[]{buttonA, buttonB};
    for (unsigned i = 0; i < 2; ++i) {
        auto available = buttons[i]->available();
        if (available.isOk() && available.value()) {
            auto status = buttons[i]->onEvent(listeners[i]);
            if (status.isErr()) {
                close(ctx);
                return status;
            }
            registeredButtons |= 1u << i;
        }
    }
    auto status = ctx.lifecycle.schedule(20);
    if (status.isErr())
        close(ctx);
    return status;
}
Status poll(StackchanContext& ctx) {
    auto status = server.poll(ctx);
    return status.isErr() ? status : ctx.lifecycle.schedule(20);
}
Status close(StackchanContext& ctx) {
    if (registeredButtons & 1)
        ctx.input.button.a.onEvent(nullptr);
    if (registeredButtons & 2)
        ctx.input.button.b.onEvent(nullptr);
    registeredButtons = 0;
    ctx.lifecycle.cancelTimer();
    robot = nullptr;
    session.reset();
    return server.close();
}
constexpr Mod mod{nullptr, start, nullptr, close, nullptr, poll};
} // namespace
STACKCHAN_MOD(mod)
