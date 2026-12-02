#include "../../../runtime/gaze_tracking.hpp"
#include "../../../runtime/installed_mod.hpp"
#include "../../../runtime/stackchan_camera.hpp"
#include "../../../runtime/stackchan_inputs.hpp"
#include "../.upstream/main/battery.hpp"
#include "../target/mod_platform.hpp"
#include "../target/stackchan_preference_ble.hpp"
#include "../target/stackchan_units.hpp"
#include "../target/stackchan_usb_dock.hpp"
#include "stackchan/balloon_model.hpp"
#include "stackchan/chat_audioio_abi.h"
#include "stackchan/context.hpp"
#include "stackchan/cores3_audio.hpp"
#include "stackchan/drawer_model.hpp"
#include "stackchan/expression.hpp"
#include "stackchan/robot_io_board.hpp"
#include "stackchan/saccade.hpp"
#include "stackchan/timezone.hpp"
#include "stackchan_clock_zone.hpp"
#include "stackchan_drawer_view.hpp"
#include "stackchan_face_button.hpp"
#include "stackchan_task_badge.hpp"
#include "stackchan_timelines.hpp"
#include "stackchan_widgets.hpp"
#include <M5Unified.h>
#include <board/board.hpp>
#include <cmath>
#include <ctime>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <nvs.h>
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
#include "touch_console.hpp"
#include <esp_rom_crc.h>
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace stackchan;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
#include "wifi_fixture.hpp"
void stackchan_wifi_fixture(bool);
#endif
esp_err_t stackchan_start_network(std::atomic<NetworkState>&);

namespace {
ExpressionState scene;
std::atomic<NetworkState> network{NetworkState::connecting};

// A strip is small enough for internal RAM, independent of PSRAM or DMA availability.
constexpr int width = 320, height = 240, rows = 30;
alignas(16) std::array<uint16_t, width * rows> pixels;
struct InputEvent {
    uint32_t code, mainSession;
    uint32_t drawerRevision{};
};
QueueHandle_t inputs;
std::atomic<bool> modReady{false};
expression::DrawerModel drawer;
expression::BalloonModel balloon;

#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
QueueHandle_t testCoordinates;
void consoleTask(void*) {
    const int flags = fcntl(STDIN_FILENO, F_GETFL);
    if (flags < 0 || fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK) < 0) {
        vTaskDelete(nullptr);
        return;
    }
    TouchConsoleParser parser;
    TouchCommand command;
    char bytes[64];
    for (;;) {
        const auto n = stackchan::usb::readTouchConsole(bytes, sizeof(bytes));
        for (int i = 0; i < n; ++i)
            if (parser.feed(bytes[i], command) && (modReady.load() || command.phase == TouchCommand::proof ||
                                                   command.phase == TouchCommand::watch))
                xQueueSend(testCoordinates, &command, portMAX_DELAY);
        if (n <= 0) vTaskDelay(pdMS_TO_TICKS(20));
    }
}

struct DrawerScrollTrace {
    struct Update {
        uint32_t presentedUs, readUs, applyUs, renderUs, lcdUs;
        bool fullFrame;
    };
    struct Sample {
        int64_t read, time, applied;
    } pending{};
    std::array<Update, 128> updates;
    unsigned mode{}, count{}, dropped{}, frames{}, playbackFrames{};
    unsigned coalesced{};
    uint32_t gapUs{}, leastHeap{}, leastLargest{}, playbackUnderruns{}, playbackGapUs{};
    int64_t started{}, lastFrame{};

    void start(unsigned nextMode) {
        mode = nextMode;
        pending = {};
        coalesced = 0;
        count = dropped = frames = playbackFrames = gapUs = playbackUnderruns = playbackGapUs = 0;
        leastHeap = leastLargest = UINT32_MAX;
        started = esp_timer_get_time();
        lastFrame = 0;
    }
    void apply(int64_t read, int64_t sample) {
        coalesced += pending.applied != 0;
        pending = {read, sample, esp_timer_get_time()};
    }
    void present(int64_t render, int64_t lcd, bool full) {
        const auto sample = pending;
        pending = {};
        if (count == updates.size()) {
            ++dropped;
            return;
        }
        updates[count++] = {uint32_t(lcd - started),
                            uint32_t(sample.time - sample.read),
                            uint32_t(sample.applied - sample.time),
                            uint32_t(render - sample.applied),
                            uint32_t(lcd - render),
                            full};
    }
    void frame(const voice::PlaybackStats& playback) {
        if (!mode)
            return;
        const auto now = esp_timer_get_time();
        if (lastFrame)
            gapUs = std::max(gapUs, uint32_t(now - lastFrame));
        lastFrame = now;
        ++frames;
        if (playback.active) {
            ++playbackFrames;
            playbackUnderruns = std::max(playbackUnderruns, playback.underruns);
            playbackGapUs = std::max(playbackGapUs, playback.longestGapUs);
        }
        constexpr auto caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
        leastHeap = std::min(leastHeap, uint32_t(heap_caps_get_free_size(caps)));
        leastLargest = std::min(leastLargest, uint32_t(heap_caps_get_largest_free_block(caps)));
    }
    void report() const {
        if (!mode)
            return;
        for (unsigned i = 0; i < count; ++i) {
            const auto& u = updates[i];
            ESP_LOGI("ui-scroll", "t_us=%u read_us=%u apply_us=%u render_us=%u lcd_us=%u full=%d",
                     unsigned(u.presentedUs), unsigned(u.readUs), unsigned(u.applyUs), unsigned(u.renderUs),
                     unsigned(u.lcdUs), int(u.fullFrame));
        }
        ESP_LOGI("ui-scroll",
                 "mode=%u updates=%u dropped=%u coalesced=%u span_us=%lld frames=%u max_frame_gap_us=%u "
                 "playback_frames=%u playback_underruns=%u max_playback_gap_us=%u "
                 "least_internal=%u least_largest=%u",
                 mode, count, dropped, coalesced, lastFrame - started, frames, unsigned(gapUs),
                 playbackFrames, unsigned(playbackUnderruns), unsigned(playbackGapUs), unsigned(leastHeap),
                 unsigned(leastLargest));
    }
};
#endif

