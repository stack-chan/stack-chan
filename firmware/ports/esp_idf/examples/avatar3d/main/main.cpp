#include "hal/usb_serial_jtag_ll.h"
#include "replay.hpp"
#include "stage.hpp"
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// One summary per active category per second. LCD completion is the
// return of the display API, not the physical panel scan.
struct Timing {
    int count = 0, read = 0, input = 0, draw = 0, lcd = 0, peak = 0;
    void add(int io, int gesture, int render, int send) {
        ++count;
        read += io;
        input += gesture;
        draw += render;
        lcd += send;
        peak = std::max(peak, gesture + render + send);
    }
    void report(const char* kind) {
        if (!count)
            return;
        printf("ui=%s n=%d touch_us=%d input_us=%d draw_us=%d lcd_us=%d read_to_push_us=%d "
               "read_to_return_us=%d peak_us=%d\n",
               kind, count, read / count, input / count, draw / count, lcd / count, (input + draw) / count,
               (input + draw + lcd) / count, peak);
        *this = {};
    }
};

extern "C" void app_main() {
    auto config = M5.config();
    config.internal_spk = false;
    config.internal_mic = false;
    M5.begin(config);
    auto& lcd = M5.Display;
    int w = lcd.width(), h = lcd.height();
    printf("Face3D LCD %d x %d\n", w, h);
#if CONFIG_IDF_TARGET_ESP32P4
    if (M5.getBoard() != m5::board_t::board_M5CoreP4X)
        return;
#else
    return;
#endif
    if (w != 480 || h != 480)
        return;
    auto buf = static_cast<uint16_t*>(heap_caps_malloc(w * h * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buf) {
        printf("PSRAM allocation failed\n");
        return;
    }
    face::Canvas canvas{buf, w, h};
    static face::Graphics3D gfx;
    auto arena = heap_caps_malloc(262144, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!arena) {
        printf("Arena failed\n");
        return;
    }
    gfx.init(w, h, arena, 262144);
    auto epoch = esp_timer_get_time(), window = epoch, lastYield = epoch;
    bool was3d = false;
    int frames = 0, render = 0, transfer = 0;
    ui::MenuState menu;
    ui::Display display;
    static hands::Stage stage;
    stage.tile.init();
    stage.cache = static_cast<uint16_t*>(
        heap_caps_malloc(sizeof(stage.tile.color), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!stage.cache) {
        printf("Hand cache allocation failed\n");
        return;
    }
    int64_t test = -1;
    int testMatch = 0, mode = -1;
    int64_t started = 0, handTime = 0, sendTime = 0, baseTime = 0;
    int samples = 0;
    Timing visible, scrolling;
    auto reportAt = epoch;
    lcd.setSwapBytes(true);
    // Local, opt-in replay. Never wait for console data; real touch cancels.
    // USB Serial/JTAG is in the default polled (no RX ring buffer) mode.
    int matched = 0, gestureMatch = 0;
    int64_t gestures = -1;
    int replayFrame = -1, cycleMatch = 0, cycleTick = -1;
    int64_t cycleEpoch = 0;
    constexpr char command[] = "!bench";
    int64_t replay = -1;
    for (;;) {
        auto begin = esp_timer_get_time();
        lgfx::touch_point_t points[2]{};
        int count = lcd.getTouch(points, 2);
        int oldScroll = menu.scroll;
        auto readAt = esp_timer_get_time();
        uint8_t c;
        if (usb_serial_jtag_ll_read_rxfifo(&c, 1) == 1) {
            constexpr char cycleCmd[] = "!cycle";
            cycleMatch = c == cycleCmd[cycleMatch] ? cycleMatch + 1 : 0;
            if (!cycleCmd[cycleMatch]) {
                cycleMatch = 0;
                if (!count && menu.capture == ui::Idle && replay < 0 && test < 0 && gestures < 0 &&
                    cycleTick < 0) {
                    menu = {};
                    stage.motion = {};
                    cycleTick = 0;
                    cycleEpoch = begin;
                    printf("cycle=start\n");
                }
            }
            constexpr char action[] = "!gest";
            gestureMatch = c == action[gestureMatch] ? gestureMatch + 1 : 0;
            if (!action[gestureMatch]) {
                gestureMatch = 0;
                if (!count && menu.capture == ui::Idle && replay < 0 && test < 0 && gestures < 0) {
                    gestures = begin;
                    menu = {};
                    replayFrame = -1;
                    printf("gestures=start\n");
                }
            }
            constexpr char trial[] = "!hands";
            testMatch = c == trial[testMatch] ? testMatch + 1 : 0;
            if (!trial[testMatch]) {
                testMatch = 0;
                if (!count && menu.capture == ui::Idle && replay < 0 && test < 0 && gestures < 0) {
                    test = begin;
                    menu = {};
                    printf("hands benchmark start\n");
                }
            }
            matched = c == command[matched] ? matched + 1 : 0;
            if (!command[matched]) {
                matched = 0;
                if (!count && menu.capture == ui::Idle && test < 0 && gestures < 0) {
                    replay = begin;
                    menu = {};
                    menu.show(ui::Drawer, 0);
                    printf("bench=start synthetic\n");
                }
            }
        }
        int x = points[0].x, y = points[0].y;
        if (replay >= 0 && (count || begin - replay >= 24000000)) {
            printf("bench=end synthetic\n");
            replay = -1;
            menu = {};
        }
        if (test >= 0 && count) {
            test = -1;
            mode = -1;
            printf("hands benchmark interrupted\n");
        }
        int segment = test < 0 ? -1 : int((begin - test) / 12000000);
        uint32_t ms = (begin - (test >= 0 ? test : replay >= 0 ? replay : epoch)) / 1000;
        int section = segment < 0 ? -1 : segment * 2 + (ms % 12000 >= 4000);
        if (section != mode) {
            if (mode >= 0 && samples) {
                printf("test hands=%d phase=%s frames=%d us=%lld fps=%.2f base_us=%lld hand_us=%lld "
                       "send_us=%lld\n",
                       mode / 2, mode % 2 ? "3d" : "front", samples, (long long)(begin - started),
                       samples * 1e6 / (begin - started), (long long)(baseTime / samples),
                       (long long)(handTime / samples), (long long)(sendTime / samples));
            }
            if (segment >= 3) {
                printf("hands benchmark done\n");
                test = -1;
                segment = section = -1;
                ms = (begin - epoch) / 1000;
            }
            mode = section;
            started = begin;
            samples = 0;
            baseTime = handTime = sendTime = 0;
        }
        int handCount = segment < 0 ? 2 : segment;
        if (replay >= 0 && ms >= 12000) {
            int phase = (ms - 12000) % 1600;
            count = 1;
            x = 340;
            y = 390 - std::min(phase, 1600 - phase) * 224 / 800;
        }
        if (gestures >= 0) {
            if (count || begin - gestures >= 20000000) {
                printf("gestures=%s\n", count ? "cancelled" : "done");
                menu = {};
                stage.motion = {};
                gestures = -1;
            } else {
                int tick = (begin - gestures) / 40000;
                if (tick / 25 != replayFrame) {
                    replayFrame = tick / 25;
                    printf("replay_step=%d gesture=%d\n", tick, int(menu.gesture));
                }
                gestureReplay(tick, count, x, y);
            }
        }
        if (cycleTick >= 0) {
            if (count || cycleTick >= cycleFrames - 1) {
                printf("cycle=%s stopped=%d\n", count ? "cancelled" : "done", !menu.cycling);
                cycleTick = -1;
            } else {
                cycleTick = std::min(cycleTick + 1, int((begin - cycleEpoch) / 40000));
                cycleReplay(cycleTick, count, x, y);
            }
        }
        auto priorGesture = menu.gesture;
        bool wasCycling = menu.cycling;
        bool grabbed = stage.motion.handle(menu, count, x, y);
        auto pose = menu.update(ms, grabbed ? 0 : count, x, y, points[1].x, points[1].y);
        if (menu.cycling != wasCycling || (menu.cycling && priorGesture != menu.gesture))
            printf("cycle_play=%d gesture=%d ms=%lu\n", menu.cycling, int(menu.gesture), (unsigned long)ms);
        stage.motion.update(menu, ms, handCount);
        bool is3d = menu.use3d(ms, pose);
        auto inputAt = esp_timer_get_time();
        canvas.renderer = is3d ? &gfx : nullptr;
        if (!menu.controls.manual)
            pose.y += 72 * std::max(0.f, pose.pitch);
        auto damage = display.render(canvas, pose, menu);
        int64_t drawn = esp_timer_get_time(), handsUs = 0;
        auto send = [&](face::Rect r, int x, int y, int width, uint16_t* data) {
            lcd.setClipRect(r.x, r.y, r.r - r.x, r.b - r.y);
            lcd.pushImage(x, y, width, width, data);
        };
        handsUs = stage.paint(damage, canvas, menu, send, esp_timer_get_time);
        lcd.clearClipRect();
        lcd.waitDisplay();
        auto end = esp_timer_get_time();
        drawn += handsUs;
        if (test >= 0) {
            ++samples;
            baseTime += drawn - begin - handsUs;
            handTime += handsUs;
            sendTime += end - drawn;
        }
        if (menu.panel != ui::Hidden) {
            auto& bucket = menu.scroll != oldScroll ? scrolling : visible;
            bucket.add(readAt - begin, inputAt - readAt, drawn - inputAt, end - drawn);
        }
        if (end - reportAt >= 1000000) {
            visible.report("visible");
            scrolling.report("scroll");
            reportAt = end;
        }
        if (is3d != was3d) {
            auto elapsed = begin - window;
            if (frames)
                printf("mode=%s frames=%d elapsed_us=%lld fps=%.2f draw_us=%d lcd_us=%d\n",
                       was3d ? "3d" : "front", frames, (long long)elapsed, frames * 1e6 / elapsed,
                       render / frames, transfer / frames);
            frames = render = transfer = 0;
            window = begin;
            was3d = is3d;
        }
        render += drawn - begin;
        transfer += end - drawn;
        frames++;
        // Let the idle task service the watchdog without pacing each frame.
        if (end - lastYield >= 500000) {
            vTaskDelay(1);
            lastYield = end;
        }
    }
}
