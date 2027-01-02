// Include once after balloonFrame in the ESP-IDF render task, for benchmark builds only.
{
    using namespace expression;
    vTaskDelay(pdMS_TO_TICKS(9000));
    Palette colors{0xffff, 0};
    if (!avatar.prepare({4,1,0,Emotion{},1,1,0,false,{},colors,true},{})) abort();
    for (int mode = 0; mode < 4; ++mode) {
        for (int batch = 0; batch < 7; ++batch) {
            int sum = 0, peak = 0, slow = 0;
            auto start = esp_timer_get_time();
            for (int i = 0; i < 24; ++i) {
                auto t = esp_timer_get_time();
                const float mouth = mode == 1 && (i & 1) ? .8f : .1f;
                const uint32_t ms = mode < 2 ? 480 : 480 + ((mode-2)*168+batch*24+i)*40;
                if (!avatar.prepare({mode==3 ? 0 : 4, mode==3 ? 2u : 1u, ms, Emotion{}, 1,1,
                                     mouth,true,{},colors,true},{})) abort();
                mainView.layout(menu, balloonFrame, nullptr, false);
                lcd::Frame tx;
                auto draw = [&](Surface s) {
                    auto empty = [](Surface) {};
                    mainView.paint(s, menu, DrawerUpdate::full, balloonFrame, nullptr, colors,
                                   [&](Surface dst) { avatar.draw(dst); }, empty, empty);
                };
#ifdef VIEWPORT_BASELINE
                for (int y = 0; y < height; y += rows) {
                    Surface s{pixels.data(), width, std::min(rows,height-y), width, 0, y};
                    draw(s);
                    auto area = updates[y/rows].changed(s, colors.secondary, false);
                    if (area.w)
                        tx.write({pixels.data()+area.y*width+area.x,area.w,area.h,width,area.x,y+area.y});
                }
#else
                damage.viewport(menu, colors, avatar.damage());
                damage.paint(pixels.data(), pixels.size(), draw, [&](Surface s) { tx.write(s); });
#endif
                tx.finish();
                int elapsed = esp_timer_get_time() - t;
                sum += elapsed;
                peak = std::max(peak, elapsed);
                slow += elapsed > 40000;
                vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(std::max(0,40000-elapsed)/1000)));
            }
            ESP_LOGI("bench","UIT vp-cpp mode=%d batch=%d us=%d peak=%d slow=%d elapsed=%d ram=%u ps=%u stack=%u",
                     mode,batch,sum,peak,slow,int(esp_timer_get_time()-start),
                     unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
                     unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
        }
    }
    updates.fill({});
    damage.valid = false;
    ESP_LOGI("bench","UIT vp-cpp done");
}
