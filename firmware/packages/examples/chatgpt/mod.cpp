#include "stackchan/json_view.hpp"
#include "stackchan/koe.hpp"
#include "stackchan/preferences.hpp"
#include "stackchan/responses_text.hpp"
#include "stackchan/web_json.hpp"
#include "stackchan/websocket.hpp"

namespace {
using namespace stackchan;
constexpr Text instructions = "You are \"スタックちゃん(Stack-chan)\", the palm sized super kawaii companion "
                              "robot baby. You must response in a short sentense.\n"
                              "ぼく、スタックちゃん！ねえ、お話しようよ！";
ai::ResponsesTextSession session;
websocket::Message<SC_WS_MESSAGE_LIMIT> inbox;
web::Buffer<16384> transcript;
web::Buffer<SC_WS_MESSAGE_LIMIT> outgoing;
StackchanContext* robot{};
unsigned buttons{};
uint64_t nextLookUs{};
uint32_t randomState = 0x3a461d25;
bool following{};
Text pending{};

float between(float low, float high) {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return low + (high - low) * (float(randomState >> 8) / 16777216.f);
}
Status saySentence(StackchanContext& ctx, Text sentence) {
    outgoing.clear();
    outgoing.append(R"({"role":"assistant","message":)");
    outgoing.quote(sentence);
    outgoing.byte('}');
    if (!outgoing.good())
        return Status::err(SC_LIMIT);
    auto status = websocket::send(outgoing.text());
    while (status.isOk() && sentence.size) {
        unsigned count = sentence.size > SC_KOE_MAX_TEXT ? SC_KOE_MAX_TEXT : sentence.size;
        while (count < sentence.size && (static_cast<uint8_t>(sentence.data[count]) & 0xc0) == 0x80)
            --count;
        if (!count)
            return Status::err(SC_INVALID);
        status = voice::speakJapanese(ctx.audio.speaker, {sentence.data, count});
        sentence = {sentence.data + count, sentence.size - count};
    }
    return status;
}
bool separator(const char* data) {
    const auto* p = reinterpret_cast<const uint8_t*>(data);
    return (p[0] == 0xe3 && p[1] == 0x80 && p[2] == 0x82) ||
           (p[0] == 0xef && p[1] == 0xbc && (p[2] == 0x81 || p[2] == 0x9f));
}
void chat(StackchanContext& ctx, Text message) {
    if (pending.size)
        return;
#ifdef STACKCHAN_CHATGPT_FIXTURE
    auto result = session.runLocal(ctx, STACKCHAN_CHATGPT_FIXTURE, instructions, message);
#else
    auto result = session.run(ctx, instructions, message);
#endif
    if (result.isOk())
        pending = result.value();
    websocket::latest(inbox.header);
}
void nextSentence(StackchanContext& ctx) {
    unsigned count = 0;
    while (count < pending.size && (pending.size - count < 3 || !separator(pending.data + count)))
        ++count;
    const Text sentence{pending.data, count};
    unsigned consumed = count < pending.size ? count + 3 : count;
    pending = {pending.data + consumed, pending.size - consumed};
    if (count && saySentence(ctx, sentence).isErr())
        pending = {};
    websocket::latest(inbox.header);
}
void button(const InputEvent& event) {
    if (!robot || !event.pressed)
        return;
    if (event.code == SC_BUTTON_A)
        following = !following;
    else if (event.code == SC_BUTTON_B)
        chat(*robot, "おはようございます");
    else if (event.code == SC_BUTTON_C && !pending.size) {
        if (voice::speakJapanese(robot->audio.speaker, "こんにちは。ぼくｽﾀｯｸﾁｬﾝ！").isOk())
            voice::speakJapanese(robot->audio.speaker, "よろしくね。");
        websocket::latest(inbox.header);
    }
}
Status close(StackchanContext& ctx) {
    robot = nullptr;
    pending = {};
    ctx.lifecycle.cancelTimer();
    ButtonInput* inputs[]{&ctx.input.button.a, &ctx.input.button.b, &ctx.input.button.c};
    for (unsigned i = 0; i < 3; ++i)
        if (buttons & (1u << i))
            inputs[i]->onEvent(nullptr);
    buttons = 0;
    following = false;
    session.reset();
    return websocket::close();
}
Status start(StackchanContext& ctx) {
    robot = &ctx;
    inbox.header = {};
    session.reset();
    PreferenceBuffer<SC_WS_URL_LIMIT> pref;
    Text host = "stackchan-base.local";
    if (Preference::get("tts", "host", pref).isOk() && pref.header.kind == SC_PREF_TEXT && pref.header.length)
        host = pref.text();
    web::Buffer<SC_WS_URL_LIMIT> url;
    url.append("ws://");
    url.append(host);
    url.append(":8080");
    if (!url.good())
        return Status::err(SC_LIMIT);
    auto status = websocket::openMessages(url.text());
    if (status.isErr())
        return status;
    ButtonInput* inputs[]{&ctx.input.button.a, &ctx.input.button.b, &ctx.input.button.c};
    for (unsigned i = 0; i < 3; ++i) {
        auto available = inputs[i]->available();
        if (available.isErr())
            return Status::err(available.error());
        if (available.value()) {
            auto bound = inputs[i]->onEvent(button);
            if (bound.isErr())
                return bound;
            buttons |= 1u << i;
        }
    }
    auto clock = ctx.audio.speaker.runtime.timing();
    if (clock.isErr())
        return Status::err(clock.error());
    nextLookUs = clock.value().now_us + 5000000;
    randomState |= static_cast<uint32_t>(clock.value().now_us);
    return ctx.lifecycle.schedule(20);
}
void readPeer(StackchanContext& ctx) {
    const auto previous = inbox.header;
    if (inbox.read().isOk() && inbox.header.connected && inbox.header.revision &&
        (previous.connection != inbox.header.connection || previous.revision != inbox.header.revision)) {
        auto packet = JsonView::parse(inbox.text, inbox.header.length);
        auto text = packet.field("message");
        if (packet.field("role").identifierEquals("user") &&
            transcript.decode(Text{text.data(), static_cast<uint32_t>(text.size())}))
            chat(ctx, transcript.text());
    }
}
Status poll(StackchanContext& ctx) {
    if (pending.size)
        nextSentence(ctx);
    else
        readPeer(ctx);
    auto clock = ctx.audio.speaker.runtime.timing();
    if (clock.isOk() && clock.value().now_us >= nextLookUs) {
        nextLookUs = clock.value().now_us + 5000000;
        if (following)
            ctx.motion.lookAt({between(.4f, 1.f), between(-.4f, .4f), between(-.02f, .2f)});
        else
            ctx.motion.lookAway();
    }
    return ctx.lifecycle.schedule(pending.size ? 1 : 20);
}
constexpr Mod mod{nullptr, start, nullptr, close, nullptr, poll};
} // namespace
STACKCHAN_MOD(mod)
