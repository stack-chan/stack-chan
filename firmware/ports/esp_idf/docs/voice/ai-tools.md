# AI Tool Execution and MCP on CoreS3 (C++)

The [CoreS3 C++ MOD SDK](../../../../sdk/README.md) provides two distinct tool mechanisms:

- **In-MOD AI tool execution** (`ToolSet` and `ToolAgent` in [`voice_contracts.hpp`](../../../../sdk/core/include/stackchan/voice_contracts.hpp) and [`tool_agent.hpp`](../../../../sdk/core/include/stackchan/tool_agent.hpp)) for handling function calls returned by an `LLM` such as `ResponsesModel`.
- **HTTP MCP server** (`MCPServerService` in [`mcp_server.hpp`](../../../../sdk/providers/include/stackchan/mcp_server.hpp)) for exposing robot capabilities to external MCP clients, demonstrated in [`packages/examples/mcp/mod.cpp`](../../../../packages/examples/mcp/mod.cpp).

> **MCP Client Limitation**: Unlike the Moddable JS host (`toolsFromMCP` / `MCPClientService`), the C++ CoreS3 host and SDK do **not** provide an MCP client or automatic remote tool discovery. If a C++ MOD needs to call remote tools, implement a custom `ToolSet` subclass over `Http` and validate all arguments manually.

## Implementing `ToolSet` and Validating Arguments

Unlike the JS `ToolSet.create()`, the C++ `ToolSet` interface has **no built-in JSON Schema runtime validator**. `responses::prepare()` ([`responses_input.hpp`](../../../../sdk/providers/include/stackchan/responses_input.hpp)) checks that each `FunctionDefinition::parametersJson` is syntactically valid JSON when building the model request (failing with `Failure::Code::resourceExhausted` if invalid or oversized), but it does **not** validate model arguments against that schema before calling `execute()`.

Every `ToolSet::execute()` implementation must validate:

1. `context.scope.cancelled()` before running side effects.
2. `call.name` and non-empty `call.callId`.
3. `call.arguments` size and JSON structure using `JsonView` (`stackchan/json_view.hpp`) and a fixed `web::Buffer`.
4. All domain constraints (required fields, allowed enums, numeric bounds, no unexpected extra keys).

Return `Failure::Code::toolFailed` on invalid arguments:

```cpp
#include "stackchan/json_view.hpp"
#include "stackchan/model_writer.hpp"
#include "stackchan/voice_contracts.hpp"

using namespace stackchan;
using namespace stackchan::voice;

class ModeTool final : public ToolSet {
    static constexpr FunctionDefinition defs_[]{
        {"current_mode", "Read the current application mode.",
         R"({"type":"object","properties":{},"additionalProperties":false})"}};
    responses::ModelWriter<512> out_;

  public:
    View<FunctionDefinition> definitions() const override { return {defs_, 1}; }

    ProviderResult<FunctionOutput> execute(const FunctionCall& call, const ToolContext& ctx) override {
        if (ctx.scope.cancelled())
            return ProviderResult<FunctionOutput>::err({Failure::Code::cancelled, "Cancelled"});
        if (call.name.size != 12 || __builtin_memcmp(call.name.data, "current_mode", 12) ||
            !call.callId.size || call.arguments.size > 64)
            return ProviderResult<FunctionOutput>::err({Failure::Code::toolFailed, "Invalid call"});
        // Accept only an empty JSON object (whitespace allowed); reject other JSON values or extra keys.
        auto args = JsonView::parse(call.arguments.data, call.arguments.size);
        if (!args.members([](JsonView, JsonView) { return false; }))
            return ProviderResult<FunctionOutput>::err({Failure::Code::toolFailed, "Invalid arguments"});

        out_.clear();
        out_.append(R"({"mode":"conversation"})");
        auto text = out_.finish();
        if (!text.size)
            return ProviderResult<FunctionOutput>::err({Failure::Code::resourceExhausted, "Output limit"});
        return ProviderResult<FunctionOutput>::ok({call.callId, text});
    }
};
```

For a complete multi-tool implementation (`set_emotion` and camera `observe` with strict `soleField()` checks and enum matching), see [`packages/examples/ai_conversation/ptt/tools.hpp`](../../../../packages/examples/ai_conversation/ptt/tools.hpp).

## Tool Loop, Cancellation, and Failure Semantics

`ToolAgent<MaxItems, MaxParts, TextBytes>` ([`tool_agent.hpp`](../../../../sdk/core/include/stackchan/tool_agent.hpp)) runs the model-and-tool loop either synchronously via `run()` or cooperatively one step per timer tick via `begin()` → `advance()` → `result()` (used by [`DialogueAgent`](../../../../packages/examples/ai_conversation/ptt/history.hpp) to avoid starving the MOD event loop):

- **Capability check**: If `tools.definitions().size > 0` and `!model.capabilities().tools`, `ToolAgent` fails immediately with `Failure::Code::unsupportedCapability`.
- **Tool round limit**: When `round == maxToolRounds`, `ToolAgent` sends `ResponseRequest::ToolChoice::none`. If the model still emits function calls at or past `maxToolRounds`, `ToolAgent` fails with `Failure::Code::resourceExhausted` (`"Tool round limit"`) and appends `{"status":"not_executed"}` outputs for those calls.
- **Cooperative cancellation**: Because Wasm MOD execution is synchronous and single-threaded, setting `Scope::aborted` cannot preempt an in-flight C++ call or host HTTP request. Check `context.scope.cancelled()` between operations (for example, [`Vision::observe()`](../../../../sdk/core/include/stackchan/vision.hpp) checks it before capture, on each camera chunk read, and around `createResponse()`).
- **Unknown-effect safety**: If `tools.execute()` returns an error or a mismatched `callId`, `ToolAgent` records `{"status":"failed","effect":"unknown"}` for that call and `{"status":"not_executed"}` for remaining calls in the batch, then stops with `AgentResult::Status::failed`. Do not blindly retry irreversible actions after cancellation or an unknown-effect failure.

