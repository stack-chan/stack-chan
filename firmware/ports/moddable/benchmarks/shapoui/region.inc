// Include once after balloonFrame in the ESP-IDF render task, for benchmark builds only.
{
    using namespace expression;
    vTaskDelay(pdMS_TO_TICKS(9000));
    menu.count = 8;
    for (unsigned i = 0; i < menu.count; ++i) {
        strcpy(menu.buttons[i].label, "Settings");
        strcpy(menu.buttons[i].icon, "settings");
    }
    Palette colors{0xffff, 0};
    for (int mode = 0; mode < 6; ++mode) {
        const bool partial = mode >= 3;
        const int action = mode % 3;
        for (int batch = 0; batch < 7; ++batch) {
            int sum = 0, peak = 0, slow = 0;
            auto start = esp_timer_get_time();
            for (int i = 0; i < 24; ++i) {
                auto t = esp_timer_get_time();
                const float mouth = action == 0 && (i & 1) ? .8f : .1f;
                const float eye = action == 1 && (i & 1) ? .1f : 1.f;
                mainView.layout(menu, balloonFrame, nullptr, false);
                damage.update(menu, {eye, eye, mouth, {}, Emotion{}, colors}, partial);
                lcd::Frame tx;
                damage.paint(pixels.data(), pixels.size(), [&](Surface s) {
                    auto face = [&](Surface dst) {
                        drawFaceDesign(dst, FaceDesign::simple, Emotion{}, eye, eye, mouth, colors, {});
                    };
                    auto empty = [](Surface) {};
                    mainView.paint(s, menu, DrawerUpdate::full, balloonFrame, nullptr, colors, face, empty, empty);
                }, [&](Surface s) { tx.write(s); });
                tx.finish();
                int elapsed = esp_timer_get_time() - t;
                sum += elapsed;
                peak = std::max(peak, elapsed);
                slow += elapsed > 40000;
                vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(std::max(0,40000-elapsed)/1000)));
            }
            ESP_LOGI("bench","UIT cpp mode=%d batch=%d us=%d peak=%d slow=%d elapsed=%d ram=%u ps=%u stack=%u",
                     mode,batch,sum,peak,slow,int(esp_timer_get_time()-start),
                     unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
                     unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
        }
    }
    damage.valid = false;
    ESP_LOGI("bench","UIT cpp done");
}
