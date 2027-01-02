#pragma once
#include "../../../../../../core/mod/package.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

struct M3Environment;
struct M3Runtime;
struct M3Function;

namespace stackchan::mod_loader {
using Dispatch = int32_t (*)(void*, uint32_t, uint8_t*, uint32_t);
using StartCandidate = const char* (*)(void* context, const char* slot, uint32_t generation);
struct BootReport {
    unsigned preferredSlot{};
    uint32_t generation{};
    std::array<std::array<char, 72>, 2> reason{};
};
enum class Installed { empty, loaded, invalid };
struct SlotReader;
struct Limits { uint32_t memoryBytes=512*1024, stackBytes=16*1024, gas=2000000, moduleBytes=512*1024; };
class Module {
public:
    Module() = default;
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;
    ~Module();
    // The caller owns the immutable WASM bytes until close().
    bool open(const uint8_t* wasm, size_t size, Dispatch dispatch, void* context, Limits limits = {});
    bool event(uint32_t kind);
    uint64_t consumedGas() const;
    void close();
    const char* error() const { return error_.data(); }

private:
  friend Installed loadSlots(Module&, Dispatch, void*, StartCandidate, BootReport*, const SlotReader (&)[2],
                             uint32_t (*)(const uint8_t*, size_t));
  bool fail(const char* reason);
  M3Environment* env_{};
  M3Runtime* runtime_{};
  M3Function* event_{};
  uint32_t gas_{};
  struct Binding {
      Dispatch dispatch{};
      void* context{};
      bool active{};
  } binding_;
    std::array<char, 160> error_{};
    uint8_t* ownedBytes_{};
};
Installed openInstalled(Module&, Dispatch, void*, StartCandidate start = nullptr,
                        BootReport* report = nullptr);
using stackchan::package::InstallResult;
InstallResult installArchive(unsigned active, uint32_t generation, const uint8_t* archive, size_t size);
size_t inactiveSlotSize(unsigned active);
}
