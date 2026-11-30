#pragma once
#include "../sdk/include/stackchan/server_abi.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <mutex>
#include <new>

class PendingRequests {
    struct Entry {
        sc_server_request header;
        httpd_req_t* socket;
        bool guarded, delivered;
        std::chrono::steady_clock::time_point deadline;
        uint8_t* body() { return reinterpret_cast<uint8_t*>(this + 1); }
    };
    Entry* queue_[3]{};
    unsigned count_{};
    uint32_t serial_{};
    bool reserved_{}, stopped_{};
    std::mutex lock_;
    sc_server_guard rule_{};
    Entry* pop() {
        Entry* entry = queue_[0];
        for (unsigned i = 1; i < count_; ++i)
            queue_[i - 1] = queue_[i];
        --count_;
        return entry;
    }
    bool occupied() const {
        if (reserved_)
            return true;
        for (unsigned i = 0; i < count_; ++i)
            if (queue_[i]->guarded)
                return true;
        return false;
    }
    static void finish(Entry* entry, const char* status, bool json, const char* body, size_t size) {
        auto* req = entry->socket;
        httpd_resp_set_status(req, status);
        httpd_resp_set_type(req, json ? "application/json" : "text/plain; charset=utf-8");
        httpd_resp_send(req, body, size);
        httpd_req_async_handler_complete(req);
        entry->~Entry();
        heap_caps_free(entry);
    }
    void expire() {
        for (;;) {
            Entry* entry{};
            {
                std::lock_guard guard(lock_);
                if (!count_ || queue_[0]->delivered || queue_[0]->deadline > std::chrono::steady_clock::now())
                    return;
                entry = pop();
            }
            finish(entry, "503 Service Unavailable", false, "Service Unavailable", 19);
        }
    }

  public:
    bool configure(sc_server_guard rule) {
        if (rule.method > SC_DELETE || rule.path[0] != '/' || !std::memchr(rule.path, 0, sizeof(rule.path)) ||
            !rule.text_size || rule.text_size > sizeof(rule.text))
            return false;
        rule_ = rule;
        return true;
    }
    bool enabled() const { return rule_.text_size != 0; }
    int32_t reserve(bool active) {
        expire();
        std::lock_guard guard(lock_);
        if (!enabled() || stopped_)
            return SC_UNAVAILABLE;
        if (active && occupied())
            return SC_BUSY;
        reserved_ = active;
        return SC_OK;
    }
    int enqueue(httpd_req_t* req, const sc_server_request& request, const uint8_t* body) {
        expire();
        const size_t pathLength = std::strcspn(request.uri, "?");
        const bool guarded = request.method == rule_.method && pathLength == std::strlen(rule_.path) &&
                             !std::memcmp(request.uri, rule_.path, pathLength);
        {
            std::lock_guard lock(lock_);
            if (guarded && !stopped_ && occupied()) {
                httpd_resp_set_type(req, "text/plain; charset=utf-8");
                return httpd_resp_send(req, rule_.text, rule_.text_size);
            }
            if (!stopped_ && count_ < 3) {
                void* memory =
                    heap_caps_malloc(sizeof(Entry) + request.size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (memory) {
                    auto* entry = new (memory) Entry{};
                    if (httpd_req_async_handler_begin(req, &entry->socket) == ESP_OK) {
                        if (!++serial_)
                            ++serial_;
                        entry->header = request;
                        entry->header.id = serial_;
                        entry->guarded = guarded;
                        entry->deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
                        if (request.size)
                            std::memcpy(entry->body(), body, request.size);
                        queue_[count_++] = entry;
                        return ESP_OK;
                    }
                    entry->~Entry();
                    heap_caps_free(entry);
                }
            }
        }
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_sendstr(req, "Service Unavailable");
        return ESP_FAIL;
    }
    int32_t next(uint8_t* data, uint32_t size) {
        if (size < sizeof(sc_server_request))
            return SC_INVALID;
        expire();
        std::lock_guard guard(lock_);
        if (!count_ || queue_[0]->delivered) {
            sc_server_request empty{};
            std::memcpy(data, &empty, sizeof(empty));
            return SC_OK;
        }
        auto& entry = *queue_[0];
        if (entry.header.size > size - sizeof(entry.header))
            return SC_LIMIT;
        std::memcpy(data, &entry.header, sizeof(entry.header));
        std::memcpy(data + sizeof(entry.header), entry.body(), entry.header.size);
        entry.delivered = true;
        return SC_OK;
    }
    int32_t reply(uint8_t* data, uint32_t size) {
        sc_server_response res{};
        if (size < sizeof(res))
            return SC_INVALID;
        std::memcpy(&res, data, sizeof(res));
        if (res.status < 200 || res.status > 599 || res.json > 1 || res.size != size - sizeof(res) ||
            res.size > SC_SERVER_BODY_LIMIT)
            return SC_INVALID;
        expire();
        Entry* entry;
        {
            std::lock_guard guard(lock_);
            if (!count_ || !queue_[0]->delivered || res.id != queue_[0]->header.id)
                return SC_BUSY;
            entry = pop();
        }
        char status[16];
        std::snprintf(status, sizeof(status), "%u Response", unsigned(res.status));
        finish(entry, status, res.json, reinterpret_cast<const char*>(data + sizeof(res)), res.size);
        return SC_OK;
    }
    void stop() {
        for (;;) {
            Entry* entry;
            {
                std::lock_guard guard(lock_);
                stopped_ = true;
                reserved_ = false;
                if (!count_)
                    return;
                entry = pop();
            }
            finish(entry, "503 Service Unavailable", false, "Service Unavailable", 19);
        }
    }
};
