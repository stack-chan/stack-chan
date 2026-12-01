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
constexpr unsigned showCount = sizeof(shows) / sizeof(shows[0]);
enum class Fetch : uint8_t { empty, start, loading, ready, failed };
Fetch fetch{};
podcast::Feed feed;
media::Prebuffer prebuffer;
media::MediaPlayer player(prebuffer, media::Mode::finite);
Http http;
media::Get feedGet;
Http::Request<2048> request{};
Http::Chunk<32> chunk{};
unsigned chunkSize{}, chunkOffset{};
unsigned show{}, episode{};
bool fetching{}, playbackError{}, notes{};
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
Text title(unsigned index) {
    auto& t = feed.items[index].title;
    return {t.bytes, t.used};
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
    chunkSize = chunkOffset = 0;
    episode = 0;
    fetch = Fetch::start;
    playbackError = false;
    syncNotes(ctx);
    return ctx.lifecycle.schedule(1);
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
        if (fetch == Fetch::loading) {
            feed.startBase(feedGet.current(shows[show].url).data);
            return 1;
        }
    }
    if (fetch == Fetch::loading) {
        if (feed.pending()) {
            if (!feed.advance())
                fetch = Fetch::failed;
        } else {
            if (chunkOffset == chunkSize) {
                auto bytes = http.read(chunk);
                if (bytes.isErr())
                    fetch = Fetch::failed;
                else if (!bytes.value().size)
                    fetch = feed.finish() ? Fetch::ready : Fetch::failed;
                else {
                    chunkSize = bytes.value().size;
                    chunkOffset = 0;
                }
            }
            if (fetch == Fetch::loading) {
                unsigned consumed;
                if (!feed.consume(chunk.data + chunkOffset, chunkSize - chunkOffset, consumed))
                    fetch = Fetch::failed;
                chunkOffset += consumed;
            }
        }
        if (fetch == Fetch::loading)
            return 1;
    }
    if (fetching)
        stopFeed();
    auto next = player.pump();
    if (next.isErr()) {
        playbackError = true;
        player.stop();
    }
    syncNotes(ctx);
    return next.isOk() ? next.value() : 0;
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
} // namespace podcast_player
