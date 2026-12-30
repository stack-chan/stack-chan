#include "../../../runtime/stackchan_inputs.hpp"
#include "input_gestures.hpp"
#include "stackchan/board_bus.hpp"
#include <array>
#include <board/board.hpp>
#include <cstring>
#include <mutex>
#if CONFIG_STACKCHAN_TEST_INPUT_CAPTURE
#include "esp_log.h"
#include "esp_timer.h"
#endif

namespace stackchan::input {
namespace {
class Device final : public Port {
    static constexpr unsigned capacity = 32;
    board::Board& board_;
    sc_input_caps caps_{};
    std::mutex mutex_;
    sc_panel_config config_{50,3,0,3};
    sc_panel_sample sample_{};
    PanelRecognizer gestures_;
    MotionRecognizer motions_;
    std::array<sc_input_event, capacity> events_{};
    unsigned count_{}, head_{}, interests_{}, running_{SC_TOUCH_PANEL};
#if CONFIG_STACKCHAN_TEST_INPUT_CAPTURE
    bool capture_{};
#endif
    bool wake_{}, powerDown_{}, reservePower_{}, shortcut_{};
    sc_input_counts counts_{};
    uint32_t nextPower_{}, nextPanel_{}, nextImu_{};

    void append(sc_input_event event) {
        if (event.kind && (interests_ & event.kind) && count_ < capacity) {
            events_[(head_ + count_) % capacity] = event;
            ++count_;
        }
    }
    void forget(unsigned kind) {
        unsigned kept = 0;
        for (unsigned i = 0; i < count_; ++i) {
            const auto event = events_[(head_ + i) % capacity];
            if (event.kind != kind) events_[(head_ + kept++) % capacity] = event;
        }
        count_ = kept;
    }
    static bool due(uint32_t ticks, uint32_t& next, uint32_t interval) {
        if (next && int32_t(ticks - next) < 0) return false;
        next = !next || ticks - next >= interval ? ticks + interval : next + interval;
        return true;
    }
    void samplePanel(uint32_t ticks) {
        if (!board_.readPanel(sample_.channels, config_.channels))
            return;
        ++counts_.panel;
        sample_.count = config_.channels;
#if CONFIG_STACKCHAN_TEST_INPUT_CAPTURE
        if (capture_)
            ESP_LOGI("physical-input", "panel %u %u %u %u", unsigned(ticks), sample_.channels[0],
                     sample_.channels[1], sample_.channels[2]);
#endif
        append(gestures_.update(sample_, ticks));
    }

