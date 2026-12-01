#pragma once
#include "../sdk/include/stackchan/boot_wifi_abi.h"
#include <cstdint>

namespace stackchan::wifi {
class BootSession {
  public:
    enum class Action : uint8_t { none, connect, synchronize, stop };

  private:
    enum class Stage : uint8_t { idle, associating, clock, delay, choice, online, offline };
    Stage stage_{Stage::idle};
    uint32_t generation_{}, owner_{}, attempt_{}, reason_{};
    int64_t deadline_{};

    Action attempt(int64_t now) {
        ++attempt_;
        stage_ = Stage::associating;
        deadline_ = now + 15000000;
        return Action::connect;
    }

  public:
    bool owns(uint32_t id) const { return id && owner_ == id; }
    bool active() const { return owner_ != 0; }
    bool controlsRetry() const { return active() && stage_ != Stage::online && stage_ != Stage::offline; }
    uint32_t open(bool saved) {
        if (active())
            return 0;
        if (!++generation_)
            ++generation_;
        owner_ = generation_;
        attempt_ = 0;
        reason_ = SC_BOOT_WIFI_CONNECTION_ERROR;
        stage_ = saved ? Stage::delay : Stage::offline;
        deadline_ = 0;
        return owner_;
    }
    Action poll(int64_t now, bool clockReady) {
        if (stage_ == Stage::delay && now >= deadline_)
            return attempt(now);
        if (stage_ == Stage::clock && clockReady) {
            stage_ = Stage::online;
            return Action::none;
        }
        if ((stage_ == Stage::clock || stage_ == Stage::associating) && now >= deadline_)
            return failed(now,
                          stage_ == Stage::clock ? SC_BOOT_WIFI_CLOCK_ERROR : SC_BOOT_WIFI_CONNECTION_ERROR);
        return Action::none;
    }
    Action joined(int64_t now, bool clockReady) {
        if (stage_ != Stage::associating)
            return Action::none;
        stage_ = clockReady ? Stage::online : Stage::clock;
        deadline_ = now + 15000000;
        return clockReady ? Action::none : Action::synchronize;
    }
    Action failed(int64_t now, uint32_t reason) {
        if (stage_ != Stage::associating && stage_ != Stage::clock)
            return Action::none;
        reason_ = reason;
        stage_ = attempt_ == 3 ? Stage::choice : Stage::delay;
        deadline_ = now + 500000;
        return Action::stop;
    }
    void associating(int64_t now) {
        if (stage_ == Stage::associating)
            deadline_ = now + 15000000;
    }
    bool choose(bool retry) {
        if (stage_ != Stage::choice)
            return false;
        stage_ = retry ? Stage::delay : Stage::offline;
        attempt_ = 0;
        deadline_ = 0;
        return true;
    }
    sc_boot_wifi_status snapshot() const {
        uint32_t state = SC_BOOT_WIFI_CONNECTING;
        switch (stage_) {
        case Stage::choice:
            state = SC_BOOT_WIFI_CHOICE;
            break;
        case Stage::online:
            state = SC_BOOT_WIFI_ONLINE;
            break;
        case Stage::offline:
            state = SC_BOOT_WIFI_SKIPPED;
            break;
        default:
            break;
        }
        return {owner_, state, attempt_, reason_, 0, {}};
    }
    void close() {
        owner_ = 0;
        stage_ = Stage::idle;
    }
};
} // namespace stackchan::wifi
