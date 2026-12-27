#include "stackchan/koe.hpp"
#include "stackchan/mcp_server.hpp"
namespace {
using namespace stackchan;
using namespace stackchan::web;
HttpServerService<2> server;
MCPServerService<2> mcp;
Buffer<2048> argument;
bool shown{}, drawerInstalled{}, waitingForNetwork{};
sc_status serverStatus = SC_UNAVAILABLE;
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
    shown = false;
    mcp.configureToken();
    mcp.addTool(
        {"set_emotion", "Change robot facial expression/emotion",
         R"({"type":"object","properties":{"emotion":{"type":"string","description":"Robot emotion. Available options: NEUTRAL, ANGRY, SAD, HAPPY, SLEEPY, DOUBTFUL, COLD, HOT"}},"required":["emotion"]})",
         setEmotion});
    mcp.addTool(
        {"say_message", "Make robot speak a message",
         R"({"type":"object","properties":{"message":{"type":"string","description":"Text message for the robot to speak"}},"required":["message"]})",
         speak});
    server.route(SC_GET, "/health", mcp.health);
    server.route(SC_POST, "/mcp",
                 [](StackchanContext& ctx, const Request& req) { return mcp.rpc(ctx, req); });
    serverStatus = server.open().error();
    DrawerItem item{};
    item.button = {1, "mcp-server:endpoint", "MCP Server", ""};
    item.kind = SC_DRAWER_TOGGLE;
    auto drawer = ctx.ui.addDrawerItem(item);
    if (drawer.isErr()) {
        server.close();
        return drawer;
    }
    drawerInstalled = true;
    if (serverStatus != SC_OK)
        return Status::ok({});
    auto scheduled = ctx.lifecycle.schedule(20);
    if (scheduled.isErr()) {
        ctx.ui.removeDrawerButton(drawerKey);
        drawerInstalled = false;
        server.close();
    }
    return scheduled;
}
Status showEndpoint(StackchanContext& ctx);
Status toggle(StackchanContext& ctx, uint16_t id) {
    if (id != 1)
        return Status::err(SC_INVALID);
    shown = !shown;
    auto state = ctx.ui.setDrawerButtonState(drawerKey, shown);
    if (state.isErr()) {
        shown = !shown;
        return state;
    }
    waitingForNetwork = shown && serverStatus == SC_OK;
    if (!shown)
        return ctx.ui.hideBalloon();
    return showEndpoint(ctx);
}
Status showEndpoint(StackchanContext& ctx) {
    if (serverStatus != SC_OK)
        return ctx.ui.showBalloon("MCP server error:\nfailed to start");
    auto connected = ctx.connectivity.network();
    if (connected.isOk() && connected.value() == NetworkState::connecting)
        return Status::ok({});
    waitingForNetwork = false;
    if (connected.isErr())
        return ctx.ui.showBalloon("MCP server unavailable:\nnetwork is not supported");
    if (connected.value() != NetworkState::connected)
        return ctx.ui.showBalloon("MCP server unavailable:\nnetwork is not connected");
    auto ip = detail::read<sc_server_address>(SC_SERVER_ADDRESS);
    if (ip.isErr())
        return ctx.ui.showBalloon("MCP server unavailable:\nIP address is not available");
    auto address = ip.value();
    Buffer<80> label;
    label.append("MCP server:\nhttp://");
    label.append(cstring(address.text));
    label.append(":8080/mcp");
    return ctx.ui.showBalloon(label.text());
}
Status poll(StackchanContext& ctx) {
    if (shown && waitingForNetwork)
        showEndpoint(ctx);
    auto result = server.poll(ctx, Response::object(R"({"error":"Not Found"})", 404));
    return result.isErr() ? result : ctx.lifecycle.schedule(20);
}
Status close(StackchanContext& ctx) {
    if (shown)
        ctx.ui.hideBalloon();
    if (drawerInstalled)
        ctx.ui.removeDrawerButton(drawerKey);
    drawerInstalled = shown = waitingForNetwork = false;
    ctx.lifecycle.cancelTimer();
    return server.close();
}
constexpr Mod mod{nullptr, start, nullptr, close, toggle, poll};
} // namespace
STACKCHAN_MOD(mod)