  public:
    explicit Device(board::Board& board) : board_(board) {
        caps_.sources = SC_BUTTON;
        caps_.buttons = 1u << SC_BUTTON_POWER;
        if (board_.hasTouchPanel())
            caps_.sources |= SC_TOUCH_PANEL;
        if (board_.hasImu())
            caps_.sources |= SC_IMU;
    }
    void reset() override {
        std::lock_guard bus(board::i2cBus());
        std::lock_guard lock(mutex_);
        if (board_.hasTouchPanel() && (config_.sensitivity_type || config_.sensitivity_level != 3))
            board_.setSensitivity(0, 3);
        config_ = {50,3,0,3};
        sample_ = {};
        gestures_ = {};
        motions_ = {};
#if CONFIG_STACKCHAN_TEST_INPUT_CAPTURE
        capture_ = false;
#endif
        running_ = SC_TOUCH_PANEL;
        interests_ = count_ = head_ = 0;
        wake_ = reservePower_ = shortcut_ = false;
    }
    void reservePower(bool enabled) override {
        std::lock_guard lock(mutex_);
        reservePower_ = enabled;
        shortcut_ = false;
    }
    bool takePowerShortcut() override {
        std::lock_guard lock(mutex_);
        if (!shortcut_)
            return false;
        shortcut_ = wake_ = false;
        return true;
    }
    bool pending() override {
        std::lock_guard lock(mutex_);
        wake_ = false;
        return count_ != 0;
    }
    void retryWake() override {
        std::lock_guard lock(mutex_);
        wake_ = false;
    }
    bool poll(uint32_t ticks) override {
        std::lock_guard bus(board::i2cBus());
        std::lock_guard lock(mutex_);
        if ((caps_.sources & SC_BUTTON) && due(ticks, nextPower_, 100)) {
            const auto down = board_.powerKey();
            if (down)
                ++counts_.buttons;
            if (down && *down != powerDown_) {
                powerDown_ = *down;
                sc_input_event event{};
                event.kind = SC_BUTTON;
                event.code = SC_BUTTON_POWER;
                event.ticks = ticks;
                event.pressed = *down;
                if (reservePower_)
                    shortcut_ |= *down;
                else
                    append(event);
            }
        }
        if (board_.hasTouchPanel() && (running_ & SC_TOUCH_PANEL) &&
            due(ticks, nextPanel_, config_.interval_ms))
            samplePanel(ticks);
        if ((running_ & SC_IMU) && due(ticks, nextImu_, 100)) {
            if (auto a = board_.acceleration()) {
                ++counts_.imu;
#if CONFIG_STACKCHAN_TEST_INPUT_CAPTURE
                if (capture_)
                    ESP_LOGI("physical-input", "accel %u %.9g %.9g %.9g", unsigned(ticks), double(a->x),
                             double(a->y), double(a->z));
#endif
                append(motions_.update(a->x, a->y, a->z, ticks));
            }
        }
        if ((!count_ && !shortcut_) || wake_) return false;
        wake_ = true;
        return true;
    }
    sc_status call(unsigned op, uint8_t* data, uint32_t size) override {
        if (op == SC_INPUT_CONFIGURE_PANEL) {
            if (size != sizeof(sc_panel_config)) return SC_INVALID;
            if (!board_.hasTouchPanel())
                return SC_UNAVAILABLE;
            sc_panel_config cfg{};
            std::memcpy(&cfg, data, size);
            if (!cfg.channels || cfg.channels > 12 || !cfg.interval_ms || cfg.interval_ms > INT32_MAX ||
                cfg.sensitivity_type > 1 || cfg.sensitivity_level > 7) return SC_INVALID;
            std::lock_guard bus(board::i2cBus());
            std::lock_guard lock(mutex_);
#if CONFIG_STACKCHAN_TEST_INPUT_CAPTURE
            if (capture_ && cfg.channels != 3)
                return SC_INVALID;
#endif
            if (!board_.setSensitivity(cfg.sensitivity_type, cfg.sensitivity_level)) {
                board_.setSensitivity(config_.sensitivity_type, config_.sensitivity_level);
                return SC_IO;
            }
            config_ = cfg;
            nextPanel_ = 0;
            return SC_OK;
        }
        std::lock_guard lock(mutex_);
        switch (op) {
#if CONFIG_STACKCHAN_TEST_INPUT_CAPTURE
        case SC_INPUT_TEST_CAPTURE: {
            uint32_t enable;
            if (size != sizeof(enable))
                return SC_INVALID;
            std::memcpy(&enable, data, size);
            if (enable > 1 || (enable && config_.channels != 3))
                return SC_INVALID;
            capture_ = enable;
            if (capture_) {
                gestures_ = {};
                motions_ = {};
                forget(SC_TOUCH_PANEL);
                forget(SC_IMU);
            }
            ESP_LOGI("physical-input", "%s", capture_ ? "begin" : "end");
            return SC_OK;
        }
        case SC_INPUT_TEST_DELIVERED: {
            if (!capture_ || size != sizeof(sc_input_event))
                return SC_INVALID;
            sc_input_event e;
            std::memcpy(&e, data, size);
            ESP_LOGI("physical-input", "event %u %u %u %u %u %u %d %d %u %lld", unsigned(e.ticks),
                     unsigned(e.kind), unsigned(e.code), unsigned(e.has_tap), unsigned(e.duration_ms),
                     unsigned(e.max_movement), int(e.tap_position), int(e.position), unsigned(e.intensity),
                     static_cast<long long>(esp_timer_get_time() / 1000));
            return SC_OK;
        }
#endif
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        case SC_INPUT_TEST_COUNTS:
            if (size != sizeof(counts_)) return SC_INVALID;
            std::memcpy(data, &counts_, size);
            return SC_OK;
#endif
        case SC_INPUT_CAPS:
            if (size != sizeof(caps_)) return SC_INVALID;
            std::memcpy(data,&caps_,size);
            return SC_OK;
        case SC_INPUT_PANEL_SAMPLE:
            if (size != sizeof(sample_)) return SC_INVALID;
            if (!board_.hasTouchPanel())
                return SC_UNAVAILABLE;
            std::memcpy(data,&sample_,size);
            return SC_OK;
        case SC_INPUT_NEXT: {
            if (size != sizeof(sc_input_event)) return SC_INVALID;
            sc_input_event event{};
            if (count_) {
                event = events_[head_];
                head_ = (head_ + 1) % capacity;
                --count_;
            }
            if (!count_) wake_ = false;
            std::memcpy(data,&event,size);
            return SC_OK;
        }
        case SC_INPUT_RUN:
        case SC_INPUT_LISTEN: {
            if (size != sizeof(sc_input_command)) return SC_INVALID;
            sc_input_command command{};
            std::memcpy(&command,data,size);
            if (command.enabled > 1 || !(command.source == SC_BUTTON || command.source == SC_IMU ||
                                         command.source == SC_TOUCH_PANEL)) return SC_INVALID;
            if (!(caps_.sources & command.source)) return SC_UNAVAILABLE;
            if (op == SC_INPUT_RUN && command.source == SC_BUTTON) return SC_INVALID;
            unsigned& mask = op == SC_INPUT_RUN ? running_ : interests_;
            if (command.enabled) mask |= command.source;
            else { mask &= ~command.source; forget(command.source); }
            return SC_OK;
        }
        default:
            return op >= SC_INPUT_TEST_COUNTS && op <= SC_INPUT_TEST_DELIVERED ? SC_UNAVAILABLE : SC_INVALID;
        }
    }
};
}
Port& device(board::Board& board) { static Device result(board); return result; }
}
