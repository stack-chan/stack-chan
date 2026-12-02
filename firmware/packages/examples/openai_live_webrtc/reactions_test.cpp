#include "reactions.hpp"
#include "stackchan/live_subscription.hpp"
#include <cassert>
#include <string>
using namespace stackchan;
int main() {
    live::Reactions history;
    live::Subscription projection;
    sc_live_subscription options{
        "[]", {"session.input_transcript.delta", "session.output_transcript.delta", "decision.event"}, {}};
    for (unsigned i = 0; i < sizeof(live::paths) / sizeof(live::paths[0]); ++i)
        options.fields[i] = live::paths[i];
    assert(projection.configure(&options));
    auto consume = [&](const std::string& text) {
        auto* j = cJSON_Parse(text.c_str());
        projection.offer(j, cJSON_GetStringValue(cJSON_GetObjectItem(j, "type")));
        cJSON_Delete(j);
        sc_live_event e{};
        assert(projection.next(&e) && e.present);
        return history.consume(e);
    };
    auto source = [&](const std::string& id, float end, bool output = false) {
        const auto json = std::string(R"({"type":"session.)") + (output ? "output" : "input") +
                          R"(_transcript.delta","end_ms":)" + std::to_string(end) + R"(,"event_id":")" + id +
                          R"("})";
        return consume(json);
    };
    auto decision = [&](const std::string& id, bool output = false, bool delegated = false) {
        const auto json =
            std::string(R"({"type":"decision.event","delegation_id":)") + (delegated ? "1" : "null") +
            R"(,"trigger_id":"t","source_event_type":"session.)" + (output ? "output" : "input") +
            R"(_transcript.delta","source_event_id":")" + id +
            R"(","event":{"type":"decision.completed","decision":{"answers":[{"type":"choice","name":"expression","choice":"concerned"},{"type":"choice","name":"gesture","choice":"nod"}]}}})";
        return consume(json);
    };
    source("one", 40);
    source("two", 40);
    source("two", 100);
    assert(!decision("two", false, true).nod);
    auto reaction = decision("two");
    assert(reaction.nod && reaction.changeExpression && reaction.emotion == Emotion::doubtful);
    assert(!decision("one").nod && !decision("two").nod);
    source("new", 39);
    assert(!decision("new").nod);
    source("out", 1, true);
    assert(!decision("new").nod && decision("out", true).nod);
    history.clear();
    assert(!decision("out", true).nod);
    const std::string longId(256, 'a');
    source(longId, 9);
    assert(decision(longId).nod);
    source(longId + "b", 10);
    assert(!decision(longId + "b").nod);
    for (int i = 0; i < 65; ++i)
        source(std::to_string(i), float(i));
    assert(!decision("0").nod && decision("64").nod);
}