class BlinkMotion {
    uint32_t phaseStart_{};
    uint32_t duration_ = 400 + esp_random() % 4601;
    bool blinking_{};
public:
    float sample(uint32_t ms) {
        if (ms - phaseStart_ >= duration_) {
            blinking_ = !blinking_;
            phaseStart_ = ms;
            duration_ = blinking_ ? 200 + esp_random() % 201 : 400 + esp_random() % 4601;
        }
        if (!blinking_) return 1.f;
        const float phase = float(ms - phaseStart_) / duration_;
        const float reopen = (phase - .25f) / .75f;
        return .2f + .8f * (phase < .25f ? 1.f - phase * 4.f : reopen * reopen);
    }
};

#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
struct PlaybackRenderTrace {
    unsigned frames{}, breathChanges{}, blinkFrames{}, mouthChanges{}, handFrames{};
    int64_t firstUs{}, lastUs{}, maxGapUs{};
    int lastOffset{}, lastMouth{};
    void presented(bool playing, int offset, float eyelid, float mouth, bool hand) {
        if (playing) {
            const auto now = esp_timer_get_time();
            if (!frames) firstUs = now;
            else maxGapUs = std::max(maxGapUs, now - lastUs);
            lastUs = now;
            const int mouthPixels = std::lround(mouth * 50);
            breathChanges += frames && offset != lastOffset;
            blinkFrames += eyelid < .9f;
            mouthChanges += frames && mouthPixels != lastMouth;
            handFrames += hand;
            lastOffset = offset;
            lastMouth = mouthPixels;
            ++frames;
        } else if (frames) {
            ESP_LOGI("voice-render", "overlap frames=%u span_us=%lld max_gap_us=%lld breath_changes=%u blink_frames=%u mouth_changes=%u hand_frames=%u",
                frames, lastUs - firstUs, maxGapUs, breathChanges, blinkFrames, mouthChanges, handFrames);
            *this = {};
        }
    }
};
#endif

void inputTask(void* data) {
    auto& devices = *static_cast<input::Port*>(data);
    auto wake = xTaskGetTickCount();
    for (;;) {
        if (modReady.load() && devices.poll(uint32_t(esp_timer_get_time() / 1000))) {
            const InputEvent event{SC_INPUT_CHANGED, 0};
            if (xQueueSend(inputs, &event, 0) != pdTRUE) devices.retryWake();
        }
        if (!xTaskDelayUntil(&wake, pdMS_TO_TICKS(10))) wake = xTaskGetTickCount();
    }
}

