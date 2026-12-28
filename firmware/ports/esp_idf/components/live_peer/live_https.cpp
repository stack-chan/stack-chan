#include "stackchan/live_signaling.hpp"
#include <cstring>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>

namespace stackchan::live {
namespace {
esp_err_t capture(esp_http_client_event_t* event) {
    if (event->event_id != HTTP_EVENT_ON_DATA)
        return ESP_OK;
    auto& reply = *static_cast<Reply*>(event->user_data);
    if (event->data_len < 0 || size_t(event->data_len) > 131072 - reply.body.size()) {
        reply.status = -1;
        return ESP_FAIL;
    }
    if (reply.status >= 0)
        reply.body.append(static_cast<const char*>(event->data), event->data_len);
    return ESP_OK;
}
} // namespace
Reply HttpsPost::send(const std::string& url, const std::string& authorization, const char* body) {
    Reply reply;
    if (url.compare(0, 8, "https://") != 0 || authorization.find_first_of("\r\n") != authorization.npos)
        return reply;
    esp_http_client_config_t cfg{};
    cfg.url = url.c_str();
    cfg.method = HTTP_METHOD_POST;
    cfg.timeout_ms = 15000;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.disable_auto_redirect = true;
    cfg.max_authorization_retries = -1; // The caller already supplies a bearer token.
    cfg.event_handler = capture;
    cfg.user_data = &reply;
    auto client = esp_http_client_init(&cfg);
    if (!client) {
        ESP_LOGW("live-session", "http_init=0 internal=%u",
                 unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        return reply;
    }
    bool ready = authorization.empty() ||
                 esp_http_client_set_header(client, "Authorization", authorization.c_str()) == ESP_OK;
    if (ready && body) {
        const auto* type = url == dockUrl ? "application/sdp" : "application/json";
        ready = esp_http_client_set_header(client, "Content-Type", type) == ESP_OK;
    }
    if (ready)
        ready = esp_http_client_set_post_field(client, body ? body : "", body ? strlen(body) : 0) == ESP_OK;
    const auto result = ready ? esp_http_client_perform(client) : ESP_ERR_INVALID_STATE;
    // IDF can return an error while processing a 401 challenge. Keep the
    // rejection visible, but never accept a partial success as a valid answer.
    const int status = esp_http_client_get_status_code(client);
    if ((result == ESP_OK || status == 401) && reply.status >= 0)
        reply.status = status;
    else {
        int detail{}, flags{};
        auto tls = esp_http_client_get_and_clear_last_tls_error(client, &detail, &flags);
        ESP_LOGW("live-session", "http_err=%d tls=%d detail=%d flags=%d socket=%d internal=%u", result, tls,
                 detail, flags, esp_http_client_get_errno(client),
                 unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    }
    esp_http_client_cleanup(client);
    return reply;
}
} // namespace stackchan::live
