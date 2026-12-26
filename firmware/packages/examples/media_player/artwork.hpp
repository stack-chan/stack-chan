#pragma once
#include "../podcast/player.hpp"
#include "panel.hpp"
#include "stackchan/artwork.hpp"

namespace media_suite {
class ArtworkSelection {
    media::Artwork job_;
    media::Artwork::Request request_;
    uint32_t generation_{};
    uint16_t primary_{}, secondary_{}, candidate_{};
    bool ready_{};
    void next() {
        job_.cancel();
        candidate_ = candidate_ == primary_ && secondary_ != primary_ ? secondary_ : 0;
    }

  public:
    bool ready() const { return ready_; }
    void clear() {
        job_.cancel();
        ready_ = false;
        generation_ = 0;
        primary_ = secondary_ = candidate_ = 0;
    }
    unsigned tick() {
        namespace pp = podcast_player;
        if (pp::fetch != pp::Fetch::ready || !pp::feed.count) {
            if (generation_)
                clear();
            return 0;
        }
        auto item = pp::feed.items[pp::episode].artwork, feed = pp::feed.channelArtwork;
        if (generation_ != pp::feed.generation || item != primary_ || feed != secondary_) {
            clear();
            generation_ = pp::feed.generation;
            primary_ = item;
            secondary_ = feed;
            candidate_ = item ? item : feed;
        }
        if (ready_ || !candidate_)
            return 0;
        if (!job_) {
            auto url = pp::feed.artwork(candidate_);
            if (!url.bytes) {
                next();
                return candidate_ ? 1 : 0;
            }
            auto result = job_.start(request_, {url.bytes, url.size});
            if (result.isErr() && result.error() != SC_BUSY)
                next();
        } else {
            auto status = job_.poll();
            if (status.isErr() || status.value() == SC_ARTWORK_FAILED)
                next();
            else if (status.value() == SC_ARTWORK_READY)
                ready_ = true;
        }
        return !ready_ && candidate_ ? 50 : 0;
    }
    Status attach(WidgetHandle view) { return job_.attach(view); }
};
} // namespace media_suite
