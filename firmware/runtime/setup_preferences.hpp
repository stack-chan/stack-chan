#pragma once
#include "preference_storage.hpp"
#include "stackchan/timezone.hpp"

namespace stackchan::preferences {
inline bool readOnly(std::string_view property, std::string_view driver) {
    return property == "driver.type" && driver != "preferences";
}

template <typename Read, typename Wifi>
bool effectiveValue(const Key& key, std::string_view driver, bool m5Base, Read read, Wifi wifi,
                    std::string& encoded) {
    const std::string_view prop = key.property;
    encoded.clear();
    if (prop == "wifi.ssid" || prop == "wifi.password") {
        std::string value;
        if (!wifi(prop == "wifi.password", value))
            return false;
        json::quote(encoded, value);
        return true;
    }
    if (!readOnly(prop, driver)) {
        const auto result = read(key, encoded);
        if (result != SC_UNAVAILABLE)
            return result == SC_OK;
    }
    if (prop == "driver.type")
        json::quote(encoded, driver == "board" || driver == "preferences" ? (m5Base ? "m5stackchan" : "none")
                                                                          : driver);
    else if (prop == "driver.offsetPan" || prop == "driver.offsetTilt")
        encoded = "0";
    else if (prop == "tts.type")
        json::quote(encoded, "stackchan-voice");
    else if (prop == "tts.voice")
        json::quote(encoded, "normal");
    else if (prop == "tts.speed")
        encoded = "100";
    else if (prop == "tts.volume") {
        constexpr unsigned coreS3DefaultPercent = 10;
        char value[5]{};
        encoded.assign(value, volume::format(coreS3DefaultPercent, value));
    } else if (prop == "time.timezone")
        json::quote(encoded, timezone::cities[timezone::tokyo].id);
    else if (prop == "ui.type")
        return read(Key{"renderer.type", false}, encoded) == SC_OK;
    else
        return false;
    return true;
}
} // namespace stackchan::preferences
