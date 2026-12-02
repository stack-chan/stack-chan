#include "base_servo_settings.hpp"
#include "external_servos.hpp"
#include "geometry.hpp"
#include "stackchan/board_bus.hpp"
#include "stackchan/robot_io_board.hpp"
#include <M5Unified.h>
#include <board/board.hpp>
#include <board/io_expander_py32.hpp>
#include <board/led_strip.hpp>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mutex>
#include <scs_servo/scs_servo.hpp>

namespace stackchan::robot_io {
namespace {
using scs_servo::ScsBus;
using scs_servo::ScsServo;
constexpr unsigned servoPowerSettleMs = 1500;

#if CONFIG_STACKCHAN_TEST_NECK_TRACE
const char* servoError(scs_servo::ScsError error) {
    using Error = scs_servo::ScsError;
    switch (error) {
    case Error::UartInit:
        return "UartInit";
    case Error::Timeout:
        return "Timeout";
    case Error::BadHeader:
        return "BadHeader";
    case Error::BadLength:
        return "BadLength";
    case Error::ChecksumMismatch:
        return "ChecksumMismatch";
    case Error::IdMismatch:
        return "IdMismatch";
    case Error::ServoError:
        return "ServoError";
    case Error::BufferTooSmall:
        return "BufferTooSmall";
    case Error::InvalidArgument:
        return "InvalidArgument";
    }
    return "unknown";
}
void probeServo(ScsServo& servo, unsigned id) {
    const auto ping = servo.ping();
    ESP_LOGI("neck-hil", "ping id=%u result=%s", id, ping ? "ack" : servoError(ping.error()));
    const auto position = servo.read_present_position();
    ESP_LOGI("neck-hil", "probe-read id=%u result=%s raw=%d", id,
             position ? "ack" : servoError(position.error()), position ? int(*position) : -1);
}
#endif

class BaseMotion final : public Motion {
    board::Board &board_;
    ScsBus bus_;
    ScsServo yaw_, pitch_;
    BaseAxes axes_;
    std::mutex lock_;
    bool powered_ = false;

    bool power(bool on) {
        std::lock_guard bus(board::peripheralBus());
        const auto result = board_.set_servo_power(on);
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        ESP_LOGI("neck-hil", "power on=%d py32_write=%s error=%d", on, result ? "ack" : "failed",
                 result ? 0 : int(result.error()));
#endif
        return bool(result);
    }
    bool torque(ScsServo& servo, [[maybe_unused]] unsigned id, bool on) {
        const auto result = servo.enable_torque(on);
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        ESP_LOGI("neck-hil", "torque id=%u on=%d result=%s", id, on,
                 result ? "ack" : servoError(result.error()));
#endif
        return bool(result);
    }
    bool powerOn() {
        if (powered_)
            return true;
        if (!power(true))
            return false;
        powered_ = true;
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        const auto rise = esp_timer_get_time();
#endif
        vTaskDelay(pdMS_TO_TICKS(servoPowerSettleMs) + 1);
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        ESP_LOGI("neck-hil", "rail_settled_us=%lld", esp_timer_get_time() - rise);
#endif
        return true;
    }

