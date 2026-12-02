#pragma once
#include "stackchan/preferences.hpp"
#include "stackchan/responses_abi.h"
namespace stackchan::ai {
class ResponsesTextSession {
    char history_[SC_TEXT_HISTORY_BYTES]{}, answer_[SC_TEXT_EVENT_BYTES]{};
    uint32_t historySize_{};
    struct Workspace {
        struct Packet {
            sc_text_parts header;
            char bytes[SC_TEXT_PACKET_BYTES];
        } packet;
        char event[SC_TEXT_EVENT_BYTES];
        Http::Request<68224> request;
        PreferenceBuffer<1024> credential;
        PreferenceBuffer<128> model;
        char bearer[1032];
    };
    static Workspace& scratch() {
        static Workspace w;
        return w;
    }
    static int32_t transform(uint32_t op, const Text (&fields)[6], int previous = SC_OK) {
        auto& p = scratch().packet;
        p.header = {};
        p.header.status = previous;
        uint32_t pos = 0;
        for (unsigned i = 0; i < 6; ++i) {
            if (fields[i].size > sizeof(p.bytes) - pos) {
                p.header = {};
                return SC_LIMIT;
            }
            p.header.sizes[i] = fields[i].size;
            detail::copy(p.bytes + pos, fields[i].data, fields[i].size);
            pos += fields[i].size;
        }
        auto status = stackchan_call(op, &p, sizeof(p));
        if (status != SC_OK) {
            p.header = {};
            return status;
        }
        if (p.header.sizes[0] > sizeof(p.bytes) || p.header.sizes[1] > sizeof(p.bytes) - p.header.sizes[0]) {
            p.header = {};
            return SC_IO;
        }
        return p.header.status;
    }
    static int consume(Text& terminal) {
        auto& w = scratch();
        auto n = stackchan_call(SC_TEXT_RECEIVE, w.event, sizeof(w.event));
        if (n < 0)
            return n;
        if (!n || uint32_t(n) > sizeof(w.event))
            return SC_IO;
        terminal = {w.event, uint32_t(n)};
        return SC_OK;
    }
    static bool lanEndpoint(Text url) {
        constexpr char scheme[] = "http://";
        if (url.size < sizeof(scheme))
            return false;
        for (unsigned i = 0; i < sizeof(scheme) - 1; ++i)
            if (url.data[i] != scheme[i])
                return false;
        unsigned pos = sizeof(scheme) - 1, octets[4]{};
        for (unsigned j = 0; j < 4; ++j) {
            unsigned digits = 0;
            while (pos < url.size && url.data[pos] >= '0' && url.data[pos] <= '9') {
                octets[j] = octets[j] * 10 + unsigned(url.data[pos++] - '0');
                ++digits;
            }
            if (!digits || digits > 3 || octets[j] > 255)
                return false;
            if (j != 3 && (pos == url.size || url.data[pos++] != '.'))
                return false;
        }
        if (pos < url.size && url.data[pos] == ':') {
            unsigned port = 0, digits = 0;
            ++pos;
            while (pos < url.size && url.data[pos] >= '0' && url.data[pos] <= '9') {
                if (++digits > 5)
                    return false;
                port = port * 10 + unsigned(url.data[pos++] - '0');
            }
            if (!port || port > 65535)
                return false;
        }
        if (pos < url.size && url.data[pos] != '/')
            return false;
        return octets[0] == 10 || octets[0] == 127 || (octets[0] == 192 && octets[1] == 168) ||
               (octets[0] == 172 && octets[1] >= 16 && octets[1] <= 31);
    }
    Result<Text> turn(StackchanContext& ctx, Text url, Text instructions, Text input, bool local) {
        auto& w = scratch();
        Text model = "gpt-4o-mini", auth{};
        if (Preference::get("ai", "model", w.model).isOk() && w.model.header.kind == SC_PREF_TEXT)
            model = w.model.text();
        bool authorized = local;
        if (!local && Preference::get("ai", "token", w.credential).isOk() &&
            w.credential.header.kind == SC_PREF_TEXT && w.credential.header.length) {
            Text key = w.credential.text();
            detail::copy(w.bearer, "Bearer ", 7);
            detail::copy(w.bearer + 7, key.data, key.size);
            auth = {w.bearer, 7 + key.size};
            authorized = true;
        }
        Text hist = historySize_ ? Text{history_, historySize_} : Text{"[]"};
        Text terminal{};
        auto status = transform(SC_TEXT_PREPARE, {model, url, instructions, input, hist, {}});
        if (status == SC_INVALID)
            return Result<Text>::err(SC_INVALID);
        if (status == SC_OK) {
            if (!authorized)
                status = SC_UNAVAILABLE;
            else {
                const auto& io = ctx.connectivity.http;
                auto opened =
                    io.open(w.request, Http::Method::post, url, "application/json", auth,
                            {reinterpret_cast<const uint8_t*>(w.packet.bytes), w.packet.header.sizes[0]},
                            Http::Timeout::total45Seconds);
                if (opened.isErr())
                    status = opened.error();
                else {
                    status = opened.value() / 100 == 2 ? consume(terminal) : SC_IO;
                    io.close();
                }
            }
        }
        status = transform(SC_TEXT_FINISH, {model, url, {}, input, hist, terminal}, status);
        auto& h = w.packet.header;
        if (h.sizes[0] > sizeof(history_) || h.sizes[1] > sizeof(answer_))
            return Result<Text>::err(SC_LIMIT);
        if (h.sizes[0]) {
            historySize_ = h.sizes[0];
            detail::copy(history_, w.packet.bytes, historySize_);
        }
        if (status != SC_OK)
            return Result<Text>::err(static_cast<sc_status>(status));
        detail::copy(answer_, w.packet.bytes + h.sizes[0], h.sizes[1]);
        return Result<Text>::ok({answer_, h.sizes[1]});
    }

  public:
    void reset() { historySize_ = 0; }
    Result<Text> run(StackchanContext& ctx, Text instructions, Text input) {
        return turn(ctx, "https://api.openai.com/v1/responses", instructions, input, false);
    }
    Result<Text> runLocal(StackchanContext& ctx, Text endpoint, Text instructions, Text input) {
        if (!lanEndpoint(endpoint))
            return Result<Text>::err(SC_INVALID);
        return turn(ctx, endpoint, instructions, input, true);
    }
};
} // namespace stackchan::ai
