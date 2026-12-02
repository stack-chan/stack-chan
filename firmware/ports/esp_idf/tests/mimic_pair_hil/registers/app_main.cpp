#include "neck_registers.hpp"
#include <board/board.hpp>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
extern "C" void app_main() {
    using namespace stackchan;
    auto board = board::Board::begin();
    if (!board || board->kind() != board::BoardKind::M5Base) {
        ESP_LOGE("neck-read", "wrong board");
        return;
    }
    const auto cfg = board->servo_bus_config();
    auto bus = scs_servo::ScsBus::create({cfg.uart, cfg.tx, cfg.rx, cfg.baud, 120, cfg.echo_cancel});
    if (!bus || !board->set_servo_power(true)) {
        ESP_LOGE("neck-read", "open failed");
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(1500) + 1);
    bool ok = true;
    for (uint8_t id : {1, 2}) {
        auto torque = neck_probe::read<1>(*bus, id, 40);
        if (!torque || (*torque)[0] != 0) {
            ESP_LOGE("neck-read", "id=%u torque off unconfirmed value=%d", id,
                     torque ? int((*torque)[0]) : -1);
            ok = false;
            break;
        }
    }
    for (int i = 0; ok && i < 3; ++i) {
        for (uint8_t id : {1, 2}) {
            auto v = neck_probe::sample(*bus, id);
            if (!v) {
                ESP_LOGE("neck-read", "id=%u error=%d", id, int(v.error()));
                ok = false;
                break;
            }
            ESP_LOGI("neck-read",
                     "sample=%d id=%u min=%u max=%u dead_pos=%u dead_neg=%u max_torque=%u position=%u "
                     "raw_load=%u decivolts=%u celsius=%u",
                     i, id, v->min, v->max, v->positiveDeadband, v->negativeDeadband, v->maxTorque,
                     v->position, v->rawLoad, v->decivolts, v->celsius);
        }
        if (ok && i < 2)
            vTaskDelay(pdMS_TO_TICKS(20) + 1);
    }
    const bool off = bool(board->set_servo_power(false));
    ESP_LOGI("neck-read", "done ok=%d rail_off=%d", ok, off);
}
