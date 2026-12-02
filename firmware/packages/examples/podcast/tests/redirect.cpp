#include "stackchan/media_get.hpp"
#include <cassert>
#include <cstring>
#include <string>
#include <vector>
using namespace stackchan;
namespace {
std::vector<std::string> visits;
std::string target, response;
unsigned status, closed;
bool active;
} // namespace
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t length) {
    if (op == SC_HTTP_OPEN || op == SC_HTTP_SECONDARY_OPEN) {
        assert(!active);
        auto* header = static_cast<sc_http_open*>(data);
        std::string url(reinterpret_cast<char*>(header + 1), header->url_size);
        visits.push_back(url);
        active = true;
        header->status = status;
        media::Url next;
        target = next.resolve(response.c_str(), url.c_str(), true) && !response.empty() ? next.bytes : "";
        return SC_OK;
    }
    if (op == SC_HTTP_REDIRECT_TARGET || op == SC_HTTP_SECONDARY_REDIRECT_TARGET) {
        assert(active);
        if (target.empty() || target.size() >= length)
            return SC_IO;
        std::memcpy(data, target.c_str(), target.size() + 1);
        return SC_OK;
    }
    assert(active && (op == SC_HTTP_CLOSE || op == SC_HTTP_SECONDARY_CLOSE));
    active = false;
    ++closed;
    return SC_OK;
}
int main() {
    media::Url url;
    auto resolved = [&](const char* relative, const char* base, const char* expected) {
        assert(url.resolve(relative, base, true));
        assert(expected == std::string(url.bytes));
    };
    resolved("../audio/./episode.mp3?file=1#part", "https://a.example/shows/dir/feed",
             "https://a.example/shows/audio/episode.mp3?file=1");
    resolved("?offset=0", "https://a.example/feed?old", "https://a.example/feed?offset=0");
    resolved("//cdn.example/r", "http://a.example/show", "http://cdn.example/r");
    resolved("/%2e%2e/cover", "https://example.com/", "https://example.com/cover");
    for (auto value : {"file:///etc", "https://u:p@example.com/a", "ftp://server/file",
                       "http://example.com/down", "http:bad", "https://", "/a\nb"})
        assert(!url.resolve(value, "https://example.com/", true));
    constexpr Text initial = "https://example.com/podcasts/feed";
    Http http;
    Http::Request<2048> request{};
    media::Get get;
    for (auto code : {301u, 302u, 303u, 307u, 308u}) {
        status = code;
        response = "../next";
        assert(get.openHop(http, request, initial).value() == 0 && !active);
    }
    assert(closed == 5 && visits[0] == initial.data && visits.back() == "https://example.com/next");
    status = 302;
    response = "/again";
    assert(get.openHop(http, request, initial).isErr() && !active && closed == 6);
    get.reset();
    http.channel = Http::Channel::secondary;
    status = 302;
    response = "http://example.com/audio";
    assert(get.openHop(http, request, initial).isErr() && !active);
    get.reset();
    status = 302;
    response = "https://cdn.example/media";
    assert(get.openHop(http, request, initial).value() == 0);
    get.reset();
    status = 200;
    assert(get.openHop(http, request, initial).value() == 200 && visits.back() == initial.data && active);
    http.close();
    assert(!active);
}
