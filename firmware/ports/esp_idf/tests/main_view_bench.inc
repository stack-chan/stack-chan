// Include only in the test build, at the start of the bench command handler.
if (command.x == 1) {
    auto sample = std::make_unique<expression::DrawerSnapshot>();
    auto& state = *sample;
    auto speech = std::make_unique<expression::BalloonLayout>();
    state.appBarVisible = state.avatarEnabled = true;
    state.batteryPercent = 75;
    state.hour = 12;
    state.minute = 34;
    state.count = 8;
    for (auto& b : state.buttons) {
        std::strcpy(b.label, "Settings");
        std::strcpy(b.icon, "settings");
    }
    auto empty = [](expression::Surface) {};
    for (int mode = 0; mode < 2; ++mode) {
        unsigned elapsed = 0, io = 0, crc = 0;
        state.opened = mode;
        state.drawerEdge = mode ? 160 : 321;
        const int w = mode ? 160 : 320, h = mode ? 240 : 44;
        const int step = pixels.size() / w;
        for (int i = 0; i <= 24; ++i) {
            state.scroll = i * 3;
            state.pressedBarButton = i % 2 ? expression::FaceBarButton::menu : expression::FaceBarButton::none;
            const auto start = esp_timer_get_time();
            mainView.layout(state, *speech, nullptr, false);
            lcd::Frame tx;
            for (int y = 0; y < h; y += step) {
                expression::Surface band{pixels.data(), w, std::min(step, h - y), w, 320 - w, y};
                if (mode)
                    mainView.paintPanel(band, state);
                else
                    mainView.paint(band, state, expression::DrawerUpdate::full, *speech, nullptr, {}, empty, empty, empty);
                if (!i)
                    crc = esp_rom_crc32_le(crc, reinterpret_cast<const uint8_t*>(band.pixels), w * band.height * 2);
                const auto a = esp_timer_get_time();
                tx.write(band);
                if (i) io += esp_timer_get_time() - a;
            }
            auto a = esp_timer_get_time();
            tx.finish();
            const auto end = esp_timer_get_time();
            if (i) {
                elapsed += end - start;
                io += end - a;
            }
            vTaskDelay(1);
        }
        ESP_LOGI("mvbench", "part=%d us=%u io=%u crc=%08x tree=%u stack=%u",
                 mode, elapsed, io, crc, unsigned(sizeof(mainView)), unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    }
    continue;
}
