#ifdef STACKCHAN_MEDIA_URL
#include "single_source.cpp"
#else
#include "../podcast/player.hpp"
#include "../web_radio/stations.hpp"
#include "artwork.hpp"
#include "controls.hpp"
#include "panel.hpp"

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
Panel panel;
ArtworkSelection artwork;
Page pageKind = Page::player;
StackchanContext* context{};
bool replacing{}, dragging{};
unsigned shownSecond = ~0u;
uint32_t shownState = ~0u;
Text txt(Text key) {
    return translation(key, language);
}
Text txt(const char* key) {
    return txt(stringText(key));
}
unsigned itemCount() {
    if (pageKind == Page::stations)
        return stationCount;
    if (pageKind == Page::shows)
        return podcast_player::showCount;
    return podcast_player::feed.count;
}
Caption clockCaption(unsigned seconds) {
    Caption c;
    constexpr const char* labels[]{"",
                                   "podcast.connecting",
                                   "podcast.buffering",
                                   "",
                                   "podcast.paused",
                                   "podcast.retrying",
                                   "podcast.ended",
                                   "podcast.playFailed"};
    auto label = podcast_player::playbackError ? "podcast.playFailed"
                                               : labels[unsigned(podcast_player::player.state())];
    if (*label) {
        c.add(txt(label));
        c.add("  ");
    }
    c.time(seconds);
    c.add(" / ");
    auto progress = podcast_player::player.progress();
    if (progress.duration > 0 && progress.estimated && podcast_player::feed.count &&
        !podcast_player::feed.items[podcast_player::episode].seconds) {
        auto pattern = txt("podcast.approximate");
        unsigned n = 0;
        while (n < pattern.size && pattern.data[n] != '{')
            ++n;
        c.add({pattern.data, n});
    }
    auto duration = unsigned(progress.duration);
    if (duration)
        c.time(duration);
    else
        c.add("--:--");
    return c;
}
unsigned positionPercent() {
    const auto p = podcast_player::player.progress();
    return p.duration > 0 ? unsigned(100 * (p.position > p.duration ? p.duration : p.position) / p.duration)
                          : 0;
}
unsigned segment{};
bool completePlan{};
void layout(unsigned step) {
    if (pageKind != Page::player) {
        const auto count = itemCount();
        const auto pages = (count + rows - 1) / rows;
        if (step == 0) {
            Caption header;
            header.add(txt(pageKind == Page::stations ? "radio.stations"
                           : pageKind == Page::shows  ? "podcast.feeds"
                                                      : "podcast.episodes"));
            header.add("  ");
            header.number(count ? page + 1 : 0);
            header.add("/");
            header.number(pages);
            panel.label({8, 0, 304, 32}, header.text());
        }
        if (step >= 1 && step <= rows && page * rows + step - 1 < count) {
            unsigned i = step - 1;
            unsigned index = page * rows + i;
            auto title = pageKind == Page::stations ? stringText(web_radio::stations[index].label)
                         : pageKind == Page::shows  ? podcast_player::shows[index].title
                                                    : podcast_player::title(index);
            const auto selected = pageKind == Page::stations ? station
                                  : pageKind == Page::shows  ? podcast_player::show
                                                             : podcast_player::episode;
            Caption name;
            if (selected == index)
                name.add("● ");
            name.add(title);
            panel.button({4, int16_t(34 + 38 * i), 312, 34}, name.text(),
                         Command(unsigned(Command::item0) + i));
        }
        if (step == 4)
            panel.button({4, 156, 92, 36}, txt("podcast.back"), Command::back);
        if (step == 5)
            panel.button({104, 156, 96, 36}, txt("podcast.previous"), Command::previous, page > 0);
        if (step == 6)
            panel.button({208, 156, 108, 36}, txt("podcast.next"), Command::next, page + 1 < pages);
        completePlan = step == 6;
        return;
    }
    const bool isRadio = activeApp == radioApp;
    if (isRadio && step == 0) {
        auto title = field(txt("radio.stationField"), stringText(web_radio::stations[station].label));
        panel.button({8, 8, 304, 52}, title.text(), Command::stations);
        constexpr Text names[]{"podcast.idle",    "podcast.connecting", "podcast.buffering",
                               "podcast.playing", "podcast.paused",     "podcast.retrying",
                               "podcast.ended",   "podcast.playFailed"};
        panel.node(Panel::Kind::paragraph, 1, {12, 68, 296, 72}, bodyColor,
                   txt(names[unsigned(radio.state())]));
    } else if (!isRadio) {
        namespace pp = podcast_player;
        const bool available = pp::fetch == pp::Fetch::ready && pp::feed.count;
        const bool failed = pp::fetch == pp::Fetch::failed;
        if (step == 0) {
            auto show = field(txt("podcast.feedField"), pp::shows[pp::show].title);
            panel.button({80, 4, 232, 26}, show.text(), Command::shows);
        } else if (step == 1) {
            Caption episode;
            if (available) {
                episode.add(pp::title(pp::episode));
                episode.add("  >");
            } else
                episode.add(txt(failed                          ? "podcast.feedFailed"
                                : pp::fetch == pp::Fetch::ready ? "podcast.empty"
                                                                : "podcast.loading"));
            auto title = field(txt("podcast.episodeField"), episode.text());
            panel.button({80, 34, int16_t(failed ? 172 : 232), 64}, title.text(), Command::episodes,
                         available);
            if (failed)
                panel.button({260, 34, 52, 64}, txt("podcast.refresh"), Command::refresh);
        } else if (step == 2) {
            auto art = panel.node(Panel::Kind::box, 1, {8, 8, 64, 64}, surfaceColor, {});
            panel.node(artwork.ready() ? Panel::Kind::artwork : Panel::Kind::note, art, {0, 0, 64, 64},
                       mutedColor, {});
        } else if (step == 3) {
            auto p = pp::player.progress();
            panel.seek({4, 102, 312, 32}, positionPercent(), p.seekable && p.duration > 0);
            panel.clockNode = panel.label({8, 134, 304, 18}, clockCaption(unsigned(p.position)).text());
        }
    }
    if (step != 4)
        return;
    completePlan = true;
    auto state = isRadio ? radio.state() : podcast_player::player.state();
    const bool pause = !isRadio && (state == State::playing || state == State::buffering);
    const bool playable = isRadio ? !radioActive()
                                  : podcast_player::fetch == podcast_player::Fetch::ready &&
                                        podcast_player::feed.count && state != State::connecting;
    panel.button({8, 156, 148, 36}, pause ? "Ⅱ" : "▶", Command::play, playable, true);
    panel.button({164, 156, 148, 36}, "■", Command::stop, state != State::idle, true);
}
void tapped(void*, MainScreenHandle, WidgetHandle);
void slid(void*, MainScreenHandle, WidgetHandle, unsigned, bool);
void closed(void*) {
    panel.screen = {};
    if (!replacing) {
        activeApp = 0;
        dragging = false;
    }
}
void build(void*, MainScreenHandle screen) {
    if (screen.session != panel.screen.session)
        return;
    if (panel.built == panel.count && !completePlan)
        layout(segment++);
    if (panel.built < panel.count) {
        if (panel.buildOne().isErr())
            return;
        const auto& node = panel.nodes[panel.built - 1];
        if (node.kind == Panel::Kind::artwork)
            artwork.attach(node.handle);
    }
    if (panel.built == panel.count && !completePlan)
        screen.schedule(1);
}
Status rebuild(StackchanContext& ctx) {
    if (!activeApp)
        return Status::ok({});
    panel.begin();
    segment = 0;
    completePlan = false;
    replacing = true;
    auto created = ctx.ui.miniApps.openWidgets(
        activeApp, {.onClose = closed, .onTap = tapped, .onTimeout = build, .onSlide = slid});
    replacing = false;
    if (created.isErr())
        return Status::err(created.error());
    panel.screen = created.value();
    return panel.screen.schedule(1);
}
uint32_t stateKey() {
    if (activeApp == radioApp)
        return unsigned(radio.state());
    return unsigned(podcast_player::fetch) * 16 + unsigned(podcast_player::player.state()) +
           (artwork.ready() ? 128 : 0);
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
    pageKind = Page::player;
    page = 0;
    context = &ctx;
    dragging = false;
    auto locale = ctx.i18n.locale();
    if (locale.isOk())
        language = locale.value();
    if (handle == podcastApp && podcast_player::fetch == podcast_player::Fetch::empty) {
        auto status = podcast_player::load(ctx);
        if (status.isErr())
            return status;
    }
    shownState = stateKey();
    shownSecond = ~0u;
    return rebuild(ctx);
}
Status dispose(StackchanContext&, uint16_t) {
    activeApp = 0;
    dragging = false;
    return Status::ok({});
}
void tapped(void*, MainScreenHandle, WidgetHandle node) {
    if (!context)
        return;
    auto& ctx = *context;
    const auto action = panel.action(node);
    namespace pp = podcast_player;
    switch (action) {
    case Command::shows:
        pageKind = Page::shows;
        page = 0;
        break;
    case Command::episodes:
        pageKind = Page::episodes;
        page = 0;
        break;
    case Command::stations:
        pageKind = Page::stations;
        page = 0;
        break;
    case Command::back:
        pageKind = Page::player;
        break;
    case Command::previous:
        if (page)
            --page;
        break;
    case Command::next:
        if ((page + 1) * rows < itemCount())
            ++page;
        break;
    case Command::item0:
    case Command::item1:
    case Command::item2: {
        unsigned i = page * rows + unsigned(action) - unsigned(Command::item0);
        if (i >= itemCount())
            return;
        if (pageKind == Page::stations) {
            radio.stop();
            radioRetryUs = 0;
            station = i;
        } else if (pageKind == Page::shows && i != pp::show) {
            pp::show = i;
            pp::load(ctx);
        } else if (pageKind == Page::episodes && i != pp::episode) {
            pp::player.stop();
            pp::episode = i;
            pp::playbackError = false;
        }
        pageKind = Page::player;
        break;
    }
    case Command::play:
        if (activeApp == radioApp) {
            if (radioActive())
                return;
            if (pp::player.stop().isErr())
                return;
            radio.stop();
            radioRetryUs = 0;
            if (radio.open({web_radio::stations[station].url, media::Mode::live}).isOk())
                ctx.lifecycle.schedule(1);
        } else {
            auto state = pp::player.state();
            if (state != State::playing && state != State::buffering && radio.stop().isErr())
                return;
            pp::togglePlayback(ctx);
        }
        break;
    case Command::stop:
        if (activeApp == radioApp) {
            radio.stop();
            radioRetryUs = 0;
        } else {
            pp::player.stop();
            pp::playbackError = false;
        }
        break;
    case Command::refresh:
        pp::load(ctx);
        break;
    default:
        return;
    }
    pp::syncNotes(ctx);
    if (artwork.tick())
        ctx.lifecycle.schedule(1);
    shownState = stateKey();
    rebuild(ctx);
}
void slid(void*, MainScreenHandle screen, WidgetHandle node, unsigned percent, bool released) {
    if (panel.action(node) != Command::seek || !context)
        return;
    const auto progress = podcast_player::player.progress();
    if (!progress.seekable || !progress.duration)
        return;
    const double seconds = progress.duration * percent / 100;
    dragging = !released;
    if (panel.clockNode && panel.built >= panel.clockNode)
        screen.setLabel(panel.nodes[panel.clockNode - 1].handle, clockCaption(unsigned(seconds)).text());
    if (released && podcast_player::player.seek(seconds).isOk())
        context->lifecycle.schedule(1);
}
uint32_t earlier(uint32_t a, uint32_t b) {
    return a && (!b || a < b) ? a : b;
}
Status advance(StackchanContext& ctx) {
    unsigned delay = podcast_player::advance(ctx);
    delay = earlier(delay, artwork.tick());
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
    if (activeApp && shownState != stateKey()) {
        shownState = stateKey();
        rebuild(ctx);
    } else if (activeApp == podcastApp && !dragging && pageKind == Page::player && completePlan &&
               panel.built == panel.count && panel.clockNode && panel.seekNode) {
        auto seconds = unsigned(podcast_player::player.progress().position);
        if (seconds != shownSecond) {
            shownSecond = seconds;
            panel.screen.setLabel(panel.nodes[panel.clockNode - 1].handle, clockCaption(seconds).text());
            if (panel.nodes[panel.seekNode - 1].kind == Panel::Kind::slider)
                panel.screen.setSlider(panel.nodes[panel.seekNode - 1].handle, positionPercent());
        }
    }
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
    artwork.clear();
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
                  .onDrawerSelection = select};
} // namespace media_suite
STACKCHAN_MOD(media_suite::mod)
#endif
