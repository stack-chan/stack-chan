#pragma once
#include "host_launcher.hpp"
#include "stackchan/boot_wifi_abi.h"
#include "stackchan/mod_abi.h"
#include <cstring>

namespace host_launcher {
class Startup {
    enum class State { idle, requesting, requested, online, offline };
    State state_{State::idle};
    State resume_{State::idle};
    unsigned slot_{};
    uint32_t generation_{};
    bool setup_{};

  public:
    void setupOnBoot() { setup_ = true; }
    bool ownsPower() const { return state_ == State::online || state_ == State::offline; }

    void resumeAfterManager(unsigned slot, uint32_t generation) {
        slot_ = slot;
        generation_ = generation;
        resume_ = state_;
    }

    int32_t call(uint8_t* data, uint32_t size) {
        if (state_ == State::requesting && !size) {
            state_ = State::requested;
            return SC_OK;
        }
        if (ownsPower() && size == sizeof(uint32_t)) {
            uint32_t offline = state_ == State::offline;
            std::memcpy(data, &offline, size);
            return SC_OK;
        }
        return SC_UNAVAILABLE;
    }

    template <typename Module, typename Run>
    const char* launch(Module& module, unsigned slot, uint32_t generation, Run run) {
        if (generation_ && (slot != slot_ || generation != generation_))
            return "returning to active MOD";
        state_ = State::requesting;
        if (!module.event(SC_LAUNCH)) {
            state_ = State::idle;
            return module.error();
        }
        const bool requested = state_ == State::requested;
        state_ = State::idle;
        if (requested && generation_) {
            state_ = resume_;
        } else if (requested || setup_) {
            const auto entry = !setup_ ? Entry::splash : requested ? Entry::ble : Entry::bleOnly;
            setup_ = false;
            const auto result = run(entry);
            if (result == Result::error)
                return "host startup failed";
            if (requested)
                state_ = result == Result::offline ? State::offline : State::online;
        }
        return nullptr;
    }
    void finishSelection() { generation_ = 0; }
};
}
