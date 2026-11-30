#include "base_servo_settings.hpp"
#include <nvs.h>

namespace stackchan::robot_io::servo {
BaseSettings loadBaseSettings(bool readAxes) {
    BaseSettings result;
    nvs_handle_t ns{};
    const auto opened = nvs_open("stackchan_cfg", NVS_READONLY, &ns);
    if (opened == ESP_ERR_NVS_NOT_FOUND)
        return result;
    if (opened != ESP_OK)
        return {false, {}};
    uint8_t enabled{};
    const auto status = nvs_get_u8(ns, "srv_en", &enabled);
    result.enabled = status == ESP_ERR_NVS_NOT_FOUND || (status == ESP_OK && enabled == 1);
    if (result.enabled && readAxes) {
        char text[769]{};
        size_t length = sizeof(text);
        if (nvs_get_str(ns, "srv_lim", text, &length) == ESP_OK && length > 1 && length <= sizeof(text))
            result.axes = parseBaseAxes({text, length - 1});
        result.enabled = result.axes.canMove();
    }
    nvs_close(ns);
    return result;
}
} // namespace stackchan::robot_io::servo
