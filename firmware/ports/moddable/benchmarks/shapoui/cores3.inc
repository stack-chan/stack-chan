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
    for (int mode = 0; mode < 3; ++mode) {
        menu.opened = mode == 2;
        menu.drawerEdge = menu.opened ? drawerOpenX : drawerHiddenX;
        const int w = menu.opened ? 160 : 320, h = mode == 1 ? 44 : 240;
        for (int batch = 0; batch < 7; ++batch) {
            int sum = 0, peak = 0, slow = 0;
            auto start = esp_timer_get_time();
            for (int i = 0; i < 24; ++i) {
                auto t = esp_timer_get_time();
                mainView.layout(menu, balloonFrame, nullptr, false);
                lcd::Frame tx;
                for (int y = 0; y < h; y += 16) {
                    Surface s{pixels.data(), w, std::min(16,h-y), w, width-w, y};
                    std::fill_n(s.pixels, w*s.height, 0);
                    auto face = [&](Surface dst) {
                        drawFaceDesign(dst, FaceDesign::simple, Emotion{}, 1, 1, i&1 ? .8f : .1f, colors, {});
                    };
                    auto empty = [](Surface) {};
                    if (menu.opened) mainView.paintPanel(s, menu);
                    else mainView.paint(s, menu, DrawerUpdate::full, balloonFrame, nullptr, colors, face, empty, empty);
                    tx.write(s);
                }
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
    ESP_LOGI("bench","UIT cpp done");
}
