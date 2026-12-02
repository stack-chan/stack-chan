#include "external_servos.hpp"
#include <sdkconfig.h>
#include <nvs.h>

namespace stackchan::robot_io::servo {
Config configuration(board::Board &board) {
    const auto profile = board.servo_bus_config();
    Config config;
    config.tx = profile.tx;
    config.rx = profile.rx;
    config.port = profile.uart;
    config.echo = profile.echo_cancel;
    const std::string_view configured = CONFIG_STACKCHAN_SERVO_DRIVER;
    char name[24]{};
    std::optional<std::string_view> preference;
    nvs_handle_t ns{};
    auto opened = nvs_open("driver", NVS_READONLY, &ns);
    bool valid = opened == ESP_OK || opened == ESP_ERR_NVS_NOT_FOUND;
    if (opened == ESP_OK && configured == "preferences") {
        size_t n = sizeof(name);
        auto result = nvs_get_str(ns, "type", name, &n);
        if (result == ESP_OK)
            preference = name;
        else if (result != ESP_ERR_NVS_NOT_FOUND)
            valid = false;
    }
    config.driver = selectDriver(configured, preference, board.kind() == board::BoardKind::M5Base);
    config.baud = config.driver == Driver::rs30x ? 115200 : 1000000;
    config.timeout = config.driver == Driver::dynamixel ? 200 : 100;
    if (opened == ESP_OK) {
        auto setting = [&](const char *key, int &value) {
            int32_t n{};
            const auto err = nvs_get_i32(ns, key, &n);
            if (err == ESP_OK)
                value = n;
            else if (err != ESP_ERR_NVS_NOT_FOUND)
                valid = false;
        };
        if (config.driver != Driver::board && config.driver != Driver::none) {
            setting("panId", config.panId);
            setting("tiltId", config.tiltId);
            setting("pwmPan", config.panPin);
            setting("pwmTilt", config.tiltPin);
            setting("offsetPan", config.panOffset);
            setting("offsetTilt", config.tiltOffset);
            setting("transmit", config.tx);
            setting("receive", config.rx);
            setting("port", config.port);
            setting("baudrate", config.baud);
            setting("timeoutMs", config.timeout);
        }
        nvs_close(ns);
    }
    if (!valid && configured != "board")
        config.driver = Driver::invalid;
    return config;
}
} // namespace stackchan::robot_io::servo
