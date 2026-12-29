#include "stackchan/live_playback.hpp"
#include "stackchan/live_subscription.hpp"
#include <cassert>

using namespace stackchan::live;
static bool interrupt(const char* json) {
    auto* event = cJSON_Parse(json);
    assert(event);
    bool result = interrupted(event);
    cJSON_Delete(event);
    return result;
}

int main() {
    assert(interrupt(R"({"event_type":"output.interrupted"})"));
    assert(interrupt(R"({"events":[{"event_type":"output.audio.start"},{"event_type":"output.interrupted"}]})"));
    assert(!interrupt(R"({"events":[{"event_type":"output.audio.end"}]})"));
    assert(!interrupt(R"({"text":"output.interrupted"})"));

    PlaybackTurns audio;
    audio.queued();
    audio.queued();
    audio.received();
    assert(!audio.discarded() && !audio.needsFlush());
    audio.interrupt();
    assert(audio.discarded() && audio.needsFlush());
    audio.queued();
    audio.received();
    assert(audio.discarded() && !audio.needsFlush());
    audio.received();
    assert(!audio.discarded());
    audio.interrupt();
    assert(audio.needsFlush());

    sc_live_subscription options{"[]", {"delta", "session.closed"}, {{"type"}}};
    Subscription queue;
    assert(queue.configure(&options) && !queue.pending());
    auto push = [&](const char* name) {
        auto* event = cJSON_CreateObject();
        cJSON_AddStringToObject(event, "type", name);
        queue.offer(event, name);
        cJSON_Delete(event);
    };
    push("delta");
    push("session.closed");
    sc_live_event out{};
    assert(queue.pending() && queue.next(&out) && out.present && out.bytes == 5);
    assert(queue.pending() && queue.next(&out) && out.present && out.bytes == 14);
    assert(!queue.pending());
    for (int i = 0; i < 9; ++i)
        push("delta");
    assert(queue.pending() && !queue.next(&out));
    assert(queue.pending() && queue.next(&out) && out.present);
    assert(!queue.pending());
}
