// Test image only. Include inside renderTask's bench command branch.
if (command.x == 1) {
    auto ram = [] { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); };
    auto ps = [] { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM); };
    auto model = std::make_unique<expression::DrawerModel>();
    auto snapshot = std::make_unique<expression::DrawerSnapshot>();
    sc_mini_app_view screen{};
    if (!model->setMain(screen)) abort();
    widgets::Display display;
    const int before = ram(), beforePs = ps();
    sc_widget slider{};
    const auto start = esp_timer_get_time();
    for (int i = 0; i < 12; ++i) {
        sc_widget node{};
        node.session = screen.handle;
        node.kind = i % 3 == 0 ? SC_WIDGET_BUTTON : i % 3 == 1 ? SC_WIDGET_TEXT : SC_WIDGET_SLIDER;
        node.color = i % 3 == 2 ? 50 : 0xffff;
        node.bounds = {int16_t(i % 3 * 106), int16_t(i / 3 * 48), 104, 44};
        if (i % 3 == 1) std::strcpy(node.text, "Volume");
#ifdef SHAPOUI_ABI_VERSION
        node.component = sc_component(node.kind);
        sui_request request{SUI_VERSION, SUI_CREATE, 0, node};
        if (model->applyUI(request) != SC_OK) abort();
        node = request.node;
#else
        if (model->createWidget(node) != SC_OK) abort();
#endif
        slider = node;
    }
    const unsigned setup = esp_timer_get_time() - start;
    for (unsigned mode = 0; mode < 3; ++mode) {
        unsigned us = 0, io = 0, area = 0, crc = 0;
        for (unsigned i = 0; i <= 24; ++i) {
            const auto t = esp_timer_get_time();
            if (mode == 1) {
                slider.color = i % 2 ? 20 : 80;
#ifdef SHAPOUI_ABI_VERSION
                sui_request request{SUI_VERSION, SUI_SET, SUI_VALUE, slider};
                if (model->applyUI(request) != SC_OK) abort();
#else
                if (!model->setWidgetSlider(slider)) abort();
#endif
            }
            model->snapshot(*snapshot);
            lcd::Frame tx;
            auto flush = [&](expression::Surface band) {
                if (!i)
                    for (int y = 0; y < band.height; ++y)
                        crc = esp_rom_crc32_le(crc, reinterpret_cast<const uint8_t*>(band.pixels + y * band.stride), band.width * 2);
                if (i) area += band.width * band.height;
                const auto a = esp_timer_get_time();
                tx.write(band);
                if (i) io += esp_timer_get_time() - a;
            };
            if (!display.draw(*model, *snapshot, pixels.data(), sizeof(pixels), mode == 0, flush)) abort();
            const auto a = esp_timer_get_time();
            tx.finish();
            const auto b = esp_timer_get_time();
            if (i) {
                us += b - t;
                io += b - a;
            }
            vTaskDelay(1);
        }
        ESP_LOGI("suibench", "m=%u us=%u io=%u area=%u crc=%08x setup=%u ram=%d ps=%d tree=%u",
                 mode, us, io, area, crc, setup, before-int(ram()), beforePs-int(ps()), unsigned(sizeof(expression::WidgetComponents)));
    }
    ESP_LOGI("suibench", "done");
    continue;
}
