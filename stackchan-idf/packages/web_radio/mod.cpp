#include "stackchan/media.hpp"
#include "stackchan/preferences.hpp"

namespace {
using namespace stackchan;
struct Station { const char* key; const char* label; Text url; };
#ifdef STACKCHAN_RADIO_FIXTURE
#define RADIO_URL(value) STACKCHAN_RADIO_FIXTURE value
#else
#define RADIO_URL(value) "http://ice2.somafm.com/" value
#endif
constexpr Station stations[] = {
    {"groovesalad","Groove Salad",RADIO_URL("groovesalad-128-mp3")},
    {"dronezone","Drone Zone",RADIO_URL("dronezone-128-mp3")},
    {"deepspaceone","Deep Space One",RADIO_URL("deepspaceone-128-mp3")},
    {"spacestation","Space Station Soma",RADIO_URL("spacestation-128-mp3")},
    {"secretagent","Secret Agent",RADIO_URL("secretagent-128-mp3")},
    {"beatblender","Beat Blender",RADIO_URL("beatblender-128-mp3")},
    {"indiepop","Indie Pop Rocks!",RADIO_URL("indiepop-128-mp3")},
    {"radioparadise","Radio Paradise",
#ifdef STACKCHAN_RADIO_FIXTURE
      RADIO_URL("mp3-128")
#else
      "http://stream-tx1.radioparadise.com/mp3-128"
#endif
    }
};
media::LivePrebuffer prebuffer;
media::MediaPlayer player(prebuffer);
constexpr unsigned menu = 1;
DrawerChoices<9> choices{{{menu, "web-radio:station", "ラジオ", {}}, SC_DRAWER_CHOICE, 0, 9, "groovesalad"},
                         {{"off", "ラジオ停止", 0, 0}}};
bool pending = true, notes{};
void syncNotes(StackchanContext& ctx) {
    bool playing=player.state()==media::State::playing;
    if (playing==notes) return;
    notes=playing;
    if (playing) ctx.ui.addEffect("music-notes"); else ctx.ui.removeEffect();
}
size_t length(const char* p) { size_t n=0; while (p[n]) ++n; return n; }
Status rootMenu(StackchanContext& ctx) {
    for (unsigned i=0; i<8; ++i) {
        auto& e = choices.options[i + 1];
        detail::copy(e.value, stations[i].key, length(stations[i].key));
        detail::copy(e.label,stations[i].label,length(stations[i].label));
    }
    return ctx.ui.addDrawerItem(choices);
}
float gain() {
    PreferenceBuffer<16> saved{};
    if (Preference::get("tts","volume",saved).isOk() && saved.header.kind == SC_PREF_INT &&
        saved.header.number >= 0 && saved.header.number <= 100)
        return float(saved.header.number) * .002f;
    return .1f;
}
Status select(StackchanContext& ctx, unsigned station) {
    pending = false;
    auto stopped = player.stop();
    syncNotes(ctx);
    if (stopped.isErr()) return stopped;
    return player.open({stations[station].url,media::Mode::live},gain())
        .andThen([&](Unit){ return ctx.lifecycle.schedule(1); });
}
Status setup(StackchanContext& ctx) {
    return rootMenu(ctx).andThen([&](Unit){return ctx.lifecycle.schedule(1);});
}
Status action(StackchanContext& ctx, uint16_t id, Text value) {
    if (id != menu)
        return Status::err(SC_INVALID);
    if (value.size == 3 && !__builtin_memcmp(value.data, "off", 3)) {
        pending=false;
        auto done=player.stop();
        syncNotes(ctx);
        ctx.ui.hideBalloon();
        return done;
    }
    for (unsigned i = 0; i < 8; ++i)
        if (value.size == length(stations[i].key) &&
            !__builtin_memcmp(value.data, stations[i].key, value.size))
            return select(ctx, i);
    return Status::err(SC_INVALID);
}
Status pump(StackchanContext& ctx) {
    if (pending) {
        auto network=ctx.connectivity.network();
        if (network.isErr() || network.value()!=NetworkState::connected) return ctx.lifecycle.schedule(500);
        return select(ctx,0);
    }
    auto before=player.state();
    auto next=player.pump();
    syncNotes(ctx);
    if (next.isErr()) return ctx.ui.showBalloon("Radio error");
    if (before!=player.state()) {
        if (player.state()==media::State::retrying) ctx.ui.showBalloon("Radio reconnecting");
        if (player.state()==media::State::playing) ctx.ui.hideBalloon();
    }
    return next.value() ? ctx.lifecycle.schedule(next.value()) : Status::ok({});
}
Status close(StackchanContext& ctx) {
    ctx.ui.hideBalloon();
    auto stopped=player.stop();
    syncNotes(ctx);
    return stopped;
}
constexpr Mod mod{.onContextCreated = setup, .onClose = close, .onTimer = pump, .onDrawerSelection = action};
}
STACKCHAN_MOD(mod)