void renderTask(void* data) {
    // The MOD's initial screen and the USB recovery message are both prepared during boot.
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    auto& board = *static_cast<board::Board*>(data);
    auto& display = board.display();
    app::BatteryMonitor battery;
    const bool hasBattery = [&] {
        std::lock_guard lock(camera::boardBus());
        return board.has_battery() && battery.begin();
    }();
    const bool hasAxp = M5.Power.getType() == m5::Power_Class::pmic_axp2101;
    int batteryPercent = -1;
    int64_t nextBatteryMs = 0, nextClockMs = 0;
    display.setSwapBytes(true);
    auto wake = xTaskGetTickCount();
    bool pressed = false, waitForRelease = true;
    int lastX = 0, lastY = 0;
    bool drawerPressed = false;
    bool outsideDrawerContact = false;
    bool drawerFrame = false;
    bool drawerSplit = false;
    constexpr int panelX = expression::drawerOpenX, panelWidth = width - panelX;
    constexpr auto frameMs = 40;
    constexpr auto frameTicks = pdMS_TO_TICKS(frameMs);
    constexpr auto drawerTicks = pdMS_TO_TICKS(20);
    int64_t nextFrameUs = 0;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    std::time_t testUtc = 0;
    bool testPressed = false, releaseTap = false;
    bool deferTap = false;
    InputEvent deferredTap{};
    int testX = 0, testY = 0;
    int watchX = -1, watchY = -1, lastPixel = -1;
    int edgeMode = 2, edgeY = 0;
    static std::array<uint16_t, width> edgeRow{};
    auto captureEdge = [&](expression::Surface band) {
        if (edgeMode == 2 || edgeY < band.originY || edgeY >= band.originY + band.height)
            return;
        const auto* row = band.pixels + (edgeY - band.originY) * band.stride;
        std::copy_n(row, band.width, edgeRow.begin() + band.originX);
    };
    uint16_t watchedPixel{};
    int lastScreen = -1, lastAppCount = -1, lastHandle = -1;
    bool lastAppBar = false, lastDrawer = false;
    std::array<char, 41> lastTitle{};
    static DrawerScrollTrace drawerTrace{};
#endif
    std::array<int32_t, (height + rows - 1) / rows> solidBands;
    solidBands.fill(-1);
    static expression::DrawerSnapshot menu;
    widgets::Display widgetDisplay;
    widgets::DrawerView drawerView;
    auto pushDrawer = [&](widgets::DrawerView::DirtyRows dirty) {
        for (int y = dirty.first; y < dirty.end; y += rows) {
            const int stripHeight = std::min(rows, dirty.end - y);
            drawerView.compose({pixels.data(), panelWidth, stripHeight, panelWidth, panelX, y}, menu);
            display.pushImage(panelX, y, panelWidth, stripHeight, pixels.data());
        }
    };
    auto sleepUntilSample = [&](TickType_t sampledAt) {
        const auto now = xTaskGetTickCount();
        auto delay = int32_t(wake - now);
        if ((!pressed || drawerPressed) && drawerView.current(drawer)
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            && drawerTrace.mode != 2
#endif
        )
            delay = std::min(delay, int32_t(sampledAt + drawerTicks - now));
        vTaskDelay(std::max<int32_t>(1, delay));
    };
    widgets::FaceButtonDisplay faceButtonDisplay;
    usb::TaskBadge taskBadge;
    usb::StatusBadge statusBadge;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    std::array<uint32_t, 4> taskBadgeCrcs{};
    std::array<std::array<uint32_t, 4>, 6> statusCrcs{};
    uint32_t approvalProofSession{}, firstApprovalCrc{};
    uint32_t lastCaptionCrc{};
    unsigned dockMouthSteps{};
#endif
    animation::Renderer timelineRenderer;
    BlinkMotion blink;
    expression::Saccade saccade(esp_random(), ExpressionState::nowMs());
    static expression::BalloonLayout balloonFrame;
    auto releaseCaption = [](expression::BalloonLayout* p) {
        std::destroy_at(p);
        heap_caps_free(p);
    };
    std::unique_ptr<expression::BalloonLayout, decltype(releaseCaption)> captionFrame(nullptr, releaseCaption);
    uint64_t captionRevision{};
    uint64_t balloonRevision = 0;
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
    PlaybackRenderTrace trace;
#endif
    for (;;) {
        std::unique_lock bus(camera::boardBus());
        const auto startTick = xTaskGetTickCount();
        const bool fullFrame = int32_t(startTick - wake) >= 0;
        int x = lastX, y = lastY;
        const auto nowUs = esp_timer_get_time();
        const int64_t nowMs = nowUs / 1000;
        if (fullFrame) {
            wake = startTick + frameTicks;
            nextFrameUs = nowUs + frameMs * 1000;
            timelineRenderer.tick(drawer, uint32_t(nowMs));
            drawer.tick(nowMs);
        }
        if (fullFrame && nowMs >= nextClockMs) {
            if ((hasAxp || hasBattery) && nowMs >= nextBatteryMs) {
                if (hasAxp) {
                    batteryPercent = M5.Power.Axp2101.getBatState() ? M5.Power.Axp2101.getBatteryLevel() : -1;
                } else {
                    const auto reading = battery.read();
                    batteryPercent = reading && std::isfinite(reading->voltage) && reading->voltage > 0
                        ? app::battery_percent_from_voltage(reading->voltage) : -1;
                }
                nextBatteryMs = nowMs + 60000;
            }
            auto now = std::time(nullptr);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (testUtc)
                now = testUtc;
#endif
            const auto local = stackchan::timezone::clock(now, stackchan_clock_offset());
            drawer.setStatus(local.hour, local.minute, batteryPercent);
            nextClockMs = nowMs + 1000;
        }
        const auto sampledAt = xTaskGetTickCount();
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        const auto readUs = drawerTrace.mode ? esp_timer_get_time() : 0;
#endif
        bool down = display.getTouch(&x, &y) != 0;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        const auto sampleUs = readUs ? esp_timer_get_time() : 0;
        int traceCommand = -1;
        bool proofRequested = false, refreshEdge = false;
        bool panelRequested = false;
        unsigned panelPixels = 0;
        uint32_t proofCrc = 0;
        uint32_t overlayCrc = 0, overlayPixels = 0;
        if (!down && fullFrame && testCoordinates) {
            TouchCommand command;
            if (releaseTap) {
                testPressed = releaseTap = false;
            } else if (xQueueReceive(testCoordinates, &command, 0) == pdTRUE) {
                if (command.phase == TouchCommand::proof) {
                    proofRequested = true;
                } else if (command.phase == TouchCommand::scrollTrace) {
                    traceCommand = command.x;
                } else if (command.phase == TouchCommand::panel) {
                    panelRequested = true;
                } else if (command.phase == TouchCommand::wifiFixture) {
                    stackchan_wifi_fixture(command.x != 0);
                    int visible = -1;
                    bool password = false, named = false, offlineChoice = false, list = false;
                    for (unsigned i = 0; const auto* node = widgetDisplay.presentedNode(i); ++i) {
                        password |= node->kind == SC_WIDGET_PASSWORD;
                        list |= node->kind == SC_WIDGET_SCROLL_REGION;
                        offlineChoice |= node->kind == SC_WIDGET_ACTION_BUTTON && node->color == 0xeb0c &&
                                         !std::strcmp(node->text, "play");
                        if (!std::strcmp(node->text, stackchan::wifi::fixtureName)) {
                            named |= sc_widget_is_label(node->kind);
                            if (node->kind == SC_WIDGET_LEVEL_ROW && node->color && node->parent) {
                                const auto* region = widgetDisplay.presentedNode(node->parent - 1);
                                if (region && region->kind == SC_WIDGET_SCROLL_REGION) {
                                    const int top = std::max(0, int(node->bounds.y));
                                    const int bottom = std::min(int(region->bounds.height),
                                                                int(node->bounds.y) + node->bounds.height);
                                    if (top < bottom)
                                        visible = region->bounds.y + (top + bottom) / 2;
                                }
                            }
                        }
                    }
                    ESP_LOGI("ui-wifi-fixture", "visible=%d password=%d list=%d offline=%d", visible,
                             int(password && named), int(list), int(offlineChoice));
                } else if (command.phase == TouchCommand::zone) {
                    if (command.x) {
                        testUtc = command.x == 1 ? 1704139200 : 0;
                        nextClockMs = 0;
                    }
                    const char* rows[]{"-", "-", "-", "-"};
                    int count = 0, marked = -1, firstTop = 0;
                    for (unsigned i = 0; count < 4; ++i) {
                        const auto* node = widgetDisplay.presentedNode(i);
                        if (!node)
                            break;
                        if (!sc_widget_is_label(node->kind) || !node->parent)
                            continue;
                        const char* offset = std::strstr(node->text, "UTC");
                        if (!offset)
                            continue;
                        const auto* row = widgetDisplay.presentedNode(node->parent - 1);
                        if (!row || row->kind != SC_WIDGET_ROW_BUTTON)
                            continue;
                        if (count == 0)
                            firstTop = row->bounds.y;
                        if (row->color == 0x31a7)
                            marked = count;
                        rows[count++] = offset;
                    }
                    drawer.snapshot(menu);
                    ESP_LOGI("ui-zone", "utc=%lld offset=%d clock=%d,%d rows=%s,%s,%s,%s mark=%d top=%d",
                             (long long)(testUtc ? testUtc : std::time(nullptr)), stackchan_clock_offset(),
                             menu.hour, menu.minute, rows[0], rows[1], rows[2], rows[3], marked, firstTop);
                } else if (command.phase == TouchCommand::edge) {
                    edgeMode = command.x;
                    edgeY = command.y;
                    refreshEdge = edgeMode != 2;
                } else if (command.phase == TouchCommand::again) {
                    if (deferredTap.mainSession && xQueueSend(inputs, &deferredTap, 0) == pdTRUE) {
                        ESP_LOGI("ui-replay", "queued session=%lu", (unsigned long)deferredTap.mainSession);
                        deferredTap = {};
                    }
                } else if (command.phase == TouchCommand::watch) {
                    watchX = command.x;
                    watchY = command.y;
                    lastPixel = -1;
                } else {
                    testX = command.x;
                    testY = command.y;
                    if (command.phase == TouchCommand::tap || command.phase == TouchCommand::down ||
                        command.phase == TouchCommand::defer) {
                        testPressed = true;
                        releaseTap = command.phase != TouchCommand::down;
                        deferTap = command.phase == TouchCommand::defer;
                    } else if (command.phase == TouchCommand::up) {
                        if (testPressed) { lastX = testX; lastY = testY; }
                        testPressed = false;
                    }
                }
            }
        }
        if (!down && testPressed) {
            down = true;
            x = testX;
            y = testY;
        }
#endif
        if (!modReady.load())
            waitForRelease = down;
        if (!down)
            waitForRelease = false;
        if (waitForRelease)
            down = false;
        if (!down)
            outsideDrawerContact = false;
        const bool drawerPointer =
            drawerPressed || (down && !pressed && !outsideDrawerContact && drawerView.accepts(menu, x, y) &&
                              drawerView.current(drawer));
        if (!fullFrame && down && !drawerPointer)
            outsideDrawerContact = true;
        if (drawerPointer) {
            if (down) {
                lastX = x;
                lastY = y;
            }
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            const int before = sampleUs ? drawerView.scroll() : 0;
#endif
            const auto hit = drawerView.pointer(drawer, down, lastX, lastY);
            const auto code = hit.event ? hit.event : hit.actionId ? SC_DRAWER_ACTION_BASE + hit.actionId : 0;
            const InputEvent input{code, hit.mainSession, hit.drawerRevision};
            if (code && xQueueSend(inputs, &input, 0) != pdTRUE)
                ESP_LOGW("stackchan", "UI event queue full");
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (sampleUs && drawerView.scroll() != before && drawerView.current(drawer))
                drawerTrace.apply(readUs, sampleUs);
            if (!down)
                ESP_LOGI("ui-touch", "release x=%d y=%d event=%lu", lastX, lastY, (unsigned long)code);
#endif
            drawerPressed = pressed = down;
        }
        if (!fullFrame) {
            // 40MHz SPIで右半分の画素を送るだけで約15msかかる。次の顔フレームまでの余裕を確保する
            const bool timeToDraw = nextFrameUs - esp_timer_get_time() >= 18000;
            const auto dirty = drawerPointer && drawerSplit && timeToDraw && drawerView.current(drawer)
                                   ? drawerView.refresh(menu)
                                   : widgets::DrawerView::DirtyRows{};
            if (dirty) {
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
                const auto renderUs = drawerTrace.pending.applied ? esp_timer_get_time() : 0;
#endif
                display.startWrite();
                pushDrawer(dirty);
                display.endWrite();
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
                if (renderUs) {
                    display.waitDMA();
                    drawerTrace.present(renderUs, esp_timer_get_time(), false);
                }
#endif
            }
            bus.unlock();
            sleepUntilSample(sampledAt);
            continue;
        }
        uint16_t keyConfirm = 0;
        if (!drawerPointer && down) {
            lastX = x;
            lastY = y;
            if (pressed) {
                drawer.touchMove(x, y);
                const int delta = widgetDisplay.moveScroll(x, y - widgetDisplay.originY());
                if (delta) {
                    InputEvent input{widgetDisplay.scrollEvent(delta), widgetDisplay.session()};
                    if (xQueueSend(inputs, &input, 0) != pdTRUE)
                        ESP_LOGW("stackchan", "UI event queue full");
                }
            } else {
                widgetDisplay.beginScroll(x, y - widgetDisplay.originY());
                const auto hit = drawer.touchBegin(x, y, !drawerFrame);
                InputEvent input{hit.event,hit.mainSession};
                if (hit.event && xQueueSend(inputs, &input, 0) != pdTRUE)
                    ESP_LOGW("stackchan", "UI event queue full");
            }
            if (widgetDisplay.session()) {
                auto phase = pressed ? widgets::Display::Drag::move : widgets::Display::Drag::begin;
                uint32_t session = widgetDisplay.session();
                const bool enabled = drawer.trackingMain(session);
                widgetDisplay.buttonPointer(phase, x, y - widgetDisplay.originY(), enabled);
                widgetDisplay.keyboardPointer(true, x, y - widgetDisplay.originY(), enabled, keyConfirm);
                auto slide = widgetDisplay.slide(phase, x, y - widgetDisplay.originY(), enabled);
                InputEvent input{slide, session};
                if (slide && xQueueSend(inputs, &input, 0) != pdTRUE)
                    ESP_LOGW("stackchan", "UI event queue full");
            }
        } else if (!drawerPointer && pressed) {
            const bool scrolled = widgetDisplay.endScroll();
            uint32_t slideSession = widgetDisplay.session();
            const auto releasedButton = widgetDisplay.buttonPointer(widgets::Display::Drag::end, lastX,
                                                                    lastY - widgetDisplay.originY(),
                                                                    drawer.trackingMain(slideSession));
            auto slide = slideSession ? widgetDisplay.slide(widgets::Display::Drag::end, lastX,
                                                            lastY - widgetDisplay.originY(),
                                                            drawer.trackingMain(slideSession))
                                      : 0;
            bool keyTouch = widgetDisplay.keyboardPointer(false, lastX, lastY - widgetDisplay.originY(),
                                                          drawer.trackingMain(slideSession), keyConfirm);
            auto touch = drawer.touchEnd(lastX,lastY);
            if (keyTouch) {
                touch.consumed = true;
                touch.event = keyConfirm ? SC_WIDGET_TAP_BASE + keyConfirm : 0;
                touch.mainSession = slideSession;
            }
            if (slide) {
                touch.event = slide;
                touch.mainSession = slideSession;
            }
            uint32_t event = 0;
            if (touch.event || touch.actionId || !touch.consumed) {
                event = touch.event
                            ? touch.event
                            : (touch.actionId ? SC_DRAWER_ACTION_BASE + touch.actionId : SC_TOUCH_ENDED);
                if (widgetDisplay.session() && touch.mainSession == widgetDisplay.session() &&
                    event >= SC_MAIN_TOUCH_BASE && event < SC_MAIN_TOUCH_BASE + (320u << 8)) {
                    event = !scrolled && releasedButton ? SC_WIDGET_TAP_BASE + releasedButton : 0;
                }
                if (widgetDisplay.deferPasswordSubmit(touch.mainSession, event))
                    event = 0;
                InputEvent input{event,touch.mainSession};
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
                if (deferTap && event && input.mainSession) {
                    deferredTap = input;
                    ESP_LOGI("ui-replay", "held session=%lu", (unsigned long)input.mainSession);
                } else
#endif
                    if (event && xQueueSend(inputs, &input, 0) != pdTRUE)
                    ESP_LOGW("stackchan", "UI event queue full");
            }
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (!keyTouch)
                ESP_LOGI("ui-touch", "release x=%d y=%d event=%lu", lastX, lastY, (unsigned long)event);
#endif
        }
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (!down)
            deferTap = false;
#endif
        pressed = down;
        auto frame = scene.snapshot();
        drawer.snapshot(menu);
        faceButtonDisplay.update(menu);
        balloon.snapshot(balloonRevision, balloonFrame);
        const bool captionVisible = usb::captionVisible();
        if (captionVisible) {
            if (!captionFrame) {
                void* memory = heap_caps_malloc(sizeof(expression::BalloonLayout), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (memory)
                    captionFrame.reset(new (memory) expression::BalloonLayout);
            }
            if (captionFrame)
                usb::snapshotCaption(captionRevision, *captionFrame);
        } else if (captionFrame) {
            captionFrame.reset();
            captionRevision = 0;
        }
        auto ms = ExpressionState::nowMs();
        taskBadge.update(usb::taskRunning(), ms);
        const auto mediaStatus = usb::displayStatus();
        statusBadge.update(mediaStatus, ms);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        uint32_t taskBadgeCrc{};
        uint32_t statusCrc{};
        uint32_t captionCrc{}, captionPixels{};
        const int badgeFrame = taskBadge.frame(ms);
#endif
        const auto playback = voice::coreS3Audio().playbackStats();
        const bool animateEyes = frame.faceMotionEnabled && !frame.customMotion && frame.design != expression::FaceDesign::relaxed;
        const float eyelid = animateEyes ? blink.sample(ms) : 1.f;
        const int dockMouth = usb::playbackMouthStep();
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (dockMouth >= 0)
            dockMouthSteps |= 1u << dockMouth;
#endif
        const float mouth = dockMouth >= 0 ? dockMouth * 0.1f : std::max(frame.mouth, playback.active && menu.chatState != SC_CHAT_UI_LISTENING ?
            std::min(1.f, playback.outputLevelQ15 / 4096.f) : 0.f);
        expression::FaceMotion motion{frame.leftGaze, frame.rightGaze};
        if (animateEyes) {
            const auto drift = saccade.sample(ms);
            motion.left.x += drift.x; motion.left.y += drift.y;
            motion.right.x += drift.x; motion.right.y += drift.y;
        }
        if (frame.faceMotionEnabled && frame.customMotion) motion.breathOffset = std::lround(6.f * frame.customBreath);
        else if (frame.faceMotionEnabled && frame.design != expression::FaceDesign::jitome)
            motion.breathOffset = std::lround(6.f * std::sin(float(ms % 6000) * (6.2831853f / 6000.f)));
        expression::Palette avatarPalette{frame.primary,frame.secondary};
        const bool customReady = frame.avatar && frame.avatar->prepare(frame.emotion, frame.leftEye*eyelid,
            frame.rightEye*eyelid, mouth, avatarPalette, motion, ms-frame.avatarStart);
        const bool keepFallback = pressed && !drawerPointer && !drawerFrame && menu.opened;
        drawerFrame = !keepFallback && drawerView.update(menu);
        const bool split = drawerFrame && menu.opened && menu.drawerEdge == panelX;
        const auto panelDirty =
            drawerSplit ? drawerView.dirtyRows() : widgets::DrawerView::DirtyRows{0, height};
        if (drawerSplit != split)
            solidBands.fill(-1);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (!split || !drawerView.current(drawer))
            drawerTrace.pending = {};
        const auto renderUs = drawerTrace.pending.applied && panelDirty ? esp_timer_get_time() : 0;
#endif
        display.startWrite();
        if (split)
            display.setClipRect(0, 0, panelX, height);
        auto composeDrawer = [&](expression::Surface band) {
#if !CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (split)
                return;
#endif
            if (drawerFrame)
                drawerView.compose(band, menu);
            else
                expression::drawDrawerOverlay(band, menu);
        };
        bool widgetFrame = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        const bool captureApproval = !approvalProofSession &&
            usb::isApprovalFrame(menu.mainSession, menu.widgetRevision);
        uint32_t approvalCrc{}, approvalPixels{};
#endif
        if ((menu.mainSession && menu.widgetRevision) || menu.screen == expression::ScreenKind::launcher) {
            bool force = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            force = captureApproval || refreshEdge || proofRequested || (lastPixel < 0 && watchY >= (menu.fullScreen ? 0 : 44));
#endif
            auto flushWidgets = [&](expression::Surface band) {
                composeDrawer(band);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
                captureEdge(band);
                if (captureApproval && band.originX == 0 && band.width == width &&
                    approvalPixels == static_cast<uint32_t>(width * band.originY)) {
                    approvalCrc = esp_rom_crc32_le(approvalCrc, reinterpret_cast<const uint8_t*>(band.pixels),
                                                   band.height * width * sizeof(uint16_t));
                    approvalPixels += band.height * width;
                }
                if (proofRequested)
                    proofCrc = esp_rom_crc32_le(proofCrc, reinterpret_cast<const uint8_t*>(band.pixels),
                                                band.width * band.height * 2);
                if (watchX >= band.originX && watchX < band.originX + band.width && watchY >= band.originY &&
                    watchY < band.originY + band.height)
                    watchedPixel = band.pixels[(watchY - band.originY) * band.stride + watchX - band.originX];
#endif
                display.pushImage(band.originX, band.originY, band.width, band.height, band.pixels);
            };
            widgetFrame =
                widgetDisplay.draw(drawer, menu, pixels.data(), sizeof(pixels), force, flushWidgets);
        } else if (widgetDisplay.active())
            widgetDisplay.reset();
        if (widgetFrame)
            solidBands.fill(-1);
        const int endY = widgetFrame ? widgetDisplay.originY() : height;
        for (int y = 0; y < endY; y += rows) {
            const int stripHeight = std::min(rows, endY - y);
            pixels.fill(frame.secondary);
            expression::Surface surface{pixels.data(), width, stripHeight, width, 0, y};
            expression::Palette palette{frame.primary,frame.secondary};
            if (customReady) frame.avatar->draw(surface);
            else expression::drawFaceDesign(surface, frame.design, frame.emotion, frame.leftEye * eyelid, frame.rightEye * eyelid,
                                 mouth, palette, motion);
            expression::drawHandAnimation(surface,frame.hand.key(),ms-frame.hand.startMs,palette);
            expression::drawHandPose(surface, frame.trackedHands, palette);
            expression::drawHandProp(surface,frame.prop.key(),ms-frame.prop.startMs,palette);
            expression::drawEmoticon(surface, frame.effect.key(), ms - frame.effect.startMs, frame.primary,
                                     frame.effectBounds);
            if (menu.screen == expression::ScreenKind::face)
                expression::drawBalloon(surface, balloonFrame, palette);
            if (menu.screen == expression::ScreenKind::face && captionFrame)
                expression::drawBalloon(surface, *captionFrame, palette);
            faceButtonDisplay.compose(surface, menu.faceButton);
            taskBadge.draw(surface, ms);
            statusBadge.draw(surface, ms);
            expression::drawDrawerBase(surface, menu);
            composeDrawer(surface);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (badgeFrame >= 0)
                for (int row = std::max(y, 8); row < std::min(y + stripHeight, 36); ++row)
                    taskBadgeCrc = esp_rom_crc32_le(taskBadgeCrc,
                        reinterpret_cast<const uint8_t*>(pixels.data() + (row - y) * width + 252), 28 * 2);
            captureEdge(surface);
            if (mediaStatus != usb::MediaStatus::idle && menu.screen == expression::ScreenKind::face)
                for (int row = std::max(y, 8); row < std::min(y + stripHeight, 36); ++row)
                    statusCrc = esp_rom_crc32_le(statusCrc,
                        reinterpret_cast<const uint8_t*>(pixels.data() + (row - y) * width + 284), 28 * 2);
            if (captionFrame && menu.screen == expression::ScreenKind::face) {
                for (int cy = std::max(y, 202); cy < std::min(y + stripHeight, 226); ++cy) {
                    captionCrc = esp_rom_crc32_le(captionCrc,
                        reinterpret_cast<const uint8_t*>(pixels.data() + (cy - y) * width + 18), 284 * 2);
                    captionPixels += 284;
                }
            }
            if (proofRequested && menu.screen == expression::ScreenKind::face && menu.faceButton.token) {
                const auto& box = menu.faceButton;
                for (int line = std::max<int>(y, box.y); line < std::min(y + stripHeight, box.y + box.height);
                     ++line) {
                    const auto* data =
                        reinterpret_cast<const uint8_t*>(pixels.data() + (line - y) * width + box.x);
                    overlayCrc = esp_rom_crc32_le(overlayCrc, data, box.width * sizeof(uint16_t));
                    overlayPixels += box.width;
                }
            }
            if (panelRequested) {
                for (int row = 0; row < stripHeight; ++row)
                    proofCrc = esp_rom_crc32_le(proofCrc,
                                                reinterpret_cast<const uint8_t*>(pixels.data() + row * width +
                                                                                 expression::drawerOpenX),
                                                (width - expression::drawerOpenX) * sizeof(uint16_t));
                panelPixels += stripHeight * (width - expression::drawerOpenX);
            }
            if (proofRequested && y + stripHeight > 44) {
                const int offset = std::max(0, 44 - y) * width;
                proofCrc =
                    esp_rom_crc32_le(proofCrc, reinterpret_cast<const uint8_t*>(pixels.data() + offset),
                                     (width * stripHeight - offset) * sizeof(uint16_t));
            }
            if (watchY >= y && watchY < y + stripHeight)
                watchedPixel = pixels[(watchY - y) * width + watchX];
#endif
            bool forceTransfer = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            forceTransfer = proofRequested || panelRequested || edgeMode != 2 ||
                            (watchY >= y && watchY < y + stripHeight);
#endif
            auto& previous = solidBands[y / rows];
            const bool solid =
                !widgetFrame && std::all_of(pixels.begin(), pixels.begin() + width * stripHeight,
                                            [&](uint16_t pixel) { return pixel == frame.secondary; });
            if (forceTransfer || !solid || previous != frame.secondary)
                display.pushImage(0, y, width, stripHeight, pixels.data());
            previous = solid ? int32_t(frame.secondary) : -1;
        }
        if (split) {
            display.clearClipRect();
            pushDrawer(panelDirty);
        }
        drawerSplit = split;
        display.endWrite();
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (renderUs) {
            display.waitDMA();
            drawerTrace.present(renderUs, esp_timer_get_time(), true);
        }
#endif
        if (widgetFrame)
            stackchan::usb::approvalFrame(menu.mainSession, menu.widgetRevision);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (badgeFrame >= 0 && endY >= 36)
            taskBadgeCrcs[badgeFrame] = taskBadgeCrc;
        if (mediaStatus != usb::MediaStatus::idle && menu.screen == expression::ScreenKind::face && endY >= 36)
            statusCrcs[unsigned(mediaStatus)][statusBadge.frame(ms)] = statusCrc;
        if (captionPixels == 284 * 24)
            lastCaptionCrc = captionCrc;
        if (widgetFrame && captureApproval && approvalPixels == width * height) {
            approvalProofSession = menu.mainSession;
            firstApprovalCrc = approvalCrc;
        }
#endif
        if (const auto event = widgetDisplay.completedPasswordSubmit()) {
            InputEvent input{event, widgetDisplay.session()};
            if (xQueueSend(inputs, &input, 0) == pdTRUE)
                widgetDisplay.acknowledgePasswordSubmit();
        }
        bus.unlock();
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        drawerTrace.frame(playback);
        if (traceCommand >= 0) {
            drawerTrace.report();
            drawerTrace.start(unsigned(traceCommand));
        }
        if (edgeMode != 2) {
            const uint16_t probe = edgeMode == 0 ? 0x2125 : 0x07ff;
            const int edge = int(std::find(edgeRow.begin(), edgeRow.end(), probe) - edgeRow.begin());
            ESP_LOGI("ui-edge", "mode=%d x=%d sample=%llu shown=%llu target=%d start=%llu from=%d", edgeMode,
                     edge, (unsigned long long)nowMs, (unsigned long long)esp_timer_get_time(),
                     int(menu.opened), (unsigned long long)menu.drawerStartedMs, menu.drawerFrom);
        }
        if (proofRequested) {
            for (unsigned state = 1; state < statusCrcs.size(); ++state) {
                const auto& frames = statusCrcs[state];
                ESP_LOGI("usb-media", "state=%u crcs=%08lx,%08lx,%08lx,%08lx", state,
                         (unsigned long)frames[0], (unsigned long)frames[1],
                         (unsigned long)frames[2], (unsigned long)frames[3]);
            }
            ESP_LOGI("usb-caption", "visible=%d last=%08lx mouth=%d steps=%x", captionVisible,
                     (unsigned long)lastCaptionCrc, dockMouth, dockMouthSteps);
            ESP_LOGI("usb-approval", "first-frame=%08lx", (unsigned long)firstApprovalCrc);
            ESP_LOGI("usb-task", "frame=%d crcs=%08lx,%08lx,%08lx,%08lx", badgeFrame,
                     (unsigned long)taskBadgeCrcs[0], (unsigned long)taskBadgeCrcs[1],
                     (unsigned long)taskBadgeCrcs[2], (unsigned long)taskBadgeCrcs[3]);
            if (overlayPixels)
                ESP_LOGI("ui-button", "crc=%08x pixels=%u pressed=%d", unsigned(overlayCrc),
                         unsigned(overlayPixels), int(menu.faceButtonPressed));
            constexpr auto caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
            ESP_LOGI("ui-heap", "free=%u largest=%u", unsigned(heap_caps_get_free_size(caps)),
                     unsigned(heap_caps_get_largest_free_block(caps)));
            ESP_LOGI("ui-proof", "crc=%08x emotion=%u eyeL=%.9g eyeR=%.9g mouth=%.9g breath=%d hand=%s handMs=%u prop=%s propMs=%u effect=%s effectMs=%u bar=%d design=%u lx=%.9g ly=%.9g rx=%.9g ry=%.9g",
                     unsigned(proofCrc), unsigned(frame.emotion), frame.leftEye * eyelid, frame.rightEye * eyelid,
                     mouth, int(motion.breathOffset), frame.hand.key().empty() ? "-" : frame.hand.name.data(),
                     unsigned(ms-frame.hand.startMs), frame.prop.key().empty() ? "-" : frame.prop.name.data(),
                     unsigned(ms-frame.prop.startMs), frame.effect.key().empty() ? "-" : frame.effect.name.data(),
                     unsigned(ms-frame.effect.startMs), int(menu.appBarVisible), unsigned(frame.design),
                     motion.left.x, motion.left.y, motion.right.x, motion.right.y);
        }
        if (panelRequested)
            ESP_LOGI("ui-panel", "crc=%08x pixels=%u edge=%d page=%d rows=%u scroll=%d lvgl=%d",
                     static_cast<unsigned>(proofCrc), panelPixels, menu.drawerEdge, menu.drawerPage,
                     expression::drawerRowCount(menu), menu.scroll, int(drawerFrame));
        if (watchX >= 0 && lastPixel != watchedPixel) {
            ESP_LOGI("ui-pixel", "presented x=%d y=%d rgb565=%04x", watchX, watchY, unsigned(watchedPixel));
            lastPixel = watchedPixel;
        }
        std::array<char, 41> title{};
        for (size_t i = 0; i + 1 < title.size() && i < sizeof(menu.view.text) && menu.view.text[i]; ++i) {
            const auto c = static_cast<unsigned char>(menu.view.text[i]);
            title[i] = c < 32 || c == 127 ? '?' : static_cast<char>(c);
        }
        const bool drawerPresented =
            menu.drawerEdge == expression::drawerOpenX || (menu.drawerEdge < width && lastDrawer);
        if (int(menu.screen) != lastScreen || int(menu.appCount) != lastAppCount ||
            menu.activeHandle != lastHandle || menu.appBarVisible != lastAppBar ||
            drawerPresented != lastDrawer || title != lastTitle) {
            const char* activeId = "";
            for (unsigned i = 0; i < menu.appCount; ++i)
                if (menu.apps[i].handle == menu.activeHandle) activeId = menu.apps[i].id;
            ESP_LOGI("ui-lcd", "presented screen=%d bar=%d drawer=%d apps=%u active=%u id=%.64s view=%.40s",
                     int(menu.screen), int(menu.appBarVisible), int(drawerPresented), unsigned(menu.appCount),
                     unsigned(menu.activeHandle), activeId, title.data());
            lastScreen = int(menu.screen);
            lastAppCount = int(menu.appCount);
            lastHandle = menu.activeHandle;
            lastAppBar = menu.appBarVisible;
            lastDrawer = drawerPresented;
            lastTitle = title;
        }
#endif
        voice::coreS3Audio().framePresented();
        scene.framePresented();
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
#if CONFIG_STACKCHAN_TRACE_ALL_PLAYBACK_RENDER
        const bool tracePlayback = playback.active;
#else
        const bool tracePlayback = playback.active && ModHttpStream::receivingBody();
#endif
        trace.presented(tracePlayback,
                        motion.breathOffset, eyelid, mouth, frame.hand.key() == "clap");
#endif
        sleepUntilSample(sampledAt);
    }
}
}

