# MCP server MOD

Build this independently installable MOD with `python3 tools/mod.py build packages/examples/mcp/mod.cpp -o mcp.scmod` from `stackchan-idf`. The MCP Server drawer toggle displays the current Wi-Fi endpoint. The device serves `GET /health` and `POST /mcp` on port 8080. Set the string preference `mcp.token` before launching. Every JSON-RPC request requires the matching Bearer token. A missing token leaves the health check available.

The MOD implements initialize, tools/list and tools/call with the set_emotion and say_message tools. It uses the public C++ SDK HTTP route and MCP tool registries. The SDK copies registered paths, tool names, descriptions and schemas. A service can replace or remove its own handlers. The host supports two listener handles on separate ports per MOD. Each listener dispatches one request at a time. Close wakes an outstanding request, invalidates the handle and releases the socket.

If ESP-IDF fails to stop a listener, its owner can retry close. Unloading the MOD immediately revokes its handles. The next MOD's first open retries any unfinished listener cleanup before using the slots. The native listener test covers stop failures during both route registration and MOD unload.

The say_message tool uses the installed Japanese voice dictionary for kanji, hiragana and katakana. See the [LAN device test](../../../ports/esp_idf/tests/http_server/README.md) for commands and coverage.
