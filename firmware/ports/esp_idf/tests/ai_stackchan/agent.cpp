#include "stackchan/tool_agent.hpp"
#include <cassert>
#include <string_view>

using namespace stackchan;
using namespace stackchan::voice;
static std::string_view str(Text t) {
    return {t.data, t.size};
}
struct Model final : LLM {
    unsigned calls{};
    bool incomplete{}, repeat{};
    char names[2][12]{"set_emotion", "observe"};
    OutputContent part{OutputContent::Type::outputText, "reply"};
    OutputItem out[3]{FunctionCall{"f1", "c1", {names[0], 11}, "{}"},
                      FunctionCall{"f2", "c2", {names[1], 7}, "{}"},
                      OutputMessage{"m", Phase::finalAnswer, {&part, 1}}};
    Capabilities capabilities() const override { return {true, true}; }
    ProviderResult<ModelResponse> createResponse(const ResponseRequest& request,
                                                 const AgentOptions&) override {
        assert(str(request.instructions) == "instructions" && request.tools.size == 2);
        ++calls;
        if (calls == 1)
            assert(request.input.size == 1);
        else {
            assert(request.input.size == 5);
            assert(str(request.input.data[1].call.name) == "set_emotion");
            assert(str(request.input.data[2].call.name) == "observe");
            assert(str(request.input.data[3].functionOutput.output) == "one");
            assert(str(request.input.data[4].functionOutput.output) == "two");
            assert(request.toolChoice == ResponseRequest::ToolChoice::none);
        }
        bool tools = calls == 1 || repeat;
        return ProviderResult<ModelResponse>::ok(
            {"r",
             incomplete ? ModelResponse::Status::incomplete : ModelResponse::Status::completed,
             {tools ? out : out + 2, incomplete ? 3u : (tools ? 2u : 1u)}});
    }
};
struct Tools final : ToolSet {
    Model& model;
    explicit Tools(Model& m) : model(m) {}
    bool fail{};
    unsigned count{};
    FunctionDefinition defs[2]{{"set_emotion", {}, "{}"}, {"observe", {}, "{}"}};
    View<FunctionDefinition> definitions() const override { return {defs, 2}; }
    ProviderResult<FunctionOutput> execute(const FunctionCall& call, const ToolContext& context) override {
        assert(str(context.callId) == str(call.callId));
        ++count;
        if (fail)
            return ProviderResult<FunctionOutput>::err({Failure::Code::toolFailed, "tool error"});
        model.names[1][0] = 'X';
        assert(str(call.name) == (count == 1 ? "set_emotion" : "observe"));
        return ProviderResult<FunctionOutput>::ok({call.callId, count == 1 ? Text("one") : Text("two")});
    }
};
int main() {
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        Model m;
        Tools t(m);
        m.incomplete = scenario == 1;
        t.fail = scenario == 2;
        m.repeat = scenario == 3;
        bool cancelled = scenario == 4;
        ToolAgent agent(m, t, "instructions", 1);
        InputContent c{InputContent::Type::text, "hello"};
        InputItem item = InputMessage{Role::user, {&c, 1}};
        auto result = agent.run({{&item, 1}, "s", "t"}, {{&cancelled}, {}});
        switch (scenario) {
        case 0:
            assert(result.status == AgentResult::Status::completed && result.appended.size == 5 &&
                   t.count == 2);
            break;
        case 1:
            assert(result.status == AgentResult::Status::incomplete && result.appended.size == 1 && !t.count);
            break;
        case 2:
            assert(result.status == AgentResult::Status::failed && t.count == 1);
            assert(str(result.appended.data[2].functionOutput.output) ==
                   R"({"status":"failed","effect":"unknown"})");
            assert(str(result.appended.data[3].functionOutput.output) == R"({"status":"not_executed"})");
            break;
        case 3:
            assert(result.status == AgentResult::Status::failed &&
                   result.error.code == Failure::Code::resourceExhausted && t.count == 2);
            break;
        case 4:
            assert(result.status == AgentResult::Status::cancelled && !m.calls && !t.count);
            break;
        }
    }
}
