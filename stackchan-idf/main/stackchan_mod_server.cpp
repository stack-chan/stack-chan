#include "../../host/runtime/stackchan_mod_server.hpp"
#include "mod_server_mailbox.hpp"
#include "mod_server_pending.hpp"
#include <cstdio>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_netif.h>
#include <new>

struct ModServer::Runtime {
    httpd_handle_t http{};
    ServerMailbox mailbox;
    PendingRequests pending;
    uint32_t bodyLimit{};
    static esp_err_t serve(httpd_req_t* req) {
        auto& server = *static_cast<Runtime*>(req->user_ctx);
        auto& box = server.mailbox;
        auto reject = [&](const char* status, const char* message) {
            httpd_resp_set_status(req, status);
            httpd_resp_sendstr(req, message);
            return ESP_FAIL;
        };
        if (req->content_len > server.bodyLimit)
            return reject("413 Payload Too Large", "Payload Too Large");
        const size_t uriBytes = std::strlen(req->uri) + 1;
        if (uriBytes > sizeof(box.request.uri))
            return reject("414 URI Too Long", "URI Too Long");
        size_t authLength = httpd_req_get_hdr_value_len(req, "Authorization");
        if (authLength >= sizeof(box.request.authorization))
            return reject("431 Request Header Fields Too Large", "Header Too Large");
        box.request = {};
        std::memcpy(box.request.uri, req->uri, uriBytes);
        if (authLength && httpd_req_get_hdr_value_str(req, "Authorization", box.request.authorization,
                                                      sizeof(box.request.authorization)) != ESP_OK)
            return reject("400 Bad Request", "Bad Request");
        const httpd_method_t methods[] = {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_PATCH, HTTP_DELETE};
        for (unsigned i = 0; i < 5; ++i)
            if (req->method == methods[i])
                box.request.method = i;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (box.request.size < req->content_len) {
            if (box.stopped() || std::chrono::steady_clock::now() >= deadline)
                return reject("408 Request Timeout", "Request Timeout");
            int n = httpd_req_recv(req, reinterpret_cast<char*>(box.body + box.request.size),
                                   req->content_len - box.request.size);
            if (n <= 0)
                return reject("400 Bad Request", "Incomplete Body");
            box.request.size += n;
        }
        if (server.pending.enabled())
            return server.pending.enqueue(req, box.request, box.body);
        sc_server_response response{};
        if (!box.serve(std::chrono::seconds(90), response))
            return reject("503 Service Unavailable", "Service Unavailable");
        char status[16];
        std::snprintf(status, sizeof(status), "%u Response", unsigned(response.status));
        httpd_resp_set_status(req, status);
        httpd_resp_set_type(req, response.json ? "application/json" : "text/plain; charset=utf-8");
        return httpd_resp_send(req, reinterpret_cast<const char*>(box.body), response.size);
    }
};
int32_t ModServer::Listener::close() {
    if (!runtime)
        return SC_OK;
    runtime->mailbox.stop();
    runtime->pending.stop();
    if (runtime->http && httpd_stop(runtime->http) != ESP_OK)
        return SC_IO;
    runtime->~Runtime();
    heap_caps_free(runtime);
    runtime = nullptr;
    handle = port = 0;
    return SC_OK;
}
void ModServer::close() {
    for (auto& slot : slots_) {
        slot.handle = 0;
        slot.close();
    }
}
int32_t ModServer::Listener::open(uint16_t portNumber, uint32_t bodyLimit, unsigned slot,
                                  const sc_server_guard* rule) {
    auto* memory = heap_caps_malloc(sizeof(Runtime), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory)
        return SC_LIMIT;
    runtime = new (memory) Runtime{};
    runtime->bodyLimit = bodyLimit;
    if (rule && !runtime->pending.configure(*rule)) {
        close();
        return SC_INVALID;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = portNumber;
    config.ctrl_port += 1 + slot;
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.max_open_sockets = 3;
    config.recv_wait_timeout = 3;
    config.send_wait_timeout = 3;
    if (httpd_start(&runtime->http, &config) != ESP_OK) {
        close();
        return SC_IO;
    }
    for (auto method : {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_PATCH, HTTP_DELETE}) {
        httpd_uri_t route{};
        route.uri = "/*";
        route.method = method;
        route.handler = Runtime::serve;
        route.user_ctx = runtime;
        if (httpd_register_uri_handler(runtime->http, &route) != ESP_OK) {
            close();
            return SC_IO;
        }
    }
    return SC_OK;
}
int32_t ModServer::call(uint32_t op, uint8_t* data, uint32_t size) {
    if (op == SC_SERVER_ADDRESS) {
        if (size != sizeof(sc_server_address))
            return SC_INVALID;
        esp_netif_ip_info_t info{};
        auto* netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (!netif || esp_netif_get_ip_info(netif, &info) != ESP_OK || !info.ip.addr)
            return SC_UNAVAILABLE;
        sc_server_address address{};
        std::snprintf(address.text, sizeof(address.text), IPSTR, IP2STR(&info.ip));
        std::memcpy(data, &address, sizeof(address));
        return SC_OK;
    }
    if (op == SC_SERVER_OPEN) {
        sc_server_options opts{};
        if (size != sizeof(opts) && size != sizeof(sc_guarded_server))
            return SC_INVALID;
        std::memcpy(&opts, data, sizeof(opts));
        if (!opts.port || opts.port > 65535 || !opts.body_limit || opts.body_limit > SC_SERVER_BODY_LIMIT)
            return SC_INVALID;
        for (auto& slot : slots_) {
            if (slot.runtime && !slot.handle && slot.close() != SC_OK)
                return SC_IO;
            if (slot.runtime && slot.port == opts.port)
                return SC_BUSY;
        }
        for (unsigned i = 0; i < 2; ++i) {
            auto& slot = slots_[i];
            if (slot.runtime)
                continue;
            sc_server_guard guard{};
            const bool guarded = size == sizeof(sc_guarded_server);
            if (guarded)
                std::memcpy(&guard, data + sizeof(opts), sizeof(guard));
            int32_t result = slot.open(uint16_t(opts.port), opts.body_limit, i, guarded ? &guard : nullptr);
            if (result != SC_OK)
                return result;
            do {
                ++serial_;
            } while (!serial_ || serial_ == slots_[1 - i].handle);
            slot.handle = opts.handle = serial_;
            slot.port = opts.port;
            std::memcpy(data, &opts, sizeof(opts));
            return SC_OK;
        }
        return SC_LIMIT;
    }
    uint32_t handle;
    if (size < sizeof(handle))
        return SC_INVALID;
    std::memcpy(&handle, data, sizeof(handle));
    for (auto& slot : slots_) {
        if (!slot.runtime || !handle || handle != slot.handle)
            continue;
        if (op == SC_SERVER_CLOSE)
            return size == sizeof(handle) ? slot.close() : SC_INVALID;
        if (op == SC_SERVER_ROUTE_RESERVE) {
            sc_server_reservation reservation{};
            if (size != sizeof(reservation))
                return SC_INVALID;
            std::memcpy(&reservation, data, size);
            if (reservation.active > 1)
                return SC_INVALID;
            return slot.runtime->pending.reserve(reservation.active != 0);
        }
        if (slot.runtime->pending.enabled()) {
            if (op == SC_SERVER_NEXT)
                return slot.runtime->pending.next(data, size);
            if (op == SC_SERVER_REPLY)
                return slot.runtime->pending.reply(data, size);
        }
        if (op == SC_SERVER_NEXT)
            return slot.runtime->mailbox.next(data, size);
        if (op == SC_SERVER_REPLY)
            return slot.runtime->mailbox.reply(data, size);
        return SC_INVALID;
    }
    return SC_UNAVAILABLE;
}