  public:
    BaseMotion(board::Board& board, ScsBus&& bus, BaseAxes axes)
        : board_(board), bus_(std::move(bus)), yaw_(bus_, scs_servo::kYawId),
          pitch_(bus_, scs_servo::kPitchId), axes_(axes) {}
    bool setTorque(bool enabled) override {
        std::lock_guard guard(lock_);
        if (enabled) {
            if (!powerOn())
                return false;
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
            probeServo(yaw_, scs_servo::kYawId);
            probeServo(pitch_, scs_servo::kPitchId);
#endif
            if (torque(yaw_, scs_servo::kYawId, true) && torque(pitch_, scs_servo::kPitchId, true))
                return true;
        } else if (!powered_)
            return true;
        auto yawOff = torque(yaw_, scs_servo::kYawId, false);
        auto pitchOff = torque(pitch_, scs_servo::kPitchId, false);
        bool off = power(false);
        powered_ = !off;
        const bool released = yawOff && pitchOff && off;
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        ESP_LOGI("neck-hil", "off ok=%d after_enable_failure=%d", released, enabled);
#endif
        return !enabled && released;
    }
    bool setPose(Pose pose, double seconds) override {
        auto goal = goalFor(pose, seconds, axes_);
        if (!goal)
            return false;
        std::lock_guard guard(lock_);
        if (!powered_)
            return false;
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        const auto begin = esp_timer_get_time();
#endif
        const bool written = yaw_.write_goal_position(goal->yaw, goal->timeMs, 0) &&
                             pitch_.write_goal_position(goal->pitch, goal->timeMs, 0);
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        ESP_LOGI("neck-hil", "goal t=%lld,%lld rad=%.8f,%.8f raw=%u,%u ms=%u ok=%d", begin,
                 esp_timer_get_time(), pose.rotation.y, pose.rotation.p, unsigned(goal->yaw),
                 unsigned(goal->pitch), unsigned(goal->timeMs), written);
#endif
        return written;
    }
    bool beginPoseSensing() override {
        std::lock_guard guard(lock_);
        if (!powerOn())
            return false;
        const bool yawOff = torque(yaw_, scs_servo::kYawId, false);
        const bool pitchOff = torque(pitch_, scs_servo::kPitchId, false);
        if (yawOff && pitchOff)
            return true;
        powered_ = !power(false);
        return false;
    }
    std::optional<Pose> getPose() override {
        std::lock_guard guard(lock_);
        if (!powered_)
            return {};
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        const auto begin = esp_timer_get_time();
#endif
        auto y = yaw_.read_present_position();
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        const auto between = esp_timer_get_time();
#endif
        auto p = pitch_.read_present_position();
        if (!y || !p)
            return {};
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
        ESP_LOGI("neck-hil", "read t=%lld,%lld,%lld raw=%u,%u", begin, between, esp_timer_get_time(),
                 unsigned(*y), unsigned(*p));
#endif
        return measuredPose(*y, *p, axes_);
    }
};

struct Rgb {
    uint8_t r = 0, g = 0, b = 0;
};
enum class LightMode { steady, timed, blink, rainbow };
class HeadLighting final : public Lighting {
    board::Py32Expander expander_;
    board::Py32LedStrip strip_;
    std::mutex lock_;
    TaskHandle_t task_ = nullptr;
    LightMode mode_ = LightMode::steady;
    LedRange range_{0, 12};
    Rgb color_;
    uint32_t period_ = 0;
    int phase_ = 0;
    int64_t due_ = 0;
    static constexpr Rgb rainbowColors[] = {{255, 0, 0}, {255, 128, 0}, {255, 255, 0},
                                            {0, 255, 0}, {0, 64, 255},  {96, 0, 255}};

#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    bool trace_{};
#endif
    bool show(bool enabled) {
        uint16_t first = 0;
        std::lock_guard bus(board::peripheralBus());
        for (int i = range_.start; i < range_.end; ++i) {
            Rgb rgb = mode_ == LightMode::rainbow ? rainbowColors[(i + phase_) % 6]
                      : enabled                   ? color_
                                                  : Rgb{};
            strip_.set(i, rgb.r, rgb.g, rgb.b);
            if (i == range_.start) first = board::Py32Expander::rgb565(rgb.r, rgb.g, rgb.b);
        }
        const bool refreshed = bool(strip_.show());
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (trace_ && refreshed)
            ESP_LOGI("led-proof", "mode=%u phase=%d first=%04x start=%d end=%d",
                     unsigned(mode_), phase_, unsigned(first), range_.start, range_.end);
#else
        (void)first;
#endif
        return refreshed;
    }
    void run() {
        for (;;) {
            TickType_t wait = portMAX_DELAY;
            {
                std::lock_guard guard(lock_);
                if (mode_ != LightMode::steady) {
                    auto now = esp_timer_get_time() / 1000;
                    if (now >= due_) {
                        bool enabled =
                            mode_ == LightMode::rainbow || (mode_ == LightMode::blink && phase_ == 0);
                        if (!show(enabled))
                            ESP_LOGW("stackchan", "PY32 LED refresh failed");
                        if (mode_ == LightMode::timed)
                            mode_ = LightMode::steady;
                        else {
                            phase_ = (phase_ + 1) % (mode_ == LightMode::blink ? 2 : 6);
                            due_ = now + period_;
                        }
                    }
                    if (mode_ != LightMode::steady) {
                        auto remaining = std::min<int64_t>(due_ - now, 60000);
                        wait = std::max<TickType_t>(1, pdMS_TO_TICKS(remaining));
                    }
                }
            }
            ulTaskNotifyTake(pdTRUE, wait);
        }
    }
    bool select(std::string_view name, LightMode mode, Rgb color, uint32_t ms, int index, int count) {
        if (name != "head")
            return false;
        std::lock_guard guard(lock_);
        mode_ = mode;
        range_ = ledRange(index, count);
        color_ = color;
        period_ = ms;
        phase_ = 0;
        due_ = esp_timer_get_time() / 1000 + ms;
        bool ok = true;
        if (mode == LightMode::steady || mode == LightMode::timed)
            ok = show(true);
        xTaskNotifyGive(task_);
        return ok;
    }

