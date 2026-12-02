#include "../base_servo_settings.hpp"
#include "nvs_stub/nvs.h"
#include <cassert>
#include <cstring>
#include <string>

using namespace stackchan::robot_io;
using namespace stackchan::robot_io::servo;
namespace {
int openResult = ESP_OK, switchResult = ESP_ERR_NVS_NOT_FOUND, limitResult = ESP_ERR_NVS_NOT_FOUND;
uint8_t storedSwitch{};
std::string storedLimits;
int reads{}, closes{};
} // namespace
int nvs_open(const char* name, nvs_open_mode_t mode, nvs_handle_t* out) {
    assert(std::strcmp(name, "stackchan_cfg") == 0 && mode == NVS_READONLY);
    *out = 1;
    return openResult;
}
void nvs_close(nvs_handle_t handle) {
    assert(handle == 1);
    ++closes;
}
int nvs_get_u8(nvs_handle_t handle, const char* key, uint8_t* out) {
    assert(handle == 1 && std::strcmp(key, "srv_en") == 0);
    *out = storedSwitch;
    return switchResult;
}
int nvs_get_str(nvs_handle_t handle, const char* key, char* out, size_t* size) {
    assert(handle == 1 && std::strcmp(key, "srv_lim") == 0);
    ++reads;
    if (storedLimits.size() + 1 > *size)
        return ESP_FAIL;
    *size = storedLimits.size() + 1;
    std::memcpy(out, storedLimits.c_str(), *size);
    return limitResult;
}

int main() {
    for (const char* text :
         {"", "{}", "null", "[]", "{", R"({"yaw_zero":512}x)", R"({"yaw_zero":0.9,"pitch_min":"10"})",
          R"({"yaw_zero":1024,"pitch_zero":-1,"yaw_min":9999999999999})",
          R"({"yaw_zero":500,"yaw_zero":501})", R"({"yaw_zero":500,"yaw\u005fzero":501})"}) {
        const auto axes = parseBaseAxes(text);
        assert(!axes.yaw.calibrated && !axes.pitch.calibrated);
        assert(goalFor({}, 0, axes)->pitch == 636);
    }
    auto axes = parseBaseAxes(R"({"yaw\u005fzero":500,"yaw_min":-20,"pitch_max":25,"pitch_zero":610})");
    assert(goalFor({}, .2, axes)->yaw == 500);
    auto goal = goalFor({{-10, -10, 0}}, .2, axes);
    assert(goal && goal->yaw == 436 && goal->pitch == 690 && goal->timeMs == 200);
    goal = goalFor({{10, 10, 0}}, .2, axes);
    assert(goal && goal->yaw == 869 && goal->pitch == 636);
    assert(radiansFromRaw(610, axes.pitch) == radiansFromRaw(636, axes.pitch));
    assert(radiansFromRaw(770, axes.pitch) == radiansFromRaw(690, axes.pitch));
    assert(radiansFromRaw(436, axes.yaw) < 0);
    assert(measuredPose(500, 770, axes)->rotation.p == -250 / radiansToTenths);
    assert(!measuredPose(1024, 620, axes));
    assert(measuredPose(1023, 1023, axes));
    axes = parseBaseAxes(R"({"yaw_min":false,"pitch_max":10})");
    assert(!axes.yaw.calibrated && axes.pitch.calibrated && goalFor({{0, -10, 0}}, 0, axes)->pitch == 652);
    for (const char* text :
         {R"({"yaw_min":10,"yaw_max":-10})", R"({"pitch_zero":1023})", R"({"pitch_max":4})"}) {
        assert(!goalFor({}, 0, parseBaseAxes(text)));
    }
    for (const int center : {0, 1, 500, 1000, 1023}) {
        axes = parseBaseAxes("{\"yaw_zero\":" + std::to_string(center) + "}");
        for (int angle = -10; angle <= 10; ++angle) {
            goal = goalFor({{double(angle), 0, 0}}, 0, axes);
            assert(goal && goal->yaw >= 51 && goal->yaw <= 869);
        }
    }
    openResult = ESP_ERR_NVS_NOT_FOUND;
    assert(loadBaseSettings(true).enabled && !reads && !closes);
    openResult = ESP_OK;
    auto settings = loadBaseSettings(true);
    assert(settings.enabled && !settings.axes.yaw.calibrated && reads == 1 && closes == 1);
    switchResult = ESP_OK;
    for (uint8_t sw : {0, 2}) {
        storedSwitch = sw;
        assert(!loadBaseSettings(true).enabled && reads == 1);
    }
    storedSwitch = 1;
    limitResult = ESP_OK;
    storedLimits = R"({"yaw_zero":512})";
    assert(!loadBaseSettings(false).axes.yaw.calibrated && reads == 1);
    assert(loadBaseSettings(true).axes.yaw.center == 512 && reads == 2);
    storedLimits = R"({"pitch_max":4})";
    assert(!loadBaseSettings(true).enabled);
    storedLimits.assign(769, ' ');
    assert(!loadBaseSettings(true).axes.yaw.calibrated);
}
