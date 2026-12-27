#include "stackchan/koe.hpp"
#include "stackchan/mcp_server.hpp"
namespace {
using namespace stackchan;
using namespace stackchan::web;
HttpServerService<2> server;
MCPServerService<2> mcp;
Buffer<2048> argument;
bool running{};
constexpr Text drawerKey = "mcp-server:endpoint";
constexpr Text names[]{"NEUTRAL", "ANGRY", "SAD", "HAPPY", "SLEEPY", "DOUBTFUL", "COLD", "HOT"};
void setEmotion(StackchanContext& ctx, WebJson args, Buffer<2048>& message) {
    bool matched = false;
    if (argument.decode(args.field("emotion")) && argument.text().size) {
        auto s = argument.text();
        for (unsigned i = 0; i < 8; ++i) {
            if (s.size != names[i].size)
                continue;
            bool same = true;
            for (unsigned j = 0; j < s.size; ++j)
                if ((s.data[j] & ~32) != names[i].data[j])
                    same = false;
            if (!same)
                continue;
            if (ctx.face.setEmotion(Emotion(i)).isErr())
                message.append("Error setting emotion");
            else {
                message.append("Robot emotion changed to: ");
                message.append(names[i]);
            }
            matched = true;
            break;
        }
        if (!matched)
            message.append("Error: Invalid emotion. Available options: NEUTRAL, ANGRY, SAD, HAPPY, "
                           "SLEEPY, DOUBTFUL, COLD, HOT");
    } else
        message.append("Error: Emotion is required and must be a string");
}
void speak(StackchanContext& ctx, WebJson args, Buffer<2048>& message) {
    if (!argument.decode(args.field("message")) || !argument.text().size)
        message.append("Error: Message is required and must be a string");
    else if (voice::speakJapanese(ctx.audio.speaker, argument.text()).isErr())
        message.append("Error speaking message");
    else {
        message.append("Robot said: \"");
        message.append(argument.text());
        message.byte('"');
    }
}
Status start(StackchanContext& ctx) {
    mcp.addTool(
        {"set_emotion", "Change robot facial expression/emotion",
         R"({"type":"object","properties":{"emotion":{"type":"string","description":"Robot emotion. Available options: NEUTRAL, ANGRY, SAD, HAPPY, SLEEPY, DOUBTFUL, COLD, HOT"}},"required":["emotion"]})",
         setEmotion});
    mcp.addTool(
        {"say_message", "Make robot speak a message",
         R"({"type":"object","properties":{"message":{"type":"string","description":"Text message for the robot to speak"}},"required":["message"]})",
         speak});
    return ctx.ui.addDrawerItem({{1, "mcp-server:endpoint", "MCP (HTTP)", ""}, SC_DRAWER_TOGGLE, 0, 0, {}});
}
Status stop(StackchanContext& ctx) {
    ctx.lifecycle.cancelTimer();
    auto result = server.close();
    running = result.isErr();
    ctx.ui.setDrawerButtonState(drawerKey, running);
    ctx.ui.hideBalloon();
    return result;
}
Status toggle(StackchanContext& ctx, uint16_t id) {
    if (id != 1)
        return Status::err(SC_INVALID);
    if (running)
        return stop(ctx);
    auto connected = ctx.connectivity.network();
    if (connected.isErr() || connected.value() != NetworkState::connected)
        return ctx.ui.showBalloon("MCP: connect to Wi-Fi first");
    mcp.configureToken();
    server.route(SC_GET, "/health", mcp.health);
    server.route(SC_POST, "/mcp",
                 [](StackchanContext& ctx, const Request& req) { return mcp.rpc(ctx, req); });
    if (server.open().isErr()) {
        server.close();
        return ctx.ui.showBalloon("MCP: failed to start");
    }
    running = true;
    auto ip = detail::read<sc_server_address>(SC_SERVER_ADDRESS);
    if (ip.isErr() || ctx.lifecycle.schedule(20).isErr() ||
        ctx.ui.setDrawerButtonState(drawerKey, true).isErr()) {
        stop(ctx);
        return ctx.ui.showBalloon("MCP: unavailable");
    }
    auto address = ip.value();
    Buffer<80> label;
    label.append("MCP server:\nhttp://");
    label.append(cstring(address.text));
    label.append(":8080/mcp");
    auto shown = ctx.ui.showBalloon(label.text());
    if (shown.isErr())
        stop(ctx);
    return shown;
}
Status poll(StackchanContext& ctx) {
    if (!running)
        return Status::ok({});
    auto result = server.poll(ctx, Response::object(R"({"error":"Not Found"})", 404));
    if (result.isOk())
        result = ctx.lifecycle.schedule(20);
    if (result.isErr())
        stop(ctx);
    return result;
}
Status close(StackchanContext& ctx) {
    auto result = stop(ctx);
    ctx.ui.removeDrawerButton(drawerKey);
    return result;
}
constexpr Mod mod{nullptr, start, nullptr, close, toggle, poll};
} // namespace
STACKCHAN_MOD(mod)
