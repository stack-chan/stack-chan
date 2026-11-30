#ifdef STACKCHAN_MEDIA_URL
#include "single_source.cpp"
#else
#include "../podcast/player.hpp"
#include "../web_radio/stations.hpp"
#include "controls.hpp"

namespace media_suite {
constexpr uint16_t podcastApp = 1, radioApp = 2;
Controls controls;
media::MediaPlayer radio(podcast_player::prebuffer);
uint16_t activeApp{};
unsigned station{}, page{};
uint64_t radioRetryUs{};
bool listing{};
Locale language = Locale::ja;
constexpr unsigned stationCount = sizeof(web_radio::stations) / sizeof(web_radio::stations[0]);
constexpr unsigned rows = 3;
using State = media::State;

bool radioPlaying() {
    return radio.state() == State::playing;
}
bool radioActive() {
    auto state = radio.state();
    return state == State::connecting || state == State::buffering || state == State::playing ||
           state == State::retrying;
}
void appendMessage(StackchanContext& ctx, podcast_player::Lines& out, Text key,
                   const LocalizationValue* args = nullptr, unsigned count = 0) {
    if (!count) {
        for (const auto& message : messages) {
            if (!same(message.key, key))
                continue;
            const char* label = message.text[unsigned(language)];
            out.append({label, unsigned(podcast_player::length(label))});
            return;
        }
    }
    MessageBuffer<192> buffer;
    auto text = ctx.i18n.localize(key, buffer, args, count);
    if (text.isOk())
        out.append(text.value());
}
Status radioView(StackchanContext& ctx) {
    if (activeApp != radioApp)
        return Status::ok({});
    podcast_player::Lines out;
    out.view.handle = radioApp;
    if (listing) {
        appendMessage(ctx, out, "radio.stations");
        out.append(" ");
        out.number(page + 1);
        out.append("/");
        out.number((stationCount + rows - 1) / rows);
        for (unsigned i = page * rows; i < stationCount && i < (page + 1) * rows; ++i) {
            out.line();
            if (i == station)
                out.append("● ");
            const auto label = web_radio::stations[i].label;
            out.append({label, unsigned(podcast_player::length(label))});
        }
        out.line();
        appendMessage(ctx, out, "podcast.back");
        out.append("     ");
        appendMessage(ctx, out, "podcast.previous");
        out.append("     ");
        appendMessage(ctx, out, "podcast.next");
    } else {
        const char* title = web_radio::stations[station].label;
        LocalizationValue field{"title", Text{title, unsigned(podcast_player::length(title))}};
        appendMessage(ctx, out, "radio.stationField", &field, 1);
        out.line();
        out.line();
        constexpr Text names[]{"podcast.idle",    "podcast.connecting", "podcast.buffering",
                               "podcast.playing", "podcast.paused",     "podcast.retrying",
                               "podcast.ended",   "podcast.playFailed"};
        appendMessage(ctx, out, names[unsigned(radio.state())]);
        out.line();
        out.line();
        out.append("▶                       ■");
    }
    return ctx.ui.miniApps.setView(out.view);
}
Status setup(StackchanContext& ctx) {
    ctx.i18n.useCatalog(messages);
    podcast_player::http.channel = Http::Channel::secondary;
    podcast_player::otherSourcePlaying = radioPlaying;
    auto a = ctx.ui.miniApps.registerApp({podcastApp, "podcast", "Podcast", 1, 0});
    if (a.isErr())
        return a;
    sc_mini_app desc{radioApp, "web-radio", {}, 1, 0};
    MessageBuffer<64> buffer;
    auto name = ctx.i18n.localize("radio.title", buffer);
    if (name.isErr() || !copyLabel(desc.title, name.value()))
        return Status::err(SC_INVALID);
    a = ctx.ui.miniApps.registerApp(desc);
    return a.isErr() ? a : controls.install(ctx);
}
Status create(StackchanContext& ctx, uint16_t handle) {
    activeApp = handle;
    auto locale = ctx.i18n.locale();
    if (locale.isOk())
        language = locale.value();
    if (handle == podcastApp)
        return podcast_player::create(ctx, handle);
    listing = false;
    return radioView(ctx);
}
Status dispose(StackchanContext& ctx, uint16_t handle) {
    activeApp = 0;
    return handle == podcastApp ? podcast_player::dispose(ctx, handle) : Status::ok({});
}
Status touchRadio(StackchanContext& ctx, unsigned x, unsigned y) {
    if (listing) {
        if (y >= 156 && y < 192) {
            if (x >= 4 && x < 96)
                listing = false;
            else if (x >= 104 && x < 200 && page)
                --page;
            else if (x >= 208 && x < 316 && (page + 1) * rows < stationCount)
                ++page;
        } else if (x >= 4 && x < 316 && y >= 34 && (y - 34) % 38 < 34) {
            const unsigned i = page * rows + (y - 34) / 38;
            if (i < (page + 1) * rows && i < stationCount) {
                radio.stop();
                station = i;
                listing = false;
            }
        }
    } else if (x >= 8 && x < 312 && y >= 8 && y < 60) {
        listing = true;
        page = 0;
    } else if (y >= 156 && y < 192) {
        if (x >= 164 && x < 312)
            radio.stop();
        else if (x >= 8 && x < 156 && !radioActive()) {
            auto stopped = podcast_player::player.stop();
            if (stopped.isErr())
                return stopped;
            radio.stop();
            radioRetryUs = 0;
            auto opened = radio.open({web_radio::stations[station].url, media::Mode::live});
            if (opened.isErr())
                return opened;
            ctx.lifecycle.schedule(1);
        }
    }
    podcast_player::syncNotes(ctx);
    return radioView(ctx);
}
Status touch(StackchanContext& ctx, uint16_t x, uint16_t y) {
    if (activeApp == radioApp)
        return touchRadio(ctx, x, y);
    if (activeApp != podcastApp)
        return Status::ok({});
    if (podcast_player::screen == podcast_player::Screen::player &&
        podcast_player::fetch == podcast_player::Fetch::ready && podcast_player::feed.count && y >= 80 &&
        y < 116 && x < 160) {
        auto stopped = radio.stop();
        if (stopped.isErr())
            return stopped;
    }
    return podcast_player::touch(ctx, x, y);
}
uint32_t earlier(uint32_t a, uint32_t b) {
    return a && (!b || a < b) ? a : b;
}
Status advance(StackchanContext& ctx) {
    unsigned delay = podcast_player::advance(ctx);
    auto before = radio.state();
    uint32_t radioDelay = 0;
    if (before == State::retrying && radioRetryUs) {
        auto timing = ctx.audio.speaker.runtime.timing();
        if (timing.isOk() && timing.value().now_us < radioRetryUs)
            radioDelay = unsigned((radioRetryUs - timing.value().now_us + 999) / 1000);
    }
    if (!radioDelay) {
        auto next = radio.pump();
        radioDelay = next.isOk() ? next.value() : 0;
        if (radio.state() == State::retrying) {
            auto timing = ctx.audio.speaker.runtime.timing();
            radioRetryUs = timing.isOk() ? timing.value().now_us + uint64_t(radioDelay) * 1000 : 0;
        }
    }
    delay = earlier(delay, radioDelay);
    if (before != radio.state())
        radioView(ctx);
    podcast_player::syncNotes(ctx);
    delay = earlier(delay, controls.advance(ctx));
    return delay ? ctx.lifecycle.schedule(delay) : Status::ok({});
}
Status select(StackchanContext& ctx, uint16_t action, Text value) {
    if (action != volumeAction)
        return Status::err(SC_INVALID);
    auto saved = controls.select(ctx, value);
    if (saved.isErr())
        return saved;
    return radioActive() ? radio.setVolume(1) : podcast_player::player.setVolume(1);
}
Status toggle(StackchanContext& ctx, uint16_t action) {
    return action == lookAction ? controls.toggle(ctx) : Status::err(SC_INVALID);
}
Status close(StackchanContext& ctx) {
    auto stopped = radio.stop();
    auto podcast = podcast_player::close(ctx);
    auto released = controls.stop(ctx);
    return stopped.isErr() ? stopped : podcast.isErr() ? podcast : released;
}
constexpr Mod mod{.onContextCreated = setup,
                  .onClose = close,
                  .onDrawerAction = toggle,
                  .onTimer = advance,
                  .onMiniAppCreate = create,
                  .onMiniAppDispose = dispose,
                  .onMiniAppTouch = touch,
                  .onDrawerSelection = select};
} // namespace media_suite
STACKCHAN_MOD(media_suite::mod)
#endif