## Static Context and Result Budgets

Wasm MODs run within a hard 512 KiB linear memory cap (`--max-memory=524288` in [`mod.py`](../../tools/mod.py)) with no dynamic heap. All tool and response budgets are compile-time fixed buffers that report `Failure::Code::resourceExhausted` on overflow:

| Component | Default Compile-Time Limits | Source |
| --- | --- | --- |
| `ToolAgent<MaxItems, MaxParts, TextBytes>` | `64` items, `64` output parts, `24,576` B text storage | [`tool_agent.hpp`](../../../../sdk/core/include/stackchan/tool_agent.hpp) |
| `ResponsesModel::Workspace` | `65,536` B request JSON, `67,840` B HTTP packet, `32` output items, `64` output parts | [`responses_model.hpp`](../../../../sdk/providers/include/stackchan/responses_model.hpp) |
| `RobotTools` (`ai_conversation` sample) | `4,096` B decoded argument, `8,192` B serialized tool output, `32,768` B JPEG image | [`ptt/tools.hpp`](../../../../packages/examples/ai_conversation/ptt/tools.hpp) |
| `DialogueAgent` (`ai_conversation` sample) | `12` turns, `64` entries, `32,768` B serialized history | [`ptt/history.hpp`](../../../../packages/examples/ai_conversation/ptt/history.hpp) |

Tool authors must bound their own buffers and serialized JSON size; `ToolAgent` copies tool outputs into its `TextBytes` arena and fails the turn if the total exceeds capacity.

## Exposing Robot Tools with `MCPServerService`

To let an external AI client control CoreS3 over HTTP, use `MCPServerService<MaxTools>` ([`mcp_server.hpp`](../../../../sdk/providers/include/stackchan/mcp_server.hpp)) together with `HttpServerService` (see [`packages/examples/mcp/mod.cpp`](../../../../packages/examples/mcp/mod.cpp)):

1. Register tools with `addTool({name, description, inputSchema, handler})`. `addTool()` verifies that `inputSchema` is a valid JSON object (`{...}`) and fits within the fixed limits:
   - `name` ≤ 64 B, `description` ≤ 256 B, `inputSchema` ≤ 1,024 B
   - Per-call text reply buffer: `Buffer<2048>`
   - Full JSON-RPC response buffer (including `tools/list` output): `Buffer<8192>`
2. Configure authentication with `mcp.configureToken()` (reads NVS `mcp.token`, up to 248 B) or `mcp.setToken(...)`. Every `POST /mcp` request is checked in constant time against `Authorization: Bearer <token>`; missing or mismatched tokens return HTTP `401`.
3. Mount `GET /health` → `mcp.health` and `POST /mcp` → `mcp.rpc`, then poll `HttpServerService::poll()` from `Mod::onTimer`. Supported JSON-RPC 2.0 methods (`protocolVersion: "2024-11-05"`): `initialize`, `tools/list`, and `tools/call`.

> **Security Warning**: `MCPServerService` serves **plain HTTP (no TLS)** on port `8080`, so Bearer tokens travel unencrypted. Run it only on an isolated test network with a dedicated disposable token, and toggle **MCP (HTTP)** off in the Drawer when finished.

## Verification

1. **Build both samples** from `firmware/`:
   ```sh
   python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o ai.scmod
   python3 ports/esp_idf/tools/mod.py build packages/examples/mcp/mod.cpp --std c++20 -o mcp.scmod
   ```
2. **Test the MCP server on CoreS3**:
   - Set NVS `mcp.token` (e.g., `test-token`), install `mcp.scmod`, connect to Wi-Fi, and enable **MCP (HTTP)** from the Drawer. Note the device IP shown in the balloon (`http://<IP>:8080/mcp`).
   - Run health, auth-rejection, discovery, and tool-call checks from a machine on the same isolated network:
     ```sh
     curl -s http://<IP>:8080/health
     curl -i -s -X POST http://<IP>:8080/mcp -H "Content-Type: application/json" -d '{"jsonrpc":"2.0","id":1,"method":"tools/list"}'
     curl -s -X POST http://<IP>:8080/mcp \
       -H "Authorization: Bearer test-token" -H "Content-Type: application/json" \
       -d '{"jsonrpc":"2.0","id":2,"method":"tools/list"}'
     curl -s -X POST http://<IP>:8080/mcp \
       -H "Authorization: Bearer test-token" -H "Content-Type: application/json" \
       -d '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"set_emotion","arguments":{"emotion":"HAPPY"}}}'
     ```
   - Confirm `/health` returns `{"status":"ok"}`, the unauthenticated request returns `401`, `tools/list` returns `set_emotion` and `say_message`, and `tools/call` changes the face expression.
   - Disable **MCP (HTTP)** in the Drawer when finished.

## Related Documents

- [Voice Conversation Quickstart](./voice-quickstart.md)
- [STT/TTS Adapter Guide (Japanese)](./stackchan-voice-adapters.md)
- [CoreS3 C++ MOD SDK README](../../../../sdk/README.md)
