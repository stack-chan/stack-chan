#include "../../../host/runtime/mod_server_json.hpp"
#include "../../../host/runtime/stackchan_mod_server.hpp"
#include "stackchan/mcp_server.hpp"
#include <cassert>
#include <chrono>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <future>
#include <thread>

using namespace stackchan;
using namespace stackchan::web;
using namespace std::chrono_literals;
ModServer host;
uint32_t lastHandle{};
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    if (op == SC_SERVER_JSON_SELECT)
        return modServerJson(static_cast<uint8_t*>(data), size);
    auto result = host.call(op, static_cast<uint8_t*>(data), size);
    if (op == SC_SERVER_OPEN && result == SC_OK)
        lastHandle = static_cast<sc_server_options*>(data)->handle;
    return result;
}
std::future<httpd_req_t> request(unsigned port, const char* path) {
    for (auto* listener : listeners) {
        if (listener->port != port)
            continue;
        auto route = listener->routes.front();
        return std::async(std::launch::async, [=] {
            httpd_req_t req;
            req.uri = path;
            req.user_ctx = route.user_ctx;
            route.handler(&req);
            return req;
        });
    }
    std::abort();
}
int main() {
    HttpServerService<2, 256> a, b, c;
    StackchanContext ctx;
    failStart = true;
    assert(a.open(8080).error() == SC_IO && serverAllocations == 0);
    failStart = false;
    for (int i = 0; i < 5; ++i) {
        failRoute = i;
        assert(a.open(8080).error() == SC_IO && listeners.empty() && serverAllocations == 0);
    }
    failRoute = 2;
    failStop = true;
    assert(a.open(8080).error() == SC_IO && serverAllocations == 1);
    assert(a.open(8080).error() == SC_IO && serverAllocations == 1);
    failStop = false;
    failRoute = -1;
    assert(a.open(8080).isOk());
    const auto stale = lastHandle;
    assert(a.open(8080).error() == SC_BUSY && b.open(8080).error() == SC_BUSY);
    assert(b.close().isOk() && listeners.size() == 1);
    assert(b.open(8081).isOk() && c.open(8082).error() == SC_LIMIT);
    auto one = [](StackchanContext&, const Request&) { return Response::text("one"); };
    auto two = [](StackchanContext&, const Request&) { return Response::text("two"); };
    assert(a.get("/x", one) && a.get("/x", two));
    char dynamicPath[] = "/x";
    assert(b.get({dynamicPath, 2}, one));
    dynamicPath[1] = 'y';
    auto ra = request(8080, "/x"), rb = request(8081, "/x");
    auto pump = [&](auto& r, auto& server) {
        auto end = std::chrono::steady_clock::now() + 2s;
        while (r.wait_for(0s) != std::future_status::ready) {
            assert(std::chrono::steady_clock::now() < end);
            assert(server.poll(ctx).isOk());
            std::this_thread::yield();
        }
        return r.get();
    };
    assert(pump(rb, b).response == "one" && pump(ra, a).response == "two");
    assert(a.remove(SC_GET, "/x") && !a.remove(SC_GET, "/x"));
    auto removed = request(8080, "/x");
    assert(pump(removed, a).status == 404);
    failStop = true;
    assert(a.close().error() == SC_IO && serverAllocations == 2);
    failStop = false;
    assert(a.close().isOk() && a.open(8080).isOk());
    ModServer other;
    auto handle = stale;
    assert(host.call(SC_SERVER_CLOSE, reinterpret_cast<uint8_t*>(&handle), sizeof(handle)) == SC_UNAVAILABLE);
    handle = lastHandle;
    assert(other.call(SC_SERVER_CLOSE, reinterpret_cast<uint8_t*>(&handle), sizeof(handle)) ==
           SC_UNAVAILABLE);
    failStop = true;
    host.close();
    assert(serverAllocations == 2 && listeners.size() == 2);
    assert(host.call(SC_SERVER_CLOSE, reinterpret_cast<uint8_t*>(&handle), sizeof(handle)) == SC_UNAVAILABLE);
    assert(c.open(8080).error() == SC_IO);
    failStop = false;
    assert(c.open(8080).isOk() && lastHandle != handle && listeners.size() == 1);
    assert(c.close().isOk());
    assert(serverAllocations == 0 && listeners.empty());
    HttpServerService<2, 256> guarded;
    assert(guarded.openWithBusyReply(8090, SC_POST, "/chat", "busy").isOk());
    auto deliver = [&](const char* uri) {
        auto route = listeners.front()->routes.at(HTTP_POST);
        httpd_req_t req;
        req.uri = uri;
        req.method = HTTP_POST;
        req.user_ctx = route.user_ctx;
        route.handler(&req);
        return req;
    };
    assert(guarded.reserve(true).isOk() && guarded.reserve(true).error() == SC_BUSY);
    assert(deliver("/chat").response == "busy");
    auto unrelated = deliver("/foo");
    assert(unrelated.completion);
    assert(guarded.reserve(false).isOk());
    failAsyncBegin = true;
    assert(deliver("/chat").status == 503);
    failAsyncBegin = false;
    auto accepted = deliver("/chat");
    assert(accepted.completion && deliver("/chat").response == "busy");
    auto third = deliver("/bar");
    assert(third.completion && deliver("/another").status == 503);
    assert(guarded.close().isOk());
    for (auto* inflight : {&accepted, &unrelated, &third}) {
        inflight->awaitResponse();
        assert(inflight->status == 503);
    }
    assert(serverAllocations == 0 && listeners.empty());
    MCPServerService<2> tools;
    auto handler = [](StackchanContext&, WebJson, Buffer<2048>&) {};
    char description[] = "two";
    assert(tools.addTool({"x", "one", "{}", handler}) &&
           tools.addTool({"x", {description, 3}, "{}", handler}));
    description[0] = '?';
    unsigned count = 0;
    tools.getTools([&](MCPTool tool) {
        ++count;
        assert(equal(tool.description, "two"));
    });
    assert(count == 1 && tools.removeTool("x") && !tools.removeTool("x"));
}
