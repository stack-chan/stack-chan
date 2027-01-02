// Include once after balloonFrame in the ESP-IDF render task, for benchmark builds only.
{
    using namespace expression;
    vTaskDelay(pdMS_TO_TICKS(9000));
    Palette colors{0xffff, 0};
    for (int mode = 0; mode < 4; ++mode) {
        const char* hand = mode == 2 ? "clap" : mode == 3 ? "thinking" : "";
        for (int batch = 0; batch < 7; ++batch) {
            int sum = 0, peak = 0, slow = 0;
            auto start = esp_timer_get_time();
            for (int i = 0; i < 24; ++i) {
                auto t = esp_timer_get_time();
                const float mouth = mode == 0 && (i & 1) ? .8f : .1f;
                const float eye = mode == 1 && (i & 1) ? .1f : 1.f;
                mainView.layout(menu, balloonFrame, nullptr, false);
                const uint32_t ms = (batch * 24 + i) * 40;
                lcd::Frame tx;
                auto draw = [&](Surface s) {
                    auto face = [&](Surface dst) {
#ifdef AVATAR_BASELINE
                        drawFaceDesign(dst, FaceDesign::simple, Emotion{}, eye, eye, mouth, colors, {});
                        drawHandAnimation(dst, hand, ms, colors);
#else
                        damage.draw(dst);
#endif
                    };
                    auto empty = [](Surface) {};
                    mainView.paint(s, menu, DrawerUpdate::full, balloonFrame, nullptr, colors, face, empty, empty);
                };
#ifdef AVATAR_BASELINE
                damage.update(menu, {eye, eye, mouth, {}, Emotion{}, colors}, mode < 2);
                if (mode >= 2) {
                    for (int y = 0; y < height; y += rows) {
                        pixels.fill(colors.secondary);
                        Surface s{pixels.data(), width, std::min(rows,height-y), width, 0, y};
                        draw(s);
                        auto area = updates[y/rows].changed(s, colors.secondary, false);
                        if (area.w)
                            tx.write({pixels.data()+area.y*width+area.x,area.w,area.h,width,area.x,y+area.y});
                    }
                } else
#else
                damage.update(menu, {eye, eye, mouth, {}, Emotion{}, colors}, true, hand, ms);
#endif
                damage.paint(pixels.data(), pixels.size(), draw, [&](Surface s) { tx.write(s); });
                tx.finish();
                int elapsed = esp_timer_get_time() - t;
                sum += elapsed;
                peak = std::max(peak, elapsed);
                slow += elapsed > 40000;
                vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(std::max(0,40000-elapsed)/1000)));
            }
            ESP_LOGI("bench","UIT parts-cpp mode=%d batch=%d us=%d peak=%d slow=%d elapsed=%d ram=%u ps=%u stack=%u",
                     mode,batch,sum,peak,slow,int(esp_timer_get_time()-start),
                     unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
                     unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
        }
    }
    updates.fill({});
    damage.valid = false;
    ESP_LOGI("bench","UIT parts-cpp done");
}
