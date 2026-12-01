#pragma once
#include <stackchan/json_view.hpp>
#include <stackchan/web_json.hpp>
#include <stackchan/websocket.hpp>

namespace hub {
enum class Lane : uint8_t { control, ensemble };
using stackchan::Status;
using stackchan::Text;
using Event = stackchan::websocket::ConnectionEvent<8192>;

Status openWorker(Lane lane, Text url);
Status next(Lane lane, Event& event);
Status send(Lane lane, Text text);
Status close(Lane lane);

inline bool ticketUnauthorized{};
inline bool unauthorized() {
    return ticketUnauthorized;
}

inline Status open(Lane lane, Text origin, Text token) {
    using namespace stackchan;
    ticketUnauthorized = false;
    if (!token.data || !token.size || !origin.data || !origin.size)
        return Status::err(SC_INVALID);
    const bool tls = origin.size > 8 && __builtin_memcmp(origin.data, "https://", 8) == 0;
    if (!tls && !(origin.size > 7 && __builtin_memcmp(origin.data, "http://", 7) == 0))
        return Status::err(SC_INVALID);
    for (uint32_t i = 0; i < token.size; ++i)
        if (static_cast<unsigned char>(token.data[i]) < 33 || token.data[i] == 127)
            return Status::err(SC_INVALID);

    web::Buffer<SC_WS_URL_LIMIT> url;
    url.append(origin);
    url.append(lane == Lane::control ? Text("/device/v1/ws-tickets")
                                     : Text("/device/v1/ensemble/ws-tickets"));
    web::Buffer<2048> authorization;
    authorization.append("Bearer ");
    authorization.append(token);
    if (!url.good() || !authorization.good())
        return Status::err(SC_LIMIT);
    Http http;
    Http::Request<2560> request;
    auto opened = http.open(request, Http::Method::post, url.text(), {}, authorization.text());
    if (opened.isErr())
        return Status::err(opened.error());
    ticketUnauthorized = opened.value() == 401;
    web::Buffer<1024> response;
    auto result = Status::ok({});
    if (opened.value() < 200 || opened.value() >= 300) {
        result = Status::err(SC_IO);
    } else {
        Http::Chunk<256> chunk;
        while (response.good()) {
            auto read = http.read(chunk);
            if (read.isErr()) {
                result = Status::err(read.error());
                break;
            }
            if (!read.value().size)
                break;
            response.append({reinterpret_cast<const char*>(read.value().data), read.value().size});
        }
    }
    auto closed = http.close();
    if (result.isErr() || closed.isErr())
        return result.isErr() ? result : closed;
    if (!response.good())
        return Status::err(SC_LIMIT);
    auto slice = response.text();
    auto field = JsonView::parse(slice.data, slice.size).field("ticket");
    web::Buffer<SC_WS_URL_LIMIT> ticket;
    if (!ticket.decode(Text(field.data(), uint32_t(field.size()))) || !ticket.text().size)
        return Status::err(SC_INVALID);

    url.clear();
    url.append(tls ? Text("wss://") : Text("ws://"));
    const uint32_t skip = tls ? 8 : 7;
    url.append({origin.data + skip, origin.size - skip});
    url.append(lane == Lane::control ? Text("/device/v1/ws?ticket=")
                                     : Text("/device/v1/ensemble/ws?ticket="));
    constexpr char hex[] = "0123456789ABCDEF";
    for (uint32_t i = 0; i < ticket.text().size; ++i) {
        const unsigned char c = ticket.text().data[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~')
            url.byte(c);
        else {
            url.byte('%');
            url.byte(hex[c >> 4]);
            url.byte(hex[c & 15]);
        }
    }
    return url.good() ? openWorker(lane, url.text()) : Status::err(SC_LIMIT);
}
} // namespace hub
