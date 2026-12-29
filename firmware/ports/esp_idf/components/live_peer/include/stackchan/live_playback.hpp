#pragma once
#include <atomic>
#include <cJSON.h>
#include <cstdint>
#include <cstring>

namespace stackchan::live {
inline bool interrupted(const cJSON* event) {
    auto matches = [](const cJSON* item) {
        auto* type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "event_type"));
        return type && !std::strcmp(type, "output.interrupted");
    };
    auto* list = cJSON_GetObjectItemCaseSensitive(event, "events");
    if (!cJSON_IsArray(list))
        return matches(event);
    for (auto* item = list->child; item; item = item->next)
        if (matches(item))
            return true;
    return false;
}

// Peer callbacks count accepted packets. Only the playback task dequeues and decodes them.
class PlaybackTurns {
    uint32_t queued_{}, consumed_{}, flushed_{};
    std::atomic<uint32_t> cutoff_{};

  public:
    void queued() { ++queued_; }
    void interrupt() { cutoff_ = queued_; }
    void received() { ++consumed_; }
    bool discarded() const { return consumed_ <= cutoff_.load(); }
    bool needsFlush() {
        auto cutoff = cutoff_.load();
        if (cutoff == flushed_)
            return false;
        flushed_ = cutoff;
        return true;
    }
};
} // namespace stackchan::live
