#pragma once
#include "../../../../sdk/include/stackchan/timeline_abi.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>

namespace stackchan::animation {
enum class Owner : uint8_t { host, mod };
using Values = std::array<int32_t, SC_TIMELINE_LANES>;
struct Command {
    uint32_t handle{}, revision{}, scope{}, count{};
    Owner owner{};
    Values values{};
    std::array<sc_timeline_step, SC_TIMELINE_STEPS> steps{};
    std::array<sc_timeline_binding, SC_TIMELINE_LANES> bindings{};
    sc_timeline_starts starts{};
    bool running{};
};

class Timelines {
  public:
    static constexpr unsigned capacity = 6;
    uint32_t create(Owner owner, int32_t initial, uint32_t scope = 0) {
        std::lock_guard guard(lock_);
        if (!next_)
            return 0;
        for (unsigned i = owner == Owner::host ? 0 : 1; i < capacity; ++i)
            if (!entries_[i]) {
                auto& entry = entries_[i];
                entry.reset(new (std::nothrow) Command);
                if (!entry)
                    return 0;
                entry->owner = owner;
                entry->scope = scope;
                entry->values[0] = initial;
                return entry->handle = next_++;
            }
        return 0;
    }
    bool to(Owner owner, uint32_t handle, int32_t target, uint16_t duration,
            uint16_t curve = SC_TIMELINE_QUAD_OUT) {
        sc_timeline_step step{0, 0, duration, curve, target};
        return play(owner, handle, &step, 1);
    }
    bool play(Owner owner, uint32_t handle, const sc_timeline_step* steps, unsigned count,
              const sc_timeline_starts& starts = {}) {
        if (!count || count > SC_TIMELINE_STEPS || !steps || (starts.mask >> count))
            return false;
        std::array<uint32_t, SC_TIMELINE_LANES> ends{};
        for (unsigned i = 0; i < count; ++i) {
            auto s = steps[i];
            if (s.lane >= SC_TIMELINE_LANES || !s.duration_ms || s.curve > SC_TIMELINE_QUAD_OUT ||
                ends[s.lane] > s.offset_ms || uint32_t(s.offset_ms) + s.duration_ms > SC_TIMELINE_MAX_MS)
                return false;
            ends[s.lane] = uint32_t(s.offset_ms) + s.duration_ms;
        }
        std::lock_guard guard(lock_);
        auto entry = find(owner, handle);
        if (!entry)
            return false;
        std::copy_n(steps, count, entry->steps.begin());
        entry->starts = starts;
        entry->count = count;
        entry->running = true;
        ++entry->revision;
        return true;
    }
    bool read(Owner owner, uint32_t handle, unsigned lane, sc_timeline_sample& sample) const {
        std::lock_guard guard(lock_);
        auto entry = find(owner, handle);
        if (!entry || lane >= SC_TIMELINE_LANES)
            return false;
        sample = {entry->values[lane], unsigned(entry->running)};
        return true;
    }
    bool bind(Owner owner, const sc_timeline_binding& target) {
        if (!target.session || !target.node || target.lane >= SC_TIMELINE_LANES ||
            target.axis > SC_TIMELINE_Y || target.reserved)
            return false;
        std::lock_guard guard(lock_);
        auto entry = find(owner, target.handle);
        if (!entry || (entry->scope && entry->scope != target.session))
            return false;
        for (auto& other : entries_)
            if (other)
                for (auto& binding : other->bindings) {
                    if (binding.session == target.session && binding.node == target.node &&
                        binding.axis == target.axis &&
                        (binding.handle != target.handle || binding.lane != target.lane))
                        return false;
                }
        entry->bindings[target.lane] = target;
        return true;
    }
    bool bound(const sc_timeline_binding& target, int32_t value) const {
        std::lock_guard guard(lock_);
        auto entry = find(Owner::mod, target.handle);
        if (!entry || target.lane >= SC_TIMELINE_LANES || entry->values[target.lane] != value)
            return false;
        const auto& binding = entry->bindings[target.lane];
        return binding.session == target.session && binding.node == target.node &&
               binding.axis == target.axis;
    }
    bool dispose(Owner owner, uint32_t handle) {
        std::lock_guard guard(lock_);
        for (auto& e : entries_)
            if (e && e->owner == owner && e->handle == handle) {
                e.reset();
                return true;
            }
        return false;
    }
    void disposeOwner(Owner owner) {
        std::lock_guard guard(lock_);
        for (auto& e : entries_)
            if (e && e->owner == owner)
                e.reset();
    }
    void invalidateScreen(uint32_t scope) {
        if (!scope)
            return;
        std::lock_guard guard(lock_);
        for (auto& e : entries_)
            if (e) {
                if (e->scope == scope) {
                    e.reset();
                    continue;
                }
                for (auto& b : e->bindings)
                    if (b.session == scope)
                        b = {};
            }
    }
    bool snapshot(unsigned slot, Command& out) const {
        std::lock_guard guard(lock_);
        if (slot >= capacity || !entries_[slot])
            return false;
        out = *entries_[slot];
        return true;
    }
    bool publish(unsigned slot, const Command& command, const Values& values, bool running) {
        std::lock_guard guard(lock_);
        auto& entry = entries_[slot];
        if (!entry || entry->handle != command.handle || entry->revision != command.revision)
            return false;
        entry->values = values;
        entry->running = running;
        return true;
    }

  private:
    Command* find(Owner owner, uint32_t id) const {
        for (auto& e : entries_)
            if (e && e->owner == owner && e->handle == id)
                return e.get();
        return nullptr;
    }
    mutable std::mutex lock_;
    std::array<std::unique_ptr<Command>, capacity> entries_;
    uint32_t next_{1};
};
} // namespace stackchan::animation
