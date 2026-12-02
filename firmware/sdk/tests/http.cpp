#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
Status request(StackchanContext& ctx) {
    auto& http = ctx.connectivity.http;
    Http::Request<128> request;
    Http::Chunk<8> chunk;
    constexpr uint8_t body[]{10, 0, 13};
    auto response = http.open(request, Http::Method::post, "https://example.test/",
                              "application/octet-stream", "Bearer token", {body, sizeof(body)});
    if (response.isErr() || response.value() != 200) return Status::err(SC_IO);
    ModScope<1> cleanup;
    auto registered = cleanup.own([](void* p) { static_cast<Http*>(p)->close(); }, &http);
    if (registered.isErr()) return registered;
    auto first = http.read(chunk);
    if (first.isErr() || first.value().size != 3 || first.value().data[2] != 13) {
        cleanup.close();
        return Status::err(SC_IO);
    }
    auto end = http.read(chunk);
    cleanup.close();
    if (end.isErr() || end.value().size != 0) return Status::err(SC_IO);
    return ctx.lifecycle.schedule(25);
}
Status onTimer(StackchanContext& ctx) {
    return ctx.lifecycle.cancelTimer().andThen([&](Unit) { return ctx.lifecycle.close(); });
}
constexpr Mod mod{nullptr, request, nullptr, nullptr, nullptr, onTimer};
}
STACKCHAN_MOD(mod)
