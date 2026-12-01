#include "../controller.hpp"
#include "stackchan/json_view.hpp"
#include "stackchan/opus.hpp"
#include "stackchan/web_json.hpp"
#include "stackchan/websocket.hpp"
namespace voice_path {
extern const char routeConfig[];
}
namespace voice_path::xiaozhi {
using web::Buffer;
using web::WebJson;
bool equal(Text a, Text b) {
    return a.size == b.size && (!a.size || !__builtin_memcmp(a.data, b.data, a.size));
}
bool quoted(WebJson value, Text s) {
    return value.raw().size == s.size + 2 && value.raw().data[0] == '"' &&
           !__builtin_memcmp(value.raw().data + 1, s.data, s.size);
}
int integer(WebJson v, int fallback) {
    if (!v.raw().data)
        return fallback;
    int n{};
    return JsonView::parse(v.raw().data, v.raw().size).integer(n) ? n : -1;
}
WebJson config;
Buffer<256> url, session;
Buffer<SC_WS_XIAOZHI_HEADER_LIMIT> headers;
Buffer<4096> value;
Buffer<16384> outgoing;
websocket::WorkerEvent<32768> event;
voice::MonoPcm<960> microphone{16000, {}};
sc_opus_encode up;
sc_opus_decode down;
struct {
    sc_ws_worker_open header;
    char data[SC_WS_URL_LIMIT + SC_WS_XIAOZHI_HEADER_LIMIT];
} handshake;
bool socketOpen{}, lease{}, codec{}, upload{};
unsigned rate{}, duration{};
Text mode{};
Status ok() {
    return Status::ok({});
}
Status send() {
    return outgoing.good() ? websocket::send(outgoing.text()) : Status::err(SC_LIMIT);
}
void envelope(Text type) {
    outgoing.clear();
    outgoing.append("{\"type\":");
    outgoing.quote(type);
    if (session.text().size) {
        outgoing.append(",\"session_id\":");
        outgoing.quote(session.text());
    }
}
Status listen(StackchanContext& ctx) {
    envelope("listen");
    outgoing.append(",\"state\":\"start\",\"mode\":");
    outgoing.quote(mode);
    outgoing.byte('}');
    auto status = send();
    if (status.isOk())
        status = ctx.audio.microphone.runtime.setInputEnabled(true);
    upload = status.isOk();
    return status;
}
Status hello() {
    outgoing.clear();
    outgoing.append(R"({"type":"hello","version":1,"transport":"websocket")");
    auto extension = config.field("helloExtension");
    if (extension.raw().size) {
        auto raw = extension.raw();
        if (raw.data[0] != '{')
            return Status::err(SC_INVALID);
        constexpr const char* reserved[] = {"type",      "version",      "transport", "features",
                                            "text_font", "audio_params", "session_id"};
        for (auto key : reserved)
            if (extension.field(key).raw().data)
                return Status::err(SC_INVALID);
        auto object = JsonView::parse(raw.data, raw.size);
        if (!object.valid())
            return Status::err(SC_INVALID);
        unsigned at = 1;
        while (at < raw.size - 1 && uint8_t(raw.data[at]) <= 32)
            ++at;
        if (at + 1 < raw.size) {
            outgoing.byte(',');
            outgoing.append({raw.data + at, raw.size - at - 1});
        }
    }
    auto features = config.field("features");
    const bool mcp = equal(features.field("mcp").raw(), "true"),
               aec = equal(features.field("aec").raw(), "true");
    if (mcp || aec) {
        outgoing.append(",\"features\":{");
        if (mcp)
            outgoing.append("\"mcp\":true");
        if (aec)
            outgoing.append(mcp ? Text(",\"aec\":true") : Text("\"aec\":true"));
        outgoing.byte('}');
    }
    outgoing.append(
        R"(,"audio_params":{"format":"opus","sample_rate":16000,"channels":1,"frame_duration":60}})");
    return send();
}
Status openCodec(StackchanContext& ctx, WebJson event) {
    if (!quoted(event.field("transport"), "websocket") || integer(event.field("version"), 1) != 1)
        return Status::err(SC_INVALID);
    auto audio = event.field("audio_params");
    rate = 24000;
    duration = 60;
    if (audio.raw().size) {
        if (!quoted(audio.field("format"), "opus") || integer(audio.field("channels"), 0) != 1)
            return Status::err(SC_INVALID);
        rate = integer(audio.field("sample_rate"), -1);
        duration = integer(audio.field("frame_duration"), -1);
    }
    session.clear();
    auto sid = event.field("session_id");
    if (sid.raw().size && (!session.decode(sid) || session.text().size > 200))
        return Status::err(SC_INVALID);
    if (codec) {
        opus::close();
        codec = false;
    }
    auto status = opus::open(rate, duration);
    if (status.isErr())
        return status;
    codec = true;
    ctx.ui.showBalloon("Audio test: ready: speak");
    return listen(ctx);
}
Status mcpMessage(WebJson payload) {
    auto id = payload.field("id"), method = payload.field("method");
    if (!quoted(payload.field("jsonrpc"), "2.0") || !id.raw().size || !method.raw().size ||
        method.raw().data[0] != '"')
        return ok();
    auto first = id.raw().data[0];
    if (first != '"' && first != '-' && (first < '0' || first > '9'))
        return ok();
    envelope("mcp");
    outgoing.append(",\"payload\":{\"jsonrpc\":\"2.0\",\"id\":");
    outgoing.append(id.raw());
    if (quoted(method, "initialize")) {
        outgoing.append(
            R"(,"result":{"protocolVersion":"2024-11-05","capabilities":{"tools":{}},"serverInfo":{"name":)");
        auto info = config.field("mcp").field("serverInfo");
        outgoing.quote(value.decode(info.field("name")) ? value.text() : Text("stack-chan"));
        outgoing.append(",\"version\":");
        outgoing.quote(value.decode(info.field("version")) ? value.text() : Text("unknown"));
        outgoing.append("}}");
    } else if (quoted(method, "tools/list"))
        outgoing.append(R"(,"result":{"tools":[],"nextCursor":""})");
    else {
        const bool tool = quoted(method, "tools/call");
        const bool valid = tool && value.decode(payload.field("params").field("name"));
        if (!tool && !value.decode(method))
            return ok();
        Buffer<4096> error{web::ReserveBuffer{}};
        if (tool && !valid)
            error.append("tools/call requires params.name");
        else {
            error.append(tool ? Text("Unknown tool: ") : Text("Unknown MCP method: "));
            error.append(value.text());
        }
        outgoing.append(tool && !valid ? R"(,"error":{"code":-32602,"message":)"
                                       : R"(,"error":{"code":-32601,"message":)");
        outgoing.quote(error.text());
        outgoing.byte('}');
    }
    outgoing.append("}}");
    return send();
}
Status silence(StackchanContext& ctx) {
    unsigned samples = rate * duration / 1000;
    if (!samples || samples > SC_OPUS_RENDER_SAMPLES)
        return Status::err(SC_INVALID);
    __builtin_memset(down.pcm, 0, samples * 2);
    return ctx.audio.speaker.writePacked(
        rate, reinterpret_cast<uint8_t*>(&down) + offsetof(sc_opus_decode, pcm) - 4, samples * 2 + 4);
}
Status textEvent(StackchanContext& ctx, WebJson item) {
    auto type = item.field("type");
    if (quoted(type, "hello"))
        return openCodec(ctx, item);
    auto sid = item.field("session_id");
    if (session.text().size && sid.raw().size && (!value.decode(sid) || !equal(value.text(), session.text())))
        return ok();
    if (quoted(type, "mcp"))
        return mcpMessage(item.field("payload"));
    if (!quoted(type, "tts"))
        return ok();
    auto state = item.field("state");
    if (quoted(state, "start")) {
        upload = false;
        return ctx.audio.microphone.runtime.setInputEnabled(false);
    }
    if (quoted(state, "stop") && codec) {
        auto status = silence(ctx);
        if (status.isOk())
            status = ctx.audio.speaker.runtime.drainPlayback();
        if (status.isErr())
            return status;
        ctx.ui.showBalloon("Audio test: turn completed");
        return listen(ctx);
    }
    return ok();
}
struct Route {
    static unsigned delay() { return upload ? 1 : 10; }
    static Status record(StackchanContext&) { return ok(); }
    static Status open(StackchanContext& ctx) {
        unsigned length = 0;
        while (length <= SC_SERVER_BODY_LIMIT && routeConfig[length])
            ++length;
        if (length > SC_SERVER_BODY_LIMIT)
            return Status::err(SC_LIMIT);
        config = WebJson::parse(routeConfig, length);
        if (!url.decode(config.field("endpoint")) || !url.text().size)
            return Status::err(SC_INVALID);
        headers.clear();
        auto token = config.field("accessToken");
        if (token.raw().size) {
            if (!value.decode(token))
                return Status::err(SC_INVALID);
            if (value.text().size) {
                headers.append("Authorization: Bearer ");
                headers.append(value.text());
                headers.append("\r\n");
            }
        }
        headers.append("Protocol-Version: 1\r\nDevice-Id: ");
        if (!value.decode(config.field("deviceId")))
            return Status::err(SC_INVALID);
        headers.append(value.text());
        headers.append("\r\nClient-Id: ");
        if (!value.decode(config.field("clientId")))
            return Status::err(SC_INVALID);
        headers.append(value.text());
        headers.append("\r\n");
        if (!headers.good() || !url.good())
            return Status::err(SC_LIMIT);
        auto setting = config.field("listeningMode");
        mode = quoted(setting, "manual")     ? Text("manual")
               : quoted(setting, "realtime") ? Text("realtime")
                                             : Text("auto");
        session.clear();
        auto status = ctx.audio.microphone.runtime.acquire(mediaBudget);
        if (status.isErr())
            return status;
        lease = true;
        status = ctx.audio.speaker.runtime.setVolume(volume);
        if (status.isErr())
            return status;
        handshake.header = {url.text().size | SC_WS_XIAOZHI_V1, headers.text().size};
        detail::copy(handshake.data, url.text().data, url.text().size);
        detail::copy(handshake.data + url.text().size, headers.text().data, headers.text().size);
        status = detail::call(SC_WS_WORKER_OPEN, &handshake,
                              sizeof(handshake.header) + url.text().size + headers.text().size);
        socketOpen = status.isOk();
        return status;
    }
    static Status close(StackchanContext& ctx) {
        auto status = ok();
        if (socketOpen) {
            status = websocket::close();
            socketOpen = false;
        }
        if (codec) {
            auto stopped = opus::close();
            if (status.isOk())
                status = stopped;
            codec = false;
        }
        if (lease) {
            ctx.audio.microphone.runtime.setInputEnabled(false);
            auto released = ctx.audio.microphone.runtime.release();
            if (status.isOk())
                status = released;
            lease = false;
        }
        upload = false;
        return status;
    }
    static Status tick(StackchanContext& ctx) {
        for (unsigned i = 0; i < 8; i++) {
            auto status = event.next();
            if (status.isErr())
                return status;
            switch (event.header.kind) {
            case SC_WS_CONNECTED:
                return hello();
            case SC_WS_IDLE:
                i = 8;
                break;
            case SC_WS_CLOSED:
            case SC_WS_FAILED:
                return Status::err(SC_IO);
            case SC_WS_TEXT: {
                auto item = WebJson::parse(reinterpret_cast<char*>(event.bytes), event.header.length);
                status = textEvent(ctx, item);
                if (status.isErr())
                    return status;
                break;
            }
            case SC_WS_BINARY: {
                if (!codec)
                    return Status::err(SC_INVALID);
                if (upload)
                    break;
                auto n = event.header.length;
                if (!n || n > sizeof(down.packet))
                    return Status::err(SC_INVALID);
                down.length = n;
                detail::copy(down.packet, event.bytes, n);
                auto decoded = opus::decode(down);
                if (decoded.isErr())
                    return Status::err(decoded.error());
                status = ctx.audio.speaker.writePacked(
                    rate, reinterpret_cast<uint8_t*>(&down) + offsetof(sc_opus_decode, pcm) - 4,
                    4 + 2 * decoded.value());
                if (status.isErr())
                    return status;
                break;
            }
            default:
                return Status::err(SC_INVALID);
            }
        }
        if (!upload)
            return ok();
        auto status = ctx.audio.microphone.read(microphone);
        if (status.isErr())
            return status;
        detail::copy(up.pcm, microphone.samples, sizeof(up.pcm));
        auto bytes = opus::encode(up);
        if (bytes.isErr())
            return Status::err(bytes.error());
        return websocket::sendBinary({up.packet, bytes.value()});
    }
};
} // namespace voice_path::xiaozhi
STACKCHAN_MOD(voice_path::Controller<voice_path::xiaozhi::Route>::definition)
