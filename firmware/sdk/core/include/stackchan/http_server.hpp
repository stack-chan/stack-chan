#pragma once
#include "mod.hpp"
#include "stackchan/server_abi.h"

namespace stackchan {
namespace web {
#ifdef __wasm__
__attribute__((target("bulk-memory")))
#endif
inline void
moveBody(void* out, const char* in, size_t n) {
    __builtin_memmove(out, in, n);
}
inline bool equal(Text a, Text b) {
    if (a.size != b.size)
        return false;
    for (unsigned i = 0; i < a.size; ++i)
        if (a.data[i] != b.data[i])
            return false;
    return true;
}
inline Text cstring(const char* data) {
    uint32_t n = 0;
    while (data[n])
        ++n;
    return {data, n};
}
inline Text path(Text uri) {
    for (unsigned i = 0; i < uri.size; ++i)
        if (uri.data[i] == '?')
            return {uri.data, i};
    return uri;
}
inline bool decodeForm(Text value, char* output, uint32_t capacity, Text& decoded) {
    unsigned n = 0;
    auto hex = [](char c) {
        return c >= '0' && c <= '9'   ? c - '0'
               : c >= 'a' && c <= 'f' ? c - 'a' + 10
               : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                      : -1;
    };
    for (unsigned i = 0; i < value.size; ++i) {
        if (n == capacity)
            return false;
        char c = value.data[i];
        if (c == '%') {
            if (value.size - i < 3)
                return false;
            int a = hex(value.data[i + 1]), b = hex(value.data[i + 2]);
            if (a < 0 || b < 0)
                return false;
            c = char(16 * a + b);
            i += 2;
        } else if (c == '+')
            c = ' ';
        output[n++] = c;
    }
    decoded = {output, n};
    return true;
}
inline bool formValue(Text body, Text key, char* output, uint32_t capacity, Text& decoded) {
    for (unsigned i = 0; i < body.size;) {
        unsigned start = i;
        while (i < body.size && body.data[i] != '=' && body.data[i] != '&')
            ++i;
        Text name{body.data + start, i - start};
        bool hasValue = i < body.size && body.data[i] == '=';
        if (hasValue)
            ++i;
        start = i;
        while (i < body.size && body.data[i] != '&')
            ++i;
        if (equal(name, key))
            return decodeForm({body.data + start, i - start}, output, capacity, decoded);
        if (i < body.size)
            ++i;
    }
    return false;
}
struct Request {
    uint32_t method;
    Text uri, authorization, body;
    Text pathname() const { return path(uri); }
    bool query(Text key, char* storage, unsigned capacity, Text& value) const {
        auto offset = pathname().size;
        return offset < uri.size &&
               formValue({uri.data + offset + 1, uri.size - offset - 1}, key, storage, capacity, value);
    }
};
struct Response {
    unsigned status;
    bool json;
    Text body;
    static Response text(Text s, unsigned status = 200) { return {status, false, s}; }
    static Response object(Text s, unsigned status = 200) { return {status, true, s}; }
};
template <unsigned Routes, unsigned Capacity = SC_SERVER_BODY_LIMIT> class HttpServerService {
    static_assert(Routes && Capacity && Capacity <= SC_SERVER_BODY_LIMIT);
    using Handler = Response (*)(StackchanContext&, const Request&);
    struct Route {
        sc_server_method method;
        char path[256]{};
        uint16_t length{};
        Handler handler{};
        Text pathname() const { return {path, length}; }
    };
    Route routes_[Routes]{};
    unsigned count_{}, handle_{};
    union Packet {
        struct {
            sc_server_request header;
            char bytes[Capacity];
        } req;
        struct {
            sc_server_response header;
            char bytes[Capacity];
        } res;
    } packet_{};

  public:
    HttpServerService() = default;
    HttpServerService(const HttpServerService&) = delete;
    HttpServerService& operator=(const HttpServerService&) = delete;
    bool remove(sc_server_method method, Text path) {
        for (unsigned i = 0; i < count_; ++i) {
            if (routes_[i].method != method || !equal(routes_[i].pathname(), path))
                continue;
            for (unsigned j = i + 1; j < count_; ++j)
                routes_[j - 1] = routes_[j];
            --count_;
            return true;
        }
        return false;
    }
    bool route(sc_server_method method, Text path, Handler handler) {
        if (!handler || !path.data || !path.size || path.size >= sizeof(routes_[0].path) ||
            path.data[0] != '/')
            return false;
        for (unsigned i = 0; i < count_; ++i)
            if (routes_[i].method == method && equal(routes_[i].pathname(), path)) {
                routes_[i].handler = handler;
                return true;
            }
        if (count_ == Routes)
            return false;
        auto& entry = routes_[count_++];
        detail::copy(entry.path, path.data, path.size);
        entry.length = uint16_t(path.size);
        entry.method = method;
        entry.handler = handler;
        return true;
    }
    bool get(Text path, Handler h) { return route(SC_GET, path, h); }
    bool post(Text path, Handler h) { return route(SC_POST, path, h); }
    bool put(Text path, Handler h) { return route(SC_PUT, path, h); }
    bool patch(Text path, Handler h) { return route(SC_PATCH, path, h); }
    bool del(Text path, Handler h) { return route(SC_DELETE, path, h); }
    Status open(unsigned port = 8080) {
        if (handle_)
            return Status::err(SC_BUSY);
        sc_server_options options{port, Capacity, 0};
        auto result = detail::call(SC_SERVER_OPEN, &options, sizeof(options));
        if (result.isOk())
            handle_ = options.handle;
        return result;
    }
    Status openWithBusyReply(unsigned port, sc_server_method method, Text path, Text text) {
        if (handle_)
            return Status::err(SC_BUSY);
        sc_guarded_server options{{port, Capacity, 0}, {}};
        auto& rule = options.guard;
        if (!path.data || !path.size || path.size >= sizeof(rule.path) || !text.data || !text.size ||
            text.size > sizeof(rule.text))
            return Status::err(SC_INVALID);
        rule.method = method;
        rule.text_size = text.size;
        detail::copy(rule.path, path.data, path.size);
        detail::copy(rule.text, text.data, text.size);
        auto result = detail::call(SC_SERVER_OPEN, &options, sizeof(options));
        if (result.isOk())
            handle_ = options.base.handle;
        return result;
    }
    Status reserve(bool active) {
        if (!handle_)
            return Status::err(SC_UNAVAILABLE);
        return detail::write(SC_SERVER_ROUTE_RESERVE, sc_server_reservation{handle_, uint32_t(active)});
    }
    Status close() {
        count_ = 0;
        if (!handle_)
            return Status::ok({});
        auto result = detail::write(SC_SERVER_CLOSE, handle_);
        if (result.isOk())
            handle_ = 0;
        return result;
    }
    Status poll(StackchanContext& ctx, Response missing = Response::text("Resource Not Found", 404)) {
        if (!handle_)
            return Status::err(SC_UNAVAILABLE);
        packet_.req.header.handle = handle_;
        auto read = detail::call(SC_SERVER_NEXT, &packet_.req, sizeof(packet_.req));
        auto head = packet_.req.header;
        if (read.isErr() || !head.id)
            return read;
        if (head.size > Capacity)
            return Status::err(SC_INVALID);
        Request req{
            head.method, cstring(head.uri), cstring(head.authorization), {packet_.req.bytes, head.size}};
        Response res = missing;
        for (unsigned i = 0; i < count_; ++i)
            if (routes_[i].method == req.method && equal(routes_[i].pathname(), req.pathname())) {
                res = routes_[i].handler(ctx, req);
                break;
            }
        if (res.body.size > Capacity)
            res = Response::text({}, 500);
        // Handler results may refer to the inbound packet or to a guest-owned buffer.
        if (res.body.size)
            moveBody(packet_.res.bytes, res.body.data, res.body.size);
        packet_.res.header = {handle_, head.id, res.status, uint32_t(res.json), res.body.size};
        auto sent = detail::call(SC_SERVER_REPLY, &packet_.res, sizeof(sc_server_response) + res.body.size);
        return sent.error() == SC_BUSY ? Status::ok({}) : sent;
    }
};
} // namespace web
} // namespace stackchan
