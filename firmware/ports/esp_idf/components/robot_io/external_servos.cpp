#include "external_servos.hpp"
#include <scs_servo/scs_bus.hpp>
#include <driver/ledc.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace stackchan::robot_io::servo {
namespace {
class UartWire final : public Wire {
    int64_t deadline_{};
    const Config &config_;

public:
    explicit UartWire(const Config &config) : config_(config) {}
    bool send(const uint8_t *packet, size_t n) override {
        const auto port = uart_port_t(config_.port);
        deadline_ = esp_timer_get_time() + config_.timeout * 1000LL;
        if (uart_flush_input(port) != ESP_OK || uart_write_bytes(port, packet, n) != int(n))
            return false;
        return uart_wait_tx_done(port, std::max<TickType_t>(1, pdMS_TO_TICKS(config_.timeout))) == ESP_OK;
    }
    bool next(uint8_t &value) override {
        const int64_t us = deadline_ - esp_timer_get_time();
        if (us <= 0)
            return false;
        return uart_read_bytes(uart_port_t(config_.port), &value, 1,
                               std::max<TickType_t>(1, pdMS_TO_TICKS((us + 999) / 1000))) == 1;
    }
};
class ScsRegisters final : public Registers {
    std::optional<scs_servo::ScsBus> &bus_;

public:
    explicit ScsRegisters(std::optional<scs_servo::ScsBus> &bus) : bus_(bus) {}
    bool write(uint8_t id, uint8_t reg, const uint8_t *data, size_t n) override {
        std::array<uint8_t, 8> parameters{reg};
        if (!bus_ || n > parameters.size() - 1)
            return false;
        std::copy_n(data, n, parameters.data() + 1);
        uint8_t scratch[4]{};
        auto response = bus_->transact(id, 3, {parameters.data(), n + 1}, scratch);
        return response && response->empty();
    }
    bool read(uint8_t id, uint8_t reg, uint8_t *data, size_t n) override {
        if (!bus_ || n > 32)
            return false;
        uint8_t request[]{reg, uint8_t(n)};
        auto response = bus_->transact(id, 2, request, {data, n});
        return response && response->size() == n;
    }
};
class NoMotion final : public Motion {
public:
    bool setTorque(bool) override { return true; }
    bool setPose(Pose, double) override { return true; }
    std::optional<Pose> getPose() override { return Pose{}; }
};
class ExternalMotion final : public Motion, public ServoMaintenance, private Rs30xPan {
    Config config_;
    std::optional<scs_servo::ScsBus> bus_;
    UartWire wire_;
    ScsRegisters scs_;
    PacketRegisters packets_;
    SerialMotion serial_;
    PwmTrajectory trajectory_;
    std::mutex lock_;
    TaskHandle_t task_{};
    bool pwmConfigured_{}, enabled_{}, running_{};
    static constexpr ledc_mode_t speed = LEDC_LOW_SPEED_MODE;
    static constexpr ledc_timer_t timer = LEDC_TIMER_3;
    static constexpr ledc_channel_t channels[]{LEDC_CHANNEL_6, LEDC_CHANNEL_7};
    bool configurePwm() {
        if (pwmConfigured_)
            return true;
        ledc_timer_config_t t{};
        t.speed_mode = speed;
        t.timer_num = timer;
        t.duty_resolution = LEDC_TIMER_14_BIT;
        t.freq_hz = 55;
        t.clk_cfg = LEDC_AUTO_CLK;
        if (ledc_timer_config(&t) != ESP_OK)
            return false;
        const int pins[]{config_.panPin, config_.tiltPin};
        for (unsigned i = 0; i < 2; ++i) {
            ledc_channel_config_t c{};
            c.speed_mode = speed;
            c.channel = channels[i];
            c.timer_sel = timer;
            c.gpio_num = pins[i];
            if (ledc_channel_config(&c) != ESP_OK) {
                if (i)
                    ledc_stop(speed, channels[0], 0);
                return false;
            }
        }
        pwmConfigured_ = true;
        return true;
    }
    bool stepPwm() {
        if (!trajectory_.tick(esp_timer_get_time())) {
            running_ = false;
            return true;
        }
        const auto values = trajectory_.degrees(config_.panOffset, config_.tiltOffset);
        for (unsigned i = 0; i < 2; ++i) {
            auto duty = pwmDuty(values[i]);
            if (ledc_set_duty_and_update(speed, channels[i], duty, 0) != ESP_OK)
                return false;
        }
        return true;
    }
    void loop() {
        for (;;) {
            TickType_t wait = portMAX_DELAY;
            {
                std::lock_guard lock(lock_);
                if (config_.driver == Driver::pwm && running_) {
                    if (!stepPwm())
                        running_ = false;
                    if (running_)
                        wait = std::max<TickType_t>(1, pdMS_TO_TICKS(16));
                } else if (config_.driver == Driver::dynamixel && enabled_) {
                    serial_.tick();
                    wait = std::max<TickType_t>(1, pdMS_TO_TICKS(125));
                }
            }
            ulTaskNotifyTake(pdTRUE, wait);
        }
    }

public:
  Rs30xPan* rs30xPan() override { return config_.driver == Driver::rs30x ? this : nullptr; }
  bool setAngleInTime(float degrees, float centiseconds) override {
      std::lock_guard lock(lock_);
      return serial_.setAngleInTime(degrees, centiseconds);
  }
    explicit ExternalMotion(Config cfg)
        : config_(cfg), wire_(config_), scs_(bus_), packets_(cfg.driver, wire_),
          serial_(cfg.driver, cfg.driver == Driver::scservo ? static_cast<Registers &>(scs_) : packets_,
                  uint8_t(cfg.panId), uint8_t(cfg.tiltId)) {}
    bool begin() {
        if (config_.driver == Driver::pwm) {
            if (config_.panPin < 0 || config_.tiltPin < 0 || !GPIO_IS_VALID_OUTPUT_GPIO(config_.panPin) ||
                !GPIO_IS_VALID_OUTPUT_GPIO(config_.tiltPin) || config_.panPin == config_.tiltPin)
                return false;
        } else {
            if (config_.driver == Driver::invalid || config_.panId < 0 || config_.panId > 252 ||
                config_.tiltId < 0 || config_.tiltId > 252 || config_.panId == config_.tiltId ||
                config_.port < 0 || config_.port >= UART_NUM_MAX || config_.tx < 0 || config_.rx < 0 ||
                !GPIO_IS_VALID_OUTPUT_GPIO(config_.tx) || !GPIO_IS_VALID_GPIO(config_.rx) ||
                config_.baud <= 0 || config_.baud > 4000000 || config_.timeout < 1 || config_.timeout > 5000)
                return false;
            auto opened = scs_servo::ScsBus::create({uart_port_t(config_.port), gpio_num_t(config_.tx),
                                                     gpio_num_t(config_.rx), uint32_t(config_.baud),
                                                     uint32_t(config_.timeout), config_.echo});
            if (!opened)
                return false;
            bus_.emplace(std::move(*opened));
        }
        if (config_.driver == Driver::pwm || config_.driver == Driver::dynamixel) {
            if (xTaskCreate([](void *self) { static_cast<ExternalMotion *>(self)->loop(); }, "external-servo",
                            4096, this, 1, &task_) != pdPASS) {
                bus_.reset();
                return false;
            }
        }
        return true;
    }
    bool setTorque(bool on) override {
        std::lock_guard lock(lock_);
        if (config_.driver == Driver::pwm)
            return true;
        const bool ok = serial_.setTorque(on);
        enabled_ = on && ok;
        if (task_)
            xTaskNotifyGive(task_);
        return ok;
    }
    bool sceneUsesSamples() const override { return config_.driver == Driver::pwm; }
    bool setPose(Pose p, double seconds) override {
        std::lock_guard lock(lock_);
        if (config_.driver != Driver::pwm)
            return serial_.setPose(p, seconds);
        if (!trajectory_.aim(p, seconds, esp_timer_get_time()) || !configurePwm())
            return false;
        running_ = true;
        if (!stepPwm()) {
            running_ = false;
            return false;
        }
        xTaskNotifyGive(task_);
        return true;
    }
    std::optional<bool> scsCalibrate(ScsAction action, unsigned axis, double& angle) override {
        std::lock_guard lock(lock_);
        return serial_.scsCalibrate(action, axis, angle);
    }
    std::optional<Pose> getPose() override {
        std::lock_guard lock(lock_);
        return config_.driver == Driver::pwm ? std::optional<Pose>(trajectory_.pose()) : serial_.getPose();
    }
    std::optional<bool> dynamixelRegister(uint8_t id, uint16_t reg, int32_t& value) override {
        std::lock_guard lock(lock_);
        return serial_.dynamixelRegister(id, reg, value);
    }
    void closeDynamixel() override {
        std::lock_guard lock(lock_);
        serial_.closeDynamixel();
    }
    void detach() override {
        if (config_.driver != Driver::pwm) {
            setTorque(false);
            return;
        }
        std::lock_guard lock(lock_);
        trajectory_.cancel();
        running_ = false;
        if (pwmConfigured_) {
            for (auto channel : channels)
                ledc_stop(speed, channel, 0);
            pwmConfigured_ = false;
        }
    }
};
} // namespace
Capabilities openExternal(const Config& cfg) {
    if (cfg.driver == Driver::none) {
        static NoMotion none;
        return {&none};
    }
    if (cfg.driver == Driver::invalid || cfg.driver == Driver::board)
        return {};
    static ExternalMotion motion(cfg);
    return motion.begin() ? Capabilities{&motion, &motion} : Capabilities{};
}
} // namespace stackchan::robot_io::servo
