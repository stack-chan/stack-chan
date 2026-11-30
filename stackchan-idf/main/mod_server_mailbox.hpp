#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include "../sdk/include/stackchan/server_abi.h"
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

class ServerMailbox {
    enum class Phase : uint8_t { idle, pending, delivered, answered, stopped };
    std::mutex mutex_;
    std::condition_variable ready_;
    Phase phase_ = Phase::idle;
    uint32_t serial_{};
    sc_server_response response_{};

  public:
    sc_server_request request{};
    uint8_t body[SC_SERVER_BODY_LIMIT];
    template <class Rep, class Period>
    bool serve(std::chrono::duration<Rep, Period> timeout, sc_server_response& response) {
        std::unique_lock lock(mutex_);
        if (phase_ != Phase::idle)
            return false;
        if (++serial_ == 0)
            ++serial_;
        request.id = serial_;
        phase_ = Phase::pending;
        const bool responded = ready_.wait_for(
            lock, timeout, [&] { return phase_ == Phase::answered || phase_ == Phase::stopped; });
        if (phase_ == Phase::stopped)
            return false;
        phase_ = Phase::idle;
        if (responded)
            response = response_;
        return responded;
    }
    void stop() {
        std::lock_guard lock(mutex_);
        phase_ = Phase::stopped;
        ready_.notify_one();
    }
    bool stopped() {
        std::lock_guard lock(mutex_);
        return phase_ == Phase::stopped;
    }
    int32_t next(uint8_t* data, uint32_t size) {
        std::lock_guard lock(mutex_);
        if (size < sizeof(request))
            return SC_INVALID;
        if (phase_ != Phase::pending) {
            sc_server_request empty{};
            std::memcpy(data, &empty, sizeof(empty));
            return SC_OK;
        }
        if (size - sizeof(request) < request.size)
            return SC_LIMIT;
        std::memcpy(data, &request, sizeof(request));
        std::memcpy(data + sizeof(request), body, request.size);
        phase_ = Phase::delivered;
        return SC_OK;
    }
    int32_t reply(uint8_t* data, uint32_t size) {
        sc_server_response response{};
        if (size < sizeof(response))
            return SC_INVALID;
        std::memcpy(&response, data, sizeof(response));
        if (response.status < 200 || response.status > 599 || response.json > 1 ||
            response.size > sizeof(body) || response.size != size - sizeof(response))
            return SC_INVALID;
        std::lock_guard lock(mutex_);
        if (phase_ != Phase::delivered || response.id != request.id)
            return SC_BUSY;
        std::memcpy(body, data + sizeof(response), response.size);
        response_ = response;
        phase_ = Phase::answered;
        ready_.notify_one();
        return SC_OK;
    }
};