void stackchan_mod_start(board::Board& board) {
    stackchan_load_clock_zone();
    stackchan::unit::configure(board.kind()==board::BoardKind::M5Base);
    stackchan::ble::setPreferenceBoard(board.kind() == board::BoardKind::M5Base);
    inputs = xQueueCreate(16, sizeof(InputEvent));
    if (!inputs) { ESP_LOGE("stackchan", "Input queue allocation failed"); return; }
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    testCoordinates = xQueueCreate(16, sizeof(TouchCommand));
    if (!testCoordinates || xTaskCreate(consoleTask, "test-touch", 4096, nullptr, 1, nullptr) != pdPASS) {
        ESP_LOGE("ui-touch", "Coordinate test input unavailable");
        return;
    }
#endif
    nvs_handle_t uiPreferences{};
    if (nvs_open("ui",NVS_READONLY,&uiPreferences)==ESP_OK) {
        char language[64]{};
        size_t n=sizeof(language);
        if (nvs_get_str(uiPreferences,"language",language,&n)==ESP_OK)
            drawer.setLocale(expression::normalizeLocale(language));
        nvs_close(uiPreferences);
    }
    constexpr BaseType_t renderCore = portNUM_PROCESSORS > 1 ? 1 : 0;
    TaskHandle_t renderer{};
    if (xTaskCreatePinnedToCore(renderTask, "stackchan-render", 10240, &board, 2, &renderer, renderCore) !=
        pdPASS) {
        ESP_LOGE("stackchan", "Display task creation failed");
        return;
    }
    auto error = stackchan_start_network(network);
    if (error != ESP_OK) {
        network = NetworkState::failed;
        ESP_LOGE("stackchan", "Wi-Fi initialization: %s", esp_err_to_name(error));
    }
    auto& audio = voice::coreS3Audio();
    auto hardware = robot_io::open(board);
    static StackchanContext context{scene,           {{audio}, {audio}},        {network},        {},
                                    hardware.motion, hardware.servoMaintenance, hardware.lighting};
    context.drawer = &drawer;
    context.gaze = &motion::gazeController(scene,hardware.motion);
    auto& devices = input::device(board);
    if (xTaskCreate(inputTask, "stackchan-input", 4096, &devices, 1, nullptr) == pdPASS)
        context.inputDevices = &devices;
    else ESP_LOGE("stackchan", "Input task allocation failed");
    context.balloon = &balloon;
    context.camera = &camera::device(board::profile_for(board.kind()).has_camera);
    static InstalledMod installed(context, espIdfModPlatform());
    modReady.store(installed.start() == mod_loader::Installed::loaded);
    xTaskNotifyGive(renderer);
    for (;;) {
        InputEvent event{};
        installed.fireTimer();
        const auto delay = installed.timerDelayMs();
        const TickType_t wait = delay ? std::max<TickType_t>(1, pdMS_TO_TICKS(*delay)) : portMAX_DELAY;
        if (xQueueReceive(inputs, &event, wait) != pdTRUE) continue;
        if (event.drawerRevision && !drawer.drawerInputCurrent(event.drawerRevision))
            continue;
        installed.touchEnded(event.code, event.mainSession);
    }
}
