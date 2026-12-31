#pragma once
#include <cstdint>
#include <cstring>

namespace stackchan::live {
enum class ChannelLabel { openai, events };

class DataChannels {
    ChannelLabel label_;
    uint16_t streams_[2]{};
    unsigned count_{};
    bool pinned_{};

  public:
    explicit DataChannels(ChannelLabel label) : label_(label) {}
    bool events() const { return label_ == ChannelLabel::events; }
    char* label() const {
        static char openai[] = "oai-events", runtime[] = "events";
        return events() ? runtime : openai;
    }
    bool ready() const { return count_ != 0; }
    uint16_t stream() const { return streams_[0]; }
    void reset() {
        count_ = 0;
        pinned_ = false;
    }
    void opened(const char* name, uint16_t id) {
        if (!name || std::strcmp(name, label()))
            return;
        if (!events()) {
            streams_[0] = id;
            count_ = 1;
        } else if (!pinned_ && count_ < 2 && (!count_ || stream() != id))
            streams_[count_++] = id;
    }
    bool receive(uint16_t id, bool binary) {
        if (!events())
            return !binary && ready() && stream() == id;
        // Both peers may open "events". Reply on the first stream that carries data.
        for (unsigned i = 0; i < count_; ++i) {
            if (streams_[i] == id) {
                pinned_ = true;
                streams_[0] = id;
                count_ = 1;
                return true;
            }
        }
        return false;
    }
    bool closed(uint16_t id) {
        for (unsigned i = 0; i < count_; ++i) {
            if (streams_[i] == id) {
                streams_[i] = streams_[--count_];
                return !count_;
            }
        }
        return false;
    }
};
} // namespace stackchan::live
