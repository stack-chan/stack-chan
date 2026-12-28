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
    http.reply = {201, response};
    assert(call.create(hubUrl, "ticket", "v=0", "app") == SignalStatus::invalidResponse);
    assert(call.id().empty());
    http.reply.body.pop_back();
    http.reply.body += R"(,"broker":{"control_token":"abcdefghijklmnopqrstuvwxyz012345"}})";
    assert(call.create(hubUrl, "ticket", "v=0", "app") == SignalStatus::ok);
    assert(http.auth == "Bearer ticket" && http.payload.find("session") == std::string::npos);
    http.reply = {503, ""};
    assert(call.hangup(hubUrl, "ticket") == SignalStatus::httpError);
    assert(http.url == std::string(hubUrl) + "/app/hangup");
    assert(http.auth == "Bearer abcdefghijklmnopqrstuvwxyz012345" && http.payload == "{}");
    http.reply.status = 204;
    assert(call.hangup(hubUrl, "ticket") == SignalStatus::ok);
    http.reply = {200, "v=0"};
    assert(call.create(dockUrl, "dock-ticket", "v=0", "dock") == SignalStatus::ok);
    assert(http.payload == "v=0" && http.auth == "Bearer dock-ticket");
    assert(call.hangup(dockUrl, "") == SignalStatus::ok && http.url == dockUrl);
    http.reply = {201, response};
    assert(call.create("direct", "key", "v=0", "{}") == SignalStatus::ok);
    assert(http.payload.find("session") != std::string::npos);
    http.reply.status = 204;
    assert(call.hangup("direct", "key") == SignalStatus::ok);
    assert(http.url == "direct/remote/hangup" && http.auth == "Bearer key");
}
