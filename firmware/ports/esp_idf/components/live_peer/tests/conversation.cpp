#include "cJSON.h"
#include "stackchan/live_conversation.hpp"
#include "stackchan/live_gain.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
using namespace stackchan::live;
namespace {
esp_peer_cfg_t cfg{};
int round_, closed_, sentAudio_, sentData_, applied_;
bool failStart;
char offer[] = "v=0\r\ns=local\r\n", answer[] = "v=0\r\ns=answer\r\n",
     event[] = "{\"type\":\"session.created\"}";
uint8_t opusSilence[] = {0xf8, 0xff, 0xfe};
struct Observer : Events {
    int offers{}, packets{}, events{};
    int offer(std::string_view sdp) override {
        assert(sdp == ::offer);
        ++offers;
        return 0;
    }
    int message(std::string_view message) override {
        assert(message == event);
        ++events;
        return 0;
    }
    int opus(uint32_t pts, const uint8_t* data, int n) override {
        assert(pts == 20 && n == 3 && !memcmp(data, opusSilence, 3));
        ++packets;
        return 0;
    }
    void state(esp_peer_state_t) override {}
};
struct Service : Post {
    std::string endpoint = "https://localhost/v1/live/sessions";
    std::string expectedAuth;
    bool bad{}, retry{}, failCreate{};
    unsigned created{}, hung{};
    Reply send(const std::string& url, const std::string& auth, const char* body) override {
        assert(auth == expectedAuth);
        if (body) {
            assert(url == endpoint);
            cJSON* request = cJSON_Parse(body);
            auto* session = cJSON_GetObjectItemCaseSensitive(request, "session");
            assert(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(session, "store")));
            auto* transport = cJSON_GetObjectItemCaseSensitive(request, "transport");
            assert(
                !strcmp("webrtc", cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(transport, "type"))));
            assert(!strcmp(offer, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(transport, "sdp"))));
            cJSON_Delete(request);
            ++created;
            if (failCreate)
                return {403, {}};
            return {
                201,
                bad ? R"({"session":{"id":"r/a"},"transport":{}})"
                    : R"({"session":{"id":"r/a"},"transport":{"type":"webrtc","sdp":"v=0\r\ns=answer\r\n"}})"};
        }
        assert(url == endpoint + "/r%2Fa/hangup");
        ++hung;
        return {retry ? 503 : 204, {}};
    }
};
} // namespace
extern "C" {
int esp_peer_open(esp_peer_cfg_t* c, const esp_peer_ops_t*, esp_peer_handle_t* h) {
    assert(c->audio_info.codec == ESP_PEER_AUDIO_CODEC_OPUS && c->audio_dir == ESP_PEER_MEDIA_DIR_SEND_RECV &&
           c->manual_ch_create);
    assert(c->extra_cfg && c->extra_size == sizeof(esp_peer_default_cfg_t));
    const auto& defaults = *static_cast<const esp_peer_default_cfg_t*>(c->extra_cfg);
    // Zero selects the SDK's 100 ms wait. Capture needs a turn every 60 ms, including encode time.
    assert(defaults.agent_recv_timeout > 0 && defaults.agent_recv_timeout <= 30);
    cfg = *c;
    *h = &cfg;
    round_ = 0;
    return 0;
}
int esp_peer_new_connection(esp_peer_handle_t) {
    return failStart ? -6 : 0;
}
int esp_peer_close(esp_peer_handle_t) {
    ++closed_;
    return 0;
}
int esp_peer_send_msg(esp_peer_handle_t, esp_peer_msg_t* m) {
    assert(std::string_view((char*)m->data, m->size) == answer);
    ++applied_;
    return 0;
}
int esp_peer_create_data_channel(esp_peer_handle_t, esp_peer_data_channel_cfg_t* c) {
    assert(c->ordered && !strcmp(c->label, "oai-events"));
    esp_peer_data_channel_info_t ch{c->label, 14};
    return cfg.on_channel_open(&ch, cfg.ctx);
}
int esp_peer_main_loop(esp_peer_handle_t) {
    if (++round_ == 1) {
        esp_peer_msg_t m{ESP_PEER_MSG_TYPE_SDP, (uint8_t*)offer, sizeof(offer)};
        return cfg.on_msg(&m, cfg.ctx);
    }
    cfg.on_state(ESP_PEER_STATE_CONNECTED, cfg.ctx);
    cfg.on_state(ESP_PEER_STATE_DATA_CHANNEL_CONNECTED, cfg.ctx);
    esp_peer_audio_frame_t a{20, opusSilence, 3};
    cfg.on_audio_data(&a, cfg.ctx);
    esp_peer_data_frame_t d{ESP_PEER_DATA_CHANNEL_STRING, 13, (uint8_t*)event, int(strlen(event))};
    cfg.on_data(&d, cfg.ctx);
    d.stream_id = 14;
    return cfg.on_data(&d, cfg.ctx);
}
int esp_peer_send_audio(esp_peer_handle_t, esp_peer_audio_frame_t* f) {
    assert(f->size == 3 && f->pts == 20);
    ++sentAudio_;
    return 0;
}
int esp_peer_send_data(esp_peer_handle_t, esp_peer_data_frame_t* f) {
    assert(f->stream_id == 14 && f->type == ESP_PEER_DATA_CHANNEL_STRING);
    ++sentData_;
    return 0;
}
const esp_peer_ops_t* esp_peer_get_default_impl() {
    static esp_peer_ops_t ops;
    return &ops;
}
}
int main() {
    using stackchan::live::speakerDrive;
    assert(speakerDrive(0).pcm == 0 && speakerDrive(10).attenuation == 6);
    assert(speakerDrive(10).pcm > .794f && speakerDrive(10).pcm < .795f);
    for (unsigned v = 1; v <= 100; ++v) {
        auto a = speakerDrive(v - 1), b = speakerDrive(v);
        assert(a.pcm < b.pcm && b.pcm <= 1 && a.attenuation >= b.attenuation);
    }
    Observer events;
    Service http;
    Conversation c(http, events);
    auto start = [&] {
        return c.open("https://localhost/v1/live/sessions", {}, R"({"model":"gpt-live-1","store":false})");
    };
    assert(c.open("https://localhost/v1/live/sessions", "fixture", "{}") != 0);
    assert(!start() && c.sendEvent("{}") == ESP_PEER_ERR_WRONG_STATE);
    assert(!c.poll() && c.sessionId() == "r/a" && applied_ == 1);
    assert(!c.poll() && events.packets == 1 && events.events == 1);
    assert(!c.sendOpus(20, opusSilence, 3) && !c.sendEvent("{}") && sentAudio_ == 1 && sentData_ == 1);
    http.retry = true;
    assert(c.close() == SignalStatus::httpError && c.sessionId() == "r/a");
    assert(start() == ESP_PEER_ERR_WRONG_STATE);
    http.retry = false;
    assert(c.close() == SignalStatus::ok && c.sessionId().empty());
    http.bad = true;
    assert(!start() && c.poll() != 0 && c.sessionId().empty() && applied_ == 1 && http.hung == 3);
    http.failCreate = true;
    assert(!start() && c.poll() != 0 && c.httpStatus() == 403 && http.hung == 3);
    failStart = true;
    assert(start() != 0 && closed_ == 4);
    failStart = false;
    http.failCreate = http.bad = false;
    http.endpoint = "https://api.openai.com/v1/live/sessions";
    http.expectedAuth = "Bearer synthetic";
    assert(c.open(http.endpoint, "synthetic", R"({"store":false})") == 0 && c.poll() == 0);
    c.remoteFinalized();
    assert(c.close() == SignalStatus::ok && http.hung == 3);
    std::cout
        << "offer/answer, Opus packets, ordered event channel, duplicate start, hangup retry, malformed "
           "response and HTTP failure passed\n";
}
