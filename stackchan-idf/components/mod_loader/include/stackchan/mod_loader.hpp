#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

struct M3Environment;
struct M3Runtime;
struct M3Function;

namespace stackchan::mod_loader {
using Dispatch = int32_t (*)(void*, uint32_t, uint8_t*, uint32_t);
enum class Installed { empty, loaded, invalid };
class Module {
public:
    Module() = default;
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;
    ~Module();
    // The caller owns the immutable WASM bytes until close().
    bool open(const uint8_t* wasm, size_t size, Dispatch dispatch, void* context);
    bool event(uint32_t kind);
    void close();
    const char* error() const { return error_.data(); }

private:
    friend Installed openInstalled(Module&, Dispatch, void*);
    bool fail(const char* reason);
    M3Environment* env_{};
    M3Runtime* runtime_{};
    M3Function* event_{};
    struct Binding { Dispatch dispatch{}; void* context{}; bool active{}; } binding_;
    std::array<char, 160> error_{};
    uint8_t* ownedBytes_{};
};
Installed openInstalled(Module&, Dispatch, void*);
}
