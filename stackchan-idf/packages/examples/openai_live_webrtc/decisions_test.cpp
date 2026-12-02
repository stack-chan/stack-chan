#include "stackchan/live_subscription.hpp"
#include "stackchan/mod_loader.hpp"
#include "stackchan/temporary_motion_abi.h"
#include <cassert>
#include <cmath>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
struct Host {
    stackchan::live::Subscription subscription;
    uint64_t now = 100;
    uint32_t phase{}, emotion{}, acquisitions{}, releases{};
    uint32_t lastCall{};
    sc_pose pose{.5f, .25f, .3f, 1};
    std::vector<sc_pose> poses;
    void inject(const std::string& text) {
        Json json(cJSON_Parse(text.c_str()), cJSON_Delete);
        assert(json);
        subscription.offer(json.get(), cJSON_GetStringValue(cJSON_GetObjectItem(json.get(), "type")));
    }
    static int32_t dispatch(void* raw, uint32_t op, uint8_t* bytes, uint32_t size) {
        auto& h = *static_cast<Host*>(raw);
        h.lastCall = op;
        switch (op) {
        case SC_LIVE_STATUS: {
            sc_live_status status{h.phase, 0, 0, 0};
            memcpy(bytes, &status, size);
            break;
        }
        case SC_LIVE_OPEN_SUBSCRIBED: {
            assert(size == sizeof(sc_live_subscribed_options));
            assert(h.subscription.configure(bytes + offsetof(sc_live_subscribed_options, subscription)));
            Json body(cJSON_CreateObject(), cJSON_Delete);
            assert(h.subscription.addTriggers(body.get()));
            auto* triggers = cJSON_GetObjectItem(body.get(), "triggers");
            assert(cJSON_GetArraySize(triggers) == 2);
            for (unsigned i = 0; i < 2; ++i) {
                auto* decisions = cJSON_GetObjectItem(cJSON_GetArrayItem(triggers, i), "decisions");
                assert(cJSON_GetArraySize(cJSON_GetObjectItem(decisions, "questions")) == 2);
            }
            h.phase = SC_LIVE_CONNECTED;
            break;
        }
        case SC_LIVE_NEXT_EVENT:
            assert(size == sizeof(sc_live_event));
            return h.subscription.next(bytes) ? SC_OK : SC_LIMIT;
        case SC_LIVE_CLOSE:
            h.phase = SC_LIVE_IDLE;
            break;
        case SC_EPOCH_MILLISECONDS:
            memcpy(bytes, &h.now, sizeof(h.now));
            break;
        case SC_EMOTION:
            memcpy(&h.emotion, bytes, sizeof(h.emotion));
            break;
        case SC_MOTION_GET_POSE:
            memcpy(bytes, &h.pose, sizeof(h.pose));
            break;
        case SC_TEMPORARY_MOTION: {
            sc_temporary_motion cmd{};
            memcpy(&cmd, bytes, sizeof(cmd));
            if (cmd.operation == 0)
                ++h.acquisitions;
            else if (cmd.operation == 1)
                h.poses.push_back(cmd.pose);
            else if (cmd.operation == 2)
                ++h.releases;
            else
                assert(false);
            break;
        }
        }
        return SC_OK;
    }
};
} // namespace
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(input), {}};
    Host host;
    stackchan::mod_loader::Module guest;
    assert(bytes.size() > 20 && guest.open(bytes.data() + 20, bytes.size() - 20, Host::dispatch, &host));
    unsigned callCount{};
    auto event = [&](unsigned n) {
        ++callCount;
        if (!guest.event(n)) {
            std::cerr << "event " << n << ", call " << callCount << ", last operation " << host.lastCall
                      << ": " << guest.error() << '\n';
            std::abort();
        }
    };
    event(SC_CONTEXT_CREATED);
    event(SC_DRAWER_ACTION_BASE + 1);
    std::string id;
    for (int i = 0; i < 256; ++i)
        id += "声";
    auto requestNod = [&] {
        host.inject(
            std::string(R"({"type":"session.input_transcript.delta","delta":"not selected","event_id":")") +
            id + R"(","end_ms":1})");
        host.inject(
            std::string(
                R"({"type":"decision.event","source_event_type":"session.input_transcript.delta","source_event_id":")") +
            id +
            R"(","delegation_id":null,"trigger_id":"r","event":{"type":"decision.completed","decision":{"answers":[{"type":"choice","name":"expression","choice":"happy"},{"type":"choice","name":"gesture","choice":"nod"}]}}})");
        event(SC_TIMER);
        event(SC_TIMER);
    };
    requestNod();
    assert(host.acquisitions == 1 && host.emotion == 3 && host.poses.size() == 1 && !host.releases);
    assert(std::abs(host.poses[0].pitch - .37f) < .0001f);
    host.now += 180;
    event(SC_TIMER);
    assert(host.poses.size() == 2 && host.poses.back().pitch == host.pose.pitch && !host.releases);
    host.now += 180;
    event(SC_TIMER);
    assert(host.releases == 1);
    event(SC_DRAWER_ACTION_BASE + 1);
    assert(host.emotion == 0);
    event(SC_TIMER);
    event(SC_DRAWER_ACTION_BASE + 1);
    host.now += 1600;
    requestNod();
    assert(host.acquisitions == 2 && host.poses.size() == 3);
    event(SC_CLOSE);
    assert(host.emotion == 0 && host.releases == 2 && host.poses.size() == 4 &&
           host.poses.back().pitch == host.pose.pitch);
    for (unsigned i = 0; i < 9; ++i)
        host.inject(
            R"({"type":"session.input_transcript.delta","event_id":"x","end_ms":2,"delta":"private"})");
    sc_live_event item{};
    assert(!host.subscription.next(&item) && !item.present);
    assert(host.subscription.next(&item) && item.present &&
           std::string(item.text, item.bytes).find("private") == std::string::npos);
    assert(host.subscription.next(&item) && !item.present);
}
