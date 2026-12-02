#pragma once
#include <cstdint>
constexpr int ESP_OK = 0;
constexpr int HTTP_EVENT_ON_HEADER = 1;
using esp_err_t = int;
struct esp_http_client_event_t {
    int event_id;
    const char *header_key, *header_value;
    void* user_data;
};
struct esp_http_client_config_t {
    const char* url;
    int timeout_ms, buffer_size, buffer_size_tx;
    bool disable_auto_redirect;
    int (*crt_bundle_attach)(void*);
    int (*event_handler)(esp_http_client_event_t*);
    void* user_data;
};
struct Client;
using esp_http_client_handle_t = Client*;
Client* esp_http_client_init(const esp_http_client_config_t*);
void esp_http_client_cleanup(Client*);
int esp_http_client_set_header(Client*, const char*, const char*);
int esp_http_client_open(Client*, int);
int64_t esp_http_client_fetch_headers(Client*);
int esp_http_client_get_status_code(Client*);
bool esp_http_client_is_complete_data_received(Client*);
int esp_http_client_read(Client*, char*, int);
