#pragma once
#include <cstdint>
struct sc_server_guard;

class ModServer {
    struct Runtime;
    struct Listener {
        Runtime* runtime{};
        uint32_t handle{}, port{};
        int32_t open(uint16_t port, uint32_t bodyLimit, unsigned slot, const sc_server_guard* rule);
        int32_t close();
    };
    Listener slots_[2]{};
    uint32_t serial_{};

  public:
    ModServer() = default;
    ModServer(const ModServer&) = delete;
    ModServer& operator=(const ModServer&) = delete;
    int32_t call(uint32_t op, uint8_t* data, uint32_t size);
    void close();
};
