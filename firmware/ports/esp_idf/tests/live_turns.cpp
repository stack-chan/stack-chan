#include "stackchan/live_duplex.hpp"
#include "stackchan/live_playback.hpp"
#include "stackchan/live_subscription.hpp"
#include <cassert>
#include <string>

using namespace stackchan::live;
static bool interrupt(const char* json) {
    auto* event = cJSON_Parse(json);
    assert(event);
    bool result = interrupted(event);
    cJSON_Delete(event);
    return result;
}

int main() {
    int16_t input[960]{};
    assert(captureLevel(input) == 0);
    for (auto& sample : input)
        sample = INT16_MIN;
    assert(captureLevel(input) == 32768);
    for (unsigned i = 0; i < 480; ++i)
        input[i] = 200;
    assert(captureLevel(input) == 16484);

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

    options.fields[1] = sc_live_field{"delta.$tail"};
    options.fields[2] = sc_live_field{"id"};
    assert(queue.configure(&options));
    auto transcript = [&](const std::string& text) {
        auto* event = cJSON_CreateObject();
        cJSON_AddStringToObject(event, "type", "delta");
        cJSON_AddStringToObject(event, "delta", text.c_str());
        cJSON_AddStringToObject(event, "id", "ab");
        queue.offer(event, "delta");
        cJSON_Delete(event);
    };
    transcript("普通の字幕");
    std::string longText;
    for (unsigned i = 0; i < 1024; ++i)
        longText += "字幕";
    transcript(longText);
    auto field = [&](unsigned index) {
        const auto& value = out.values[index];
        return std::string(out.text + value.offset, value.length);
    };
    assert(queue.next(&out) && out.present && field(1) == "普通の字幕" && field(2) == "ab");
    assert(queue.next(&out) && out.present && field(2) == "ab");
    const auto glyphs = (sizeof(out.text) - 7) / 3;
    assert(field(1) == longText.substr(longText.size() - glyphs * 3));
    assert(out.values[1].utf16_units == glyphs);
    push("session.closed");
    assert(queue.next(&out) && out.present && field(0) == "session.closed" && !out.values[1].length);

    options.fields[1] = sc_live_field{"delta"};
    assert(queue.configure(&options));
    transcript(longText);
    assert(!queue.next(&out));
}
