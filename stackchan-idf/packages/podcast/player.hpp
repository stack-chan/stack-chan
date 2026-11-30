#pragma once
#include "feed.hpp"
#include "stackchan/media.hpp"

namespace podcast_player {
using namespace stackchan;
struct Show {
    Text title, url;
};
#ifdef STACKCHAN_PODCAST_FEED
constexpr Show shows[] = {{"Fixture", STACKCHAN_PODCAST_FEED}};
#else
constexpr Show shows[] = {{"ugo Robotics Radio", "https://anchor.fm/s/10bcbfa14/podcast/rss"},
                          {"NPR News Now", "https://feeds.npr.org/500005/podcast.xml"}};
#endif
constexpr unsigned showCount = sizeof(shows) / sizeof(shows[0]), handle = 1;
enum class Screen : uint8_t { player, shows, episodes };
enum class Fetch : uint8_t { empty, start, loading, ready, failed };
Screen screen{};
Fetch fetch{};
podcast::Feed feed;
media::Prebuffer prebuffer;
media::MediaPlayer player(prebuffer, media::Mode::finite);
Http http;
media::Get feedGet;
Http::Request<2048> request{};
Http::Chunk<32> chunk{};
unsigned show{}, episode{}, page{}, lastSecond = ~0u;
bool open{}, fetching{}, playbackError{}, notes{};
bool (*otherSourcePlaying)(){};
void syncNotes(StackchanContext& ctx) {
    bool playing = player.state() == media::State::playing || (otherSourcePlaying && otherSourcePlaying());
    if (playing != notes) {
        notes = playing;
        if (notes)
            ctx.ui.addEffect("music-notes");
        else
            ctx.ui.removeEffect();
    }
}
size_t length(const char* s) {
    size_t n = 0;
    while (s[n])
        ++n;
    return n;
}

struct Lines {
    MiniAppView view{handle, {}, {}};
    unsigned used{};
    void append(Text text, unsigned columns = 48) {
        for (unsigned i = 0; i < text.size && columns;) {
            auto c = uint8_t(text.data[i]);
            unsigned bytes = c < 128 ? 1 : (c & 224) == 192 ? 2 : (c & 240) == 224 ? 3 : 4;
            if (bytes > text.size - i || used + bytes >= sizeof(view.text) || (bytes > 1 && columns < 2))
                break;
            if (bytes == 1 && c < 32)
                view.text[used++] = ' ';
            else {
                detail::copy(view.text + used, text.data + i, bytes);
                used += bytes;
            }
            i += bytes;
            columns -= bytes > 1 ? 2 : 1;
        }
    }
    void line() {
        if (used + 2 < sizeof(view.text)) {
            view.text[used++] = '\n';
            view.text[used++] = '\n';
        }
    }
    void number(unsigned n) {
        char digits[10];
        unsigned count = 0;
        do {
            digits[count++] = char('0' + n % 10);
            n /= 10;
        } while (n);
        while (count)
            append({digits + --count, 1});
    }
};
Text title(unsigned index) {
    auto& t = feed.items[index].title;
    return {t.bytes, t.used};
}
Status draw(StackchanContext& ctx) {
    syncNotes(ctx);
    if (!open)
        return Status::ok({});
    Lines out;
    if (screen == Screen::player) {
        out.append("番組  ");
        out.append(shows[show].title, 26);
        out.line();
        if (fetch == Fetch::failed)
            out.append("取得失敗   更新");
        else if (fetch != Fetch::ready)
            out.append("エピソード取得中");
        else if (!feed.count)
            out.append("エピソードなし");
        else {
            out.append("エピソード  ");
            out.append(title(episode), 26);
        }
        out.line();
        out.append(player.state() == media::State::playing || player.state() == media::State::buffering
                       ? Text("一時停止                   停止")
                       : Text("再生                       停止"));
        out.line();
        auto p = player.progress();
        if (playbackError)
            out.append("再生エラー");
        else {
            out.number(unsigned(p.position));
            out.append("s / ");
            if (feed.count && feed.items[episode].seconds)
                out.number(feed.items[episode].seconds);
            else
                out.append("?");
            out.append("s");
        }
        out.line();
        out.append("[------------------------------]");
    } else {
        unsigned count = screen == Screen::shows ? showCount : feed.count;
        for (unsigned row = 0; row < 4; ++row) {
            unsigned index = page * 4 + row;
            if (index < count)
                out.append(screen == Screen::shows ? shows[index].title : title(index), 30);
            out.line();
        }
        out.append("前へ        戻る        次へ");
    }
    return ctx.ui.miniApps.setView(out.view);
}
Status setup(StackchanContext& ctx) {
    return ctx.ui.miniApps.registerApp({handle, "stackchan.podcast", "Podcast", 1, 0});
}
void stopFeed() {
    if (fetching)
        http.close();
    fetching = false;
}
Status load(StackchanContext& ctx) {
    stopFeed();
    feedGet.reset();
    player.stop();
    feed.reset();
    episode = page = 0;
    fetch = Fetch::start;
    playbackError = false;
    auto shown = draw(ctx);
    return shown.isOk() ? ctx.lifecycle.schedule(1) : shown;
}
Status create(StackchanContext& ctx, uint16_t) {
    open = true;
    screen = Screen::player;
    return fetch == Fetch::empty ? load(ctx) : draw(ctx);
}
Status dispose(StackchanContext&, uint16_t) {
    open = false;
    return Status::ok({});
}
Status close(StackchanContext& ctx) {
    stopFeed();
    auto result = player.stop();
    syncNotes(ctx);
    return result;
}
uint32_t advance(StackchanContext& ctx) {
    if (fetch == Fetch::start) {
        auto status = feedGet.openHop(http, request, shows[show].url);
        if (status.isOk() && !status.value())
            return 1;
        fetching = status.isOk();
        fetch = fetching && status.value() == 200 ? Fetch::loading : Fetch::failed;
        if (fetch == Fetch::loading && !feed.base(feedGet.current(shows[show].url).data))
            fetch = Fetch::failed;
    }
    if (fetch == Fetch::loading) {
        auto bytes = http.read(chunk);
        if (bytes.isOk() && !bytes.value().size)
            fetch = feed.finish() ? Fetch::ready : Fetch::failed;
        else if (bytes.isErr() || !feed.push(bytes.value().data, bytes.value().size))
            fetch = Fetch::failed;
        if (fetch == Fetch::loading)
            return 1;
    }
    const bool feedCompleted = fetching || fetch == Fetch::failed;
    if (fetching)
        stopFeed();
    auto before = player.state();
    auto next = player.pump();
    if (next.isErr()) {
        playbackError = true;
        player.stop();
    }
    auto sec = unsigned(player.progress().position);
    if (feedCompleted || before != player.state() || lastSecond != sec || next.isErr()) {
        draw(ctx);
        lastSecond = sec;
    }
    return next.isOk() ? next.value() : 0;
}
Status pump(StackchanContext& ctx) {
    const auto delay = advance(ctx);
    return delay ? ctx.lifecycle.schedule(delay) : Status::ok({});
}
Status togglePlayback(StackchanContext& ctx) {
    if (fetch != Fetch::ready || !feed.count)
        return Status::ok({});
    auto state = player.state();
    Status action = Status::ok({});
    if (state == media::State::paused)
        action = player.resume();
    else if (state == media::State::playing || state == media::State::buffering)
        action = player.pause();
    else {
        player.stop();
        auto& item = feed.items[episode];
        action =
            player.open({{item.url.bytes, item.url.used}, media::Mode::finite, false, double(item.seconds)});
    }
    playbackError = action.isErr();
    return action.isOk() ? ctx.lifecycle.schedule(1) : action;
}
Status touch(StackchanContext& ctx, uint16_t x, uint16_t y) {
    if (y < 8)
        return Status::ok({});
    const unsigned row = (y - 8) / 36;
    if (screen != Screen::player) {
        const unsigned count = screen == Screen::shows ? showCount : feed.count;
        if (row >= 4) {
            if (x < 100 && page)
                --page;
            else if (x >= 210 && (page + 1) * 4 < count)
                ++page;
            else if (x >= 100 && x < 210)
                screen = Screen::player;
        } else if (page * 4 + row < count) {
            unsigned selected = page * 4 + row;
            if (screen == Screen::shows && selected != show) {
                show = selected;
                screen = Screen::player;
                return load(ctx);
            }
            if (screen == Screen::episodes && selected != episode) {
                player.stop();
                episode = selected;
                playbackError = false;
            }
            screen = Screen::player;
        }
        return draw(ctx);
    }
    if (row == 0) {
        screen = Screen::shows;
        page = show / 4;
    } else if (row == 1) {
        if (fetch == Fetch::failed)
            return load(ctx);
        if (fetch == Fetch::ready && feed.count) {
            screen = Screen::episodes;
            page = episode / 4;
        }
    } else if (row == 2 && fetch == Fetch::ready && feed.count) {
        if (x >= 160) {
            player.stop();
            playbackError = false;
        } else
            togglePlayback(ctx);
    } else if (row == 4 && feed.count && feed.items[episode].seconds && player.progress().seekable) {
        auto result = player.seek(double(x) * feed.items[episode].seconds / 319);
        if (result.isOk())
            ctx.lifecycle.schedule(1);
    }
    return draw(ctx);
}
constexpr Mod mod{nullptr, setup, nullptr, close, nullptr, pump, create, dispose, touch};
} // namespace podcast_player
