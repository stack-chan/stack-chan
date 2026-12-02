#include "stackchan/mod.hpp"

namespace probe {
extern const stackchan::Text streamUrl, reportUrl;
}
namespace {
using namespace stackchan;
struct Report {
    uint32_t bytes{}, digest{};
    sc_frame_window idle{}, stream{};
};
static_assert(sizeof(Report) == 88);
Http::Request<2200> request;
Http::Chunk<8192> chunk;
bool waitingForIdle;

Status receive(StackchanContext& ctx, Report& result) {
    auto& http = ctx.connectivity.http;
    auto opened = http.open(request, Http::Method::get, probe::streamUrl);
    if (opened.isErr()) return Status::err(opened.error());
    auto status = opened.value() == 200 ? SC_OK : SC_IO;
    bool measuring = false;
    while (status == SC_OK) {
        auto read = http.read(chunk);
        if (read.isErr()) { status = read.error(); break; }
        auto bytes = read.value();
        if (!bytes.size) break;
        if (!result.bytes) {
            auto start = ctx.ui.beginFrameWindow();
            if (start.isErr()) { status = start.error(); break; }
            measuring = true;
        }
        result.bytes += bytes.size;
        if (result.bytes == 240 * 1024) {
            auto end = ctx.ui.endFrameWindow();
            if (end.isErr()) { status = end.error(); break; }
            measuring = false;
            result.stream = end.value();
        }
        auto sum = Http::crc32(chunk, bytes.size, result.digest);
        if (sum.isErr()) { status = sum.error(); break; }
        result.digest = sum.value();
    }
    if (measuring) ctx.ui.endFrameWindow();
    auto closed = http.close();
    return status == SC_OK ? closed : Status::err(status);
}

Result<bool> report(StackchanContext& ctx, const Report& result) {
    auto& http = ctx.connectivity.http;
    Bytes body{reinterpret_cast<const uint8_t*>(&result), sizeof(result)};
    auto opened = http.open(request, Http::Method::post, probe::reportUrl, "application/octet-stream", {}, body);
    if (opened.isErr()) return Result<bool>::err(opened.error());
    auto closed = http.close();
    if (closed.isErr()) return Result<bool>::err(closed.error());
    if (opened.value() == 202) return Result<bool>::ok(true);
    return opened.value() == 204 ? Result<bool>::ok(false) : Result<bool>::err(SC_IO);
}

Status startTrial(StackchanContext& ctx) {
    if (waitingForIdle) return Status::ok({});
    auto start = ctx.ui.beginFrameWindow();
    if (start.isErr()) return start;
    auto scheduled = ctx.lifecycle.schedule(2000);
    waitingForIdle = scheduled.isOk();
    if (!waitingForIdle) ctx.ui.endFrameWindow();
    return scheduled;
}
Status endTrial(StackchanContext& ctx) {
    if (!waitingForIdle) return Status::ok({});
    waitingForIdle = false;
    Report result;
    auto idle = ctx.ui.endFrameWindow();
    if (idle.isErr()) return Status::err(idle.error());
    result.idle = idle.value();
    auto verified = receive(ctx,result).andThen([&](Unit){ return report(ctx,result); });
    if (verified.isOk() && verified.value()) return startTrial(ctx);
    return ctx.face.setEmotion(verified.isOk() ? Emotion::happy : Emotion::sad);
}
Status setup(StackchanContext& ctx) {
    auto hand = ctx.ui.setHandAnimation("clap");
    if (hand.isErr()) return hand;
    auto network = ctx.connectivity.wait(20000);
    if (network.isErr() || network.value() != NetworkState::connected) return ctx.face.setEmotion(Emotion::sad);
    return startTrial(ctx);
}
constexpr Mod mod{nullptr, setup, startTrial, nullptr, nullptr, endTrial};
}
STACKCHAN_MOD(mod)
