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
media::MediaPlayer player;
constexpr unsigned menu = 1, off = 2, first = 10;
bool pending = true, notes{};
void syncNotes(StackchanContext& ctx) {
    bool playing=player.state()==media::State::playing;
    if (playing==notes) return;
    notes=playing;
    if (playing) ctx.ui.addEffect("music-notes"); else ctx.ui.removeEffect();
}
size_t length(const char* p) { size_t n=0; while (p[n]) ++n; return n; }
Status rootMenu(StackchanContext& ctx) {
    DrawerButton root{menu, "radio", "ラジオ", {}};
    return ctx.ui.setDrawerButtons(&root,1);
}
Status options(StackchanContext& ctx) {
    DrawerButton entries[9]{{off,"radio-stop","ラジオ停止",{}}};
    for (unsigned i=0; i<8; ++i) {
        auto& e=entries[i+1];
        e.action_id=first+i;
        detail::copy(e.key,stations[i].key,length(stations[i].key));
        detail::copy(e.label,stations[i].label,length(stations[i].label));
    }
    return ctx.ui.setDrawerButtons(entries).andThen([&](Unit){return ctx.ui.openDrawer();});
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
Status action(StackchanContext& ctx,uint16_t id) {
    if (id == menu) return options(ctx);
    auto menuStatus = rootMenu(ctx);
    if (menuStatus.isErr()) return menuStatus;
    if (id == off) {
        pending=false;
        auto done=player.stop();
        syncNotes(ctx);
        ctx.ui.hideBalloon();
        return done;
    }
    return id>=first && id<first+8 ? select(ctx,id-first) : Status::err(SC_INVALID);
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
constexpr Mod mod{nullptr,setup,nullptr,close,action,pump};
}
STACKCHAN_MOD(mod)