  public:
    explicit HeadLighting(board::Py32Expander expander) : expander_(expander), strip_(expander_, 12) {}
    bool begin() {
        // The shipped M5 base routes "head" to PY32 pin 13; Board::led_strip() drives the optional cat ears.
        constexpr uint8_t driveHigh = 0x14, pin = 13;
        uint8_t drive{};
        std::unique_lock bus(board::peripheralBus());
        auto &i2c = m5::In_I2C;
        if (!expander_.set_direction(pin, true) || !expander_.set_pull_up(pin, true) ||
            !i2c.readRegister(expander_.address(), driveHigh, &drive, 1, expander_.kI2cFreq) ||
            !i2c.writeRegister8(expander_.address(), driveHigh, drive & ~(1u << (pin - 8)),
                                expander_.kI2cFreq) ||
            !expander_.set_led_count(12))
            return false;
        bus.unlock();
        vTaskDelay(pdMS_TO_TICKS(200));
        bus.lock();
        if (!strip_.show())
            return false;
        return xTaskCreate([](void *p) { static_cast<HeadLighting *>(p)->run(); }, "stackchan-led", 3072,
                           this, 2, &task_) == pdPASS;
    }
    bool enableTrace(bool enabled) override {
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        std::lock_guard guard(lock_);
        trace_ = enabled;
        return true;
#else
        return false;
#endif
    }
    bool lightOn(std::string_view n, uint8_t r, uint8_t g, uint8_t b, uint32_t duration, int i,
                 int count) override {
        return select(n, duration ? LightMode::timed : LightMode::steady, {r, g, b}, duration, i, count);
    }
    bool lightOff(std::string_view n, int i, int count) override {
        return select(n, LightMode::steady, {}, 0, i, count);
    }
    bool lightBlink(std::string_view n, uint8_t r, uint8_t g, uint8_t b, uint32_t duration, int i,
                    int count) override {
        return select(n, LightMode::blink, {r, g, b}, std::max<uint32_t>(50, duration / 2), i, count);
    }
    bool lightRainbow(std::string_view n, int i, int count) override {
        return select(n, LightMode::rainbow, {}, 100, i, count);
    }
};
} // namespace

Capabilities open(board::Board &board) {
    static Capabilities caps = [&] {
        Capabilities result;
        const auto config = servo::configuration(board);
        const bool base = config.driver == servo::Driver::board && board.kind() == board::BoardKind::M5Base;
        const auto settings = servo::loadBaseSettings(base);
        if (base && settings.enabled) {
            auto cfg = board.servo_bus_config();
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
            constexpr int timeoutMs = 120;
#else
            constexpr int timeoutMs = 20;
#endif
            auto bus = ScsBus::create({cfg.uart, cfg.tx, cfg.rx, cfg.baud, timeoutMs, cfg.echo_cancel});
            if (bus) {
                static BaseMotion motion(board, std::move(*bus), settings.axes);
                result.motion = &motion;
#if CONFIG_STACKCHAN_TEST_NECK_TRACE
                ESP_LOGI("neck-hil",
                         "source=BaseMotion.read_present_position uart=%d tx=%d rx=%d baud=%u echo=%d "
                         "timeout_ms=%d power_wait_ms=%u",
                         int(cfg.uart), int(cfg.tx), int(cfg.rx), unsigned(cfg.baud), cfg.echo_cancel,
                         timeoutMs, servoPowerSettleMs);
#endif
            }
        } else if (settings.enabled) {
            const auto external = servo::openExternal(config);
            result.motion = external.motion;
            result.servoMaintenance = external.servoMaintenance;
        }
        if (!result.motion) ESP_LOGW("stackchan", "Selected servo driver unavailable");
        if (board.kind() != board::BoardKind::M5Base) return result;
        auto expander = [] {
            std::lock_guard bus(board::peripheralBus());
            return board::Py32Expander::probe();
        }();
        if (expander) {
            static HeadLighting lights(*expander);
            if (lights.begin())
                result.lighting = &lights;
        }
        return result;
    }();
    return caps;
}
} // namespace stackchan::robot_io
