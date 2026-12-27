#pragma once
#include "stackchan/preferences.hpp"
#include "stackchan/web_json.hpp"
namespace stackchan::web {
struct MCPTool {
    Text name, description, inputSchema;
    void (*handler)(StackchanContext&, WebJson, Buffer<2048>&);
};
template <unsigned MaxTools> class MCPServerService {
    struct StoredTool {
        char name[65]{}, description[257]{}, schema[1025]{};
        uint16_t n{}, d{}, s{};
        decltype(MCPTool::handler) handler{};
        MCPTool view() const { return {{name, n}, {description, d}, {schema, s}, handler}; }
        void assign(MCPTool tool) {
            detail::copy(name, tool.name.data, n = tool.name.size);
            detail::copy(description, tool.description.data, d = tool.description.size);
            detail::copy(schema, tool.inputSchema.data, s = tool.inputSchema.size);
            handler = tool.handler;
        }
    };
    StoredTool tools_[MaxTools]{};
    unsigned count_{};
    static constexpr unsigned responseBytes = 8192;
    Buffer<responseBytes> output;
    Buffer<2048> message;
    Buffer<64> method;
    PreferenceBuffer<256> preference;
    Buffer<248> configured; // 255 bytes less "Bearer "
    Text trim(Text t) {
        auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
        while (t.size && space(*t.data)) {
            ++t.data;
            --t.size;
        }
        while (t.size && space(t.data[t.size - 1]))
            --t.size;
        return t;
    }
    bool authorized(Text header) {
        Text expected = trim(configured.text());
        header = trim(header);
        if (!expected.size || header.size < 7)
            return false;
        constexpr char bearer[] = "bearer";
        for (unsigned i = 0; i < 6; i++)
            if ((header.data[i] | 32) != bearer[i])
                return false;
        if (header.data[6] != ' ' && header.data[6] != '\t')
            return false;
        Text token = trim({header.data + 6, header.size - 6});
        uint32_t diff = token.size ^ expected.size;
        for (unsigned i = 0; i < token.size || i < expected.size; i++)
            diff |= (i < token.size ? uint8_t(token.data[i]) : 0) ^
                    (i < expected.size ? uint8_t(expected.data[i]) : 0);
        return !diff;
    }

    void describe(MCPTool tool) {
        output.append(R"({"name":)");
        output.quote(tool.name);
        output.append(R"(,"description":)");
        output.quote(tool.description);
        output.append(R"(,"inputSchema":)");
        output.append(tool.inputSchema);
        output.byte('}');
    }

  public:
    void configureToken(Text token = {}) {
        token = trim(token);
        if (!token.size && Preference::get("mcp", "token", preference).isOk() &&
            preference.header.kind == SC_PREF_TEXT)
            token = preference.text();
        setToken(token);
    }
    bool setToken(Text token) {
        configured.clear();
        configured.append(trim(token));
        return configured.good();
    }
    bool addTool(MCPTool tool) {
        if (!tool.name.data || !tool.name.size || tool.name.size >= sizeof(StoredTool::name) ||
            tool.description.size >= sizeof(StoredTool::description) ||
            (tool.description.size && !tool.description.data) || !tool.inputSchema.data ||
            tool.inputSchema.size >= sizeof(StoredTool::schema) || !tool.handler || !tool.inputSchema.size ||
            tool.inputSchema.data[0] != '{' ||
            !WebJson::parse(tool.inputSchema.data, tool.inputSchema.size).data())
            return false;
        unsigned slot = 0;
        while (slot < count_ && !equal(tools_[slot].view().name, tool.name))
            ++slot;
        if (slot == MaxTools)
            return false;
        // Check the escaped list in the existing output buffer before committing a replacement.
        output.clear();
        for (unsigned i = 0; i < count_; ++i)
            if (i != slot)
                describe(tools_[i].view());
        describe(tool);
        // Reserve 128 bytes for the request ID and 64 for the JSON-RPC envelope.
        if (!output.good() || output.text().size + 192 + count_ > responseBytes)
            return false;
        tools_[slot].assign(tool);
        if (slot == count_)
            ++count_;
        return true;
    }
    bool removeTool(Text name) {
        for (unsigned i = 0; i < count_; ++i)
            if (equal(tools_[i].view().name, name)) {
                for (++i; i < count_; ++i)
                    tools_[i - 1] = tools_[i];
                --count_;
                return true;
            }
        return false;
    }
    template <class Visit> void getTools(Visit visit) const {
        for (unsigned i = 0; i < count_; ++i)
            visit(tools_[i].view());
    }
    static Response health(StackchanContext&, const Request&) {
        return Response::object(R"({"status":"ok"})");
    }
    Response rpc(StackchanContext& ctx, const Request& req) {
        if (!authorized(req.authorization))
            return Response::object(R"({"error":"Unauthorized"})", 401);
        auto doc = WebJson::parse(req.body.data, req.body.size);
        auto id = raw(doc.field("id"));
        output.clear();
        output.append(R"({"jsonrpc":"2.0","id":)");
        if (id.size && (id.data[0] == '"' || id.data[0] == '-' || (id.data[0] >= '0' && id.data[0] <= '9')))
            output.append(id);
        else
            output.append("null");
        auto error = [&](Text code, Text detail) {
            output.append(R"(,"error":{"code":)");
            output.append(code);
            output.append(R"(,"message":)");
            output.quote(detail);
            output.append("}}");
            return output.good() ? Response::object(output.text()) : Response::object("{}", 500);
        };
        if (!doc.data())
            return error("-32700", "Parse error");
        if (!method.decode(doc.field("jsonrpc")) || !equal(method.text(), "2.0"))
            return error("-32600", "Invalid Request");
        if (!method.decode(doc.field("method")))
            return error("-32601", "Method not found");
        if (equal(method.text(), "initialize")) {
            output.append(
                R"(,"result":{"protocolVersion":"2024-11-05","capabilities":{"tools":{}},"serverInfo":{"name":"stack-chan-mcp-server","version":"1.0.0"}}})");
        } else if (equal(method.text(), "tools/list")) {
            output.append(R"(,"result":{"tools":[)");
            for (unsigned i = 0; i < count_; ++i) {
                if (i)
                    output.byte(',');
                describe(tools_[i].view());
            }
            output.append("]}}");
        } else if (equal(method.text(), "tools/call")) {
            auto params = doc.field("params");
            auto args = params.field("arguments");
            message.clear();
            if (!method.decode(params.field("name")))
                return error("-32602", "Invalid tool name");
            unsigned i = 0;
            while (i < count_ && !equal(tools_[i].view().name, method.text()))
                ++i;
            if (i == count_)
                return error("-32602", "Invalid tool name");
            tools_[i].handler(ctx, args, message);
            if (!message.good())
                return Response::object("{}", 500);
            output.append(R"(,"result":{"content":[{"type":"text","text":)");
            output.quote(message.text());
            output.append("}]}}");
        } else
            return error("-32601", "Method not found");
        return output.good() ? Response::object(output.text()) : Response::object("{}", 500);
    }
};
} // namespace stackchan::web
