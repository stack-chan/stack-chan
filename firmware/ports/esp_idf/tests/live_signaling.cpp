#include "stackchan/live_signaling.hpp"
#include <cassert>

using namespace stackchan::live;

struct FakePost final : Post {
    std::string url, auth, payload;
    Reply reply;
    Reply send(const std::string& endpoint, const std::string& authorization, const char* body) override {
        url = endpoint;
        auth = authorization;
        payload = body ? body : "";
        return reply;
    }
};

int main() {
    FakePost http;
    Signaling call(http);
    const std::string response = R"({"session":{"id":"remote"},"transport":{"type":"webrtc","sdp":"v=0"}})";
    http.reply = {503, ""};
    assert(call.create("direct", "key", "v=0", "{}") == SignalStatus::httpError);
    assert(call.id().empty());
    http.reply = {201, response};
    assert(call.create("direct", "key", "v=0", "{}") == SignalStatus::ok);
    assert(http.payload.find("session") != std::string::npos);
    http.reply.status = 204;
    assert(call.hangup("direct", "key") == SignalStatus::ok);
    assert(http.url == "direct/remote/hangup" && http.auth == "Bearer key");
}
