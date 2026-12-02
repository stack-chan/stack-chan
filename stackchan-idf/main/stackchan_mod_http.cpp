#include "../../host/runtime/stackchan_mod_http.hpp"
#include "http_deadline.hpp"
#include "stackchan/http_auth_abi.h"
#include <cstring>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_timer.h>
#include <new>
#include <string>
#include <strings.h>
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
#include <atomic>
namespace {
std::atomic_uint receivers{};
}
bool ModHttpStream::receivingBody() {
    return receivers.load() != 0;
}
void ModHttpStream::noteReceiving(bool active) {
    if (receiving_ == active)
        return;
    receiving_ = active;
    if (active)
        ++receivers;
    else
        --receivers;
}
#else
bool ModHttpStream::receivingBody() {
    return false;
}
void ModHttpStream::noteReceiving(bool) {
}
#endif

bool ModHttpStream::refreshDeadline() {
    if (!deadlineUs_)
        return true;
    const int remaining = stackchan::http::remainingMs(deadlineUs_, esp_timer_get_time());
    return remaining > 0 && esp_http_client_set_timeout_ms(client_, remaining) == ESP_OK;
}

int32_t ModHttpStream::open(uint8_t* data, uint32_t size) {
    if (client_) return SC_BUSY;
    sc_http_open request{};
    if (size < sizeof(request)) return SC_INVALID;
    std::memcpy(&request, data, sizeof(request));
    bool timed = (request.method & SC_HTTP_DEADLINE_45S) != 0;
    request.method &= ~uint32_t(SC_HTTP_DEADLINE_45S);
    const auto credential=request.method & (SC_HTTP_AUTH_ELEVENLABS|SC_HTTP_AUTH_HUME);
    if(credential==(SC_HTTP_AUTH_ELEVENLABS|SC_HTTP_AUTH_HUME) || (credential && !request.authorization_size)) return SC_INVALID;
    request.method &= ~(SC_HTTP_AUTH_ELEVENLABS|SC_HTTP_AUTH_HUME);
    if (request.method > 2 || !request.url_size || request.url_size > 2048 ||
        request.content_type_size > 128 || request.authorization_size > 2048 ||
        request.body_size > 196 * 1024 || (request.method != 1 && request.body_size))
        return SC_INVALID;
    if (size != sizeof(request) + request.url_size + request.content_type_size +
                request.authorization_size + request.body_size) return SC_INVALID;
    auto* text = reinterpret_cast<const char*>(data + sizeof(request));
    std::string url(text, request.url_size);
    text += request.url_size;
    std::string type(text, request.content_type_size);
    text += request.content_type_size;
    std::string authorization(text, request.authorization_size);
    text += request.authorization_size;
    auto valid = [](const std::string& s) { return s.find_first_of("\r\n\0", 0, 3) == s.npos; };
    if (!valid(url) || !valid(type) || !valid(authorization)) return SC_INVALID;
    const bool tls = url.rfind("https://", 0) == 0;
    if (!tls && (url.rfind("http://", 0) != 0 || !authorization.empty())) return SC_INVALID;
    esp_http_client_config_t cfg{};
    cfg.url = url.c_str();
    cfg.method = request.method==2 ? HTTP_METHOD_DELETE : request.method ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    // STT and language-model providers may finish inference before sending response headers.
    deadlineUs_ = timed ? esp_timer_get_time() + 45000000 : 0;
    cfg.timeout_ms = timed ? 45000 : request.method ? 30000 : 10000;
    cfg.buffer_size = 8192;
    cfg.disable_auto_redirect = true;
    if (!request.method && authorization.empty()) {
        cfg.user_data = this;
        cfg.event_handler = [](esp_http_client_event_t* event) {
            auto& stream = *static_cast<ModHttpStream*>(event->user_data);
            if (stream.openingUrl_ && event->event_id == HTTP_EVENT_ON_HEADER && event->header_key &&
                event->header_value && !strcasecmp(event->header_key, "Location")) {
                stream.redirect_.reset(new (std::nothrow) stackchan::media::Url);
                if (stream.redirect_ &&
                    !stream.redirect_->resolve(event->header_value, stream.openingUrl_, true))
                    stream.redirect_.reset();
            }
            return ESP_OK;
        };
    }
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    client_ = esp_http_client_init(&cfg);
    if (!client_) return SC_LIMIT;
    auto fail = [this]() { close(); return SC_IO; };
    if (!type.empty() && esp_http_client_set_header(client_, "Content-Type", type.c_str()) != ESP_OK) return fail();
    const char* header=credential==SC_HTTP_AUTH_ELEVENLABS ? "xi-api-key" : credential==SC_HTTP_AUTH_HUME ? "X-Hume-Api-Key" : "Authorization";
    if (!authorization.empty() && esp_http_client_set_header(client_, header, authorization.c_str()) != ESP_OK) return fail();
    if (!refreshDeadline() || esp_http_client_open(client_, request.body_size) != ESP_OK)
        return fail();
    size_t pos = 0;
    while (pos < request.body_size) {
        if (!refreshDeadline())
            return fail();
        int n = esp_http_client_write(client_, text + pos, request.body_size - pos);
        if (n <= 0) return fail();
        pos += n;
    }
    if (!refreshDeadline())
        return fail();
    openingUrl_ = url.c_str();
    const auto headers = esp_http_client_fetch_headers(client_);
    openingUrl_ = nullptr;
    if (headers < 0 || !refreshDeadline())
        return fail();
    request.status = esp_http_client_get_status_code(client_);
    std::memcpy(data, &request, sizeof(request));
    return SC_OK;
}
int32_t ModHttpStream::redirectTarget(uint8_t* data, uint32_t size) const {
    if (!client_ || !redirect_ || !stackchan::media::isRedirect(esp_http_client_get_status_code(client_)))
        return SC_IO;
    if (size <= redirect_->size)
        return SC_LIMIT;
    std::memcpy(data, redirect_->bytes, redirect_->size + 1);
    return SC_OK;
}

int32_t ModHttpStream::read(uint8_t* data, uint32_t size) {
    if (!client_) return SC_UNAVAILABLE;
    if (size <= sizeof(sc_http_read) || size > 8192 + sizeof(sc_http_read)) return SC_INVALID;
    auto* buffer = reinterpret_cast<char*>(data + sizeof(sc_http_read));
    if (!refreshDeadline()) {
        close();
        return SC_IO;
    }
    int n = esp_http_client_read(client_, buffer, size - sizeof(sc_http_read));
    if (!refreshDeadline() || n < 0 || (!n && !esp_http_client_is_complete_data_received(client_))) {
        close();
        return SC_IO;
    }
    sc_http_read result{static_cast<uint32_t>(n)};
    noteReceiving(n > 0 && !esp_http_client_is_complete_data_received(client_));
    std::memcpy(data, &result, sizeof(result));
    return SC_OK;
}

void ModHttpStream::close() {
    openingUrl_ = nullptr;
    redirect_.reset();
    deadlineUs_ = 0;
    noteReceiving(false);
    if (client_) {
        esp_http_client_cleanup(client_);
        client_ = nullptr;
    }
}
