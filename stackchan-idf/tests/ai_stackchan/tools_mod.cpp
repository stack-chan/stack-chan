#include "../../packages/ai_stackchan/tools.hpp"
#include "stackchan/tool_agent.hpp"

namespace {
using namespace ai_stackchan;
ResponsesModel::Workspace workspace;
Status run(StackchanContext& ctx) {
    static ResponsesModel model("fixture", "fixture-model", workspace);
    auto camera = ctx.camera.available();
    if (camera.isErr())
        return Status::err(camera.error());
    static RobotTools tools(ctx, model, camera.value());
    static ToolAgent agent(model, tools, instructions, 4);
    InputContent part{InputContent::Type::text, "なにが見える？"};
    InputItem input = InputMessage{Role::user, {&part, 1}};
    auto result = agent.run({{&input, 1}, "fixture-session", "1"}, {});
    if (result.status != AgentResult::Status::completed)
        return Status::err(SC_IO);
    char buffer[256];
    auto text = outputText(result.response, buffer, sizeof(buffer));
    if (text.isErr())
        return Status::err(SC_IO);
    return ctx.ui.showBalloon(text.value());
}
constexpr Mod mod{.onContextCreated = run};
} // namespace
STACKCHAN_MOD(mod)
