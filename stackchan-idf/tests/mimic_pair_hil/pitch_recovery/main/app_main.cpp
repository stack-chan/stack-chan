#include "diagnostic.hpp"
#include "esp_log.h"

extern "C" void app_main() {
    const auto result = recovery::once({false, false, false},
                                       [](recovery::Operation, int) { return false; });
    if (result == recovery::Result::Inhibited)
        ESP_LOGW("pitch-recovery", "INHIBITED: independent drive inhibit, stop and yaw isolation unverified");
}
