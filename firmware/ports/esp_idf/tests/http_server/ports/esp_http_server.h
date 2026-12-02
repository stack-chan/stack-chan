#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <future>
#include <memory>
#include <string>
#include <vector>

enum httpd_method_t : uint8_t { HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_PATCH, HTTP_DELETE };
using esp_err_t = int;
constexpr auto ESP_OK = 0, ESP_FAIL = -1;
struct httpd_req_t {
    const char* uri = "/";
    httpd_method_t method = HTTP_GET;
    size_t content_len{};
    void* user_ctx{};
    unsigned status = 200;
    std::string response, body, auth;
    size_t offset{};
    std::shared_ptr<std::promise<std::pair<unsigned, std::string>>> completion;
    void awaitResponse() {
        if (completion) {
            auto result = completion->get_future().get();
            status = result.first;
            response = std::move(result.second);
        }
    }
};
struct httpd_uri_t {
    const char* uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t*);
    void* user_ctx;
};
struct httpd_config_t {
    unsigned server_port{}, ctrl_port{32768}, max_open_sockets{}, recv_wait_timeout{}, send_wait_timeout{};
    bool (*uri_match_fn)(){};
};
#define HTTPD_DEFAULT_CONFIG()                                                                               \
    httpd_config_t {                                                                                         \
    }
inline bool httpd_uri_match_wildcard() {
    return true;
}
struct FakeListener {
    unsigned port;
    std::vector<httpd_uri_t> routes;
};
using httpd_handle_t = FakeListener*;
inline std::vector<httpd_handle_t> listeners;
inline int failRoute = -1;
inline bool failStart{}, failStop{};
inline int httpd_start(httpd_handle_t* out, const httpd_config_t* config) {
    if (failStart)
        return ESP_FAIL;
    for (auto* socket : listeners)
        if (socket->port == config->server_port)
            return ESP_FAIL;
    *out = new FakeListener{config->server_port, {}};
    listeners.push_back(*out);
    return ESP_OK;
}
inline int httpd_stop(httpd_handle_t socket) {
    if (failStop)
        return ESP_FAIL;
    for (auto i = listeners.begin(); i != listeners.end(); ++i) {
        if (*i != socket)
            continue;
        listeners.erase(i);
        delete socket;
        return ESP_OK;
    }
    return ESP_FAIL;
}
inline int httpd_register_uri_handler(httpd_handle_t socket, const httpd_uri_t* route) {
    if (int(socket->routes.size()) == failRoute)
        return ESP_FAIL;
    socket->routes.push_back(*route);
    return ESP_OK;
}
inline int httpd_resp_set_status(httpd_req_t* r, const char* s) {
    return std::sscanf(s, "%u", &r->status) == 1 ? ESP_OK : ESP_FAIL;
}
inline int httpd_resp_set_type(httpd_req_t*, const char*) {
    return ESP_OK;
}
inline int httpd_resp_send(httpd_req_t* r, const char* s, size_t n) {
    r->response.assign(s, n);
    return ESP_OK;
}
inline int httpd_resp_sendstr(httpd_req_t* r, const char* s) {
    r->response = s;
    return ESP_OK;
}
inline size_t httpd_req_get_hdr_value_len(httpd_req_t* req, const char*) {
    return req->auth.size();
}
inline int httpd_req_get_hdr_value_str(httpd_req_t* req, const char*, char* out, size_t size) {
    if (size <= req->auth.size())
        return ESP_FAIL;
    std::memcpy(out, req->auth.c_str(), req->auth.size() + 1);
    return ESP_OK;
}
inline int httpd_req_recv(httpd_req_t* req, char* out, size_t size) {
    auto n = std::min(size, req->body.size() - req->offset);
    std::memcpy(out, req->body.data() + req->offset, n);
    req->offset += n;
    return int(n);
}

inline bool failAsyncBegin{};
inline int httpd_req_async_handler_begin(httpd_req_t* req, httpd_req_t** out) {
    if (failAsyncBegin)
        return ESP_FAIL;
    req->completion = std::make_shared<std::promise<std::pair<unsigned, std::string>>>();
    *out = new httpd_req_t(*req);
    return ESP_OK;
}
inline int httpd_req_async_handler_complete(httpd_req_t* req) {
    req->completion->set_value({req->status, req->response});
    delete req;
    return ESP_OK;
}
